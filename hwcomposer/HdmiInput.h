//
// SPDX-License-Identifier: Apache-2.0
//
// The picture of an HDMI input on the TV's video plane, behind the menus. It goes from the plug to the screen without Android,
// here is only said which input and where.
//
#pragma once

#include <hardware/hwcomposer2.h>
#include <linux/videodev2.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "BurnInProtection.h"
#include "Hdr.h"
#include "PictureTables.h"
#include "Shape.h"

class HdmiInput {
public:
    HdmiInput(int screenWidth, int screenHeight, BurnInProtection& protection, ScreenColours& colours)
        : mScreenWidth(screenWidth), mScreenHeight(screenHeight), mProtection(protection), mColours(colours) {}
    ~HdmiInput() { hide(); }
    bool show(int port, const hwc_rect_t& to);
    void hide();

private:
    struct Rect {
        int x, y, w, h;
        bool operator==(const Rect&) const = default;
    };
    struct Size {
        int w, h;
        bool interlaced, fast;  // fast: more than 60 pictures a second
        bool operator==(const Size&) const = default;
    };
    bool start(int port);
    void follow();
    Size signal();
    Hdr::Picture kind(const Size& s);
    void mute(bool on);
    bool place(const Size& s, const Rect& to, const Shape& shape);

    const int mScreenWidth, mScreenHeight;
    BurnInProtection& mProtection;
    ScreenColours& mColours;
    int mPort = 0, mPorts = -1, mWindow = -1;
    int mFailed = 0;        // the port that didn't open, and until when it isn't tried again
    std::chrono::steady_clock::time_point mRetryAt;
    Hdr mHdr;
    PictureTables mTables;
    std::thread mThread;    // a device can change its picture size at any time
    std::mutex mLock;       // for the two below
    std::condition_variable mWake;
    bool mStop = false;
    Rect mTo = {};
};
