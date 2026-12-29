//
// SPDX-License-Identifier: Apache-2.0
//
// Tells Android when the panel starts a new picture, and switches it between 60 and 50 pictures a second. 50 is for videos with
// 25 or 50: at 60 every fifth picture of them stays twice as long, and movements jerk.
//
// The time comes from the panel itself, /dev/o20n_panel in our kernel. If the panel doesn't run at the rate that Android was told,
// for example because an HDMI input changed it, a timer of the processor takes over.
//
#pragma once

#include <hardware/hwcomposer2.h>
#include <stdint.h>

#include <condition_variable>
#include <mutex>
#include <thread>

class PanelClock {
public:
    PanelClock();
    ~PanelClock();
    bool works() const { return mFd >= 0; }    // else Android's timer for simple screens has to do it, always 60
    int modes() const { return works() ? 2 : 1; }
    static int64_t period(int mode) { return mode ? 20'000'000 : 16'666'666; }
    int mode();
    bool setMode(int mode);
    void again();    // something else may have changed the panel's rate
    void setCallback(HWC2_PFN_VSYNC callback, hwc2_callback_data_t data);
    void enable(bool on);

private:
    struct Picture {
        int64_t time;    // CLOCK_MONOTONIC
        uint32_t count, unused;
    };
    void loop();
    bool next(Picture& p);
    bool tell(int mode);

    int mFd = -1;
    std::mutex mMutex;
    std::condition_variable mChanged;
    HWC2_PFN_VSYNC mCallback = nullptr;
    hwc2_callback_data_t mData = nullptr;
    bool mEnabled = false, mStop = false;
    int mMode = 0;
    uint32_t mNumber = 0;    // grows with every new mode
    std::thread mThread;
};
