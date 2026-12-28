//
// SPDX-License-Identifier: Apache-2.0
//
// Dolby Vision films: HEVC with a small block of numbers for every picture. The blocks don't go to the decoder but with the picture
// to the display, in the form that webOS uses. The display hands them to LG's library, see dolby/.
//
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <mutex>
#include <vector>

namespace o20n {

// data: one picture with start codes. video gets it without the parts for Dolby Vision, block the numbers, empty if there are none
void splitDolby(const uint8_t* data, size_t size, std::vector<uint8_t>* video, std::vector<uint8_t>* block);
bool hasStartCode(const uint8_t* data, size_t size);
int dolbyProfile(const std::vector<uint8_t>& block);    // 5 or 8, 0: another one

// memory that the display can read
class DolbyMemory {
public:
    static constexpr size_t kMost = 4096;    // for one block. The library has 4976 bytes
    ~DolbyMemory() { close(); }
    bool open();
    void close();
    // the address for the display, 0: no room or not usable
    uint32_t put(const std::vector<uint8_t>& block);
    void giveBack(uint32_t address);

private:
    static constexpr int kSlots = 48;    // more than the decoder has pictures
    static constexpr size_t kSlot = 8192;
    std::mutex mLock;
    int mFd = -1;
    uint8_t* mMemory = nullptr;
    uint32_t mAddress = 0;
    bool mUsed[kSlots] = {};
};

}  // namespace o20n
