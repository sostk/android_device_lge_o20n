//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "standby.o20n"
#include "Standby.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
constexpr char kPanel[] = "/dev/video40", kMode[] = "/sys/module/o20n_standby/parameters/mode",
               kWakes[] = "/sys/module/o20n_standby/parameters/wakes";
constexpr uint32_t kMute = V4L2_CID_USER_BASE + 0x4000 + 3;    // V4L2_CID_EXT_VBE_MUTE

bool wanted() {
    char mode = '0';
    const int fd = open(kMode, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;    // an older kernel
    if (TEMP_FAILURE_RETRY(read(fd, &mode, 1)) != 1) mode = '0';
    close(fd);
    return mode == '1' || mode == '2';
}
}  // namespace

int Standby::wakes() {
    char text[16] = "";
    const int fd = open(kWakes, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;    // an older kernel
    if (TEMP_FAILURE_RETRY(read(fd, text, sizeof(text) - 1)) <= 0) text[0] = 0;
    close(fd);
    return atoi(text);
}

bool Standby::slept() {
    const int now = wakes();
    if (now == mWakes) return false;
    mWakes = now;
    ALOGI("back from standby %d", now);
    return true;
}

bool Standby::black(bool on) {
    const int fd = open(kPanel, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        ALOGE("%s: %s", kPanel, strerror(errno));
        return false;
    }
    v4l2_control c = {kMute, on};
    // these drivers answer some errors with positive numbers
    const int r = TEMP_FAILURE_RETRY(ioctl(fd, VIDIOC_S_CTRL, &c));
    if (r) ALOGE("panel black %d: %d %s", on, r, r < 0 ? strerror(errno) : "");
    close(fd);
    return !r;
}

void Standby::screen(bool on) {
    const bool dark = !on;
    if (mBlack == dark) return;
    // a panel that is black gets its picture back even if somebody turned standby off meanwhile
    if (mBlack != 1 && !wanted()) return;
    if (!black(dark)) return;
    mBlack = dark;
    ALOGI("panel %s", dark ? "black" : "on");
}
