//
// SPDX-License-Identifier: Apache-2.0
//
// Android's composer for simple screens (HWC2OnFbAdapter: the GPU draws everything into one picture), and with
// androidboot.o20n.direct_video=1 one video that the display hardware puts behind it. An HDMI input always goes that way.
//
#define LOG_TAG "hwcomposer.o20n"
#include "Composer.h"

#include <algorithm>
#include <cutils/properties.h>
#include <errno.h>
#include <hardware/fb.h>
#include <hardware/gralloc.h>
#include <hwc2onfbadapter/HWC2OnFbAdapter.h>
#include <log/log.h>
#include <string.h>
#include <sync/sync.h>
#include <sys/mman.h>
#include <unistd.h>

#include <map>
#include <memory>

#include "../gralloc/gralloc_priv.h"
#include "../hdmi/input_handle.h"
#include "BurnInProtection.h"
#include "HdmiInput.h"
#include "PanelClock.h"
#include "PictureTables.h"
#include "Standby.h"
#include "VideoPlane.h"

using android::HWC2OnFbAdapter;

namespace {

struct Layer {
    int32_t asked = HWC2_COMPOSITION_INVALID;    // how SurfaceFlinger wants it drawn
    int32_t transform = 0;
    float alpha = 1;
    hwc_frect_t crop = {};
    hwc_rect_t frame = {};
    int bufferWidth = 0, bufferHeight = 0;
    int input = 0;                    // HDMI port, when that is an HDMI input
    VideoTicket* ticket = nullptr;    // the start of the buffer, when that is a video picture

    void forget() {
        if (ticket) munmap(ticket, 4096);
        ticket = nullptr;
    }
};

class Composer : public HWC2OnFbAdapter {
public:
    explicit Composer(framebuffer_device_t* fb)
        : HWC2OnFbAdapter(fb), mFb(fb), mPlane(fb->width, fb->height, mProtection, mColours), mInput(fb->width, fb->height, mProtection, mColours),
          mDirect(property_get_bool("ro.boot.o20n.direct_video", false)), mHdr(mDirect && property_get_bool("ro.boot.o20n.hdr", true)),
          mDolby(mHdr && property_get_bool("ro.boot.o20n.dolby_vision", true)) {
        mBase = hwc2_device::getFunction;
        hwc2_device::getFunction = function;
        mBaseCapabilities = hwc2_device::getCapabilities;
        hwc2_device::getCapabilities = capabilities;
        if (mDirect) ALOGI("videos go to the screen without a copy");
    }

private:
    static Composer& of(hwc2_device_t* d) { return static_cast<Composer&>(HWC2OnFbAdapter::cast(d)); }
    template <typename PFN>
    PFN base(int32_t what) { return reinterpret_cast<PFN>(mBase(this, what)); }
    Layer* find(hwc2_layer_t l) {
        auto i = mLayers.find(l);
        return i == mLayers.end() ? nullptr : &i->second;
    }

    static int32_t destroyLayer(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l) {
        Composer& c = of(d);
        if (Layer* a = c.find(l)) a->forget();
        c.mLayers.erase(l);
        if (c.mVideo == l) c.mVideo = 0;
        return c.base<HWC2_PFN_DESTROY_LAYER>(HWC2_FUNCTION_DESTROY_LAYER)(d, display, l);
    }

    static int32_t setBuffer(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, buffer_handle_t buffer, int32_t fence) {
        Composer& c = of(d);
        // waits for the fence
        const int32_t r = c.base<HWC2_PFN_SET_LAYER_BUFFER>(HWC2_FUNCTION_SET_LAYER_BUFFER)(d, display, l, buffer, fence);
        if (r != HWC2_ERROR_NONE) return r;
        Layer& a = c.mLayers[l];
        a.forget();
        a.input = 0;
        const auto* h = private_handle_t::from(buffer);
        if (!h || h->format != HAL_PIXEL_FORMAT_YV12 || h->size < 4096) return r;
        void* p = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, h->fd, 0);
        if (p == MAP_FAILED) return r;
        a.ticket = static_cast<VideoTicket*>(p);
        a.bufferWidth = h->width;
        a.bufferHeight = h->height;
        if (!a.ticket->valid()) a.forget();    // a normal picture
        return r;
    }

    static int32_t setStream(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, buffer_handle_t stream) {
        Composer& c = of(d);
        Layer& a = c.mLayers[l];
        a.forget();
        a.input = inputPort(stream);
        return c.base<HWC2_PFN_SET_LAYER_SIDEBAND_STREAM>(HWC2_FUNCTION_SET_LAYER_SIDEBAND_STREAM)(d, display, l, stream);
    }

    static int32_t setType(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, int32_t type) {
        Composer& c = of(d);
        c.mLayers[l].asked = type;
        return c.base<HWC2_PFN_SET_LAYER_COMPOSITION_TYPE>(HWC2_FUNCTION_SET_LAYER_COMPOSITION_TYPE)(d, display, l, type);
    }
    static int32_t setAlpha(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, float v) {
        Composer& c = of(d);
        c.mLayers[l].alpha = v;
        return c.base<HWC2_PFN_SET_LAYER_PLANE_ALPHA>(HWC2_FUNCTION_SET_LAYER_PLANE_ALPHA)(d, display, l, v);
    }
    static int32_t setFrame(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, hwc_rect_t v) {
        Composer& c = of(d);
        c.mLayers[l].frame = v;
        return c.base<HWC2_PFN_SET_LAYER_DISPLAY_FRAME>(HWC2_FUNCTION_SET_LAYER_DISPLAY_FRAME)(d, display, l, v);
    }
    static int32_t setCrop(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, hwc_frect_t v) {
        Composer& c = of(d);
        c.mLayers[l].crop = v;
        return c.base<HWC2_PFN_SET_LAYER_SOURCE_CROP>(HWC2_FUNCTION_SET_LAYER_SOURCE_CROP)(d, display, l, v);
    }
    static int32_t setTransform(hwc2_device_t* d, hwc2_display_t display, hwc2_layer_t l, int32_t v) {
        Composer& c = of(d);
        c.mLayers[l].transform = v;
        return c.base<HWC2_PFN_SET_LAYER_TRANSFORM>(HWC2_FUNCTION_SET_LAYER_TRANSFORM)(d, display, l, v);
    }

    static int32_t validate(hwc2_device_t* d, hwc2_display_t display, uint32_t* types, uint32_t* requests) {
        Composer& c = of(d);
        // the plane can show one video, not turned and not see-through. Everything else is drawn by the GPU
        c.mVideo = 0;
        int videos = 0;
        c.mDrawn = 0;
        for (auto& [id, a] : c.mLayers) {
            if (!a.input && (!c.mDirect || !a.ticket)) continue;
            videos++;
            if (a.asked == (a.input ? HWC2_COMPOSITION_SIDEBAND : HWC2_COMPOSITION_DEVICE) && !a.transform && a.alpha >= 1) c.mVideo = id;
        }
        if (videos > 1) c.mVideo = 0;
        for (auto& [id, a] : c.mLayers) {
            if (id != c.mVideo) c.mDrawn++;
            c.markLayerDirty(id, id != c.mVideo && a.asked != HWC2_COMPOSITION_CLIENT);
        }
        const int32_t r = c.base<HWC2_PFN_VALIDATE_DISPLAY>(HWC2_FUNCTION_VALIDATE_DISPLAY)(d, display, types, requests);
        if (c.mVideo) *requests = 1;
        return r;
    }

    // from now on these are drawn by the GPU, until SurfaceFlinger asks again
    static int32_t accept(hwc2_device_t* d, hwc2_display_t display) {
        Composer& c = of(d);
        const auto changed = c.getDirtyLayers();
        const int32_t r = c.base<HWC2_PFN_ACCEPT_DISPLAY_CHANGES>(HWC2_FUNCTION_ACCEPT_DISPLAY_CHANGES)(d, display);
        if (r != HWC2_ERROR_NONE) return r;
        for (auto id : changed) if (Layer* a = c.find(id)) a->asked = HWC2_COMPOSITION_CLIENT;
        return r;
    }

    // what is drawn below the video must not cover it
    static int32_t getRequests(hwc2_device_t* d, hwc2_display_t display, int32_t* requests, uint32_t* count, hwc2_layer_t* layers, int32_t* what) {
        Composer& c = of(d);
        const uint32_t room = *count;
        const int32_t r = c.base<HWC2_PFN_GET_DISPLAY_REQUESTS>(HWC2_FUNCTION_GET_DISPLAY_REQUESTS)(d, display, requests, count, layers, what);
        if (r != HWC2_ERROR_NONE || !c.mVideo) return r;
        if (layers && what) {
            if (!room) return r;
            layers[0] = c.mVideo;
            what[0] = HWC2_LAYER_REQUEST_CLEAR_CLIENT_TARGET;
        }
        *count = 1;
        return r;
    }

    static int32_t setTarget(hwc2_device_t* d, hwc2_display_t display, buffer_handle_t b, int32_t fence, int32_t space, hwc_region_t damage) {
        Composer& c = of(d);
        c.mDrawnNew = true;
        return c.base<HWC2_PFN_SET_CLIENT_TARGET>(HWC2_FUNCTION_SET_CLIENT_TARGET)(d, display, b, fence, space, damage);
    }

    static int32_t present(hwc2_device_t* d, hwc2_display_t display, int32_t* fence) {
        Composer& c = of(d);
        Layer* a = c.mVideo ? c.find(c.mVideo) : nullptr;
        if (!c.mDirect && !a && !c.mWasVideo && !c.mCleared) {
            const int32_t r = c.base<HWC2_PFN_PRESENT_DISPLAY>(HWC2_FUNCTION_PRESENT_DISPLAY)(d, display, fence);
            if (r == HWC2_ERROR_NONE) c.shown();
            return r;
        }
        if (c.getState() != State::VALIDATED) return HWC2_ERROR_NOT_VALIDATED;
        *fence = -1;

        bool video = false;
        const bool input = a && a->input;
        if (!input) c.mInput.hide();
        if (a && a->ticket) {
            const VideoTicket t = *a->ticket;    // the owner of the buffer could change it meanwhile
            const float w = a->bufferWidth, h = a->bufferHeight;
            if (t.valid() && w > 0 && h > 0) {
                // the crop is in pixels of the small buffer, and that is a bit wider than its picture
                const float pw = c.pictureWidth(t, w), ph = h;
                const hwc_frect_t from = {a->crop.left / pw, a->crop.top / ph, a->crop.right / pw, a->crop.bottom / ph};
                video = c.mPlane.show(t, from, a->frame);
                if (video) __atomic_store_n(&a->ticket->state, VideoTicket::kShown, __ATOMIC_RELEASE);
            }
        }
        if (!video) c.mPlane.hide();
        if (input) video = c.mInput.show(a->input, a->frame);
        // the kernel sets the panel's rate for an input by itself
        if (c.mWasInput && !input) c.mClock.again();
        c.mWasInput = input;
        auto seeThrough = reinterpret_cast<fb_set_see_through_t>(c.mFb->reserved_proc[0]);
        auto clear = reinterpret_cast<fb_clear_t>(c.mFb->reserved_proc[1]);
        seeThrough(c.mFb, video);
        if (video && !c.mDrawn) {
            if (!c.mCleared) clear(c.mFb);
            c.mCleared = true;
        } else if (c.mDrawnNew || c.mCleared || video != c.mWasVideo) {    // the same menus again: nothing to do
            c.postBuffer();
            c.mCleared = false;
        }
        c.mDrawnNew = false;
        c.mWasVideo = video;
        c.shown();
        return HWC2_ERROR_NONE;
    }

    void shown() {
        mProtection.shown();
        mColours.start();
    }

    // the decoder makes the buffer's width a multiple of 16, see C2LgVideoDec
    static float pictureWidth(const VideoTicket& t, float bufferWidth) {
        const int w = ticketPicture(t.shownWidth(), t.shownWidth());
        return w > 0 && w <= bufferWidth ? w : bufferWidth;
    }

    static void capabilities(hwc2_device_t* d, uint32_t* count, int32_t* what) {
        Composer& c = of(d);
        uint32_t base = 0;    // it doesn't say how many it writes
        c.mBaseCapabilities(d, &base, nullptr);
        if (!what) {
            *count = base + 1;
            return;
        }
        const uint32_t room = *count;
        c.mBaseCapabilities(d, count, what);
        if (room > base) what[base] = HWC2_CAPABILITY_SIDEBAND_STREAM;
        *count = std::min(room, base + 1);
    }

    // Only videos on the plane, see VideoPlane. The brightness is left open, Android has values for that
    static int32_t hdrCapabilities(hwc2_device_t* d, hwc2_display_t display, uint32_t* count, int32_t* types, float* most, float* average, float* least) {
        Composer& c = of(d);
        if (!c.mHdr) return c.base<HWC2_PFN_GET_HDR_CAPABILITIES>(HWC2_FUNCTION_GET_HDR_CAPABILITIES)(d, display, count, types, most, average, least);
        if (display != c.getDisplayId()) return HWC2_ERROR_BAD_DISPLAY;
        static constexpr int32_t kTypes[] = {HAL_HDR_HDR10, HAL_HDR_HLG, HAL_HDR_DOLBY_VISION};
        const uint32_t all = c.mDolby ? 3 : 2, room = types ? std::min(*count, all) : all;
        if (types) std::copy_n(kTypes, room, types);
        *count = room;
        if (most) *most = 0;
        if (average) *average = 0;
        if (least) *least = 0;
        return HWC2_ERROR_NONE;
    }

    static int32_t setPowerMode(hwc2_device_t* d, hwc2_display_t display, int32_t mode) {
        Composer& c = of(d);
        const int32_t e = c.base<HWC2_PFN_SET_POWER_MODE>(HWC2_FUNCTION_SET_POWER_MODE)(d, display, mode);
        if (!e && mode != HWC2_POWER_MODE_OFF && c.mStandby.slept()) {
            c.mColours.again();
            c.mProtection.again();
            c.mClock.again();
            // for the sound and the HDMI keys
            property_set("vendor.o20n.wakes", std::to_string(++c.mSlept).c_str());
        }
        if (!e) c.mStandby.screen(mode != HWC2_POWER_MODE_OFF);
        return e;
    }

    // the same picture at 60 (0) and 50 Hz (1), for Android's choice
    static int32_t getConfigs(hwc2_device_t* d, hwc2_display_t display, uint32_t* count, hwc2_config_t* configs) {
        Composer& c = of(d);
        if (display != c.getDisplayId()) return HWC2_ERROR_BAD_DISPLAY;
        const uint32_t all = c.mClock.modes(), room = configs ? std::min(*count, all) : all;
        if (configs) for (uint32_t i = 0; i < room; i++) configs[i] = i;
        *count = room;
        return HWC2_ERROR_NONE;
    }
    static int32_t getAttribute(hwc2_device_t* d, hwc2_display_t display, hwc2_config_t config, int32_t what, int32_t* value) {
        Composer& c = of(d);
        if (config >= (uint32_t)c.mClock.modes()) return HWC2_ERROR_BAD_CONFIG;
        const int32_t r = c.base<HWC2_PFN_GET_DISPLAY_ATTRIBUTE>(HWC2_FUNCTION_GET_DISPLAY_ATTRIBUTE)(d, display, c.getConfigId(), what, value);
        if (r == HWC2_ERROR_NONE && what == HWC2_ATTRIBUTE_VSYNC_PERIOD) *value = PanelClock::period(config);
        return r;
    }
    static int32_t getConfig(hwc2_device_t* d, hwc2_display_t display, hwc2_config_t* config) {
        Composer& c = of(d);
        if (display != c.getDisplayId()) return HWC2_ERROR_BAD_DISPLAY;
        *config = c.mClock.mode();
        return HWC2_ERROR_NONE;
    }
    static int32_t setConfig(hwc2_device_t* d, hwc2_display_t display, hwc2_config_t config) {
        Composer& c = of(d);
        if (display != c.getDisplayId()) return HWC2_ERROR_BAD_DISPLAY;
        return config < (uint32_t)c.mClock.modes() && c.mClock.setMode(config) ? HWC2_ERROR_NONE : HWC2_ERROR_BAD_CONFIG;
    }
    static int32_t registerCallback(hwc2_device_t* d, int32_t what, hwc2_callback_data_t data, hwc2_function_pointer_t f) {
        Composer& c = of(d);
        if (what == HWC2_CALLBACK_VSYNC) {
            c.mClock.setCallback(reinterpret_cast<HWC2_PFN_VSYNC>(f), data);
            return HWC2_ERROR_NONE;
        }
        return c.base<HWC2_PFN_REGISTER_CALLBACK>(HWC2_FUNCTION_REGISTER_CALLBACK)(d, what, data, f);
    }
    static int32_t setVsync(hwc2_device_t* d, hwc2_display_t display, int32_t on) {
        Composer& c = of(d);
        if (display != c.getDisplayId()) return HWC2_ERROR_BAD_DISPLAY;
        if (on != HWC2_VSYNC_ENABLE && on != HWC2_VSYNC_DISABLE) return HWC2_ERROR_BAD_PARAMETER;
        c.mClock.enable(on == HWC2_VSYNC_ENABLE);
        return HWC2_ERROR_NONE;
    }

    static hwc2_function_pointer_t function(hwc2_device_t* d, int32_t what) {
        auto fp = [](auto f) { return reinterpret_cast<hwc2_function_pointer_t>(f); };
        if (of(d).mClock.works()) switch (what) {
            case HWC2_FUNCTION_GET_DISPLAY_CONFIGS: return fp(getConfigs);
            case HWC2_FUNCTION_GET_DISPLAY_ATTRIBUTE: return fp(getAttribute);
            case HWC2_FUNCTION_GET_ACTIVE_CONFIG: return fp(getConfig);
            case HWC2_FUNCTION_SET_ACTIVE_CONFIG: return fp(setConfig);
            case HWC2_FUNCTION_REGISTER_CALLBACK: return fp(registerCallback);
            case HWC2_FUNCTION_SET_VSYNC_ENABLED: return fp(setVsync);
        }
        switch (what) {
            case HWC2_FUNCTION_DESTROY_LAYER: return fp(destroyLayer);
            case HWC2_FUNCTION_SET_LAYER_BUFFER: return fp(setBuffer);
            case HWC2_FUNCTION_SET_LAYER_SIDEBAND_STREAM: return fp(setStream);
            case HWC2_FUNCTION_SET_LAYER_COMPOSITION_TYPE: return fp(setType);
            case HWC2_FUNCTION_SET_LAYER_PLANE_ALPHA: return fp(setAlpha);
            case HWC2_FUNCTION_SET_LAYER_DISPLAY_FRAME: return fp(setFrame);
            case HWC2_FUNCTION_SET_LAYER_SOURCE_CROP: return fp(setCrop);
            case HWC2_FUNCTION_SET_LAYER_TRANSFORM: return fp(setTransform);
            case HWC2_FUNCTION_SET_CLIENT_TARGET: return fp(setTarget);
            case HWC2_FUNCTION_ACCEPT_DISPLAY_CHANGES: return fp(accept);
            case HWC2_FUNCTION_GET_DISPLAY_REQUESTS: return fp(getRequests);
            case HWC2_FUNCTION_VALIDATE_DISPLAY: return fp(validate);
            case HWC2_FUNCTION_PRESENT_DISPLAY: return fp(present);
            case HWC2_FUNCTION_GET_HDR_CAPABILITIES: return fp(hdrCapabilities);
            case HWC2_FUNCTION_SET_POWER_MODE: return fp(setPowerMode);
            default: return of(d).mBase(d, what);
        }
    }

    framebuffer_device_t* const mFb;
    BurnInProtection mProtection;    // these before the two that use them
    ScreenColours mColours;
    VideoPlane mPlane;
    HdmiInput mInput;
    Standby mStandby;
    int mSlept = property_get_int32("vendor.o20n.wakes", 0);
    PanelClock mClock;
    const bool mDirect;
    const bool mHdr;            // films in HDR go to the panel as HDR
    const bool mDolby;
    hwc2_function_pointer_t (*mBase)(hwc2_device_t*, int32_t);
    void (*mBaseCapabilities)(hwc2_device_t*, uint32_t*, int32_t*);
    std::map<hwc2_layer_t, Layer> mLayers;
    hwc2_layer_t mVideo = 0;    // on the video plane, 0: none
    int mDrawn = 0;             // layers that the GPU draws
    bool mDrawnNew = false, mCleared = false, mWasVideo = false, mWasInput = false;
};

}  // namespace

hwc2_device* openScreen() {
    const hw_module_t* gralloc;
    framebuffer_device_t* fb;
    int e = hw_get_module(GRALLOC_HARDWARE_MODULE_ID, &gralloc);
    if (!e) e = framebuffer_open(gralloc, &fb);
    if (e) {
        ALOGE("no screen: %s", strerror(-e));
        return nullptr;
    }
    return new Composer(fb);
}
