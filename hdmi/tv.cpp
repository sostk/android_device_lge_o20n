/* SPDX-License-Identifier: Apache-2.0 */
#define LOG_TAG "o20n-hdmi"

#include "tv.h"
#include "sockets.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/cec.h>
#include <log/log.h>
#include <poll.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <chrono>

#include "lg_hdmi.h"

namespace o20n {

using Clock = std::chrono::steady_clock;
/* The drivers have no events for the ports and eARC, LG's own programs look now and then too. */
constexpr int kNameEvery = 6; /* checks */
constexpr auto kCheckEvery = std::chrono::milliseconds(500);
constexpr uint32_t kVendorLg = 0x00e091;

int Io::open(const char* path) { return ::open(path, O_RDWR | O_CLOEXEC); }
int Io::ioctl(int fd, unsigned long request, void* arg) { return ::ioctl(fd, request, arg); }

/* A plain 4K TV with stereo sound, or also Dolby Digital and Dolby Digital Plus, or HDR10 and HLG. A device reads its place in the HDMI tree from it, CEC and ARC need that. */
std::array<uint8_t, 256> makeEdid(int port, bool dolby, bool hdr, bool dolbyVision) {
    std::array<uint8_t, 256> e{};
    static const uint8_t base[126] = {
            0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x1e, 0x6d, 0x20, 0x00, 1, 1, 1, 1, /* GSM */
            1, 30, 1, 3, 0x80, 144, 81, 0x78, 0x0a,                    /* 2020, EDID 1.3, 144 x 81 cm */
            0xee, 0x91, 0xa3, 0x54, 0x4c, 0x99, 0x26, 0x0f, 0x50, 0x54, /* sRGB */
            0x21, 0x08, 0x00, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
            /* 3840x2160 60 Hz */
            0x08, 0xe8, 0x00, 0x30, 0xf2, 0x70, 0x5a, 0x80, 0xb0, 0x58, 0x8a, 0x00, 0xa0, 0x2a, 0x53, 0x00, 0x00, 0x1e,
            /* 1920x1080 60 Hz */
            0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40, 0x58, 0x2c, 0x45, 0x00, 0xa0, 0x2a, 0x53, 0x00, 0x00, 0x1e,
            /* 24-60 Hz, 30-135 kHz, 600 MHz */
            0, 0, 0, 0xfd, 0, 24, 60, 30, 135, 60, 0, 0x0a, ' ', ' ', ' ', ' ', ' ', ' ',
            0, 0, 0, 0xfc, 0, 'L', 'G', ' ', 'T', 'V', 0x0a, ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    std::vector<uint8_t> more = {
            2, 3, 0, 0xf1, /* length below; sound, YCbCr */
            0x4a, 97, 96, 16, 31, 4, 19, 93, 34, 32, 1, /* 4K 60/50, 1080p 60/50, 720p 60/50, 24 and 30 Hz, 480p */
            0x23, 0x09, 0x07, 0x07, /* stereo PCM, 32-48 kHz */
            0x83, 0x01, 0, 0, /* front speakers */
            0x67, 0x03, 0x0c, 0x00, uint8_t(port << 4), 0x00, 0x00, 340 / 5, /* HDMI: the address, port.0.0.0 */
            0x67, 0xd8, 0x5d, 0xc4, 1, 600 / 5, 0x80, 0x00}; /* HDMI 2.0 */

    if (hdr) {
        /* the same as from LG's software */
        const uint8_t picture[] = {
                0xe3, 0x05, 0xc0, 0x00, /* BT.2020, YCbCr and RGB */
                0xe3, 0x06, 0x0d, 0x01, /* SDR, HDR10, HLG */
                0xe2, 0x0f, 0x03}; /* the first two pictures also in 4:2:0, 10 bits need that at 60 Hz */
        more[more.size() - 8 - 2] = 0xb8; /* 30 and 36 bits */
        more[more.size() - 1] = 0x03; /* also in 4:2:0 */
        more.insert(more.end(), picture, picture + sizeof(picture));
        /* Dolby Vision, normal and low latency, with this panel's black, white and colours: LG's 21Y_Criterion_3A */
        const uint8_t vision[] = {0xeb, 0x01, 0x46, 0xd0, 0x00, 0x48, 0x03, 0x76, 0x82, 0x5e, 0x6d, 0x95};
        if (dolbyVision) more.insert(more.end(), vision, vision + sizeof(vision));
    }
    if (dolby) {
        const uint8_t formats[] = {
                0x15, 0x07, 640 / 8, /* Dolby Digital, 6 channels, 32-48 kHz, 640 kbit/s */
                0x57, 0x06, 0x00}; /* Dolby Digital Plus, 8 channels, 44.1 and 48 kHz, no Atmos */
        const int sound = 4 + 11; /* where that block begins */
        more.insert(more.begin() + sound + 4, formats, formats + sizeof(formats));
        more[sound] += sizeof(formats);
    }
    memcpy(&e[0], base, sizeof(base));
    e[126] = 1;
    memcpy(&e[128], more.data(), more.size());
    e[130] = more.size();
    for (int block = 0; block < 256; block += 128) {
        uint8_t sum = 0;
        for (int i = 0; i < 127; i++) sum += e[block + i];
        e[block + 127] = -sum;
    }
    return e;
}

Tv::~Tv() {
    if (mThread.joinable()) {
        uint64_t one = 1;
        if (write(mExit, &one, sizeof(one)) == sizeof(one)) mThread.join();
    }
    for (int fd : {mCec, mPortsFd, mEarcFd, mExit})
        if (fd >= 0) close(fd);
}

bool Tv::control(int fd, bool set, uint32_t id, void* data, uint32_t size) {
    struct v4l2_ext_control c = {};
    struct v4l2_ext_controls all = {};
    if (fd < 0) return false;
    c.id = id;
    c.size = size;
    c.ptr = data;
    all.ctrl_class = V4L2_CTRL_CLASS_USER;
    all.count = 1;
    all.controls = &c;
    /* these drivers answer some errors with positive numbers */
    int ret = mIo.ioctl(fd, set ? VIDIOC_S_EXT_CTRLS : VIDIOC_G_EXT_CTRLS, &all);
    if (ret) ALOGE("control 0x%x: %d %s", id, ret, strerror(errno));
    return ret == 0;
}

bool Tv::startCec() {
    uint32_t mode = CEC_MODE_INITIATOR | CEC_MODE_EXCL_FOLLOWER_PASSTHRU;
    uint16_t root = 0; /* the TV itself is 0.0.0.0. The driver then takes logical address 0, TV. */

    mCec = mIo.open("/dev/cec0");
    if (mCec < 0) {
        ALOGE("/dev/cec0: %s", strerror(errno));
        return false;
    }
    if (mIo.ioctl(mCec, CEC_S_MODE, &mode) || mIo.ioctl(mCec, CEC_ADAP_S_PHYS_ADDR, &root)) {
        ALOGE("CEC: %s", strerror(errno));
        close(mCec);
        mCec = -1;
        return false;
    }
    return true;
}

bool Tv::writeEdids() {
    bool ok = true;
    mDolby = mDolbyWanted ? mDolbyWanted() : 0;
    for (int port = 1; port <= kPorts; port++) {
        auto data = makeEdid(port, mDolby >> (port - 1) & 1, mHdr, mDolbyVision);
        struct v4l2_ext_hdmi_edid edid = {};
        edid.port = chip_port(port);
        edid.size = V4L2_EXT_HDMI_EDID_SIZE_256;
        edid.pData = data.data();
        ok &= control(mPortsFd, true, V4L2_CID_EXT_HDMI_EDID, &edid, sizeof(edid));
    }
    return ok;
}

bool Tv::startPorts() {
    mPortsFd = mIo.open("/dev/video12");
    if (mPortsFd < 0) {
        ALOGE("/dev/video12: %s", strerror(errno));
        return false;
    }
    /* first every EDID, then on: the kernel tells the devices to read it when a port goes on */
    bool ok = writeEdids();
    for (int port = 1; port <= kPorts; port++) {
        struct v4l2_ext_hdmi_hpd hpd = {.port = uint32_t(chip_port(port)), .hpd_state = V4L2_EXT_HDMI_HPD_ENABLE};
        ok &= control(mPortsFd, true, V4L2_CID_EXT_HDMI_HPD, &hpd, sizeof(hpd));
    }
    return ok;
}

bool Tv::start() {
    mExit = eventfd(0, EFD_CLOEXEC);
    if (mExit < 0) return false;
    mEarcFd = mIo.open("/dev/video13");
    if (mEarcFd < 0) ALOGE("/dev/video13: %s", strerror(errno));
    bool ok = startPorts();
    ok &= startCec();
    mThread = std::thread(&Tv::loop, this);
    return ok;
}

bool Tv::connected(int port) {
    struct v4l2_ext_hdmi_connection_state s = {};
    if (port < 1 || port > kPorts) return false;
    s.port = chip_port(port);
    return control(mPortsFd, false, V4L2_CID_EXT_HDMI_CONNECTION_STATE, &s, sizeof(s)) && s.state;
}

/* The "source product description" of HDMI: 8 letters for the maker, 16 for the product */
std::string Tv::readName(int port) {
    struct v4l2_ext_hdmi_spd_info s = {};
    s.port = chip_port(port);
    if (!control(mPortsFd, false, V4L2_CID_EXT_HDMI_SPD_INFO, &s, sizeof(s))) return "";
    auto text = [](const unsigned char* from, size_t size) {
        std::string t;
        for (size_t i = 0; i < size && from[i]; i++)
            if (from[i] >= ' ' && from[i] < 127) t += static_cast<char>(from[i]);
        t.erase(0, t.find_first_not_of(' '));
        t.erase(t.find_last_not_of(' ') + 1);
        return t;
    };
    std::string product = text(s.product_description, V4L2_EXT_HDMI_SPD_IF_DESC_LEN);
    return product.empty() ? text(s.vendor_name, V4L2_EXT_HDMI_SPD_IF_VENDOR_LEN) : product;
}

bool Tv::addLogicalAddress(int address) {
    struct cec_log_addrs a = {};
    if (mCec < 0 || address != CEC_LOG_ADDR_TV) return false;
    /* The driver may have it already. A second request for the same would be "busy". */
    if (!mIo.ioctl(mCec, CEC_ADAP_G_LOG_ADDRS, &a) && a.num_log_addrs && a.log_addr[0] == address) return true;

    clearLogicalAddresses();
    a = {};
    a.num_log_addrs = 1;
    a.cec_version = CEC_OP_CEC_VERSION_1_4;
    a.vendor_id = kVendorLg;
    a.log_addr_type[0] = CEC_LOG_ADDR_TYPE_TV;
    a.primary_device_type[0] = CEC_OP_PRIM_DEVTYPE_TV;
    a.all_device_types[0] = CEC_OP_ALL_DEVTYPE_TV;
    strcpy(a.osd_name, "TV");
    if (mIo.ioctl(mCec, CEC_ADAP_S_LOG_ADDRS, &a)) {
        ALOGE("logical address %d: %s", address, strerror(errno));
        return false;
    }
    return a.log_addr[0] == address;
}

void Tv::clearLogicalAddresses() {
    struct cec_log_addrs none = {};
    if (mCec >= 0 && mIo.ioctl(mCec, CEC_ADAP_S_LOG_ADDRS, &none)) ALOGE("clear addresses: %s", strerror(errno));
}

int Tv::vendorId() { return kVendorLg; }
int Tv::cecVersion() { return CEC_OP_CEC_VERSION_1_4; }

Sent Tv::send(const uint8_t* message, size_t length) {
    struct cec_msg m = {};
    {
        std::lock_guard<std::mutex> l(mLock);
        if (!mCecOn) return Sent::FAIL;
    }
    if (mCec < 0 || !length || length > CEC_MAX_MSG_SIZE) return Sent::FAIL;
    m.len = length;
    memcpy(m.msg, message, length);
    if (mIo.ioctl(mCec, CEC_TRANSMIT, &m)) return errno == EBUSY ? Sent::BUSY : Sent::FAIL;
    if (m.tx_status & CEC_TX_STATUS_OK) return Sent::OK;
    if (m.tx_status & CEC_TX_STATUS_NACK) return Sent::NACK;
    if (m.tx_status & CEC_TX_STATUS_ARB_LOST) return Sent::BUSY;
    return Sent::FAIL;
}

bool Tv::setEarc(bool on) {
    std::lock_guard<std::mutex> l(mLock);
    struct v4l2_ext_earc e = {.port = kArcPort, .earc_enable_state = on};
    if (mEarcFd < 0) return false;
    /* switching it on unplugs the device for a moment, so only when needed */
    if (on == mEarcOn) return true;
    if (!control(mEarcFd, true, V4L2_CID_EXT_EARC, &e, sizeof(e))) return false;
    mEarcOn = on;
    mSeenEarc = Earc::IDLE;
    mSeenCapabilities.clear();
    return true;
}

bool Tv::earcEnabled() {
    std::lock_guard<std::mutex> l(mLock);
    return mEarcOn;
}

bool Tv::readEarc(Earc* state, std::vector<uint8_t>* capabilities) {
    struct v4l2_ext_earc_connection_info info = {};
    *state = Earc::IDLE;
    capabilities->clear();
    /* the driver keeps its last answer when the cable is pulled */
    if (!mEarcOn || !connected(kArcPort)) return true;
    info.port = kArcPort;
    if (!control(mEarcFd, false, V4L2_CID_EXT_EARC_CONNECTION_INFO, &info, sizeof(info))) return false;
    switch (info.status) {
        case V4L2_EXT_EARC_IDLE2: *state = Earc::ARC_PENDING; break; /* no answer, the driver went back to ARC */
        case V4L2_EXT_EARC_DISC1:
        case V4L2_EXT_EARC_DISC2: *state = Earc::EARC_PENDING; break;
        case V4L2_EXT_EARC_EARC: *state = Earc::CONNECTED; break;
    }
    /* the version comes first and is never 0; they are read some time after the connection */
    if (*state == Earc::CONNECTED && info.capability[0])
        capabilities->assign(info.capability, info.capability + sizeof(info.capability));
    return true;
}

Earc Tv::earc() {
    std::lock_guard<std::mutex> l(mLock);
    Earc state;
    std::vector<uint8_t> c;
    readEarc(&state, &c);
    return state;
}

std::vector<uint8_t> Tv::earcCapabilities() {
    std::lock_guard<std::mutex> l(mLock);
    Earc state;
    std::vector<uint8_t> c;
    readEarc(&state, &c);
    return c;
}

void Tv::enableCec(bool on) {
    std::lock_guard<std::mutex> l(mLock);
    mCecOn = on;
}
void Tv::enableWakeup(bool on) {
    std::lock_guard<std::mutex> l(mLock);
    mWakeup = on;
}
void Tv::enableSystemControl(bool on) {
    std::lock_guard<std::mutex> l(mLock);
    mSystemControl = on;
}

void Tv::onHotplug(std::function<void(int, bool)> f) {
    std::lock_guard<std::mutex> l(mLock);
    mHotplug = std::move(f);
    mSeen = {};
}
void Tv::hdr(bool on, bool dolbyVision) {
    mHdr = on;
    mDolbyVision = dolbyVision;
}
void Tv::dolby(std::function<int()> wanted) { mDolbyWanted = std::move(wanted); }
void Tv::onCable(std::function<void(int, bool)> f) {
    std::lock_guard<std::mutex> l(mLock);
    mCable = std::move(f);
    mSeenCable = {};
}
void Tv::onName(std::function<void(int, const std::string&)> f) {
    std::lock_guard<std::mutex> l(mLock);
    mName = std::move(f);
    mSeenName = {};
}
void Tv::onMessage(std::function<void(const uint8_t*, size_t)> f) {
    std::lock_guard<std::mutex> l(mLock);
    mMessage = std::move(f);
}
void Tv::onEarc(std::function<void(Earc)> state, std::function<void(const std::vector<uint8_t>&)> capabilities) {
    std::lock_guard<std::mutex> l(mLock);
    mEarcState = std::move(state);
    mEarcCapabilities = std::move(capabilities);
    mSeenEarc = Earc::IDLE;
    mSeenCapabilities.clear();
}

/* what still gets through while Android sleeps, as in Android's own CEC driver */
static bool passesInSleep(uint8_t opcode) {
    switch (opcode) {
        case CEC_MSG_ABORT:
        case CEC_MSG_DEVICE_VENDOR_ID:
        case CEC_MSG_GET_CEC_VERSION:
        case CEC_MSG_GET_MENU_LANGUAGE:
        case CEC_MSG_GIVE_DEVICE_POWER_STATUS:
        case CEC_MSG_GIVE_DEVICE_VENDOR_ID:
        case CEC_MSG_GIVE_OSD_NAME:
        case CEC_MSG_GIVE_PHYSICAL_ADDR:
        case CEC_MSG_REPORT_PHYSICAL_ADDR:
        case CEC_MSG_REPORT_POWER_STATUS:
        case CEC_MSG_SET_OSD_NAME:
        case CEC_MSG_IMAGE_VIEW_ON: /* enableWakeup() decides about these two */
        case CEC_MSG_TEXT_VIEW_ON:
        case CEC_MSG_DECK_CONTROL:
        case CEC_MSG_PLAY:
        case CEC_MSG_SYSTEM_AUDIO_MODE_REQUEST:
        case CEC_MSG_USER_CONTROL_PRESSED:
            return true;
        default:
            return false;
    }
}

void Tv::receive() {
    struct cec_msg m = {};
    m.timeout = 1; /* never wait here, someone may have been quicker */
    if (mIo.ioctl(mCec, CEC_RECEIVE, &m)) return;
    if (!(m.rx_status & CEC_RX_STATUS_OK) || m.len < 1 || m.len > CEC_MAX_MSG_SIZE) return;

    std::lock_guard<std::mutex> l(mLock);
    if (!mCecOn || !mMessage) return;
    if (m.len > 1) {
        uint8_t opcode = m.msg[1];
        if (!mWakeup && (opcode == CEC_MSG_IMAGE_VIEW_ON || opcode == CEC_MSG_TEXT_VIEW_ON)) return;
        if (!mSystemControl && !passesInSleep(opcode)) return;
    }
    mMessage(m.msg, m.len);
}

void Tv::check() {
    /* a device reads it when it is plugged in again */
    if (mPortsFd >= 0 && mDolbyWanted && mDolbyWanted() != mDolby) writeEdids();
    std::lock_guard<std::mutex> l(mLock);
    bool names = mName && mChecks++ % kNameEvery == 0;
    for (int port = 1; port <= kPorts && (mHotplug || mCable || mName); port++) {
        bool now = connected(port);
        if (mHotplug && now != mSeen[port]) {
            mSeen[port] = now;
            mHotplug(port, now);
        }
        if (mCable && now != mSeenCable[port]) {
            mSeenCable[port] = now;
            mCable(port, now);
        }
        /* it comes some time after the picture, and another device may be behind the same socket now */
        if (names || (mName && !now && !mSeenName[port].empty())) {
            std::string name = now ? readName(port) : "";
            if (name != mSeenName[port]) mName(port, mSeenName[port] = name);
        }
    }
    if (!mEarcOn || !mEarcState) return;
    Earc state;
    std::vector<uint8_t> capabilities;
    if (!readEarc(&state, &capabilities)) return;
    if (state != mSeenEarc) {
        mSeenEarc = state;
        mEarcState(state);
    }
    if (capabilities != mSeenCapabilities) {
        mSeenCapabilities = capabilities;
        if (!capabilities.empty()) mEarcCapabilities(capabilities);
    }
}

void Tv::loop() {
    auto next = Clock::now();
    while (true) {
        struct pollfd p[2] = {{mExit, POLLIN, 0}, {mCec, POLLIN | POLLPRI, 0}};
        auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(next - Clock::now()).count();
        if (poll(p, 2, wait > 0 ? wait : 0) < 0 && errno != EINTR) ALOGE("poll: %s", strerror(errno));
        if (p[0].revents) return;
        if (p[1].revents & POLLPRI) {
            struct cec_event e = {}; /* only about our own addresses, but it has to be taken */
            mIo.ioctl(mCec, CEC_DQEVENT, &e);
        }
        if (p[1].revents & POLLIN) receive();
        if (p[1].revents & (POLLERR | POLLHUP | POLLNVAL)) usleep(100000);
        if (Clock::now() >= next) {
            check();
            next = Clock::now() + kCheckEvery;
        }
    }
}

}  // namespace o20n
