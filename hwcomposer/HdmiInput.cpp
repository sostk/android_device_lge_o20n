//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "HdmiInput.h"

#include <errno.h>
#include <fcntl.h>
#include <log/log.h>
#include <math.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>

namespace {
constexpr char kPorts[] = "/dev/video12", kWindow[] = "/dev/video30";
constexpr int kPanelWidth = 3840, kPanelHeight = 2160;
constexpr auto kLookEvery = std::chrono::milliseconds(250);

// LG's additions to V4L2, linux/v4l2-ext/videodev2-ext.h
constexpr uint32_t kHdmi = V4L2_CID_USER_BASE + 0x5000, kVsc = V4L2_CID_USER_BASE + 0x2000;
constexpr uint32_t kTiming = kHdmi + 0, kConnected = kHdmi + 8, kDisconnect = kHdmi + 12;
constexpr uint32_t kWinRegion = kVsc + 0, kConnectInfo = kVsc + 12;
constexpr uint32_t kFromNothing = 0, kFromHdmi = 3, kToNothing = 0, kToDisplay = 1;
struct rect16 { uint16_t x, y, w, h; };
struct timing_info {
    uint32_t port;
    uint16_t hFreq, vFreq, hTotal, vTotal, hPorch, vPorch;
    rect16 active;
    uint16_t scanType;
    uint32_t hdmi, depth;
    uint8_t lowLatency;
};
struct connection_state { uint32_t port; uint8_t state; };
struct win_region { rect16 crop, size, out; uint32_t rotation; };
struct connect_info { uint32_t source; uint8_t index, attr; uint32_t to; };
static_assert(sizeof(timing_info) == 40 && sizeof(connection_state) == 8 && sizeof(win_region) == 28 && sizeof(connect_info) == 12);

template <typename T>
bool control(int fd, bool set, uint32_t id, T* value) {
    v4l2_ext_control c = {};
    c.id = id;
    c.size = sizeof(T);
    c.string = reinterpret_cast<char*>(value);
    v4l2_ext_controls all = {};
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    all.count = 1;
    all.controls = &c;
    // these drivers answer some errors with positive numbers
    const int r = TEMP_FAILURE_RETRY(ioctl(fd, set ? VIDIOC_S_EXT_CTRLS : VIDIOC_G_EXT_CTRLS, &all));
    if (r) ALOGE("HDMI input, control 0x%x: %d %s", id, r, r < 0 ? strerror(errno) : "");
    return !r;
}
}  // namespace

bool HdmiInput::show(int port, const hwc_rect_t& to) {
    if (port != mPort) {
        hide();
        const auto now = std::chrono::steady_clock::now();
        if (port == mFailed && now < mRetryAt) return false;    // this is asked for every frame
        mFailed = 0;
        if (!start(port)) {
            mFailed = port;
            mRetryAt = now + std::chrono::seconds(1);
            return false;
        }
    }
    const double kx = (double)kPanelWidth / mScreenWidth, ky = (double)kPanelHeight / mScreenHeight;
    auto even = [](double v) { return (int)lround(v / 2) * 2; };
    Rect r;
    r.x = std::clamp(even(to.left * kx), 0, kPanelWidth - 16);
    r.y = std::clamp(even(to.top * ky), 0, kPanelHeight - 16);
    r.w = std::clamp(even(to.right * kx) - r.x, 16, kPanelWidth - r.x);
    r.h = std::clamp(even(to.bottom * ky) - r.y, 16, kPanelHeight - r.y);
    std::lock_guard<std::mutex> l(mLock);
    if (!(r == mTo)) {
        mTo = r;
        mWake.notify_one();
    }
    return true;
}

bool HdmiInput::start(int port) {
    int input = port;
    connect_info from = {kFromHdmi, uint8_t(port - 1), 0, kToDisplay};    // the window counts from 0
    mPorts = open(kPorts, O_RDWR | O_CLOEXEC);
    mWindow = open(kWindow, O_RDWR | O_CLOEXEC);
    mPort = port;
    if (mPorts < 0 || mWindow < 0 || ioctl(mPorts, VIDIOC_S_INPUT, &input)) {
        ALOGE("HDMI %d: %s", port, strerror(errno));
    } else if (control(mWindow, true, kConnectInfo, &from)) {
        ALOGI("HDMI %d on the screen", port);
        mStop = false;
        mTo = {};
        mThread = std::thread(&HdmiInput::follow, this);
        return true;
    }
    hide();
    return false;
}

void HdmiInput::hide() {
    if (mThread.joinable()) {
        {
            std::lock_guard<std::mutex> l(mLock);
            mStop = true;
        }
        mWake.notify_one();
        mThread.join();
    }
    if (mWindow >= 0) {
        connect_info nothing = {kFromNothing, 0, 0, kToNothing};
        control(mWindow, true, kConnectInfo, &nothing);
        close(mWindow);
    }
    if (mPorts >= 0) {
        v4l2_control off = {kDisconnect, mPort};    // the port may save power again
        if (ioctl(mPorts, VIDIOC_S_CTRL, &off)) ALOGE("HDMI %d off: %s", mPort, strerror(errno));
        close(mPorts);
    }
    mPorts = mWindow = -1;
    mPort = 0;
}

// {0, 0}: no picture comes in
HdmiInput::Size HdmiInput::signal() {
    connection_state c = {(uint32_t)mPort, 0};
    if (!control(mPorts, false, kConnected, &c) || !c.state) return {0, 0};
    timing_info t = {};
    t.port = mPort;
    if (!control(mPorts, false, kTiming, &t)) return {0, 0};
    const Size s = {t.active.w, t.active.h};
    return s.w >= 320 && s.w <= 4096 && s.h >= 200 && s.h <= 2304 ? s : Size{0, 0};
}

bool HdmiInput::place(const Size& s, const Rect& to) {
    Rect r = to;
    // computers have other shapes. The 720 and 1440 wide ones of videos have no square pixels: they fill the screen
    const double shape = (double)s.w / s.h;
    if (s.w != 720 && s.w != 1440 && s.h > 576 && fabs(shape - 16 / 9.0) > 0.15) {
        if (shape * r.h < r.w) {
            r.w = (int)(shape * r.h / 2) * 2;
            r.x += (to.w - r.w) / 4 * 2;
        } else {
            r.h = (int)(r.w / shape / 2) * 2;
            r.y += (to.h - r.h) / 4 * 2;
        }
    }
    auto w16 = [](int v) { return (uint16_t)v; };
    win_region w = {{0, 0, w16(s.w), w16(s.h)}, {0, 0, w16(s.w), w16(s.h)}, {w16(r.x), w16(r.y), w16(r.w), w16(r.h)}, 0};
    ALOGI("HDMI %d: %dx%d at %dx%d+%d+%d", mPort, s.w, s.h, r.w, r.h, r.x, r.y);
    return control(mWindow, true, kWinRegion, &w);
}

void HdmiInput::follow() {
    Size seen = {}, placed = {};
    Rect at = {};
    std::unique_lock<std::mutex> l(mLock);
    while (!mStop) {
        const Rect to = mTo;
        l.unlock();
        const Size now = signal();
        // twice the same: while a device changes its picture, the numbers can be half old, half new
        if (now.w && now == seen && to.w && (!(now == placed) || !(to == at)) && place(now, to)) {
            placed = now;
            at = to;
        }
        if (!now.w) placed = {};    // it comes back as a new one
        seen = now;
        l.lock();
        mWake.wait_for(l, kLookEvery, [&] { return mStop || !(mTo == to); });
    }
}
