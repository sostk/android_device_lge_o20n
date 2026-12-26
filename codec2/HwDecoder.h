//
// SPDX-License-Identifier: Apache-2.0
//
// LG's video decoder: /dev/vdec takes the stream and says when a picture is ready, /dev/hma lets the picture be read.
//
#pragma once

#include <atomic>
#include <functional>
#include <thread>
#include <stddef.h>
#include <stdint.h>

namespace o20n {

struct Picture {
    uint64_t index;        // what feed() got with the data of this picture
    const uint8_t* y;      // 8 bit, first visible pixel
    const uint8_t* uv;     // Cb and Cr alternating
    int stride;
    int width, height;     // visible part
    bool damaged;
};

class HwDecoder {
public:
    // both are called from the decoder's own thread. The picture's memory goes back when onPicture returns
    using OnPicture = std::function<void(const Picture&)>;
    using OnEnd = std::function<void(bool failed)>;    // after sendEnd(), or when the decoder gave up

    ~HwDecoder() { close(); }
    bool open(OnPicture onPicture, OnEnd onEnd);
    bool feed(const uint8_t* data, size_t size, uint64_t index);    // waits while the input buffer is full
    bool sendEnd();
    void close();
    bool isOpen() const { return mFd >= 0; }

private:
    void run();
    void ring(int at, void* to, int n) const;
    const uint8_t* cached(unsigned int phys, size_t size);

    OnPicture mOnPicture;
    OnEnd mOnEnd;
    std::thread mThread;
    std::atomic<bool> mStop{false};
    int mFd = -1, mHma = -1;
    const uint8_t* mRing = nullptr;
    int mRingSize = 0;
    uint8_t* mInput = nullptr;
    size_t mInputSize = 0;
    uint8_t* mPool = nullptr;
    unsigned int mPoolPhys = 0;
    size_t mPoolSize = 0;
};

}  // namespace o20n
