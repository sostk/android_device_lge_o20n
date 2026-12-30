//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "PictureTables.h"

#include <cutils/properties.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/system_properties.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <iterator>
#include <thread>
#include <vector>

namespace {
constexpr char kDevice[] = "/dev/video50", kFile[] = "/vendor/etc/picture.bin", kContrastFile[] = "/vendor/etc/contrast.bin", kWhite[] = "/vendor/etc/white-balance.txt", kCount[] = "/sys/module/o20n_picture/parameters/resets";
constexpr auto kLookEvery = std::chrono::milliseconds(250);

// LG's additions to V4L2, linux/v4l2-ext/v4l2-controls-ext.h
constexpr uint32_t kVpq = V4L2_CID_USER_BASE + 0x3000 + 0x400;
constexpr uint32_t kValues = kVpq + 1, kSharpness = kVpq + 2, kNoise = kVpq + 7, kMpegNoise = kVpq + 8, kDecontour = kVpq + 34;
constexpr uint32_t kSeen = kVpq + 3, kContrast = kVpq + 4, kCurve = kVpq + 5, kColourGain = kVpq + 16, kLocalTable = kVpq + 23, kLocal = kVpq + 24;
constexpr auto kContrastEvery = std::chrono::milliseconds(30);  // webOS's
constexpr uint32_t kGamma = kVpq + 11, kTemperature = kVpq + 18;
constexpr int kSteps = 1024, kFull = 32767, kAsItIs = 192;
constexpr uint16_t kFromHdmi = 5, kFromFilm = 10;

constexpr int kKinds = 4, kSizes[kKinds] = {980, 648, 216, 672}, kLevels[kKinds] = {51, 4, 4, 4}, kAll = 51 + 3 * 4;

struct pq_data { uint32_t version, length, window; const void* data; };
struct pq_table { uint16_t head[4]; const void* data; };
struct pq_values { int32_t shown[4], chip[4]; };
struct pq_contrast { uint16_t level; const void* data; };
struct pq_gamma { uint32_t steps; const uint32_t* colour[3]; };
static_assert(sizeof(pq_data) == 24 && sizeof(pq_table) == 16 && sizeof(pq_values) == 32 && sizeof(pq_gamma) == 32 && sizeof(pq_contrast) == 16);

// what webOS starts with, until tuning/ says something: standard, standard and "Cinema Home"
constexpr PictureTables::Levels kStandard[PictureTables::RANGES] = {
        {95, 50, 55, 0, 25, 1, 1, 1, 1, 20, 2, 80, 1}, {100, 50, 65, 0, 25, 1, 1, 1, 1, 20, 1, 100, 1}, {100, 50, 50, 0, 20, 1, 1, 1, 1, -50, 1, 100, 0}};
}  // namespace

// picture.bin, made with LG's own library for the 65 inch C1
struct PictureTables::File {
    char name[8];
    uint16_t have[kKinds];                          // different tables of each kind
    uint16_t index[2][4][2][2][4][kAll];            // fast, hdr, interlaced, film, size, level of each kind
    int16_t chip[4][2][4][101];                     // hdr, wide, value: what the chip gets for 0 to 100
    uint16_t gamma[4][kSteps];                      // low, medium, high 1, high 2
    uint8_t tables[];

    const uint8_t* table(int kind, int number) const {
        const uint8_t* t = tables;
        for (int k = 0; k < kind; k++) t += kSizes[k] * have[k];
        return t + kSizes[kind] * number;
    }
    bool good(size_t size) const {
        if (size < sizeof(File) || memcmp(name, "O20NPQ02", 8)) return false;
        size_t all = sizeof(File);
        for (int k = 0; k < kKinds; k++) all += kSizes[k] * have[k];
        if (size != all) return false;
        const uint16_t* i = &index[0][0][0][0][0][0];
        for (size_t n = 0; n < sizeof(index) / sizeof(*i); n += kAll)
            for (int k = 0, l = 0; k < kKinds; k++)
                for (int q = 0; q < kLevels[k]; q++)
                    if (i[n + l++] >= have[k]) return false;
        return true;
    }
};

namespace {
// stays mapped, it is needed as long as the process lives
template <typename T>
const T* map(const char* name) {
    const int fd = ::open(name, O_RDONLY | O_CLOEXEC);
    struct stat s = {};
    void* p = MAP_FAILED;
    if (fd >= 0 && !fstat(fd, &s) && s.st_size >= (off_t)sizeof(T)) p = mmap(nullptr, s.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (fd >= 0) close(fd);
    if (p != MAP_FAILED && !static_cast<T*>(p)->good(s.st_size)) {
        munmap(p, s.st_size);
        p = MAP_FAILED;
    }
    if (p == MAP_FAILED) ALOGE("%s isn't usable, the driver keeps its own values", name);
    return p == MAP_FAILED ? nullptr : static_cast<const T*>(p);
}

int control(int picture, unsigned long how, uint32_t id, uint32_t version, void* data, uint32_t size) {
    pq_data d = {version, size, 0, data};
    v4l2_ext_control c = {};
    c.id = id;
    c.size = sizeof(d);
    c.string = reinterpret_cast<char*>(&d);
    v4l2_ext_controls all = {};
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    all.count = 1;
    all.controls = &c;
    // these drivers answer some errors with positive numbers
    const int r = TEMP_FAILURE_RETRY(ioctl(picture, how, &all));
    if (r) ALOGE("picture, control 0x%x: %d %s", id, r, r < 0 ? strerror(errno) : "");
    return r;
}
}  // namespace

const ContrastFile* Contrast::file() {
    static const ContrastFile* const f = map<ContrastFile>(kContrastFile);
    return f;
}

void Contrast::start(int hdr, bool fast, int level) {
    stop();
    const ContrastFile* f = file();
    const int picture = f ? ::open(kDevice, O_RDWR | O_CLOEXEC) : -1;
    if (picture < 0) return;
    const ContrastFile::Table& t = f->table(hdr, fast, level);
    // what stays the same. The last three numbers are the picture mode, webOS's standard, and two for a curve that isn't used here
    struct { uint8_t control[14]; uint16_t mode; uint8_t hue, saturation; } chip = {{}, 1, 255, 64};
    static_assert(sizeof(chip) == 18);
    memcpy(chip.control, t.control, sizeof(chip.control));
    pq_contrast contrast = {(uint16_t)level, &chip};
    bool ok = !control(picture, VIDIOC_S_EXT_CTRLS, kLocalTable, 1, const_cast<uint8_t*>(t.localTable), sizeof(t.localTable));
    ok = ok && !control(picture, VIDIOC_S_EXT_CTRLS, kContrast, 0x30, &contrast, sizeof(contrast));
    ok = ok && !control(picture, VIDIOC_S_EXT_CTRLS, kLocal, 1, const_cast<uint8_t*>(t.local), sizeof(t.local));
    ALOGI("dynamic contrast %d%s", level, ok ? "" : ", refused");
    if (!ok) {
        ::close(picture);
        return;
    }
    mCurve.use(f, &t, level);
    mThread = std::thread([=, this] { run(picture, hdr); });
}

void Contrast::stop() {
    if (!mThread.joinable()) return;
    {
        std::lock_guard<std::mutex> l(mLock);
        mStop = true;
    }
    mWake.notify_one();
    mThread.join();
    mStop = false;
}

void Contrast::run(int picture, int hdr) {
    pthread_setname_np(pthread_self(), "contrast");
    ContrastCurve::Curve sent = {}, now = {};
    int sentGain = -1, gain = 0;
    std::unique_lock<std::mutex> l(mLock);
    do {
        ContrastCurve::Seen seen = {};
        if (control(picture, VIDIOC_G_EXT_CTRLS, kSeen, 1, &seen, sizeof(seen))) break;
        if (seen.peakHigh >= 0) {   // else the driver couldn't count
            mCurve.next(seen, hdr > 1, &now, &gain);
            if (!(now == sent) && control(picture, VIDIOC_S_EXT_CTRLS, kCurve, 0x30, &now, sizeof(now))) break;
            sent = now;
            v4l2_control c = {kColourGain, gain};
            if (gain != sentGain && ioctl(picture, VIDIOC_S_CTRL, &c)) {
                ALOGE("dynamic contrast stops, the colour gain is refused: %s", strerror(errno));
                break;
            }
            sentGain = gain;
        }
    } while (!mWake.wait_for(l, kContrastEvery, [this] { return mStop; }));
    ::close(picture);
}

PictureTables::~PictureTables() {
    if (mPicture >= 0) close(mPicture);
    if (mCount >= 0) close(mCount);
    // the file stays mapped, this lives as long as the process
}

bool PictureTables::open() {
    if (mTried) return mFile;
    mTried = true;
    mPicture = ::open(kDevice, O_RDWR | O_CLOEXEC);
    if (mPicture < 0) ALOGE("%s: %s", kDevice, strerror(errno));
    mCount = ::open(kCount, O_RDONLY | O_CLOEXEC);
    if (mCount < 0) ALOGW("%s: %s", kCount, strerror(errno));   // an older kernel
    if (mPicture >= 0) mFile = file();
    return mFile;
}

const PictureTables::File* PictureTables::file() {
    static const File* const f = map<File>(kFile);
    return f;
}

bool PictureTables::parse(const char* text, Levels* levels, int count) {
    static constexpr int kLow[] = {0, 0, 0, -50, 0, 0, 0, 0, 0, -70, 0, 0, 0}, kHigh[] = {100, 100, 100, 50, 50, 3, 3, 3, 3, 50, 3, 100, 3};
    constexpr int n = std::size(kLow);
    int all[RANGES * n];
    for (int i = 0; i < count * n; i++) {
        char* end;
        errno = 0;
        const long v = strtol(text, &end, 10);
        if (errno || end == text || *end != (i < count * n - 1 ? ',' : 0) || v < kLow[i % n] || v > kHigh[i % n]) return false;
        all[i] = v;
        text = end + 1;
    }
    static_assert(sizeof(Levels) == n * sizeof(int));
    memcpy(levels, all, count * sizeof(Levels));
    return true;
}

void PictureTables::wanted(std::string* seen, Levels levels[RANGES]) {
    char text[PROPERTY_VALUE_MAX], dolby[PROPERTY_VALUE_MAX];
    property_get(PICTURE_PROPERTY, text, "");
    property_get(PICTURE_DOLBY_PROPERTY, dolby, "");
    const std::string now = std::string(text) + ";" + dolby;
    if (*seen == now) return;
    *seen = now;
    if (!parse(text, levels, 2)) memcpy(levels, kStandard, 2 * sizeof(Levels));
    if (!parse(dolby, levels + DOLBY, 1)) levels[DOLBY] = kStandard[DOLBY];
}

int PictureTables::resets() {
    char text[16] = "";
    if (mCount < 0 || pread(mCount, text, sizeof(text) - 1, 0) <= 0) return 0;
    return atoi(text);
}

bool PictureTables::send(int picture, uint32_t id, const void* data, uint32_t size) {
    return !control(picture, VIDIOC_S_EXT_CTRLS, id, 1, const_cast<void*>(data), size);
}

bool PictureTables::sendTable(uint32_t id, const uint16_t head[4], int kind, int level, const uint16_t* index) {
    pq_table t = {};
    memcpy(t.head, head, sizeof(t.head));
    for (int k = 0; k < kind; k++) index += kLevels[k];
    t.data = mFile->table(kind, index[level]);
    return send(mPicture, id, &t, sizeof(t));
}

void PictureTables::update(const Source& s) {
    const auto now = std::chrono::steady_clock::now();
    const bool same = mSent && s == mSource;
    if (same && now < mNext) return;
    mNext = now + kLookEvery;
    if (!open()) return;

    wanted(&mText, mLevels);
    Levels l = mLevels[!s.hdr ? NORMAL : s.hdr == 1 ? DOLBY : HDR];
    l.temperature = l.gamma = l.light = 0;    // ScreenColours does these
    const int count = resets();     // before sending: one in between is seen the next time
    if (same && l == mAt && count == mResets) return;

    const int size = s.height < 650 ? 0 : s.height <= 900 ? 1 : s.height <= 1620 ? 2 : 3;   // LG's borders
    const int hdr = std::clamp(s.hdr, 0, 3);
    const uint16_t* index = mFile->index[s.fast][hdr][s.interlaced][s.film][size];
    // first the sharpness: it also says where the picture comes from, and with that the driver may start over
    const uint16_t source = s.film ? kFromFilm : kFromHdmi;
    const uint16_t sharp[4] = {(uint16_t)l.sharpness, (uint16_t)l.superResolution, source, 0};
    const uint16_t noise[4] = {(uint16_t)l.noise, source, 0, 0}, mpeg[4] = {(uint16_t)l.mpegNoise}, contour[4] = {(uint16_t)l.gradation};
    bool ok = sendTable(kSharpness, sharp, 0, l.sharpness, index);
    ok &= sendTable(kNoise, noise, 1, l.noise, index);
    ok &= sendTable(kMpegNoise, mpeg, 2, l.mpegNoise, index);
    ok &= sendTable(kDecontour, contour, 3, l.gradation, index);

    pq_values v = {{l.contrast, l.brightness, l.colour, l.tint}, {}};
    for (int i = 0; i < 4; i++) v.chip[i] = mFile->chip[hdr][s.wide][i][v.shown[i] + (i == 3 ? 50 : 0)];
    ok &= send(mPicture, kValues, &v, sizeof(v));

    mContrast.start(hdr, s.fast, l.contrastLevel);
    const auto took = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - now);
    ALOGI("picture values for %s, %d lines%s%s, HDR %d%s: %d %d %d %d, sharpness %d %d, noise %d %d %d%s, reset %d, %d us", s.film ? "a film" : "HDMI", s.height,
          s.interlaced ? " interlaced" : "", s.fast ? ", fast" : "", hdr, s.wide ? ", wide" : "", l.contrast, l.brightness, l.colour, l.tint, l.sharpness,
          l.superResolution, l.noise, l.mpegNoise, l.gradation, ok ? "" : ", not all taken", count, (int)took.count());
    mSource = s;
    mAt = l;
    mResets = count;
    mSent = true;
}

void ScreenColours::start() {
    std::call_once(mOnce, [this] {
        property_set(PICTURE_RANGE_PROPERTY, "0");
        property_set(PICTURE_KIND_PROPERTY, "0");
        std::thread([this] {
            uint32_t seen = 0;
            for (;;) {
                update();
                const timespec most = {60, 0};
                __system_property_wait(nullptr, seen, &seen, &most);    // until any property changes
            }
        }).detach();
    });
}

void ScreenColours::video(Hdr::Type type) {
    const int kind = std::min<int>(type, Hdr::DOLBY);
    const auto range = kind == Hdr::SDR ? PictureTables::NORMAL : kind == Hdr::DOLBY ? PictureTables::DOLBY : PictureTables::HDR;
    std::lock_guard<std::mutex> l(mLock);
    if (kind == mKind) return;
    mKind = kind;
    if (range != mRange) {
        mRange = range;
        set();
        property_set(PICTURE_RANGE_PROPERTY, std::to_string(range).c_str());
    }
    property_set(PICTURE_KIND_PROPERTY, std::to_string(kind).c_str());
}

void ScreenColours::again() {
    std::lock_guard<std::mutex> l(mLock);
    mSent = false;
    set();
}

void ScreenColours::update() {
    std::lock_guard<std::mutex> l(mLock);
    set();
}

// with LG's numbers and rounding: the colour temperature is a factor for each colour, between the factory's three points. The menu
// ends at -50, webOS's Eye Comfort Mode is -70
void ScreenColours::set() {
    if (!mTried) {
        mTried = true;
        mPicture = open(kDevice, O_RDWR | O_CLOEXEC);
        for (auto& point : mGain) std::fill(std::begin(point), std::end(point), kAsItIs);
        int g[9], n = 0;
        if (FILE* f = fopen(kWhite, "re")) {
            while (n < 9 && fscanf(f, "%d", &g[n]) == 1 && g[n] >= 64 && g[n] <= kAsItIs) n++;
            fclose(f);
        }
        if (n == 9) memcpy(mGain, g, sizeof(mGain));
        else ALOGE("%s isn't usable, white isn't neutral", kWhite);
    }
    if (mPicture >= 0 && !mSent) {
        // the other place where webOS could change the colours stays neutral
        static constexpr uint16_t kNeutral[6] = {kAsItIs, kAsItIs, kAsItIs, 64, 64, 64};
        PictureTables::send(mPicture, kTemperature, kNeutral, sizeof(kNeutral));
    }
    const PictureTables::File* file = PictureTables::file();
    if (mPicture < 0 || !file) return;
    PictureTables::wanted(&mText, mLevels);
    const int t = mLevels[mRange].temperature, gamma = mLevels[mRange].gamma, light = mLevels[mRange].light;
    if (mSent && t == mTemperature && gamma == mGamma && light == mLight) return;

    auto between = [t](int from, int a, int to, int b) { return a + (b - a) * (t - from) / (to - from); };
    // webOS changes the panel's own limits for this. Those are left alone here, the picture gets darker instead, so 100 is what the
    // panel does by itself. At 0 a tenth of it is left, else nobody could find the way back
    const float dim = powf(0.1f + 0.9f * light / 100, 1 / 2.2f);
    std::vector<uint32_t> line[3];
    int gain[3];
    for (int c = 0; c < 3; c++) {
        const int cool = mGain[0][c], medium = mGain[1][c], warm = mGain[2][c], warm1 = medium + (warm - medium) * 20 / 50;
        const int comfort = c == 1 ? int(warm * 0.9) : c == 2 ? int(warm * 0.7) : warm;
        gain[c] = t >= 0 ? between(50, cool, 0, medium) : t >= -20 ? between(0, medium, -20, warm1) : t >= -50 ? between(-20, warm1, -50, warm) : between(-50, warm, -70, comfort);
        const float factor = (0.5f + 0.5f * gain[c] / kAsItIs) * dim;
        for (uint16_t v : file->gamma[gamma]) line[c].push_back(std::min(int(v * factor + 0.5), kFull));
    }
    const pq_gamma all = {kSteps, {line[0].data(), line[1].data(), line[2].data()}};
    const bool ok = PictureTables::send(mPicture, kGamma, &all, sizeof(all));
    ALOGI("the screen: colour temperature %d (%d %d %d), gamma %d, light %d%s%s", t, gain[0], gain[1], gain[2], gamma, light, mRange == PictureTables::HDR ? ", HDR" : mRange ? ", Dolby Vision" : "", ok ? "" : ", not taken");
    mTemperature = t;
    mGamma = gamma;
    mLight = light;
    mSent = true;
}
