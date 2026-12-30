//
// SPDX-License-Identifier: Apache-2.0
//
// The TV's own protection against burn-in: the menus are drawn 20x10 pixels bigger than the panel, and the part that is shown moves
// by a pixel every few minutes. webOS leaves it on, and the display driver then sets only one of its two sizes back when the first
// picture is shown, so every row would start at another place. Setting it again after the first picture makes both match.
//
// The same call also carries the size of the video window. webOS sends it after every change of that window, HDMI and films alike.
//
#pragma once

#include <condition_variable>
#include <mutex>

#include "OrbitPath.h"

class BurnInProtection {
public:
    struct Rect { int x = 0, y = 0, w = 0, h = 0; };
    // after a picture was shown. Only the first call does something, the rest happens in its own thread
    void shown();
    // the part of the video that is shown and its place on the panel, {}: no video. After the window was set, before it shows
    void video(const Rect& in, const Rect& out);

    // after the chip has forgotten it, like after the first picture
    void again();

private:
    void run();
    bool set(bool bigger);      // the sizes of the menus and the video, "bigger": the menus go over the panel's edge
    bool move(const OrbitPath& p);

    std::once_flag mOnce;
    std::mutex mLock;           // for everything below
    std::condition_variable mWake;
    bool mAgain = false;
    int mWindow = -1;
    OrbitPath mAt;
    Rect mIn, mOut;
};
