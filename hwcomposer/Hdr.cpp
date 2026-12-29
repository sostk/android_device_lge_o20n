//
// SPDX-License-Identifier: Apache-2.0
//
#define LOG_TAG "hwcomposer.o20n"
#include "Hdr.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

namespace {
constexpr char kPicture[] = "/dev/video50", kTables[] = "/vendor/etc/hdr.bin";

// LG's additions to V4L2, linux/v4l2-ext/v4l2-controls-ext.h
constexpr uint32_t kWindowType = V4L2_CID_USER_BASE + 0x2000 + 11;
constexpr uint32_t kPq = V4L2_CID_USER_BASE + 0x3000, kHdr = kPq + 0x200, kVpq = kPq + 0x400;
constexpr uint32_t kTone = kHdr + 5, kColour = kHdr + 6, kHlgGain = kHdr + 7;
constexpr uint32_t kCube = kVpq + 20, kMatrix = kVpq + 27, kMode = kVpq + 28;
constexpr int kPoints = 33;

struct pq_data { uint32_t version, length, window; const void* data; };
struct tone { uint32_t type; struct { uint32_t x[kPoints], y[kPoints]; } colour[3]; };
struct cube { uint32_t version, sections; const uint16_t* data; uint32_t infoSize; const uint32_t* info; };
struct matrix { uint8_t gamma, degamma; int16_t m[9]; uint32_t mix[12]; };
struct matrix_v3 { matrix m; const void* dark; };
static_assert(sizeof(pq_data) == 24 && sizeof(tone) == 796 && sizeof(cube) == 32 && sizeof(matrix) == 68 && sizeof(matrix_v3) == 80);
}  // namespace

// hdr.bin, out of LG's software for the 65 inch C1
struct Hdr::Tables {
    char name[8];
    uint32_t x[kPoints], peak[12], y[kPoints][12];              // HDR10, for sources of twelve brightnesses
    uint32_t hlgX[kPoints], hlgPeak[9], hlgY[kPoints][9];
    uint16_t hlgGain[66];
    uint32_t colour[3][34];                                     // for each type
    matrix panel[2];                                            // BT.709 stays, BT.2020 is too wide for the panel
    uint8_t dark[824];
};

Hdr::~Hdr() {
    if (mPicture >= 0) close(mPicture);
    delete mTables;
}

bool Hdr::load() {
    if (mTables) return true;
    static_assert(sizeof(Tables) == 4628);
    Tables t;
    const int fd = open(kTables, O_RDONLY | O_CLOEXEC);
    const ssize_t n = fd < 0 ? -1 : TEMP_FAILURE_RETRY(read(fd, &t, sizeof(t)));
    if (fd >= 0) close(fd);
    if (n != sizeof(t) || memcmp(t.name, "O20NHDR1", 8)) {
        ALOGE("%s isn't usable, HDR keeps the driver's own curve", kTables);
        return false;
    }
    mTables = new Tables(t);
    return true;
}

bool Hdr::send(uint32_t id, uint32_t version, const void* data, uint32_t size) {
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
    const int r = TEMP_FAILURE_RETRY(ioctl(mPicture, VIDIOC_S_EXT_CTRLS, &all));
    if (r) ALOGE("HDR, control 0x%x: %d %s", id, r, r < 0 ? strerror(errno) : "");
    return !r;
}

int Hdr::peak(int mastering, int content) {
    int p = mastering;
    if (!mastering) p = content ? content : 4000;
    else if (mastering <= 4000 && content && content <= mastering) p = content;
    return std::max(p, 450);
}

namespace {
// between two brightnesses it is a straight line, rounded like LG does it
uint32_t between(const uint32_t* at, const uint32_t* y, int n, uint32_t peak) {
    if (peak <= at[0]) return y[0];
    if (peak >= at[n - 1]) return y[n - 1];
    int i = 1;
    while (at[i] <= peak) i++;
    const float low = y[i - 1], up = float(y[i]) - low;
    return uint32_t(up * float(peak - at[i - 1]) / float(at[i] - at[i - 1]) + low + 0.5f);
}
}  // namespace

int Hdr::pqType(Type type) {
    static constexpr int kPqTypes[] = {0, 2, 3, 1, 1};
    return kPqTypes[type];
}

void Hdr::set(int window, const Picture& p) {
    if (mPicture < 0) mPicture = open(kPicture, O_RDWR | O_CLOEXEC);
    if (mPicture < 0) {
        ALOGE("%s: %s", kPicture, strerror(errno));
        return;     // only half of it would be worse than nothing
    }
    static constexpr int kWindowTypes[] = {0, 1, 3, 2, 5};
    const uint32_t type = pqType(p.type);
    static constexpr const char* kNames[] = {"SDR", "HDR10", "HLG", "Dolby Vision", "Dolby Vision, low latency"};
    ALOGI("the picture is %s, colours %d, up to %d cd/m2", kNames[p.type], p.colours, p.peak);

    v4l2_control c = {kWindowType, kWindowTypes[p.type]};
    if (const int r = TEMP_FAILURE_RETRY(ioctl(window, VIDIOC_S_CTRL, &c))) ALOGE("HDR, window: %d %s", r, r < 0 ? strerror(errno) : "");
    const uint32_t mode[5] = {type, (uint32_t)p.colours, 1000, 0, 0};
    send(kMode, 1, mode, sizeof(mode));
    if (!load()) return;

    // the colours: a cube that changes nothing, the matrix does it
    std::vector<uint16_t> values(kPoints * kPoints * kPoints * 3);
    for (int i = 0, a = 0; a < kPoints; a++)
        for (int b = 0; b < kPoints; b++)
            for (int d = 0; d < kPoints; d++)
                for (int v : {d, b, a}) values[i++] = std::min(v * 128, 4095);
    const uint32_t info[7] = {1, type, 2, (uint32_t)p.colours, 1, p.type == SDR && p.colours == 2 ? 2u : 0u, 24};
    const cube all = {1, 1, values.data(), sizeof(info), info};
    send(kCube, 1, &all, sizeof(all));
    const matrix_v3 to = {mTables->panel[p.colours == 2], mTables->dark};
    send(kMatrix, 3, &to, sizeof(to));

    const bool curve = p.type == HDR10 || p.type == HLG;
    send(kColour, 1, mTables->colour[curve ? p.type : SDR], sizeof(mTables->colour[0]));
    if (!curve) return;
    if (p.type == HLG) send(kHlgGain, 1, mTables->hlgGain, sizeof(mTables->hlgGain));
    tone t;
    t.type = type;
    for (auto& line : t.colour)
        for (int i = 0; i < kPoints; i++) {
            line.x[i] = p.type == HLG ? mTables->hlgX[i] : mTables->x[i];
            line.y[i] = p.type == HLG ? between(mTables->hlgPeak, mTables->hlgY[i], 9, 1023) : between(mTables->peak, mTables->y[i], 12, p.peak);
        }
    send(kTone, 1, &t, sizeof(t));
}
