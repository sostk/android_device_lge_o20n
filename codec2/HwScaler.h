//
// SPDX-License-Identifier: Apache-2.0
//
// The decoder writes HEVC only in a packed form that nothing but the display hardware can read. So the pictures go through that:
// /dev/vo takes them, and the "general purpose scaler" /dev/video70 writes them back into memory as NV12, 8 bit, 1920x1080 at most.
// A width that is no multiple of 16 gets stretched by a pixel or two, all others come out exactly.
//
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <stdint.h>

#include "lg_vdec.h"
#include "lg_vo.h"

namespace o20n {

class HwScaler {
public:
    struct Result {
        decoded_buffer_t from;     // the decoder's picture
        const uint8_t* y;          // nullptr: the scaler lost it
        const uint8_t* uv;
        int stride, width, height;
    };
    using OnResult = std::function<void(const Result&)>;               // in the scaler's own thread, in the order of send()
    using OnFree = std::function<void(const decoded_buffer_t&)>;       // the display does not read this picture any more

    ~HwScaler() { close(); }
    bool open(OnResult onResult, OnFree onFree);
    bool send(const decoded_buffer_t& f);    // waits while two pictures are on their way
    void finish();                           // waits until every picture has come out
    void quit();                             // nobody waits any more, close() has to follow
    void close();
    bool isOpen() const { return mVo >= 0; }

private:
    struct Sent { decoded_buffer_t f; vo_write w; uint32_t number; int64_t at; int tries; };

    bool start(const decoded_buffer_t& f, int width, int height);
    void stop();
    void run();
    void number(Sent& s);
    void sendAgain();

    OnResult mOnResult;
    OnFree mOnFree;
    int mVo = -1, mGps = -1;
    int mWidth = 0, mHeight = 0, mStride = 0;             // what comes out
    int mFromWidth = 0, mFromHeight = 0, mFromStride = 0; // what goes in
    struct { void* at[2]; size_t size[2]; } mBuffers[3] = {};
    std::thread mThread;

    std::mutex mWrite;    // taken before mLock: pictures go to the display in the order of mSent
    std::mutex mLock;     // everything below
    std::condition_variable mCond;
    std::deque<Sent> mSent;
    decoded_buffer_t mShown = {};    // stays with the display until the next one is there
    bool mHaveShown = false, mStop = false;
    uint32_t mNumber = 0;
};

}  // namespace o20n
