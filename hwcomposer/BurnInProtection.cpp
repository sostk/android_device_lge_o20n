//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "BurnInProtection.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <pthread.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <chrono>
#include <thread>

#include "OrbitPath.h"

namespace {
constexpr int kPanelWidth = 3840, kPanelHeight = 2160;
constexpr auto kStep = std::chrono::minutes(3);    // webOS: a bit less than 3

// LG's additions to V4L2, linux/v4l2-ext/videodev2-ext.h
constexpr uint32_t kOrbitWindow = V4L2_CID_USER_BASE + 0x2000 + 17, kOrbitMove = kOrbitWindow + 1;
struct vsc_rect { uint16_t x, y, w, h; };
struct vsc_orbit { vsc_rect osd_input, video_input, osd_output, video_output; };
static_assert(sizeof(vsc_orbit) == 32);

vsc_rect small(const BurnInProtection::Rect& r) { return {(uint16_t)r.x, (uint16_t)r.y, (uint16_t)r.w, (uint16_t)r.h}; }

bool send(int window, uint32_t id, vsc_orbit o) {
    v4l2_ext_control c = {};
    c.id = id;
    c.size = sizeof(o);
    c.string = reinterpret_cast<char*>(&o);
    v4l2_ext_controls all = {};
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    all.count = 1;
    all.controls = &c;
    if (TEMP_FAILURE_RETRY(ioctl(window, VIDIOC_S_EXT_CTRLS, &all)) >= 0) return true;
    ALOGE("burn-in protection: %s", strerror(errno));
    return false;
}
}  // namespace

bool BurnInProtection::set(bool bigger) {
    // always the size of the menus on this TV, see gralloc
    const vsc_rect menus = {0, 0, 1920, 1080};
    const vsc_rect to = {0, 0, uint16_t(kPanelWidth + (bigger ? OrbitPath::kWidth : 0)), uint16_t(kPanelHeight + (bigger ? OrbitPath::kHeight : 0))};
    return send(mWindow, kOrbitWindow, {menus, small(mIn), to, small(mOut)});
}

bool BurnInProtection::move(const OrbitPath& p) {
    const vsc_rect panel = {0, 0, kPanelWidth, kPanelHeight};
    return send(mWindow, kOrbitMove, {{(uint16_t)p.x, (uint16_t)p.y, kPanelWidth, kPanelHeight}, small(mIn), panel, small(mOut)});
}

void BurnInProtection::video(const Rect& in, const Rect& out) {
    std::lock_guard<std::mutex> l(mLock);
    mIn = in;
    mOut = out;
    if (mWindow < 0) return;    // it is sent with the rest
    set(true);
    move(mAt);
}

void BurnInProtection::shown() {
    std::call_once(mOnce, [this] {
        std::lock_guard<std::mutex> l(mLock);
        // stays open: this is also the device of the video plane
        mWindow = open("/dev/video30", O_RDWR | O_CLOEXEC);
        if (mWindow < 0) {
            ALOGW("no burn-in protection, /dev/video30: %s", strerror(errno));
            return;
        }
        if (!set(true) || !move(mAt)) {
            close(mWindow);
            mWindow = -1;
            return;
        }
        ALOGI("burn-in protection is on");
        std::thread(&BurnInProtection::run, this).detach();
    });
}

void BurnInProtection::again() {
    std::lock_guard<std::mutex> l(mLock);
    if (mWindow < 0) return;
    set(true);
    move(mAt);
    mAgain = true;
    mWake.notify_all();
}

void BurnInProtection::run() {
    pthread_setname_np(pthread_self(), "burn-in");
    // The display's firmware misses the call right after the first picture (measured: 10 ms later is too early), and it ignores the
    // same values. So once more a bit later, off and on, else the picture can stay slanted.
    static constexpr int kWaits[] = {300, 2700, 12000};
    size_t n = 0;
    std::unique_lock<std::mutex> l(mLock);
    while (true) {
        const std::chrono::milliseconds wait = n < std::size(kWaits) ? std::chrono::milliseconds(kWaits[n]) : kStep;
        if (mWake.wait_for(l, wait, [this] { return mAgain; })) {
            mAgain = false;
            n = 0;
            continue;
        }
        if (n < std::size(kWaits)) {
            n++;
            set(false);
            OrbitPath none;
            none.x = none.y = 0;
            move(none);
            l.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            l.lock();
            set(true);
            move(mAt);
            ALOGI("burn-in protection set again");
            continue;
        }
        mAt.next();
        if (move(mAt)) continue;
        close(mWindow);
        mWindow = -1;
        return;
    }
}
