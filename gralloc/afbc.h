/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Arm's block format for pictures (AFBC), written without compression. This is how the TV's own system feeds the display.
 * Picture = one 16 byte entry for each 16x16 block (rounded up to 1024 bytes), then 1024 bytes for each block. A block is
 * 16 tiles of 4x4 pixels. The entry has the place of the block (32 bit), then 16 sizes of 6 bit; size 1 = not compressed.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace afbc {

// Which tile (row * 4 + column) is stored 1st, 2nd... Arm doesn't publish the order, the test picture shows which one is right.
constexpr unsigned kOrders = 3;
constexpr uint8_t kOrder[kOrders][16] = {
        {5, 1, 0, 4, 8, 12, 13, 9, 10, 14, 15, 11, 7, 3, 2, 6},
        {0, 1, 5, 4, 2, 3, 7, 6, 10, 11, 15, 14, 8, 9, 13, 12},
        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
};

constexpr size_t blocks(unsigned size) { return (size + 15) / 16; }
constexpr size_t headerSize(unsigned w, unsigned h) {
    return (blocks(w) * blocks(h) * 16 + 1023) & ~size_t(1023);
}
constexpr size_t pictureSize(unsigned w, unsigned h) {
    return headerSize(w, h) + blocks(w) * blocks(h) * 1024;
}

inline void writeHeader(uint8_t* picture, unsigned w, unsigned h) {
    const size_t count = blocks(w) * blocks(h);
    // sixteen times the 6 bit number 1, behind the 32 bit offset
    uint64_t low = 0, high = 0;
    for (unsigned i = 0; i < 16; i++) {
        const unsigned bit = 32 + i * 6;
        if (bit < 64) low |= uint64_t(1) << bit;
        else high |= uint64_t(1) << (bit - 64);
    }
    for (size_t i = 0; i < count; i++) {
        const uint64_t entry[2] = {low | (headerSize(w, h) + i * 1024), high};
        memcpy(picture + i * 16, entry, 16);
    }
}

// rows: 16 rows of w pixels, w a multiple of 16. out: the place of this row of blocks. order(x) = order for the block at x
template <typename Order>
inline void writeBlocks(uint8_t* out, const uint32_t* rows, unsigned w, Order order) {
    uint32_t block[256];
    for (unsigned x = 0; x < w; x += 16) {
        const uint8_t* tiles = kOrder[order(x)];
        uint32_t* p = block;
        for (unsigned i = 0; i < 16; i++) {
            const uint32_t* tile = rows + size_t(tiles[i] >> 2) * 4 * w + x + (tiles[i] & 3) * 4;
            for (unsigned y = 0; y < 4; y++, p += 4) memcpy(p, tile + size_t(y) * w, 16);
        }
        memcpy(out, block, sizeof(block));
        out += sizeof(block);
    }
}

}  // namespace afbc
