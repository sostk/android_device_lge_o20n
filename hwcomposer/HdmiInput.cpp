//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "HdmiInput.h"
#include "../hdmi/sockets.h"

#include <cutils/properties.h>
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
constexpr uint32_t kBlack = V4L2_CID_BG_COLOR;    // 1: the window is black, 0: it shows its picture
constexpr auto kLookEvery = std::chrono::milliseconds(250);

// LG's additions to V4L2, linux/v4l2-ext/videodev2-ext.h
constexpr uint32_t kHdmi = V4L2_CID_USER_BASE + 0x5000, kVsc = V4L2_CID_USER_BASE + 0x2000;
constexpr uint32_t kTiming = kHdmi + 0, kDrm = kHdmi + 1, kAvi = kHdmi + 4, kDolby = kHdmi + 6, kConnected = kHdmi + 8, kDisconnect = kHdmi + 12;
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
struct drm_info {
    uint32_t port;
    uint8_t version, length;
    uint32_t eotf, meta;
    uint16_t primaries[6], white[2], maxMastering, minMastering, maxContent, maxAverage;
};
struct avi_info {
    uint32_t port, mode, encoding, activeInfo, barInfo, scanInfo, colorimetry, aspect, activeAspect, scaling;
    uint8_t vic, repeat;
    uint32_t itContent, extendedColorimetry, rgbRange, yccRange, contentType, moreColorimetry;
    uint16_t bars[4];
    uint32_t packetStatus;
    uint8_t packet[31];
};
struct dolby_info { uint32_t port, type; };
struct connection_state { uint32_t port; uint8_t state; };
struct win_region { rect16 crop, size, out; uint32_t rotation; };
struct connect_info { uint32_t source; uint8_t index, attr; uint32_t to; };
static_assert(sizeof(timing_info) == 40 && sizeof(connection_state) == 8 && sizeof(win_region) == 28 && sizeof(connect_info) == 12);
static_assert(sizeof(drm_info) == 40 && sizeof(avi_info) == 112);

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
    int input = chip_port(port);
    connect_info from = {kFromHdmi, uint8_t(input - 1), 0, kToDisplay};    // the window counts from 0
    mPorts = open(kPorts, O_RDWR | O_CLOEXEC);
    mWindow = open(kWindow, O_RDWR | O_CLOEXEC);
    mPort = port;
    if (mPorts < 0 || mWindow < 0 || ioctl(mPorts, VIDIOC_S_INPUT, &input)) {
        ALOGE("HDMI %d: %s", port, strerror(errno));
    } else if (mute(true); control(mWindow, true, kConnectInfo, &from)) {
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
        mute(true);
        connect_info nothing = {kFromNothing, 0, 0, kToNothing};
        control(mWindow, true, kConnectInfo, &nothing);
        mProtection.video({}, {});
        mHdr.set(mWindow, {});  // for whatever is shown there next
        mColours.video(PictureTables::NORMAL);
        mTables.forget();
        close(mWindow);
    }
    if (mPorts >= 0) {
        v4l2_control off = {kDisconnect, chip_port(mPort)};    // the port may save power again
        if (ioctl(mPorts, VIDIOC_S_CTRL, &off)) ALOGE("HDMI %d off: %s", mPort, strerror(errno));
        close(mPorts);
    }
    mPorts = mWindow = -1;
    mPort = 0;
}

// The window starts black (the kernel says scaler_local_mute ON, 777) and stays so until it is told. Like webOS: black while an
// input is connected or its picture changes, and when nothing is shown
void HdmiInput::mute(bool on) {
    v4l2_control c = {kBlack, on};
    if (ioctl(mWindow, VIDIOC_S_CTRL, &c)) ALOGE("HDMI %d, black %d: %s", mPort, on, strerror(errno));
}

// width 0: no picture comes in
HdmiInput::Size HdmiInput::signal() {
    connection_state c = {(uint32_t)chip_port(mPort), 0};
    if (!control(mPorts, false, kConnected, &c) || !c.state) return {};
    timing_info t = {};
    t.port = chip_port(mPort);
    if (!control(mPorts, false, kTiming, &t)) return {};
    const Size s = {t.active.w, t.active.h, t.scanType == 0, t.vFreq > 610};    // vFreq is in tenths
    return s.w >= 320 && s.w <= 4096 && s.h >= 200 && s.h <= 2304 ? s : Size{};
}

// what the device says about its picture
Hdr::Picture HdmiInput::kind(const Size& s) {
    Hdr::Picture p;
    // these pictures look wrong without LG's library, so only when the devices were told that we take them (hdmi/)
    static const bool dolby = property_get_bool("ro.boot.o20n.dolby_vision", true);
    dolby_info v = {(uint32_t)chip_port(mPort), 0};
    if (dolby && control(mPorts, false, kDolby, &v) && v.type) {
        p.type = v.type == 3 ? Hdr::DOLBY_LL : Hdr::DOLBY;
        return p;
    }
    drm_info d = {};
    d.port = chip_port(mPort);
    if (control(mPorts, false, kDrm, &d) && (d.eotf == 2 || d.eotf == 3)) p.type = d.eotf == 2 ? Hdr::HDR10 : Hdr::HLG;
    if (p.type == Hdr::HDR10) p.peak = Hdr::peak(d.maxMastering, d.maxContent);
    avi_info a = {};
    a.port = chip_port(mPort);
    if (!control(mPorts, false, kAvi, &a)) return p;
    if (a.colorimetry == 3 && (a.extendedColorimetry == 5 || a.extendedColorimetry == 6)) p.colours = 2;
    else if (a.colorimetry == 1) p.colours = 0;
    else if (a.colorimetry == 2 || a.encoding == 0 || a.encoding == 3) p.colours = 1;
    else p.colours = s.h > 576;     // it doesn't say
    return p;
}

bool HdmiInput::place(const Size& s, const Rect& to, const Shape& shape) {
    const Shape::Rect f = shape.from(s.w, s.h), r = shape.at(s.w, s.h, {to.x, to.y, to.w, to.h});
    auto w16 = [](int v) { return (uint16_t)v; };
    win_region w = {{w16(f.x), w16(f.y), w16(f.w), w16(f.h)}, {0, 0, w16(s.w), w16(s.h)}, {w16(r.x), w16(r.y), w16(r.w), w16(r.h)}, 0};
    ALOGI("HDMI %d: %dx%d+%d+%d of %dx%d at %dx%d+%d+%d", mPort, f.w, f.h, f.x, f.y, s.w, s.h, r.w, r.h, r.x, r.y);
    if (!control(mWindow, true, kWinRegion, &w)) return false;
    mProtection.video({f.x, f.y, f.w, f.h}, {r.x, r.y, r.w, r.h});
    return true;
}

void HdmiInput::follow() {
    Size seen = {}, placed = {};
    Rect at = {};
    Shape as;
    Hdr::Picture kindSeen, kindSet;
    bool told = false, black = true;
    std::unique_lock<std::mutex> l(mLock);
    while (!mStop) {
        const Rect to = mTo;
        l.unlock();
        const Size now = signal();
        char text[PROPERTY_VALUE_MAX];
        property_get(SHAPE_PROPERTY, text, "");
        const Shape shape = Shape::parse(text);
        const Hdr::Picture what = now.w ? kind(now) : Hdr::Picture{};
        if (now.w && now == seen && what == kindSeen && (!told || !(what == kindSet))) {
            mHdr.set(mWindow, what);
            mColours.video(what.type == Hdr::SDR ? PictureTables::NORMAL : what.type == Hdr::HDR10 || what.type == Hdr::HLG ? PictureTables::HDR : PictureTables::DOLBY);
            kindSet = what;
            told = true;
        }
        kindSeen = what;
        const bool steady = now.w && now == placed && what == kindSet;    // since the last look
        // before it is seen. The driver goes back to its own values when it notices the new picture, that is over by now
        if (steady) mTables.update({false, Hdr::pqType(what.type), what.colours == 2, now.h, now.interlaced, now.fast});
        if (black && steady) {    // webOS waits 60 to 330 ms
            mute(false);
            black = false;
            ALOGI("HDMI %d: shown", mPort);
        } else if (!black && (!now.w || !(now == placed))) {
            mute(true);
            black = true;
        }
        // twice the same: while a device changes its picture, the numbers can be half old, half new
        if (now.w && now == seen && to.w && (!(now == placed) || !(to == at) || !(shape == as)) && place(now, to, shape)) {
            placed = now;
            at = to;
            as = shape;
        }
        if (!now.w) placed = {};    // it comes back as a new one
        seen = now;
        l.lock();
        mWake.wait_for(l, kLookEvery, [&] { return mStop || !(mTo == to); });
    }
}
