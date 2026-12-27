//
// SPDX-License-Identifier: Apache-2.0
//
// The TV's own protection against burn-in: the menus are drawn 20x10 pixels bigger than the panel, and the part that is shown moves
// by a pixel every few minutes. webOS leaves it on, and the display driver then sets only one of its two sizes back when the first
// picture is shown, so every row would start at another place. Setting it again after the first picture makes both match.
//
#pragma once

#include <mutex>

class BurnInProtection {
public:
    // after a picture was shown. Only the first call does something, the rest happens in its own thread
    void shown();

private:
    void run(int window);
    std::once_flag mOnce;
};
