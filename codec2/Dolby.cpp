//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "o20n-codec2"
#include "Dolby.h"

#include <errno.h>
#include <fcntl.h>
#include <log/log.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace o20n {

namespace {
// kdriver/core/hma/hma_drv.h
struct hma_alloc { char pool[16]; int size, align; unsigned int paddr; };
constexpr unsigned long kHmaAlloc = _IOWR('h', 5, hma_alloc);

constexpr int kNumbers = 62, kSecondLayer = 63;    // what HEVC leaves open for others
constexpr uint8_t kStart[] = {0, 0, 0, 1};

// the next 00 00 01, or size
size_t nextStart(const uint8_t* d, size_t at, size_t size) {
    for (size_t i = at + 2; i < size;) {
        if (d[i] > 1) i += 3;
        else if (d[i] == 1 && !d[i - 1] && !d[i - 2]) return i - 2;
        else i++;
    }
    return size;
}
}  // namespace

bool hasStartCode(const uint8_t* d, size_t size) { return size >= 4 && !d[0] && !d[1] && (d[2] == 1 || (!d[2] && d[3] == 1)); }

void splitDolby(const uint8_t* d, size_t size, std::vector<uint8_t>* video, std::vector<uint8_t>* block) {
    video->clear();
    block->clear();
    video->reserve(size);
    size_t at = nextStart(d, 0, size);
    video->insert(video->end(), d, d + at);
    while (at < size) {
        const size_t next = nextStart(d, at + 3, size);
        const uint8_t* n = d + at + 3;
        size_t length = next - at - 3;
        const int type = length >= 2 ? n[0] >> 1 & 63 : -1;
        if (type == kNumbers) {
            while (length > 2 && !n[length - 1]) length--;    // zeros belong to the next start code
            if (block->empty() && length > 2) {
                block->assign(std::begin(kStart), std::end(kStart));
                block->insert(block->end(), n + 2, n + length);
            }
        } else if (type != kSecondLayer) {
            video->insert(video->end(), d + at, d + next);
        }
        at = next;
    }
}

// The start of the block: 8 bits 25, 6 bits type, 11 bits format, 4 bits kind. Kind 0 has Dolby's own colours, 1 those of HDR10,
// HLG or normal pictures
int dolbyProfile(const std::vector<uint8_t>& block) {
    if (block.size() < 8 || block[4] != 25) return 0;
    const int kind = block[7] >> 3 & 15;
    return kind == 0 ? 5 : kind == 1 ? 8 : 0;
}

bool DolbyMemory::open() {
    close();
    std::lock_guard<std::mutex> l(mLock);
    mFd = ::open("/dev/hma", O_RDWR | O_CLOEXEC);
    hma_alloc a = {"vdec", (int)(kSlots * kSlot), 4096, 0};
    void* p = MAP_FAILED;
    if (mFd >= 0 && TEMP_FAILURE_RETRY(ioctl(mFd, kHmaAlloc, &a)) >= 0) p = mmap(nullptr, kSlots * kSlot, PROT_READ | PROT_WRITE, MAP_SHARED, mFd, 0);
    if (p == MAP_FAILED) {
        ALOGE("memory for Dolby Vision: %s", strerror(errno));
        if (mFd >= 0) ::close(mFd);
        mFd = -1;
        return false;
    }
    mMemory = (uint8_t*)p;
    mAddress = a.paddr;
    memset(mUsed, 0, sizeof(mUsed));
    return true;
}

void DolbyMemory::close() {
    std::lock_guard<std::mutex> l(mLock);
    if (mMemory) munmap(mMemory, kSlots * kSlot);
    if (mFd >= 0) ::close(mFd);
    mMemory = nullptr;
    mFd = -1;
}

// a list of: what it is, how long, the content filled up to 4 bytes. The numbers are those of webOS' video player
uint32_t DolbyMemory::put(const std::vector<uint8_t>& block) {
    constexpr uint32_t kEnd = 0, kProfile = 4, kBlock = 5, kType = 16, kDolby = 4;
    const int profile = dolbyProfile(block);
    if (!profile || block.size() > kMost) return 0;
    std::lock_guard<std::mutex> l(mLock);
    int i = 0;
    while (i < kSlots && mUsed[i]) i++;
    if (!mMemory || i == kSlots) return 0;
    mUsed[i] = true;

    // whole words, this memory isn't cached
    std::vector<uint32_t> all = {kType, 4, kDolby, kProfile, 4, (uint32_t)profile, kBlock, (uint32_t)block.size()};
    const size_t from = all.size();
    all.resize(from + (block.size() + 3) / 4);
    memcpy(&all[from], block.data(), block.size());
    all.insert(all.end(), {kEnd, 0});
    volatile uint32_t* to = reinterpret_cast<uint32_t*>(mMemory + i * kSlot);
    for (uint32_t v : all) *to++ = v;
    __sync_synchronize();
    return mAddress + i * kSlot;
}

void DolbyMemory::giveBack(uint32_t address) {
    std::lock_guard<std::mutex> l(mLock);
    const size_t i = (address - mAddress) / kSlot;
    if (address && i < kSlots) mUsed[i] = false;
}

}  // namespace o20n
