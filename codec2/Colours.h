//
// SPDX-License-Identifier: Apache-2.0
//
// What the decoder found in the stream about HDR, for the display
//
#pragma once

#include <algorithm>

#include "../gralloc/video_ticket.h"
#include "lg_vdec.h"

namespace o20n {

constexpr VideoColours kNormalColours = {0, 1, 0, 0};

// HEVC counts in 1/10000 cd/m2. No screen has only one, so a small number is already in cd/m2
inline int32_t brightness(uint32_t v) { return std::min(v > 10000 ? v / 10000 : v, 10000u); }

// before: of the pictures before this one, or what the file says. It stays for all that this picture doesn't say
inline VideoColours coloursOf(const decoded_buffer_t::decoded_buffer_hdr& h, const VideoColours& before) {
    // numbers of H.273: 16 is PQ, 18 is HLG. A stream may say BT.709 for old TVs and HLG in an extra message
    auto typeOf = [](int t) { return t == 16 ? 1 : t == 18 ? 2 : 0; };
    int type = typeOf(h.hdr_transfer_characteristic_idc);
    if (!type) type = typeOf(h.transfer_characteristics);
    if (!type && (h.transfer_characteristics == 0 || h.transfer_characteristics == 2)) type = before.type;
    if (!type) return kNormalColours;

    VideoColours c = {type, 2, 0, 0};
    switch (h.colour_primaries) {
        case 0: case 2: if (before.type) c.primaries = before.primaries; break;
        case 1: c.primaries = 1; break;
        case 5: case 6: c.primaries = 0; break;
    }
    if (type != 1) return c;
    const bool same = before.type == type;
    c.mastering = h.max_display_mastering_luminance ? brightness(h.max_display_mastering_luminance) : same ? before.mastering : 0;
    c.content = h.max_content_light_level ? std::min<int32_t>(h.max_content_light_level, 10000) : same ? before.content : 0;
    return c;
}

}  // namespace o20n
