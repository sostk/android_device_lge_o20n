//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "panelclock.o20n"
#include "PanelClock.h"

#include <cutils/properties.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/ioctl.h>
#include <log/log.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

namespace {
constexpr char kDevice[] = "/dev/o20n_panel";
constexpr unsigned int kSetRate = _IO('F', 0xa0);
constexpr int64_t kMs = 1'000'000;
constexpr int64_t kPatience = 700 * kMs;     // for the panel to change its rate
constexpr int64_t kLookAgain = 2000 * kMs;   // while the timer does it
constexpr int kSure = 4;                     // so many right ones in a row

int64_t now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1'000'000'000LL + t.tv_nsec;
}

void sleepUntil(int64_t when) {
    const timespec t = {(time_t)(when / 1'000'000'000), (long)(when % 1'000'000'000)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr) == EINTR) {}
}
}  // namespace

PanelClock::PanelClock() {
    static_assert(sizeof(Picture) == 16);
    if (!property_get_bool("ro.boot.o20n.panel_clock", false)) return;
    mFd = open(kDevice, O_RDWR | O_CLOEXEC);
    if (mFd < 0) {
        ALOGI("%s: %s, always 60 Hz", kDevice, strerror(errno));    // an older kernel
        return;
    }
    tell(0);    // whoever was here before may have left it at 50
    mThread = std::thread(&PanelClock::loop, this);
}

PanelClock::~PanelClock() {
    if (mFd < 0) return;
    {
        std::lock_guard lock(mMutex);
        mStop = true;
    }
    mChanged.notify_all();
    mThread.join();
    close(mFd);
}

bool PanelClock::tell(int mode) {
    if (!TEMP_FAILURE_RETRY(ioctl(mFd, kSetRate, mode ? 50 : 60))) return true;
    ALOGE("%d Hz: %s", mode ? 50 : 60, strerror(errno));
    return false;
}

int PanelClock::mode() {
    std::lock_guard lock(mMutex);
    return mMode;
}

bool PanelClock::setMode(int mode) {
    if (!works() || mode < 0 || mode >= modes()) return false;
    std::lock_guard lock(mMutex);
    if (mode == mMode) return true;
    if (!tell(mode)) return false;
    mMode = mode;
    mNumber++;
    return true;
}

void PanelClock::again() {
    if (!works()) return;
    std::lock_guard lock(mMutex);
    tell(mMode);
    mNumber++;
}

void PanelClock::setCallback(HWC2_PFN_VSYNC callback, hwc2_callback_data_t data) {
    std::lock_guard lock(mMutex);
    mCallback = callback;
    mData = data;
}

void PanelClock::enable(bool on) {
    {
        std::lock_guard lock(mMutex);
        mEnabled = on;
    }
    mChanged.notify_all();
}

// false: the panel is silent, that takes 100 ms
bool PanelClock::next(Picture& p) {
    return TEMP_FAILURE_RETRY(read(mFd, &p, sizeof(p))) == sizeof(p);
}

void PanelClock::loop() {
    pthread_setname_np(pthread_self(), "PanelClock");
    Picture last = {};
    uint32_t number = ~0u;
    int right = 0;             // pictures in a row that came in time
    int64_t since = 0;         // when they stopped to, or the mode is new
    int64_t timer = 0;         // the timer's last tick, 0: the panel does it
    int64_t look = 0;          // when to try the panel again
    bool said = false;

    std::unique_lock lock(mMutex);
    while (true) {
        if (!mEnabled && !mStop) {
            mChanged.wait(lock, [this] { return mEnabled || mStop; });
            last = {};
            since = now();
        }
        if (mStop) return;
        const int mode = mMode;
        const int64_t period = PanelClock::period(mode);
        if (number != mNumber) {
            number = mNumber;
            last = {};
            right = 0;
            timer = 0;
            since = now();
            said = false;
        }
        lock.unlock();

        int64_t tick = 0;
        if (timer && now() < look) {
            timer += period;
            const int64_t t = now();
            if (timer < t) timer += (t - timer + period - 1) / period * period;
            sleepUntil(timer);
            tick = timer;
        } else {
            Picture p = {};
            const bool came = next(p);
            const uint32_t n = p.count - last.count;
            // 60 and 50 are 20% apart
            const bool good = came && last.time && n && n < 10 && llabs(p.time - last.time - n * period) < period / 12;
            last = came ? p : Picture{};
            if (good) {
                if (++right >= kSure) {
                    if (!said) ALOGI("the panel shows %d pictures a second", mode ? 50 : 60);
                    said = true;
                    timer = 0;
                    since = p.time;
                }
                if (!timer) tick = p.time;
            } else {
                right = 0;
                const int64_t t = now();
                if (timer ? t > look + 200 * kMs : t - since > kPatience) {
                    if (!timer) ALOGW("the panel doesn't show %d pictures a second, a timer has to do", mode ? 50 : 60);
                    said = false;
                    timer = timer ? timer : t;
                    look = t + kLookAgain;
                }
            }
        }

        lock.lock();
        // under the lock, so that nobody is called who is gone already
        if (tick && mEnabled && number == mNumber && mCallback) mCallback(mData, 0, tick);
    }
}
