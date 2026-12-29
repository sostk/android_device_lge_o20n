//
// SPDX-License-Identifier: Apache-2.0
//
// The picture mode for what is on the video plane: contrast, brightness, colour and tint, and LG's own tables for sharpness and
// noise reduction. The tables depend on where the picture comes from and how big it is, the picture mode only chooses the level.
// The driver goes back to its own values when another kind of picture comes in, then everything is sent again.
//
#pragma once

#include <stdint.h>

#include <chrono>
#include <mutex>
#include <string>

// from tuning/: twelve numbers for normal pictures and twelve for HDR, see PictureTables::Levels
#define PICTURE_PROPERTY "persist.vendor.o20n.picture"

class PictureTables {
public:
    struct Source {
        bool film = false;          // from an app, not HDMI
        int hdr = 0;                // 0: none, 1: Dolby Vision, 2: HDR10, 3: HLG
        bool wide = false;          // the colours are BT.2020
        int height = 0;
        bool interlaced = false;
        bool fast = false;          // more than 60 pictures a second
        bool operator==(const Source&) const = default;
    };
    struct Levels {
        int contrast, brightness, colour, tint;             // 0 to 100, tint -50 to 50
        int sharpness;                                      // 0 to 50
        int superResolution, noise, mpegNoise, gradation;   // 0: off, 1: low, 2: medium, 3: high
        int temperature;                                    // -50 warm to 50 cool
        int gamma;                                          // 0: low, 1: medium, 2: high 1, 3: high 2
        int light;                                          // 0 to 100, how bright the screen is
        bool operator==(const Levels&) const = default;
    };
    ~PictureTables();
    // as often as wanted, it only does something after a change
    void update(const Source& source);
    // nothing is shown any more
    void forget() { mSent = false; }

    static bool parse(const char* text, Levels levels[2]);
    // what tuning/ wants now, or webOS's standard mode. text: the last one that was seen
    static void wanted(std::string* text, Levels levels[2]);
    static bool send(int picture, uint32_t id, const void* data, uint32_t size);
    struct File;
    static const File* file();  // nullptr: not usable

private:
    bool open();
    int resets();
    bool sendTable(uint32_t id, const uint16_t head[4], int kind, int level, const uint16_t* index);

    const File* mFile = nullptr;
    bool mTried = false;
    int mPicture = -1, mCount = -1;
    std::string mText;
    Levels mLevels[2];
    bool mSent = false;
    Source mSource;
    Levels mAt;
    int mResets = 0;
    std::chrono::steady_clock::time_point mNext;
};

//
// The colours of the whole screen, menus too: the brightness curve, the colour temperature and the OLED light. The panel isn't neutral by itself,
// every TV has its own white balance from the factory.
// Lives as long as the service.
class ScreenColours {
public:
    // something in HDR is on the video plane, then the HDR values are used
    void video(bool hdr);
    // from now on in its own thread: a menu that stands still draws nothing that could tell of a new picture mode
    void start();
    // looks once
    void update();

private:
    void set();

    std::once_flag mOnce;
    std::mutex mLock;   // the HDMI input has its own thread, too
    int mPicture = -1;
    bool mTried = false, mHdr = false, mSent = false;
    int mGain[3][3];    // cool, medium, warm: red, green, blue. 192: as it is
    std::string mText;
    PictureTables::Levels mLevels[2];
    int mTemperature = 0, mGamma = 0, mLight = 0;
};
