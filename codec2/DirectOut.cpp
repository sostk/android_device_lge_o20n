//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "o20n-codec2"
#include "DirectOut.h"

#include <cutils/native_handle.h>
#include <cutils/properties.h>
#include <errno.h>
#include <hardware/gralloc.h>
#include <log/log.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <vector>

#include <C2AllocatorGralloc.h>

#include "../gralloc/gralloc_priv.h"
#include "../gralloc/video_ticket.h"

namespace o20n {

namespace {
constexpr size_t kTicketSize = 4096;
constexpr int64_t kStuck = 200;    // ms without any news
constexpr int64_t kStillShown = 50;    // ms. The screen changes a bit after the composer said so
constexpr int64_t kFieldsShown = 120;    // with half pictures a picture takes 40 ms, and one is always waiting

int64_t nowMs() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }

// the buffer behind Android's wrapping, the file in it still belongs to the block
struct Handle {
    explicit Handle(const std::shared_ptr<C2GraphicBlock>& block)
        : native(android::UnwrapNativeCodec2GrallocHandle(block->handle())), h(private_handle_t::from(native)) {}
    ~Handle() { if (native) native_handle_delete(native); }
    Handle(const Handle&) = delete;
    native_handle_t* native;
    private_handle_t* h;
};
}  // namespace

bool DirectOut::wanted() { return property_get_bool("ro.boot.o20n.direct_video", false); }
bool DirectOut::hdrWanted() { return wanted() && property_get_bool("ro.boot.o20n.hdr", true); }

void DirectOut::start(OnFree onFree, Take take, bool dolby) {
    stop();
    if (dolby) mDolby.open();
    mOnFree = std::move(onFree);
    mTake = std::move(take);
    mStop = false;
    mThread = std::thread([this] { run(); });
}

void DirectOut::stop() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mStop = true;
        mCond.notify_all();
    }
    if (mThread.joinable()) mThread.join();
    for (Out& o : mOut) drop(o);
    mOut.clear();
    mBlack.clear();
    mDolby.close();
}

void DirectOut::drop(Out& o) {
    munmap(o.ticket, kTicketSize);
    if (o.extra) mDolby.giveBack(o.extra);
    mOnFree(o.f);
}

bool DirectOut::canShow(const std::shared_ptr<C2GraphicBlock>& block) {
    Handle b(block);
    return b.h && b.h->format == HAL_PIXEL_FORMAT_YV12 && (size_t)b.h->size >= kTicketSize && (b.h->usage & GRALLOC_USAGE_HW_COMPOSER);
}

// The display shows the halves one after the other and makes whole pictures of them. LG's display driver takes the rate in 16 bits
static void setFields(VideoTicket& t, const decoded_buffer_t& f) {
    const bool top = f.interlace == decoded_buffer_t::decoded_buffer_interlace_top_first;
    t.interlace = top ? 1 : f.interlace == decoded_buffer_t::decoded_buffer_interlace_bottom_first ? 2 : 0;
    t.fields = !t.interlace ? 1 : (f.display_period & 7) == 3 ? 3 : 2;
    int n = f.framerate_num, by = f.framerate_den;
    while (n > 0xffff || by > 0xffff) { n = (n + 1) / 2; by = (by + 1) / 2; }
    if (n <= 0 || by <= 0) { n = 0; by = 1; }
    t.rate = n; t.rateBy = by;
}

bool DirectOut::put(const std::shared_ptr<C2GraphicBlock>& block, const decoded_buffer_t& f, const VideoColours& colours,
                    const std::vector<uint8_t>* dolby) {
    Handle b(block);
    if (!b.h) return false;
    bool black;
    {
        std::lock_guard<std::mutex> l(mLock);
        black = mBlack.count(b.h->id);
    }
    if (!black) {
        void* all = mmap(nullptr, b.h->size, PROT_READ | PROT_WRITE, MAP_SHARED, b.h->fd, 0);
        if (all == MAP_FAILED) { ALOGE("small buffer: %s", strerror(errno)); return false; }
        const size_t luma = (size_t)b.h->stride * ((b.h->height + 1) & ~1);
        memset(all, 16, luma);
        memset((uint8_t*)all + luma, 128, b.h->size - luma);
        munmap(all, b.h->size);
    }
    void* p = mmap(nullptr, kTicketSize, PROT_READ | PROT_WRITE, MAP_SHARED, b.h->fd, 0);
    if (p == MAP_FAILED) { ALOGE("ticket: %s", strerror(errno)); return false; }

    static std::atomic<uint64_t> next{0};
    VideoTicket t = {};
    memcpy(t.magic, VideoTicket::kMagic, sizeof(t.magic));
    t.number = ++next;
    t.width = f.width; t.height = f.height; t.stride = f.stride;
    t.cropLeft = f.crop_left; t.cropRight = f.crop_right; t.cropTop = f.crop_top; t.cropBottom = f.crop_bottom;
    t.y = f.addr_y; t.cb = f.addr_cb; t.cr = f.addr_cr;
    t.priv = f.vdec_priv;
    setFields(t, f);
    t.colours = colours;
    if (dolby && !(t.extra = mDolby.put(*dolby))) ALOGW("picture without the numbers for Dolby Vision, %zu bytes", dolby->size());
    t.state = VideoTicket::kWaiting;
    t.sum = t.check();
    if (!t.valid()) {
        ALOGE("picture %dx%d at %08x cannot go straight to the screen", f.width, f.height, f.addr_y);
        mDolby.giveBack(t.extra);
        munmap(p, kTicketSize);
        return false;
    }

    std::lock_guard<std::mutex> l(mLock);
    if (mStop) { mDolby.giveBack(t.extra); munmap(p, kTicketSize); return false; }
    // Android gave us this buffer again, so nobody waits for the picture that it stood for
    for (Out& o : mOut) if (o.buffer == b.h->id && !o.doneAt) o.doneAt = nowMs();
    memcpy(p, &t, sizeof(t));
    __atomic_thread_fence(__ATOMIC_RELEASE);
    mBlack.insert(b.h->id);
    mOut.push_back({f, t.number, b.h->id, static_cast<VideoTicket*>(p), 0, t.extra});
    mLastChange = nowMs();
    mCond.notify_all();
    return true;
}

// When the app throws pictures away, nobody tells us, and with all pictures given out the decoder would wait for ever. But then their
// buffers are free again: what we can get from the pool stands for nothing any more.
void DirectOut::findUnused(std::unique_lock<std::mutex>& l) {
    l.unlock();
    std::vector<std::shared_ptr<C2GraphicBlock>> free;
    std::set<int> ids;
    while (free.size() < 8) {
        auto block = mTake();
        if (!block) break;
        if (Handle b(block); b.h) ids.insert(b.h->id);
        free.push_back(std::move(block));
    }
    l.lock();
    for (Out& o : mOut) if (!o.doneAt && ids.count(o.buffer)) o.doneAt = nowMs();
}

void DirectOut::run() {
    std::unique_lock<std::mutex> l(mLock);
    while (!mStop) {
        if (mOut.empty()) { mCond.wait(l, [this] { return mStop || !mOut.empty(); }); continue; }
        // the newest one on the screen: what is older is not needed any more, shown or not
        uint64_t shown = 0;
        for (const Out& o : mOut) {
            if (!o.doneAt && __atomic_load_n(&o.ticket->state, __ATOMIC_ACQUIRE) == VideoTicket::kShown) shown = o.number;
        }
        const int64_t now = nowMs();
        std::list<Out> back;
        for (auto i = mOut.begin(); i != mOut.end();) {
            if (!i->doneAt && i->number < shown) i->doneAt = now;
            auto n = std::next(i);
            if (i->doneAt && now - i->doneAt >= (i->f.interlace == decoded_buffer_t::decoded_buffer_interlace_none ? kStillShown : kFieldsShown)) back.splice(back.end(), mOut, i);
            i = n;
        }
        if (!back.empty()) {
            l.unlock();
            for (Out& o : back) drop(o);
            l.lock();
            mLastChange = nowMs();
            continue;
        }
        if (now - mLastChange >= kStuck) {
            findUnused(l);
            mLastChange = nowMs();
        }
        mCond.wait_for(l, std::chrono::milliseconds(4), [this] { return mStop; });
    }
}

}  // namespace o20n
