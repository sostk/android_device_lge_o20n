//
// SPDX-License-Identifier: Apache-2.0
//
// Like android.hardware.graphics.composer@2.1-service, but with our own screen. A module for the normal service would have to know
// exactly when a picture was shown, and /dev/fb0 does not say that.
//
#define LOG_TAG "hwcomposer.o20n"
#include <errno.h>
#include <sched.h>
#include <string.h>

#include <binder/ProcessState.h>
#include <composer-passthrough/2.1/HwcLoader.h>
#include <hidl/LegacySupport.h>
#include <log/log.h>

#include "Composer.h"

using android::hardware::graphics::composer::V2_1::IComposer;
using android::hardware::graphics::composer::V2_1::passthrough::HwcHal;
using android::hardware::graphics::composer::V2_1::passthrough::HwcLoader;

int main() {
    android::ProcessState::initWithDriver("/dev/vndbinder");
    android::ProcessState::self()->setThreadPoolMaxThreadCount(4);
    android::ProcessState::self()->startThreadPool();

    // same as the main thread of SurfaceFlinger
    sched_param param = {.sched_priority = 2};
    if (sched_setscheduler(0, SCHED_FIFO | SCHED_RESET_ON_FORK, &param)) ALOGE("SCHED_FIFO: %s", strerror(errno));

    android::hardware::configureRpcThreadpool(4, true /* will join */);

    hwc2_device* screen = openScreen();
    auto hal = std::make_unique<HwcHal>();
    if (!screen || !hal->initWithDevice(screen, false /* exact time of every picture */)) return 1;
    android::sp<IComposer> composer = HwcLoader::createComposer(std::move(hal));
    if (composer == nullptr || composer->registerAsService() != android::NO_ERROR) {
        ALOGE("cannot register the service");
        return 1;
    }
    android::hardware::joinRpcThreadpool();
    ALOGE("service is terminating");
    return 1;
}
