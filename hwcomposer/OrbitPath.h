//
// SPDX-License-Identifier: Apache-2.0
//
#pragma once

// one pixel at a time through all places of the shown part in the bigger picture, line by line and back again
struct OrbitPath {
    static constexpr int kWidth = 20, kHeight = 10;
    int x = kWidth / 2, y = kHeight / 2;
    int dx = -1, dy = -1;

    void next() {
        if (x + dx >= 0 && x + dx <= kWidth) {
            x += dx;
            return;
        }
        dx = -dx;
        if (y + dy < 0 || y + dy > kHeight) dy = -dy;
        y += dy;
    }
};
