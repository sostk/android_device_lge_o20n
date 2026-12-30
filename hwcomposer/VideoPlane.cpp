//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "VideoPlane.h"

#include <cutils/properties.h>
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
// With half pictures the display's clock and the video's are never quite the same, and nothing keeps them together. Usually one
// waits at most. When it is more, one is left out, else they would become more and more, and the decoder needs their memory again
constexpr int kMostWaiting = 1;
// Android already waited for the right moment, so every picture may come at once
constexpr int kAtOnce = 60 << 16 | 1;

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

VideoPlane::VideoPlane(int screenWidth, int screenHeight, BurnInProtection& protection, ScreenColours& colours)
    : mScreenWidth(screenWidth), mScreenHeight(screenHeight), mProtection(protection), mColours(colours), mFields(property_get_bool("ro.boot.o20n.fields", true)) {}

bool VideoPlane::open(bool dolby) {
    if (mVo >= 0 && dolby != mDolby) hide();    // only a new queue takes the flag
    if (mVo >= 0) return true;
    mVo = ::open("/dev/vo", O_RDWR | O_CLOEXEC);
    mWindow = ::open(kWindowDevice, O_RDWR | O_CLOEXEC);
    vo_output_port port = {kWindowPort, 1};
    if (mVo < 0 || mWindow < 0) {
        ALOGE("/dev/vo or %s: %s", kWindowDevice, strerror(errno));
    } else if (setBlack(true); setWindowControl(mWindow, kVscConnectInfo, vsc_connect_info{kFromDecoder, 0, 0, kToDisplay}) &&
               CALL(mVo, VO_SET_DE_ID, 0) >= 0 && CALL(mVo, VO_SET_OUTPUT_PORT, &port) >= 0 && CALL(mVo, VO_SET_FREERUN, 1) >= 0 &&
               (!dolby || CALL(mVo, VO_ADD_FLAGS, kVoDolby) >= 0)) {
        mDolby = dolby;
        mRate = 0;
        mInterlaced = false;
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
        setBlack(true);
        setWindowControl(mWindow, kVscConnectInfo, vsc_connect_info{kFromNothing, 0, 0, kToNothing});
        mProtection.video({}, {});
        setColours({0, 1, 0, 0});    // for whatever is shown there next
        mTables.forget();
        ::close(mWindow);
    }
    mVo = mWindow = -1;
    mNumber = 0;
    mWidth = mHeight = mStride = 0;
    mIn = mOut = {};
}

// The window starts black and stays so until it is told, see HdmiInput::mute()
void VideoPlane::setBlack(bool on) {
    v4l2_control c = {V4L2_CID_BG_COLOR, on};
    if (CALL(mWindow, VIDIOC_S_CTRL, &c) >= 0) mBlack = on;
}

// Normal pictures come out right without a word, so only when HDR starts, changes or ends
void VideoPlane::setColours(const VideoColours& c) {
    Hdr::Picture p;
    if (c.type == 3) {
        p.type = Hdr::DOLBY;    // LG's library does the colours
    } else if (c.type) {
        p.type = c.type == 1 ? Hdr::HDR10 : Hdr::HLG;
        p.colours = c.primaries;
        if (p.type == Hdr::HDR10) p.peak = Hdr::peak(c.mastering, c.content);
    }
    if (p == mPicture) return;
    mHdr.set(mWindow, p);
    mColours.video(p.type == Hdr::SDR ? PictureTables::NORMAL : p.type == Hdr::DOLBY ? PictureTables::DOLBY : PictureTables::HDR);
    mPicture = p;
}

// Half pictures follow the display's own clock, that needs the true rate: at 60 a second it would show the first half again before
// the next picture comes, and things that move would jump back. Films between them stay at that rate, too.
void VideoPlane::setRate(const VideoTicket& t) {
    int rate = kAtOnce;
    mInterlaced |= mFields && t.interlace;
    if (mInterlaced) {
        int n = t.rate, by = t.rateBy;
        if (n > 31 * by) n % 2 ? by *= 2 : n /= 2;    // some count the halves
        rate = n >= 23 * by && n <= 31 * by && by <= 0xffff ? n << 16 | by : 25 << 16 | 1;
    }
    if (rate == mRate) return;
    CALL(mVo, VO_SET_FRAMERATE_ES, (unsigned int)rate);
    CALL(mVo, VO_SET_FRAMERATE_CONTAINER, (unsigned int)rate);
    if (mInterlaced) ALOGI("half pictures, %s first, %d/%d pictures a second", t.interlace == 2 ? "lower" : "upper", (unsigned int)rate >> 16, rate & 0xffff);
    mRate = rate;
}

void VideoPlane::setTables(const VideoTicket& t) {
    mTables.update({true, Hdr::pqType(mPicture.type), mPicture.colours == 2, t.shownHeight(), mInterlaced, t.rateBy > 0 && t.rate > 61 * t.rateBy});
}

bool VideoPlane::setWindow(const Rect& in, int width, int height, const Rect& out) {
    auto r = [](const Rect& a) { return vsc_rect{(uint16_t)a.x, (uint16_t)a.y, (uint16_t)a.w, (uint16_t)a.h}; };
    if (!setWindowControl(mWindow, kVscWinRegion, vsc_win_region{r(in), {0, 0, (uint16_t)width, (uint16_t)height}, r(out), 0})) return false;
    mProtection.video({in.x, in.y, in.w, in.h}, {out.x, out.y, out.w, out.h});
    return true;
}

bool VideoPlane::show(const VideoTicket& t, const hwc_frect_t& from, const hwc_rect_t& to) {
    if (!open(t.colours.type == 3)) return false;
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
        setColours(t.colours);
        if (newSize) mInterlaced = false;
        setRate(t);
        setTables(t);
        int waiting = 0;
        if (mInterlaced && mNumber && !newSize && CALL(mVo, VO_GET_DISPLAYING_QUEUE_SIZE, &waiting) >= 0 && waiting > kMostWaiting) {
            mNumber = t.number;
            return true;
        }
        vo_write p = {};
        p.priv = t.number;
        p.pts = (int64_t)(t.number % 1000000) * 1000000;
        p.crop_left = t.cropLeft; p.crop_right = t.cropRight; p.crop_top = t.cropTop; p.crop_bottom = t.cropBottom;
        p.interlace = mFields ? t.interlace : 0;    // the kernel counts them like the ticket
        p.display_period = p.interlace ? t.fields : 1;
        p.multi_picture_index = -1;
        p.addr_y = t.y; p.addr_cb = t.cb; p.addr_cr = t.cr;
        p.flags = 1;    // Android already waited for the right moment
        p.extra = t.extra;
        p.decoder_priv = t.priv;
        if (CALL(mVo, VO_WRITE_PICTURE, &p) < 0) return false;
        // the display holds the first one back until another one comes, that may be the same
        if (!mNumber || newSize) CALL(mVo, VO_WRITE_PICTURE, &p);
        if (mBlack) setBlack(false);
        mNumber = t.number;
    } else {
        setTables(t);    // the picture mode can change while the video is stopped
    }
    return true;
}
