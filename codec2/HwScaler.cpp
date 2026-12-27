//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "o20n-codec2"
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <vector>
#include <log/log.h>

#include "HwScaler.h"

namespace o20n {

namespace {
constexpr int kMaxWidth = 1920, kMaxHeight = 1080;
constexpr unsigned int kPort = 3;             // the display's way to the scaler, not to the screen
constexpr size_t kOnTheWay = 2;               // two are enough for 60 pictures a second, the scaler has three buffers
constexpr uint32_t kNumbers = 1000000;        // the time given to the display is the picture's number in ms, it has 32 bits of 1/90 ms
constexpr int64_t kLate = 300;                // ms
constexpr int kTries = 4;
constexpr uint32_t kGpsMaxSize = V4L2_CID_USER_BASE + 0xA001;
constexpr uint32_t kType = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;

int64_t nowMs() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }

#define CALL(fd, cmd, arg) call(fd, #cmd, cmd, (unsigned long)(arg))
int call(int fd, const char* name, unsigned long cmd, unsigned long arg) {
    int r = TEMP_FAILURE_RETRY(ioctl(fd, cmd, arg));
    if (r < 0) ALOGE("%s: %s", name, strerror(errno));
    return r;
}
}  // namespace

bool HwScaler::open(OnResult onResult, OnFree onFree) {
    close();
    mOnResult = std::move(onResult);
    mOnFree = std::move(onFree);
    mNumber = 0;
    mVo = ::open("/dev/vo", O_RDWR | O_CLOEXEC);
    vo_output_port port = {kPort, 1};
    if (mVo < 0) { ALOGE("/dev/vo: %s", strerror(errno)); return false; }
    if (CALL(mVo, VO_SET_DE_ID, 0) < 0 || CALL(mVo, VO_SET_OUTPUT_PORT, &port) < 0 || CALL(mVo, VO_SET_FREERUN, 1) < 0) {
        close();
        return false;
    }
    CALL(mVo, VO_SET_FRAMERATE_ES, 60 << 16 | 1);
    CALL(mVo, VO_SET_FRAMERATE_CONTAINER, 60 << 16 | 1);
    return true;
}

// for one size of pictures
bool HwScaler::start(const decoded_buffer_t& f, int width, int height) {
    mFromWidth = width; mFromHeight = height; mFromStride = f.stride;
    mWidth = width; mHeight = height;
    if (width > kMaxWidth || height > kMaxHeight) {    // 4K: the biggest size with the same shape
        const double k = std::min((double)kMaxWidth / width, (double)kMaxHeight / height);
        mWidth = std::min((int)(width * k + 0.5), kMaxWidth) & ~1;
        mHeight = std::min((int)(height * k + 0.5), kMaxHeight) & ~1;
    }
    mWidth = (mWidth + 1) & ~1;
    mHeight = (mHeight + 1) & ~1;

    mGps = ::open("/dev/video70", O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (mGps < 0) { ALOGE("/dev/video70: %s", strerror(errno)); return false; }
    int input = 0;    // the decoder that feeds it
    v4l2_control most = {.id = kGpsMaxSize, .value = kMaxWidth << 16 | kMaxHeight};
    v4l2_format format = {};
    format.type = kType;
    format.fmt.pix_mp.width = mWidth;
    format.fmt.pix_mp.height = mHeight;
    format.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12M;
    format.fmt.pix_mp.num_planes = 2;
    v4l2_requestbuffers buffers = {};
    buffers.count = 3;
    buffers.type = kType;
    buffers.memory = V4L2_MEMORY_MMAP;
    if (CALL(mGps, VIDIOC_S_INPUT, &input) < 0 || CALL(mGps, VIDIOC_S_CTRL, &most) < 0 || CALL(mGps, VIDIOC_S_FMT, &format) < 0 ||
        CALL(mGps, VIDIOC_REQBUFS, &buffers) < 0) return false;
    mStride = format.fmt.pix_mp.plane_fmt[0].bytesperline;
    if ((int)format.fmt.pix_mp.width != mWidth || (int)format.fmt.pix_mp.height != mHeight || mStride < mWidth || buffers.count != 3) {
        ALOGE("the scaler wants %ux%u, not %dx%d", format.fmt.pix_mp.width, format.fmt.pix_mp.height, mWidth, mHeight);
        return false;
    }
    for (unsigned int n = 0; n < 3; n++) {
        v4l2_plane planes[2] = {};
        v4l2_buffer b = {};
        b.index = n; b.type = kType; b.memory = V4L2_MEMORY_MMAP; b.m.planes = planes; b.length = 2;
        if (CALL(mGps, VIDIOC_QUERYBUF, &b) < 0) return false;
        for (int k = 0; k < 2; k++) {
            const size_t need = (size_t)mStride * (k ? mHeight / 2 : mHeight);
            if (planes[k].length < need) { ALOGE("the scaler's buffer is too small"); return false; }
            void* p = mmap(nullptr, planes[k].length, PROT_READ, MAP_SHARED, mGps, planes[k].m.mem_offset);
            if (p == MAP_FAILED) { ALOGE("the scaler's memory: %s", strerror(errno)); return false; }
            mBuffers[n].at[k] = p;
            mBuffers[n].size[k] = planes[k].length;
        }
        if (CALL(mGps, VIDIOC_QBUF, &b) < 0) return false;
    }
    int type = kType;
    if (CALL(mGps, VIDIOC_STREAMON, &type) < 0) return false;

    vo_framebuffer_info info = {f.width, f.height, f.stride};
    if (CALL(mVo, VO_SET_FRAMEBUFFER_INFO, &info) < 0) return false;
    CALL(mVo, VO_SET_PAR, 1 << 16 | 1);
    CALL(mVo, VO_SET_COLOR_SUBSAMPLE, 2 << 16 | 2);
    mStop = false;
    mThread = std::thread([this] { run(); });
    ALOGI("%dx%d through the scaler as %dx%d", width, height, mWidth, mHeight);
    return true;
}

void HwScaler::quit() {
    std::lock_guard<std::mutex> l(mLock);
    mStop = true;
    mCond.notify_all();
}

void HwScaler::stop() {
    quit();
    if (mThread.joinable()) mThread.join();
    if (mGps < 0) return;
    CALL(mVo, VO_FLUSH_ALL, 0);
    int type = kType;
    CALL(mGps, VIDIOC_STREAMOFF, &type);
    for (auto& b : mBuffers) for (int k = 0; k < 2; k++) if (b.at[k]) { munmap(b.at[k], b.size[k]); b.at[k] = nullptr; }
    ::close(mGps);
    mGps = -1;
    std::vector<decoded_buffer_t> back;
    {
        std::lock_guard<std::mutex> l(mLock);
        if (mHaveShown) back.push_back(mShown);
        for (const Sent& s : mSent) back.push_back(s.f);
        mSent.clear();
        mHaveShown = false;
    }
    for (const auto& f : back) mOnFree(f);
}

void HwScaler::close() {
    stop();
    if (mVo >= 0) {
        vo_output_port port = {kPort, 0};
        CALL(mVo, VO_SET_OUTPUT_PORT, &port);
        ::close(mVo);
        mVo = -1;
    }
}

bool HwScaler::send(const decoded_buffer_t& f) {
    const int width = f.width - f.crop_left - f.crop_right, height = f.height - f.crop_top - f.crop_bottom;
    if (mVo < 0 || width < 16 || height < 16) return false;
    if (mGps < 0 || width != mFromWidth || height != mFromHeight || f.stride != mFromStride) {
        finish();
        stop();
        if (!start(f, width, height)) { stop(); return false; }
    }

    Sent s = {};
    s.f = f;
    s.w.crop_left = f.crop_left; s.w.crop_right = f.crop_right; s.w.crop_top = f.crop_top; s.w.crop_bottom = f.crop_bottom;
    s.w.display_period = 1;
    s.w.multi_picture_index = -1;
    s.w.addr_y = f.addr_y; s.w.addr_cb = f.addr_cb; s.w.addr_cr = f.addr_cr;
    s.w.flags = 1;
    s.w.decoder_priv = f.vdec_priv;
    {
        std::unique_lock<std::mutex> l(mLock);
        mCond.wait(l, [this] { return mStop || mSent.size() < kOnTheWay; });
        if (mStop) return false;
    }
    std::lock_guard<std::mutex> w(mWrite);
    bool first;
    {
        std::lock_guard<std::mutex> l(mLock);
        first = !mHaveShown && mSent.empty();
        number(s);
        mSent.push_back(s);
        mCond.notify_all();
    }
    const bool ok = CALL(mVo, VO_WRITE_PICTURE, &s.w) >= 0;
    // the display holds the first one back until another one comes, that may be the same
    if (ok && first) CALL(mVo, VO_WRITE_PICTURE, &s.w);
    return true;    // if it did not work, run() finds out
}

void HwScaler::number(Sent& s) {
    mNumber = mNumber % kNumbers + 1;
    s.number = mNumber;
    s.w.priv = mNumber;
    s.w.pts = mNumber * 1000000ll;
    s.at = nowMs();
}

// The display left one out. All that are on their way once more, with new numbers, so that they come out in the right order
void HwScaler::sendAgain() {
    std::lock_guard<std::mutex> w(mWrite);
    std::vector<vo_write> all;
    {
        std::lock_guard<std::mutex> l(mLock);
        if (mStop || mSent.empty()) return;
        ALOGW("picture %u did not come out, once more", mSent.front().number);
        mSent.front().tries++;
        for (Sent& s : mSent) {
            number(s);
            all.push_back(s.w);
        }
    }
    for (vo_write& p : all) CALL(mVo, VO_WRITE_PICTURE, &p);
}

void HwScaler::finish() {
    std::unique_lock<std::mutex> l(mLock);
    if (mGps >= 0) mCond.wait(l, [this] { return mStop || mSent.empty(); });
}

void HwScaler::run() {
    for (;;) {
        {
            std::unique_lock<std::mutex> l(mLock);
            mCond.wait(l, [this] { return mStop || !mSent.empty(); });
            if (mStop) return;
        }
        pollfd p = {mGps, POLLIN, 0};
        poll(&p, 1, 20);

        v4l2_plane planes[2] = {};
        v4l2_buffer b = {};
        b.type = kType; b.memory = V4L2_MEMORY_MMAP; b.m.planes = planes; b.length = 2;
        const bool got = TEMP_FAILURE_RETRY(ioctl(mGps, VIDIOC_DQBUF, &b)) >= 0 && b.index < 3;
        if (!got && (p.revents & (POLLIN | POLLERR))) usleep(2000);    // says it has something and has nothing

        // the picture's number comes back as its time. One that is not on its way: the same one again, no harm
        const uint32_t number = got ? b.timestamp.tv_sec * 1000 + (b.timestamp.tv_usec + 500) / 1000 : 0;
        std::vector<Sent> lost;
        Sent found = {};
        bool again = false;
        {
            std::lock_guard<std::mutex> l(mLock);
            const bool known = got && std::any_of(mSent.begin(), mSent.end(), [&](const Sent& s) { return s.number == number; });
            const bool late = !mSent.empty() && nowMs() - mSent.front().at > kLate;
            if (known && mSent.front().number == number) {
                found = mSent.front();
            } else if (known || late) {
                again = mSent.front().tries < kTries;
                if (!again) { lost.push_back(mSent.front()); mSent.pop_front(); }
            }
        }
        for (const Sent& s : lost) {
            ALOGW("the scaler lost picture %u", s.number);
            mOnResult({s.f, nullptr, nullptr, 0, 0, 0});
            mOnFree(s.f);
        }
        if (found.number) {
            mOnResult({found.f, (const uint8_t*)mBuffers[b.index].at[0], (const uint8_t*)mBuffers[b.index].at[1], mStride, mWidth, mHeight});
        }
        if (got) CALL(mGps, VIDIOC_QBUF, &b);
        if (again) sendAgain();
        decoded_buffer_t before = {};
        bool haveBefore = false;
        {
            std::lock_guard<std::mutex> l(mLock);
            if (found.number) {
                haveBefore = mHaveShown;
                before = mShown;
                mShown = found.f;
                mHaveShown = true;
                mSent.pop_front();    // only now: finish() returns after the last onResult
            }
            mCond.notify_all();
        }
        if (haveBefore) mOnFree(before);
    }
}

}  // namespace o20n
