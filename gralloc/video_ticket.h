/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * A picture of the video decoder that goes to the screen without a copy: the decoder puts this at the start of a small black
 * buffer, the composer gives the picture it stands for to the display hardware.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// What kind of picture it is. Brightness in cd/m2, 0: not known
struct VideoColours {
    int32_t type;         // 0: normal, 1: HDR10, 2: HLG, 3: Dolby Vision
    int32_t primaries;    // 0: BT.601, 1: BT.709, 2: BT.2020
    int32_t mastering;    // of the screen that the film was made on
    int32_t content;      // the brightest spot of the film
    bool valid() const {
        return type >= 0 && type <= 3 && primaries >= 0 && primaries <= 2 && mastering >= 0 && mastering <= 10000 && content >= 0 && content <= 10000;
    }
};

struct VideoTicket {
    static constexpr char kMagic[16] = "o20n-video-tick";
    static constexpr uint32_t kWaiting = 0, kShown = 1;

    char magic[16];
    uint64_t number;    // never the same twice
    int32_t width, height, stride;
    int32_t cropLeft, cropRight, cropTop, cropBottom;
    uint32_t y, cb, cr;    // addresses in the decoder's memory
    uint32_t priv;         // with it the kernel finds out how the picture is packed
    // two half pictures one after the other, like most antenna channels: 1 the upper lines come first, 2 the lower ones, 0 not
    int32_t interlace;
    int32_t fields;        // half pictures to show, 2 or 3. 1 if not interlaced
    int32_t rate, rateBy;  // whole pictures a second, 0: not known
    VideoColours colours;
    uint32_t extra;        // address of the numbers for Dolby Vision, 0: none
    uint32_t sum;
    uint32_t state;    // written by the composer: kShown = this one is on the screen, all older ones are not needed any more

    uint32_t check() const {
        uint32_t s = 0x6f32306e;
        const auto* b = reinterpret_cast<const uint8_t*>(this);
        for (size_t i = 0; i < offsetof(VideoTicket, sum); i++) s = (s << 5 | s >> 27) ^ b[i];
        return s;
    }
    // any app can put anything into a buffer, so the picture has to be in the memory that only the video decoder uses
    bool valid() const {
        auto ours = [](uint32_t a) { return a >= 0x33800000u && a < 0x53800000u; };
        const bool numbers = !extra || (colours.type == 3 && !(extra & 7) && extra >= 0x55000000u && extra < 0x56c00000u);
        return numbers && !memcmp(magic, kMagic, sizeof(magic)) && sum == check() && ours(y) && ours(cb) && ours(cr) && width >= 64 &&
               height >= 64 && width <= 4096 && height <= 2304 && cropLeft >= 0 && cropRight >= 0 && cropTop >= 0 &&
               cropBottom >= 0 && cropLeft < width && cropRight < width && cropTop < height && cropBottom < height &&
               shownWidth() >= 16 && shownHeight() >= 16 && interlace >= 0 && interlace <= 2 && fields >= 1 && fields <= 3 &&
               rate >= 0 && rate <= 0xffff && rateBy >= 1 && rateBy <= 0xffff && colours.valid();
    }
    int shownWidth() const { return width - cropLeft - cropRight; }
    int shownHeight() const { return height - cropTop - cropBottom; }
};

// Size of the picture inside the small buffer that stands for a video of this width: the same shape, less memory
inline int ticketPicture(int size, int videoWidth) {
    const int k = videoWidth >= 1920 ? 4 : videoWidth >= 960 ? 2 : 1;
    return (size / k + 1) & ~1;
}

// framebuffer_device_t::reserved_proc[0] of our screen: what is behind the picture may shine through where it is transparent
using fb_set_see_through_t = void (*)(struct framebuffer_device_t*, bool);
// reserved_proc[1]: nothing but transparency
using fb_clear_t = int (*)(struct framebuffer_device_t*);
