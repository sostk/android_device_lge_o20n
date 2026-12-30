//
// SPDX-License-Identifier: Apache-2.0
//
#pragma once

#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#include <SimpleC2Component.h>
#include <SimpleC2Interface.h>

#include "CatchUp.h"
#include "DirectOut.h"
#include "HwDecoder.h"

namespace android {

// H.264, HEVC, VP9, AV1, MPEG-2 and MPEG-4 in LG's video decoder. The pictures are copied into Android's buffers, or go
// straight to the screen (DirectOut.h)
class C2LgVideoDec : public SimpleC2Component {
public:
    class IntfImpl;

    C2LgVideoDec(o20n::Codec codec, c2_node_id_t id, const std::shared_ptr<IntfImpl>& intf);
    ~C2LgVideoDec() override;

    c2_status_t onInit() override;
    c2_status_t onStop() override;
    void onReset() override;
    void onRelease() override;
    c2_status_t onFlush_sm() override;
    void process(const std::unique_ptr<C2Work>& work, const std::shared_ptr<C2BlockPool>& pool) override;
    c2_status_t drain(uint32_t drainMode, const std::shared_ptr<C2BlockPool>& pool) override;

private:
    struct Out {
        std::shared_ptr<C2Buffer> buffer;
        std::unique_ptr<C2Param> size;    // set when the picture size changed
    };

    bool inOrder() const { return mCodec == o20n::Codec::VP9 || mCodec == o20n::Codec::AV1; }    // pictures come out as they went in
    bool startDecoder();
    void stopDecoder();
    void onPicture(const o20n::Picture& p);
    bool onRaw(uint64_t index, const decoded_buffer_t& f);
    void setPool(const std::shared_ptr<C2BlockPool>& pool);
    c2_status_t fetch(C2BlockPool& pool, uint32_t w, uint32_t h, std::shared_ptr<C2GraphicBlock>* block, bool* waited = nullptr);
    bool leaveOut(uint64_t index);
    void done(uint64_t index, Out out, int width, int height);
    void setColours(const decoded_buffer_t::decoded_buffer_hdr& hdr, bool dolby = false);
    bool takeDolby(uint64_t index);
    bool waitForEnd();
    void giveBack(uint64_t index, Out out);
    void giveBackEmpty(uint64_t olderThan);

    const o20n::Codec mCodec;
    std::shared_ptr<IntfImpl> mIntf;
    o20n::HwDecoder mDecoder;
    const bool mDirect = mCodec != o20n::Codec::AVC && !isMpeg(mCodec) && o20n::DirectOut::wanted();
    o20n::DirectOut mDirectOut;
    VideoColours mColours = o20n::kNormalColours;    // of the newest picture, only for the decoder's thread
    std::vector<uint8_t> mBlock;     // the newest numbers for Dolby Vision, only for the decoder's thread
    std::atomic<bool> mCopyOnly = false;    // the app wants to read or draw the pictures
    std::vector<uint8_t> mConfig;    // SPS and PPS (and VPS), sent again with the first picture after every start of the decoder
    bool mSendConfig = true;
    bool mSignalledEos = false;

    std::mutex mLock;    // everything below
    std::condition_variable mCond;
    std::shared_ptr<C2BlockPool> mPool;
    uint32_t mTicketWidth = 0, mTicketHeight = 0;    // size of the small buffers
    std::set<uint64_t> mWaiting;    // sent to the decoder, no picture yet
    std::map<uint64_t, int64_t> mTimes;    // of those in mWaiting, in the video, us
    o20n::CatchUp mCatchUp;
    uint32_t mLeftOut = 0;
    float mRate = 0;    // what the player said last
    std::map<uint64_t, std::vector<uint8_t>> mBlocks;    // Dolby Vision: the numbers of those pictures
    int mGivingBack = 0;    // out of mWaiting, but Android does not have them yet: the end must not overtake them
    static constexpr uint64_t kNone = ~0ull;
    uint64_t mEosIndex = kNone;    // this job is still in process(), its picture goes to mEosOut
    Out mEosOut;
    bool mEnded = false, mFailed = false, mQuit = false;
    uint32_t mWidth = 0, mHeight = 0;
};

}  // namespace android
