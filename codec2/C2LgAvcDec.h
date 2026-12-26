//
// SPDX-License-Identifier: Apache-2.0
//
#pragma once

#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#include <SimpleC2Component.h>
#include <SimpleC2Interface.h>

#include "HwDecoder.h"

namespace android {

// H.264 in LG's video decoder. The pictures are copied into Android's buffers
class C2LgAvcDec : public SimpleC2Component {
public:
    class IntfImpl;
    static constexpr char kName[] = "c2.lge.avc.decoder";

    C2LgAvcDec(c2_node_id_t id, const std::shared_ptr<IntfImpl>& intf);
    ~C2LgAvcDec() override;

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

    bool startDecoder();
    void stopDecoder();
    void onPicture(const o20n::Picture& p);
    bool waitForEnd();
    void giveBack(uint64_t index, Out out);
    void giveBackEmpty(uint64_t olderThan);

    std::shared_ptr<IntfImpl> mIntf;
    o20n::HwDecoder mDecoder;
    std::vector<uint8_t> mConfig;    // SPS and PPS, sent again with the first picture after every start of the decoder
    bool mSendConfig = true;
    bool mSignalledEos = false;

    std::mutex mLock;    // everything below
    std::condition_variable mCond;
    std::shared_ptr<C2BlockPool> mPool;
    std::set<uint64_t> mWaiting;    // sent to the decoder, no picture yet
    static constexpr uint64_t kNone = ~0ull;
    uint64_t mEosIndex = kNone;    // this job is still in process(), its picture goes to mEosOut
    Out mEosOut;
    bool mEnded = false, mFailed = false, mQuit = false;
    uint32_t mWidth = 0, mHeight = 0;
};

}  // namespace android
