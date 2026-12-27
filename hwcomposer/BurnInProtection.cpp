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

bool set(int window, uint32_t id, const vsc_rect& in, const vsc_rect& out) {
    vsc_orbit o = {};
    o.osd_input = in;
    o.osd_output = out;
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

bool move(int window, const OrbitPath& p) {
    return set(window, kOrbitMove, {(uint16_t)p.x, (uint16_t)p.y, kPanelWidth, kPanelHeight}, {0, 0, kPanelWidth, kPanelHeight});
}
}  // namespace

void BurnInProtection::shown() {
    std::call_once(mOnce, [this] {
        // stays open: this is also the device of the video plane
        const int window = open("/dev/video30", O_RDWR | O_CLOEXEC);
        if (window < 0) {
            ALOGW("no burn-in protection, /dev/video30: %s", strerror(errno));
            return;
        }
        // always the size of the menus on this TV, see gralloc
        const vsc_rect menus = {0, 0, 1920, 1080};
        const vsc_rect bigger = {0, 0, kPanelWidth + OrbitPath::kWidth, kPanelHeight + OrbitPath::kHeight};
        if (!set(window, kOrbitWindow, menus, bigger) || !move(window, OrbitPath{})) {
            close(window);
            return;
        }
        ALOGI("burn-in protection is on");
        std::thread(&BurnInProtection::run, this, window).detach();
    });
}

void BurnInProtection::run(int window) {
    pthread_setname_np(pthread_self(), "burn-in");
    OrbitPath p;
    // The display's firmware misses the call right after the first picture (measured: 10 ms later is too early), and it ignores the
    // same values. So once more a bit later, off and on, else the picture can stay slanted.
    for (int wait : {300, 2700, 12000}) {
        std::this_thread::sleep_for(std::chrono::milliseconds(wait));
        const vsc_rect menus = {0, 0, 1920, 1080}, panel = {0, 0, kPanelWidth, kPanelHeight};
        const vsc_rect bigger = {0, 0, kPanelWidth + OrbitPath::kWidth, kPanelHeight + OrbitPath::kHeight};
        set(window, kOrbitWindow, menus, panel);
        set(window, kOrbitMove, panel, panel);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        set(window, kOrbitWindow, menus, bigger);
        move(window, p);
        ALOGI("burn-in protection set again");
    }
    do {
        std::this_thread::sleep_for(kStep);
        p.next();
    } while (move(window, p));
    close(window);
}
