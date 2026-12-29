/*
 * The TV's HDMI side without anything of Android in it: ports, EDID, CEC and eARC, through the kernel's
 * /dev/cec0 (standard Linux CEC), /dev/video12 (ports) and /dev/video13 (eARC).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace o20n {

constexpr int kPorts = 4;   /* numbered from 1, as on the back of the TV */
constexpr int kArcPort = 2; /* the only one with ARC and eARC wired */

enum class Earc { IDLE, EARC_PENDING, ARC_PENDING, CONNECTED };
enum class Sent { OK, NACK, BUSY, FAIL };

/* The way to the kernel, replaced in the test. */
struct Io {
    virtual ~Io() = default;
    virtual int open(const char* path);
    virtual int ioctl(int fd, unsigned long request, void* arg);
};

std::array<uint8_t, 256> makeEdid(int port, bool dolby, bool hdr, bool dolbyVision = false);

class Tv {
  public:
    explicit Tv(Io& io) : mIo(io) {}
    ~Tv();

    /* Until this has run, the kernel shows every port as unplugged to the devices behind it. */
    bool start();

    bool hasCec() const { return mCec >= 0; }
    bool hasEarc() const { return mEarcFd >= 0; }
    static int address(int port) { return port << 12; }

    bool connected(int port);

    bool addLogicalAddress(int address);
    void clearLogicalAddresses();
    int vendorId();
    int cecVersion();
    Sent send(const uint8_t* message, size_t length);

    bool setEarc(bool on);
    bool earcEnabled();
    Earc earc();
    std::vector<uint8_t> earcCapabilities();

    void enableCec(bool on);
    void enableWakeup(bool on);
    void enableSystemControl(bool on);

    /* Called from the class's own thread. A new listener first hears about everything that is already connected. */
    void onHotplug(std::function<void(int port, bool connected)> f);
    void dolby(std::function<int()> wanted); /* before start(): which ports may send Dolby sound, bit 0 is HDMI 1. Asked again all the time */
    void hdr(bool on, bool dolbyVision = false); /* before start(): may devices send HDR10 and HLG, and Dolby Vision? */
    void onCable(std::function<void(int port, bool connected)> f); /* the same for a second listener */
    /* What the device calls itself in its picture signal ("PS5"), for those without CEC. "": unplugged, or it doesn't say */
    void onName(std::function<void(int port, const std::string& name)> f);
    void onMessage(std::function<void(const uint8_t* message, size_t length)> f);
    void onEarc(std::function<void(Earc)> state, std::function<void(const std::vector<uint8_t>&)> capabilities);

  private:
    bool control(int fd, bool set, uint32_t id, void* data, uint32_t size);
    bool startCec();
    bool startPorts();
    std::string readName(int port);
    bool readEarc(Earc* state, std::vector<uint8_t>* capabilities);
    void loop();
    void receive();
    void check();

    Io& mIo;
    int mCec = -1, mPortsFd = -1, mEarcFd = -1, mExit = -1;
    std::thread mThread;

    std::mutex mLock; /* everything below */
    bool mCecOn = true, mWakeup = true, mSystemControl = true, mEarcOn = false;
    std::array<bool, kPorts + 1> mSeen{}, mSeenCable{};
    std::array<std::string, kPorts + 1> mSeenName;
    int mChecks = 0;
    Earc mSeenEarc = Earc::IDLE;
    std::vector<uint8_t> mSeenCapabilities;
    std::function<void(int, bool)> mHotplug, mCable;
    std::function<void(int, const std::string&)> mName;
    std::function<int()> mDolbyWanted; /* only before the thread starts */
    int mDolby = 0;
    bool mHdr = false, mDolbyVision = false; /* only before the thread starts */
    bool writeEdids();
    std::function<void(const uint8_t*, size_t)> mMessage;
    std::function<void(Earc)> mEarcState;
    std::function<void(const std::vector<uint8_t>&)> mEarcCapabilities;
};

}  // namespace o20n
