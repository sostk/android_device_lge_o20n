/*
 * Android's three HDMI interfaces of a TV (CEC, ports, eARC) on top of tv.cpp.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#define LOG_TAG "o20n-hdmi"

#include <aidl/android/hardware/tv/hdmi/cec/BnHdmiCec.h>
#include <aidl/android/hardware/tv/hdmi/connection/BnHdmiConnection.h>
#include <aidl/android/hardware/tv/hdmi/connection/Result.h>
#include <aidl/android/hardware/tv/hdmi/earc/BnEArc.h>
#include <aidl/android/hardware/tv/hdmi/earc/Result.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <log/log.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "tv.h"

using ndk::ScopedAStatus;
namespace cec = aidl::android::hardware::tv::hdmi::cec;
namespace connection = aidl::android::hardware::tv::hdmi::connection;
namespace earc = aidl::android::hardware::tv::hdmi::earc;

namespace o20n {

class Cec : public cec::BnHdmiCec {
  public:
    explicit Cec(Tv& tv) : mTv(tv) {}

    ScopedAStatus addLogicalAddress(cec::CecLogicalAddress address, cec::Result* result) override {
        if (address < cec::CecLogicalAddress::TV || address >= cec::CecLogicalAddress::BROADCAST)
            *result = cec::Result::FAILURE_INVALID_ARGS;
        else
            *result = mTv.addLogicalAddress(int(address)) ? cec::Result::SUCCESS : cec::Result::FAILURE_BUSY;
        return ScopedAStatus::ok();
    }
    ScopedAStatus clearLogicalAddress() override {
        mTv.clearLogicalAddresses();
        return ScopedAStatus::ok();
    }
    /* The switch belongs to the sound driver and only Android's sound service may use that: audio/audio_hw.c does it when the
     * sound moves to ARC, right after this call. */
    ScopedAStatus enableAudioReturnChannel(int32_t port, bool on) override {
        ALOGI("ARC on port %d %s", port, on ? "on" : "off");
        return ScopedAStatus::ok();
    }
    ScopedAStatus getCecVersion(int32_t* version) override {
        *version = mTv.cecVersion();
        return ScopedAStatus::ok();
    }
    ScopedAStatus getPhysicalAddress(int32_t* address) override {
        *address = 0;
        return ScopedAStatus::ok();
    }
    ScopedAStatus getVendorId(int32_t* id) override {
        *id = mTv.vendorId();
        return ScopedAStatus::ok();
    }
    ScopedAStatus sendMessage(const cec::CecMessage& message, cec::SendMessageResult* result) override {
        std::vector<uint8_t> m{uint8_t((int(message.initiator) & 15) << 4 | (int(message.destination) & 15))};
        m.insert(m.end(), message.body.begin(), message.body.end());
        switch (mTv.send(m.data(), m.size())) {
            case Sent::OK: *result = cec::SendMessageResult::SUCCESS; break;
            case Sent::NACK: *result = cec::SendMessageResult::NACK; break;
            case Sent::BUSY: *result = cec::SendMessageResult::BUSY; break;
            case Sent::FAIL: *result = cec::SendMessageResult::FAIL; break;
        }
        return ScopedAStatus::ok();
    }
    ScopedAStatus setCallback(const std::shared_ptr<cec::IHdmiCecCallback>& callback) override {
        if (!callback) {
            mTv.onMessage(nullptr);
            return ScopedAStatus::ok();
        }
        mTv.onMessage([callback](const uint8_t* m, size_t length) {
            cec::CecMessage message;
            message.initiator = cec::CecLogicalAddress(m[0] >> 4);
            message.destination = cec::CecLogicalAddress(m[0] & 15);
            message.body.assign(m + 1, m + length);
            callback->onCecMessage(message);
        });
        return ScopedAStatus::ok();
    }
    /* the TV never answers while Android is off */
    ScopedAStatus setLanguage(const std::string&) override { return ScopedAStatus::ok(); }
    ScopedAStatus enableWakeupByOtp(bool on) override {
        mTv.enableWakeup(on);
        return ScopedAStatus::ok();
    }
    ScopedAStatus enableCec(bool on) override {
        mTv.enableCec(on);
        return ScopedAStatus::ok();
    }
    ScopedAStatus enableSystemCecControl(bool on) override {
        mTv.enableSystemControl(on);
        return ScopedAStatus::ok();
    }

  private:
    Tv& mTv;
};

class Connection : public connection::BnHdmiConnection {
  public:
    explicit Connection(Tv& tv) : mTv(tv) {}

    ScopedAStatus getPortInfo(std::vector<connection::HdmiPortInfo>* ports) override {
        for (int port = 1; port <= kPorts; port++) {
            connection::HdmiPortInfo info;
            info.type = connection::HdmiPortType::INPUT;
            info.portId = port;
            info.cecSupported = mTv.hasCec();
            info.arcSupported = mTv.hasCec() && port == kArcPort;
            info.eArcSupported = mTv.hasEarc() && port == kArcPort;
            info.physicalAddress = Tv::address(port);
            ports->push_back(info);
        }
        return ScopedAStatus::ok();
    }
    ScopedAStatus isConnected(int32_t port, bool* connected) override {
        *connected = mTv.connected(port);
        return ScopedAStatus::ok();
    }
    ScopedAStatus setCallback(const std::shared_ptr<connection::IHdmiConnectionCallback>& callback) override {
        if (callback)
            mTv.onHotplug([callback](int port, bool connected) { callback->onHotplugEvent(connected, port); });
        else
            mTv.onHotplug(nullptr);
        return ScopedAStatus::ok();
    }
    /* Only says how a changed EDID would be announced. Ours never change. */
    ScopedAStatus setHpdSignal(connection::HpdSignal signal, int32_t port) override {
        if (port < 1 || port > kPorts)
            return ScopedAStatus::fromServiceSpecificError(int(connection::Result::FAILURE_INVALID_ARGS));
        mSignal[port] = signal;
        return ScopedAStatus::ok();
    }
    ScopedAStatus getHpdSignal(int32_t port, connection::HpdSignal* signal) override {
        *signal = port < 1 || port > kPorts ? connection::HpdSignal::HDMI_HPD_PHYSICAL : mSignal[port].load();
        return ScopedAStatus::ok();
    }

  private:
    Tv& mTv;
    std::atomic<connection::HpdSignal> mSignal[kPorts + 1] = {};
};

static earc::IEArcStatus status(Earc state) {
    switch (state) {
        case Earc::IDLE: return earc::IEArcStatus::IDLE;
        case Earc::EARC_PENDING: return earc::IEArcStatus::EARC_PENDING;
        case Earc::ARC_PENDING: return earc::IEArcStatus::ARC_PENDING;
        case Earc::CONNECTED: return earc::IEArcStatus::EARC_CONNECTED;
    }
}

class EArc : public earc::BnEArc {
  public:
    explicit EArc(Tv& tv) : mTv(tv) {}

    ScopedAStatus setEArcEnabled(bool on) override {
        if (!mTv.hasEarc()) return ScopedAStatus::fromServiceSpecificError(int(earc::Result::FAILURE_NOT_SUPPORTED));
        if (!mTv.setEarc(on)) return ScopedAStatus::fromServiceSpecificError(int(earc::Result::FAILURE_UNKNOWN));
        return ScopedAStatus::ok();
    }
    ScopedAStatus isEArcEnabled(bool* on) override {
        *on = mTv.earcEnabled();
        return ScopedAStatus::ok();
    }
    ScopedAStatus setCallback(const std::shared_ptr<earc::IEArcCallback>& callback) override {
        if (!callback) {
            mTv.onEarc(nullptr, nullptr);
            return ScopedAStatus::ok();
        }
        mTv.onEarc([callback](Earc state) { callback->onStateChange(status(state), kArcPort); },
                   [callback](const std::vector<uint8_t>& c) { callback->onCapabilitiesReported(c, kArcPort); });
        return ScopedAStatus::ok();
    }
    ScopedAStatus getState(int32_t port, earc::IEArcStatus* state) override {
        *state = port == kArcPort ? status(mTv.earc()) : earc::IEArcStatus::IDLE;
        return ScopedAStatus::ok();
    }
    ScopedAStatus getLastReportedAudioCapabilities(int32_t port, std::vector<uint8_t>* capabilities) override {
        if (port == kArcPort) *capabilities = mTv.earcCapabilities();
        return ScopedAStatus::ok();
    }

  private:
    Tv& mTv;
};

}  // namespace o20n

template <class T>
static std::shared_ptr<T> add(o20n::Tv& tv) {
    auto service = ndk::SharedRefBase::make<T>(tv);
    std::string name = std::string(T::descriptor) + "/default";
    LOG_ALWAYS_FATAL_IF(AServiceManager_addService(service->asBinder().get(), name.c_str()) != STATUS_OK,
                        "can't add %s", name.c_str());
    return service;
}

int main() {
    static o20n::Io io;
    static o20n::Tv tv(io);

    /* Without the hardware the services still have to appear, Android waits for them. */
    if (!tv.start()) ALOGE("HDMI works only in part");
    ABinderProcess_setThreadPoolMaxThreadCount(2);
    ABinderProcess_startThreadPool();
    auto cec = add<o20n::Cec>(tv);
    auto connection = add<o20n::Connection>(tv);
    auto earc = add<o20n::EArc>(tv);
    ABinderProcess_joinThreadPool();
    return 1;
}
