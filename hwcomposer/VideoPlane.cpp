//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "VideoPlane.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <math.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>

#include "../codec2/lg_vo.h"

namespace {
constexpr char kWindowDevice[] = "/dev/video30";    // window 0, the whole screen
constexpr unsigned int kWindowPort = 0;
// the TV counts its windows in pixels of the panel, whatever size the menus have
constexpr int kPanelWidth = 3840, kPanelHeight = 2160;

// LG's additions to V4L2, linux/v4l2-ext/videodev2-ext.h
constexpr uint32_t kVsc = V4L2_CID_USER_BASE + 0x2000;
constexpr uint32_t kVscWinRegion = kVsc + 0, kVscConnectInfo = kVsc + 12;
constexpr uint32_t kFromNothing = 0, kFromDecoder = 4, kToNothing = 0, kToDisplay = 1;
struct vsc_rect { uint16_t x, y, w, h; };
struct vsc_win_region { vsc_rect crop, size, out; uint32_t rotation; };
struct vsc_connect_info { uint32_t source; uint8_t index, attr; uint32_t to; };
static_assert(sizeof(vsc_win_region) == 28 && sizeof(vsc_connect_info) == 12);

#define CALL(fd, cmd, arg) call(fd, #cmd, cmd, (unsigned long)(arg))
int call(int fd, const char* name, unsigned long cmd, unsigned long arg) {
    const int r = TEMP_FAILURE_RETRY(ioctl(fd, cmd, arg));
    if (r < 0) ALOGE("%s: %s", name, strerror(errno));
    return r;
}

template <typename T>
bool setWindowControl(int fd, uint32_t id, const T& value) {
    v4l2_ext_control c = {};
    c.id = id;
    c.size = sizeof(value);
    c.string = reinterpret_cast<char*>(const_cast<T*>(&value));
    v4l2_ext_controls all = {};
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    all.count = 1;
    all.controls = &c;
    return CALL(fd, VIDIOC_S_EXT_CTRLS, &all) >= 0;
}
}  // namespace

VideoPlane::VideoPlane(int screenWidth, int screenHeight) : mScreenWidth(screenWidth), mScreenHeight(screenHeight) {}

bool VideoPlane::open() {
    if (mVo >= 0) return true;
    mVo = ::open("/dev/vo", O_RDWR | O_CLOEXEC);
    mWindow = ::open(kWindowDevice, O_RDWR | O_CLOEXEC);
    vo_output_port port = {kWindowPort, 1};
    if (mVo < 0 || mWindow < 0) {
        ALOGE("/dev/vo or %s: %s", kWindowDevice, strerror(errno));
    } else if (setWindowControl(mWindow, kVscConnectInfo, vsc_connect_info{kFromDecoder, 0, 0, kToDisplay}) &&
               CALL(mVo, VO_SET_DE_ID, 0) >= 0 && CALL(mVo, VO_SET_OUTPUT_PORT, &port) >= 0 && CALL(mVo, VO_SET_FREERUN, 1) >= 0) {
        CALL(mVo, VO_SET_FRAMERATE_ES, 60 << 16 | 1);
        CALL(mVo, VO_SET_FRAMERATE_CONTAINER, 60 << 16 | 1);
        return true;
    }
    hide();
    return false;
}

void VideoPlane::hide() {
    if (mVo >= 0) {
        vo_output_port port = {kWindowPort, 0};
        CALL(mVo, VO_FLUSH_ALL, 0);
        CALL(mVo, VO_SET_OUTPUT_PORT, &port);
        ::close(mVo);
    }
    if (mWindow >= 0) {
        setWindowControl(mWindow, kVscConnectInfo, vsc_connect_info{kFromNothing, 0, 0, kToNothing});
        ::close(mWindow);
    }
    mVo = mWindow = -1;
    mNumber = 0;
    mWidth = mHeight = mStride = 0;
    mIn = mOut = {};
}

bool VideoPlane::setWindow(const Rect& in, int width, int height, const Rect& out) {
    auto r = [](const Rect& a) { return vsc_rect{(uint16_t)a.x, (uint16_t)a.y, (uint16_t)a.w, (uint16_t)a.h}; };
    return setWindowControl(mWindow, kVscWinRegion, vsc_win_region{r(in), {0, 0, (uint16_t)width, (uint16_t)height}, r(out), 0});
}

bool VideoPlane::show(const VideoTicket& t, const hwc_frect_t& from, const hwc_rect_t& to) {
    if (!open()) return false;
    const int w = t.shownWidth(), h = t.shownHeight();
    const bool newSize = t.width != mWidth || t.height != mHeight || t.stride != mStride;
    if (newSize) {
        vo_framebuffer_info info = {t.width, t.height, t.stride};
        if (CALL(mVo, VO_SET_FRAMEBUFFER_INFO, &info) < 0) return false;
        CALL(mVo, VO_SET_PAR, 1 << 16 | 1);
        CALL(mVo, VO_SET_COLOR_SUBSAMPLE, 2 << 16 | 2);
        mWidth = t.width; mHeight = t.height; mStride = t.stride;
    }

    // what sticks out of the screen has to go, from the picture too
    const double tw = std::max(1, to.right - to.left), th = std::max(1, to.bottom - to.top);
    const double x0 = std::clamp(to.left, 0, mScreenWidth), x1 = std::clamp(to.right, 0, mScreenWidth);
    const double y0 = std::clamp(to.top, 0, mScreenHeight), y1 = std::clamp(to.bottom, 0, mScreenHeight);
    if (x1 - x0 < 8 || y1 - y0 < 8) return false;
    const double fw = from.right - from.left, fh = from.bottom - from.top;
    auto even = [](double v) { return (int)lround(v / 2) * 2; };
    auto rect = [&](double l, double tp, double r, double b, int maxW, int maxH) {
        Rect a = {std::clamp(even(l), 0, maxW - 16), std::clamp(even(tp), 0, maxH - 16), 0, 0};
        a.w = std::clamp(even(r) - a.x, 16, maxW - a.x);
        a.h = std::clamp(even(b) - a.y, 16, maxH - a.y);
        return a;
    };
    const Rect in = rect((from.left + (x0 - to.left) / tw * fw) * w, (from.top + (y0 - to.top) / th * fh) * h,
                         (from.left + (x1 - to.left) / tw * fw) * w, (from.top + (y1 - to.top) / th * fh) * h, w, h);
    const double kx = (double)kPanelWidth / mScreenWidth, ky = (double)kPanelHeight / mScreenHeight;
    const Rect out = rect(x0 * kx, y0 * ky, x1 * kx, y1 * ky, kPanelWidth, kPanelHeight);
    if (newSize || !(in == mIn) || !(out == mOut)) {
        if (!setWindow(in, w, h, out)) return false;
        ALOGI("video %dx%d, part %dx%d+%d+%d, at %dx%d+%d+%d", w, h, in.w, in.h, in.x, in.y, out.w, out.h, out.x, out.y);
        mIn = in; mOut = out;
    }

    if (t.number != mNumber) {
        vo_write p = {};
        p.priv = t.number;
        p.pts = (int64_t)(t.number % 1000000) * 1000000;
        p.crop_left = t.cropLeft; p.crop_right = t.cropRight; p.crop_top = t.cropTop; p.crop_bottom = t.cropBottom;
        p.display_period = 1;
        p.multi_picture_index = -1;
        p.addr_y = t.y; p.addr_cb = t.cb; p.addr_cr = t.cr;
        p.flags = 1;    // Android already waited for the right moment
        p.decoder_priv = t.priv;
        if (CALL(mVo, VO_WRITE_PICTURE, &p) < 0) return false;
        // the display holds the first one back until another one comes, that may be the same
        if (!mNumber || newSize) CALL(mVo, VO_WRITE_PICTURE, &p);
        mNumber = t.number;
    }
    return true;
}
