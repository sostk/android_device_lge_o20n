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

#include "HwScaler.h"

namespace o20n {

enum class Codec { AVC, HEVC, VP9, AV1, MPEG2, MPEG4, DOLBY };    // DOLBY: HEVC, see Dolby.h
inline bool isMpeg(Codec c) { return c == Codec::MPEG2 || c == Codec::MPEG4; }
bool codecWanted(Codec c);    // MPEG-2 and MPEG-4 are not tested yet: only with androidboot.o20n.mpeg=1, or =raster for unpacked pictures.
                              // DOLBY only with androidboot.o20n.direct_video=1

struct Picture {
    uint64_t index;        // what feed() got with the data of this picture
    const uint8_t* y;      // 8 bit, first visible pixel
    const uint8_t* uv;     // Cb and Cr alternating
    int stride;
    int width, height;     // visible part
    bool damaged;
    decoded_buffer_t::decoded_buffer_hdr hdr;    // what the stream says about its colours
};

class HwDecoder {
public:
    // called from a thread of the decoder, never at the same time. The picture's memory goes back when onPicture returns
    using OnPicture = std::function<void(const Picture&)>;
    // before that: true = the picture is taken as it is, giveBack() follows later. From the same thread
    using OnRaw = std::function<bool(uint64_t index, const decoded_buffer_t&)>;
    // before the scaler, that is slow: true = this one is not needed. From the same thread
    using OnLeaveOut = std::function<bool(uint64_t index)>;
    using OnEnd = std::function<void(bool failed)>;    // after sendEnd(), or when the decoder gave up

    ~HwDecoder() { close(); }
    bool open(Codec codec, OnPicture onPicture, OnEnd onEnd, OnRaw onRaw = nullptr, OnLeaveOut onLeaveOut = nullptr);
    bool feed(const uint8_t* data, size_t size, uint64_t index);    // waits while the input buffer is full
    bool sendEnd();
    void close();
    bool isOpen() const { return mFd >= 0; }
    void giveBack(const decoded_buffer_t& f);    // from any thread, before close()

private:
    void run();
    void ring(int at, void* to, int n) const;
    void toPicture(const decoded_buffer_t& f);
    bool openScaler();
    const uint8_t* cached(unsigned int phys, size_t size);

    HwScaler mScaler;    // all but H.264, those pictures are packed (MPEG: see codecWanted)
    bool mPacked = false;
    OnPicture mOnPicture;
    OnRaw mOnRaw;
    OnLeaveOut mOnLeaveOut;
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
