//
// SPDX-License-Identifier: Apache-2.0
//
// Tells the display hardware what kind of picture comes in on the video plane: normal, HDR10 or HLG, and in which colours. It then
// gets the brightness curve and the colours for this panel, with the numbers and in the order of LG's own software. For Dolby Vision
// LG's library does the curve and the colours, see dolby/.
//
#pragma once

#include <stdint.h>

#include <string>

class Hdr {
public:
    enum Type { SDR, HDR10, HLG, DOLBY, DOLBY_LL };   // LL: low latency, the device has done a part of the work
    struct Picture {
        Type type = SDR;
        int colours = 1;    // 0: BT.601, 1: BT.709, 2: BT.2020
        int peak = 0;       // the brightest the picture gets in cd/m2, for HDR10
        bool operator==(const Picture&) const = default;
    };
    ~Hdr();
    // window: /dev/video30, open
    void set(int window, const Picture& picture);
    // from the mastering display and the brightest pixel, 0 if not known
    static int peak(int mastering, int content);
    // the same in the numbers of LG's picture library
    static int pqType(Type type);

private:
    struct Tables;
    bool load();
    bool send(uint32_t id, uint32_t version, const void* data, uint32_t size);

    Tables* mTables = nullptr;
    int mPicture = -1;
};
