//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "o20n-codec2"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cutils/properties.h>
#include <log/log.h>

#include "HwDecoder.h"
#include "lg_vdec.h"

namespace o20n {

namespace {
// kdriver/core/hma/hma_drv.h
struct hma_alloc { char pool[16]; int size, align; unsigned int paddr; };
struct hma_cache_ctl { unsigned int paddr, offset, size; int operation; };
struct hma_pool_info { char pool[16]; unsigned long long addr; int size; };
constexpr unsigned long kHmaCacheCtl = _IOW('h', 2, hma_cache_ctl);
constexpr unsigned long kHmaCached = _IOW('h', 4, int);
constexpr unsigned long kHmaPoolInfo = _IOWR('h', 6, hma_pool_info);
constexpr unsigned long kHmaSetAddr = _IOW('h', 7, hma_alloc);
constexpr int kHmaCacheInvalidate = 0;

constexpr uint64_t kTick = 1000000;    // the decoder gets index * kTick as the time, and gives it back with the picture

#define CALL(fd, cmd, arg) call(fd, #cmd, cmd, (unsigned long)(arg))
LX_VDEC_CODEC_T chipCodec(Codec c) {
    switch (c) {
        case Codec::AVC: return LX_VDEC_CODEC_H264_HP;
        case Codec::HEVC: case Codec::DOLBY: return LX_VDEC_CODEC_HEVC;
        case Codec::VP9: return LX_VDEC_CODEC_VP9;
        case Codec::AV1: return LX_VDEC_CODEC_AV1;
        case Codec::MPEG2: return LX_VDEC_CODEC_MPEG2_HP;    // MPEG-1 as well
        case Codec::MPEG4: return LX_VDEC_CODEC_MPEG4_ASP;
    }
}

int call(int fd, const char* name, unsigned long cmd, unsigned long arg) {
    int r = TEMP_FAILURE_RETRY(ioctl(fd, cmd, arg));
    if (r < 0) ALOGE("%s: %s", name, strerror(errno));
    return r;
}

bool mpegRaster() {
    char v[PROPERTY_VALUE_MAX];
    property_get("ro.boot.o20n.mpeg", v, "");
    return !strcmp(v, "raster");
}
}  // namespace

bool codecWanted(Codec c) {
    if (c == Codec::DOLBY) return property_get_bool("ro.boot.o20n.direct_video", false) && property_get_bool("ro.boot.o20n.hdr", true) && property_get_bool("ro.boot.o20n.dolby_vision", true);
    return !isMpeg(c) || mpegRaster() || property_get_bool("ro.boot.o20n.mpeg", false);
}

bool HwDecoder::openScaler() {
    return mScaler.open([this](const HwScaler::Result& r) {
                            mOnPicture({(uint64_t)r.from.timestamp / kTick, r.y, r.uv, r.stride, r.width, r.height, r.from.error_blocks != 0, r.from.hdr});
                        }, [this](const decoded_buffer_t& f) { giveBack(f); });
}

bool HwDecoder::open(Codec codec, OnPicture onPicture, OnEnd onEnd, OnRaw onRaw, OnLeaveOut onLeaveOut) {
    close();
    mOnPicture = std::move(onPicture);
    mOnEnd = std::move(onEnd);
    mOnRaw = std::move(onRaw);
    mOnLeaveOut = std::move(onLeaveOut);
    mPacked = codec != Codec::AVC && !(isMpeg(codec) && mpegRaster());
    mStop = false;

    mFd = ::open("/dev/vdec", O_RDWR | O_CLOEXEC);
    mHma = ::open("/dev/hma", O_RDWR | O_CLOEXEC);
    if (mFd < 0 || mHma < 0) {
        ALOGE("/dev/vdec or /dev/hma: %s", strerror(errno));
        close();
        return false;
    }

    // the pictures. Read through the CPU cache, that is many times faster, so the old content has to go before each picture
    hma_pool_info pool = {"photofb", 0, 0};
    int yes = 1;
    if (CALL(mHma, kHmaPoolInfo, &pool) < 0 || pool.size <= 0) { close(); return false; }
    hma_alloc whole = {.pool = "photofb", .size = pool.size, .align = 4096, .paddr = (unsigned int)pool.addr};
    if (CALL(mHma, kHmaSetAddr, &whole) < 0 || CALL(mHma, kHmaCached, &yes) < 0) { close(); return false; }
    // writable only because throwing away cache content counts as writing
    void* p = mmap(nullptr, pool.size, PROT_READ | PROT_WRITE, MAP_SHARED, mHma, 0);
    if (p == MAP_FAILED) { ALOGE("picture memory: %s", strerror(errno)); close(); return false; }
    mPool = (uint8_t*)p; mPoolPhys = pool.addr; mPoolSize = pool.size;

    LX_VDEC_BUFFER_INFO_T ring = {};
    if (CALL(mFd, LX_VDEC_GET_NOTI_INFO, &ring) < 0) { close(); return false; }
    p = mmap(nullptr, ring.size, PROT_READ, MAP_SHARED, mFd, 0);
    if (p == MAP_FAILED) { ALOGE("message ring: %s", strerror(errno)); close(); return false; }
    mRing = (const uint8_t*)p; mRingSize = ring.size;

    LX_VDEC_MEMORY_FORMAT_T raster = LX_VDEC_MEMORY_FORMAT_RASTER;
    if (CALL(mFd, LX_VDEC_SET_INPUT_DEVICE, LX_VDEC_SRC_BUFF) < 0 ||
        CALL(mFd, LX_VDEC_SET_OUTPUT_DEVICE, LX_VDEC_DST_BUFF) < 0 ||
        CALL(mFd, LX_VDEC_SET_CODEC, chipCodec(codec)) < 0) { close(); return false; }
    if (mPacked) {
        // with onRaw the display may need its driver for itself, so only when a picture has to go this way
        if (!mOnRaw && !openScaler()) { close(); return false; }
    } else if (CALL(mFd, LX_VDEC_SET_OUTPUT_MEMORY_FORMAT, &raster) < 0) { close(); return false; }
    LX_VDEC_BUFFER_INFO_T input = {};
    if (CALL(mFd, LX_VDEC_INIT, 0) < 0 || CALL(mFd, LX_VDEC_GET_CPB_INFO, &input) < 0) { close(); return false; }
    p = mmap(nullptr, input.size, PROT_READ | PROT_WRITE, MAP_SHARED, mFd, mRingSize);
    if (p == MAP_FAILED) { ALOGE("input buffer: %s", strerror(errno)); close(); return false; }
    mInput = (uint8_t*)p; mInputSize = input.size;

    mThread = std::thread([this] { run(); });
    return true;
}

void HwDecoder::close() {
    mStop = true;
    mScaler.quit();
    if (mThread.joinable()) mThread.join();    // it looks at mStop at least once a second
    mScaler.close();
    if (mInput) munmap(mInput, mInputSize);
    if (mRing) munmap((void*)mRing, mRingSize);
    if (mPool) munmap(mPool, mPoolSize);
    if (mFd >= 0) ::close(mFd);
    if (mHma >= 0) ::close(mHma);
    mInput = nullptr; mRing = nullptr; mPool = nullptr;
    mFd = mHma = -1;
}

bool HwDecoder::feed(const uint8_t* data, size_t size, uint64_t index) {
    LX_VDEC_ES_DATA_T d = {};
    if (mFd < 0 || !size) return false;
    if (size > mInputSize / 2) { ALOGE("%zu bytes for one picture are too many", size); return false; }
    d.size = size;
    if (CALL(mFd, LX_VDEC_GET_ES_BUFFER, &d) < 0) return false;
    if ((size_t)d.buf1_size + d.buf2_size < size || d.buf1_offset + (size_t)d.buf1_size > mInputSize ||
        d.buf2_offset + (size_t)d.buf2_size > mInputSize || d.buf1_size > size) {
        ALOGE("strange input buffer");
        return false;
    }
    memcpy(mInput + d.buf1_offset, data, d.buf1_size);
    if (d.buf2_size) memcpy(mInput + d.buf2_offset, data + d.buf1_size, size - d.buf1_size);
    d.au_type = LX_VAU_DATA;
    d.frame_count = 1;
    d.timestamp = index * kTick;
    d.uid = index;
    return CALL(mFd, LX_VDEC_PUT_ES_BUFFER, &d) >= 0;
}

bool HwDecoder::sendEnd() { return mFd >= 0 && CALL(mFd, LX_VDEC_EOS, 0) >= 0; }

void HwDecoder::ring(int at, void* to, int n) const {
    for (uint8_t* d = (uint8_t*)to; n--; at = (at + 1) % mRingSize) *d++ = mRing[at];
}

const uint8_t* HwDecoder::cached(unsigned int phys, size_t size) {
    if (phys < mPoolPhys || phys - mPoolPhys + size > mPoolSize) {
        ALOGE("picture at %08x is not in the picture memory", phys);
        return nullptr;
    }
    hma_cache_ctl c = {phys, phys - mPoolPhys, (unsigned int)size, kHmaCacheInvalidate};
    if (CALL(mHma, kHmaCacheCtl, &c) < 0) return nullptr;
    return mPool + c.offset;
}

void HwDecoder::giveBack(const decoded_buffer_t& f) {
    unsigned int address = f.addr_y;
    CALL(mFd, LX_VDEC_UNREF_DECODEBUFFER, &address);
}

void HwDecoder::toPicture(const decoded_buffer_t& f) {
    // display_width and _height still have the lines that only fill up the last block, 1088 instead of 1080
    const int w = f.width - f.crop_left - f.crop_right, h = f.height - f.crop_top - f.crop_bottom;
    const int left = f.crop_left & ~1, top = f.crop_top & ~1;
    const uint8_t* y = nullptr;
    const uint8_t* uv = nullptr;
    if (w > 0 && h > 0 && left >= 0 && top >= 0 && left + w <= f.stride) {
        y = cached(f.phys_y, (size_t)f.stride * (top + h));
        uv = cached(f.phys_cb, (size_t)f.stride * ((top + h + 1) / 2));
    }
    if (y && uv) {
        mOnPicture({(uint64_t)f.timestamp / kTick, y + (size_t)top * f.stride + left,
                    uv + (size_t)(top / 2) * f.stride + left, f.stride, w, h, f.error_blocks != 0, f.hdr});
    } else {
        ALOGE("cannot use picture %dx%d stride %d at %08x", w, h, f.stride, f.phys_y);
    }
}

void HwDecoder::run() {
    while (!mStop) {
        LX_VDEC_BUFFER_INFO_T i = {};
        if (CALL(mFd, LX_VDEC_GET_NOTI_INFO_WAIT, &i) < 0) { mOnEnd(true); return; }
        if (i.write_offset < 0) continue;    // nothing for a second
        for (int tail = i.read_offset; tail != i.write_offset && !mStop;) {
            unsigned int size, id;
            uint8_t buf[8192] = {};
            decoded_buffer_t f;

            ring(tail, &size, 4);
            tail = (tail + 4) % mRingSize;
            if (size < 4 || size > sizeof(buf)) { ALOGE("strange message, %u bytes", size); mOnEnd(true); return; }
            ring(tail, buf, size);
            tail = ((tail + size + 3) & ~3u) % mRingSize;
            CALL(mFd, LX_VDEC_SET_NOTI_TAIL, tail);
            memcpy(&id, buf, 4);
            if (id != LX_VDEC_READ_MAGIC2('D', 'E', 'C', 'O')) continue;
            memcpy(&f, buf + 4, sizeof(f));

            if (f.phys_y) {
                if (mOnRaw && mOnRaw((uint64_t)f.timestamp / kTick, f)) {
                    // taken
                } else if (!mPacked) {
                    toPicture(f);
                    giveBack(f);
                } else if (mOnLeaveOut && mOnLeaveOut((uint64_t)f.timestamp / kTick)) {
                    giveBack(f);
                } else if ((!mScaler.isOpen() && !openScaler()) || !mScaler.send(f)) {
                    if (!mStop) ALOGE("the scaler does not take the picture");
                    giveBack(f);
                }
            }
            if (f.report & (decoded_buffer::DECODED_REPORT_SEQUENCE_INIT_FAILED | decoded_buffer::DECODED_REPORT_NOT_SUPPORTED_STREAM |
                            decoded_buffer::DECODED_REPORT_RESOURCE_BUSY)) {
                ALOGE("the decoder gave up, report %x", f.report);
                mOnEnd(true);    // and go on: feed() must not wait for ever
            }
            if (f.report & decoded_buffer::DECODED_REPORT_EOS) {
                mScaler.finish();
                mOnEnd(false);
            }
        }
    }
}

}  // namespace o20n
