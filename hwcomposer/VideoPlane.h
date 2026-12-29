//
// SPDX-License-Identifier: Apache-2.0
//
// The TV's video plane, behind the menus: shows pictures of the video decoder without copying them.
//
#pragma once

#include <hardware/hwcomposer2.h>
#include <stdint.h>

#include "../gralloc/video_ticket.h"
#include "BurnInProtection.h"
#include "Hdr.h"
#include "PictureTables.h"

class VideoPlane {
public:
    VideoPlane(int screenWidth, int screenHeight, BurnInProtection& protection, ScreenColours& colours);
    ~VideoPlane() { hide(); }
    // the part "from" of the visible picture (0..1 of its size) at "to" on the screen of the menus
    bool show(const VideoTicket& t, const hwc_frect_t& from, const hwc_rect_t& to);
    void hide();

private:
    struct Rect {
        int x, y, w, h;
        bool operator==(const Rect&) const = default;
    };
    bool open(bool dolby);
    void setBlack(bool on);
    void setColours(const VideoColours& c);
    void setRate(const VideoTicket& t);
    void setTables(const VideoTicket& t);
    bool setWindow(const Rect& in, int width, int height, const Rect& out);

    const int mScreenWidth, mScreenHeight;
    BurnInProtection& mProtection;
    ScreenColours& mColours;
    int mVo = -1, mWindow = -1;
    bool mBlack = true;      // the window doesn't show its picture
    uint64_t mNumber = 0;    // the one that is shown, 0: none
    int mWidth = 0, mHeight = 0, mStride = 0;
    Rect mIn = {}, mOut = {};
    const bool mFields;     // half pictures as such, off with androidboot.o20n.fields=0
    int mRate = 0;          // as VO_SET_FRAMERATE_ES wants it
    Hdr mHdr;
    PictureTables mTables;
    Hdr::Picture mPicture;       // what the display hardware was told, normal at first
    bool mDolby = false;         // the queue was opened for Dolby Vision
    bool mInterlaced = false;    // since this video started
};
