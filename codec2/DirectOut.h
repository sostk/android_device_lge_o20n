//
// SPDX-License-Identifier: Apache-2.0
//
// Pictures that go to the screen without a copy: writes a ticket (video_ticket.h) into Android's buffer, and gives the picture back
// to the decoder when the composer has shown a newer one.
//
#pragma once

#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include <C2Buffer.h>

#include "Colours.h"
#include "Dolby.h"
#include "lg_vdec.h"

struct VideoTicket;

namespace o20n {

class DirectOut {
public:
    using OnFree = std::function<void(const decoded_buffer_t&)>;
    using Take = std::function<std::shared_ptr<C2GraphicBlock>()>;    // a free buffer, or nullptr at once
    ~DirectOut() { stop(); }
    static bool wanted();    // androidboot.o20n.direct_video=1
    static bool hdrWanted();    // and not androidboot.o20n.hdr=0
    void start(OnFree onFree, Take take, bool dolby = false);
    void stop();    // all pictures go back
    // only a buffer that goes straight to the composer can stand for a picture. Not when an app wants to read or draw it
    static bool canShow(const std::shared_ptr<C2GraphicBlock>& block);
    // dolby: the numbers for Dolby Vision, with colours of type 3. true: the picture is ours until onFree
    bool put(const std::shared_ptr<C2GraphicBlock>& block, const decoded_buffer_t& f, const VideoColours& colours = kNormalColours,
             const std::vector<uint8_t>* dolby = nullptr);

private:
    struct Out {
        decoded_buffer_t f;
        uint64_t number;
        int buffer;
        VideoTicket* ticket;
        int64_t doneAt;    // 0: still needed
        uint32_t extra;    // in mDolby, 0: none
    };
    void run();
    void drop(Out& o);
    void findUnused(std::unique_lock<std::mutex>& l);

    DolbyMemory mDolby;
    OnFree mOnFree;
    Take mTake;
    int64_t mLastChange = 0;
    std::thread mThread;
    std::mutex mLock;
    std::condition_variable mCond;
    std::list<Out> mOut;    // oldest first
    std::set<int> mBlack;    // buffers that are already black
    bool mStop = false;
};

}  // namespace o20n
