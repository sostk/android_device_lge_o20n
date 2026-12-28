/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Graphics memory for the LG C1: plain rows of pixels in ION memory, shared as dma-buf.
 */
#include <cutils/properties.h>
#include <errno.h>
#include <fcntl.h>
#include <ion/ion.h>
#include <linux/fb.h>
#include <log/log.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <mutex>

#include "gralloc_priv.h"
#include "screenbuf.h"

// not in libion's headers: heap number and flag of the 4.4 kernel
static constexpr unsigned kIonSystemHeap = 1u << 0;
// Cached, and we say ourselves when to write the cache back (gralloc_unlock). Then ION maps the whole picture at once.
// With only the first bit it maps every 4 KB on its first use, and takes all of them away again after each write back.
static constexpr unsigned kIonFlagCached = 1u << 0 | 1u << 1;

static constexpr int kStrideAlign = 64;  // pixels, enough for the Mali and for video

static std::mutex gLock;

static int ionFd() {
    static const int fd = ion_open();
    return fd;
}

template <typename T>
static T alignUp(T v, T a) {
    return (v + a - 1) / a * a;
}

static bool isYuv(int format) {
    return format == HAL_PIXEL_FORMAT_YV12 || format == HAL_PIXEL_FORMAT_YCBCR_420_888;
}

static int bytesPerPixel(int format) {
    switch (format) {
        case HAL_PIXEL_FORMAT_RGBA_FP16:
            return 8;
        case HAL_PIXEL_FORMAT_RGBA_8888:
        case HAL_PIXEL_FORMAT_RGBX_8888:
        case HAL_PIXEL_FORMAT_BGRA_8888:
        case HAL_PIXEL_FORMAT_RGBA_1010102:
            return 4;
        case HAL_PIXEL_FORMAT_RGB_888:
            return 3;
        case HAL_PIXEL_FORMAT_RGB_565:
        case HAL_PIXEL_FORMAT_RAW16:
            return 2;
        case HAL_PIXEL_FORMAT_BLOB:
            return 1;
        default:
            return 0;
    }
}

// Memory that the display can show, for the pictures SurfaceFlinger draws for the whole screen. -1: take normal memory.
// framebuffer.cpp finds out by itself which kind it gets, the kernel knows its own buffers.
static int allocForScreen(int width, int height, int stride) {
    struct Screen {
        int fd = -1;
        int width = 0, height = 0;
    };
    static const Screen screen = [] {
        Screen s;
        if (!screenbuf_wanted()) return s;
        int fd = open("/dev/graphics/fb0", O_RDWR | O_CLOEXEC);  // Android's place for it
        if (fd < 0) fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
        fb_var_screeninfo var;
        fb_fix_screeninfo fix;
        if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0) {
            ALOGE("can't ask the screen for memory: %s", strerror(errno));
            if (fd >= 0) close(fd);
            return s;
        }
        if (strcmp(fix.id, "osd0_fb")) {  // not the TV's driver
            close(fd);
            return s;
        }
        s.fd = fd;
        s.width = var.xres;
        s.height = var.yres;
        ALOGI("the GPU gets memory of the screen, %dx%d", s.width, s.height);
        return s;
    }();
    if (screen.fd < 0 || width != screen.width || height != screen.height) return -1;
    const int fd = ioctl(screen.fd, FBDEV_IO_SCREENBUF_ALLOC,
                         static_cast<unsigned long>(stride) * 4 * (height + kScreenExtraRows));
    if (fd < 0) ALOGE("no screen memory: %s", strerror(errno));
    return fd;
}

static int gralloc_alloc(alloc_device_t*, int width, int height, int format, int usage,
                         buffer_handle_t* outHandle, int* outStride) {
    if (!outHandle || !outStride || width <= 0 || height <= 0) return -EINVAL;
    if (format == HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED) format = HAL_PIXEL_FORMAT_RGBA_8888;

    int64_t stride, size;
    if (isYuv(format)) {
        // Y, then Cr, then Cb. The colour rows are half as long, aligned to 16 as YV12 asks for
        // The Mali reads every plane as a picture of its own, its rows have to start at 64 bytes: so 128 for Y
        stride = alignUp<int64_t>(width, 2 * kStrideAlign);
        const int64_t rows = alignUp<int64_t>(height, 2);
        size = stride * rows + alignUp<int64_t>(stride / 2, 16) * rows;
    } else {
        const int bpp = bytesPerPixel(format);
        if (!bpp) {
            ALOGE("format 0x%x is not supported", format);
            return -EINVAL;
        }
        stride = format == HAL_PIXEL_FORMAT_BLOB ? width
                                                 : alignUp<int64_t>(width, kStrideAlign);
        size = stride * height * bpp;
    }
    size = alignUp<int64_t>(size, sysconf(_SC_PAGESIZE));
    if (size > INT32_MAX) return -EINVAL;

    // This kernel can't clean the processor's cache out of a dma-buf before a read, so memory that the Mali writes
    // must not be cached. With SwiftShader there is only the processor and caching is always right.
    static const bool haveMali = [] {
        char v[PROPERTY_VALUE_MAX];
        property_get("ro.hardware.vulkan", v, "");
        return strcmp(v, "o20n") == 0;
    }();
    const int gpu = GRALLOC_USAGE_HW_TEXTURE | GRALLOC_USAGE_HW_RENDER | GRALLOC_USAGE_HW_FB |
                    GRALLOC_USAGE_HW_COMPOSER | static_cast<int>(1u << 24) /* GPU_DATA_BUFFER */;
    const bool cached = !haveMali || !(usage & gpu);

    int fd = -1;
    if (haveMali && (usage & GRALLOC_USAGE_HW_FB) &&
        (format == HAL_PIXEL_FORMAT_RGBA_8888 || format == HAL_PIXEL_FORMAT_RGBX_8888)) {
        fd = allocForScreen(width, height, stride);
    }
    int err = 0;
    if (fd < 0) err = ion_alloc_fd(ionFd(), size, 0, kIonSystemHeap, cached ? kIonFlagCached : 0, &fd);
    if (err < 0 || fd < 0) {
        ALOGE("no memory for %dx%d format 0x%x (%lld bytes): %s", width, height, format,
              static_cast<long long>(size), strerror(-err));
        return -ENOMEM;
    }

    auto* h = static_cast<private_handle_t*>(
            native_handle_create(private_handle_t::kNumFds, private_handle_t::numIntsExpected()));
    if (!h) {
        close(fd);
        return -ENOMEM;
    }
    h->fd = fd;
    h->magic = private_handle_t::kMagic;
    h->format = format;
    h->width = width;
    h->height = height;
    h->stride = stride;
    h->size = size;
    h->cached = cached;
    h->usage = usage;
    static std::atomic<int> nextId{0};
    h->id = ++nextId;
    h->base = 0;
    *outHandle = h;
    *outStride = stride;
    return 0;
}

static void unmapBuffer(private_handle_t* h) {
    std::lock_guard<std::mutex> l(gLock);
    if (h->base) munmap(reinterpret_cast<void*>(h->base), h->size);
    h->base = 0;
}

static int gralloc_free(alloc_device_t*, buffer_handle_t handle) {
    auto* h = private_handle_t::from(handle);
    if (!h) return -EINVAL;
    unmapBuffer(h);
    native_handle_close(h);
    native_handle_delete(h);
    return 0;
}

static int gralloc_register(gralloc_module_t const*, buffer_handle_t handle) {
    auto* h = private_handle_t::from(handle);
    if (!h) return -EINVAL;
    h->base = 0;  // an address from another process means nothing here
    return 0;
}

static int gralloc_unregister(gralloc_module_t const*, buffer_handle_t handle) {
    auto* h = private_handle_t::from(handle);
    if (!h) return -EINVAL;
    unmapBuffer(h);
    return 0;
}

static int mapBuffer(private_handle_t* h) {
    std::lock_guard<std::mutex> l(gLock);
    if (h->base) return 0;
    void* p = mmap(nullptr, h->size, PROT_READ | PROT_WRITE, MAP_SHARED, h->fd, 0);
    if (p == MAP_FAILED) {
        const int err = -errno;
        ALOGE("mmap of %d bytes failed: %s", h->size, strerror(-err));
        return err;
    }
    h->base = reinterpret_cast<uintptr_t>(p);
    return 0;
}

static int gralloc_lock(gralloc_module_t const*, buffer_handle_t handle, int, int, int, int, int,
                        void** vaddr) {
    auto* h = private_handle_t::from(handle);
    if (!h || isYuv(h->format)) {
        // YV12 has a fixed layout and may be locked as plain memory, the flexible format may not
        if (!h || h->format != HAL_PIXEL_FORMAT_YV12) return -EINVAL;
    }
    if (const int err = mapBuffer(h)) return err;
    *vaddr = reinterpret_cast<void*>(h->base);
    return 0;
}

static int gralloc_lock_ycbcr(gralloc_module_t const*, buffer_handle_t handle, int, int, int, int,
                              int, android_ycbcr* out) {
    auto* h = private_handle_t::from(handle);
    if (!h || !isYuv(h->format)) return -EINVAL;
    if (const int err = mapBuffer(h)) return err;
    auto* y = reinterpret_cast<uint8_t*>(h->base);
    const size_t rows = alignUp(h->height, 2);
    const size_t cstride = alignUp(h->stride / 2, 16);
    memset(out, 0, sizeof(*out));
    out->y = y;
    out->cr = y + h->stride * rows;
    out->cb = y + h->stride * rows + cstride * (rows / 2);
    out->ystride = h->stride;
    out->cstride = cstride;
    out->chroma_step = 1;
    return 0;
}

static int gralloc_unlock(gralloc_module_t const*, buffer_handle_t handle) {
    auto* h = private_handle_t::from(handle);
    if (!h) return -EINVAL;
    if (h->cached) ion_sync_fd(ionFd(), h->fd);
    return 0;
}

static int gralloc_close(hw_device_t* dev) {
    delete reinterpret_cast<alloc_device_t*>(dev);
    return 0;
}

static int gralloc_device_open(const hw_module_t* module, const char* name, hw_device_t** device) {
    if (!strcmp(name, GRALLOC_HARDWARE_FB0)) return fb_device_open(module, device);
    if (strcmp(name, GRALLOC_HARDWARE_GPU0)) return -EINVAL;
    if (ionFd() < 0) {
        ALOGE("can't open /dev/ion");
        return -ENODEV;
    }
    auto* dev = new alloc_device_t{};
    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.module = const_cast<hw_module_t*>(module);
    dev->common.close = gralloc_close;
    dev->alloc = gralloc_alloc;
    dev->free = gralloc_free;
    *device = &dev->common;
    return 0;
}

static hw_module_methods_t gralloc_methods = {
        .open = gralloc_device_open,
};

gralloc_module_t HAL_MODULE_INFO_SYM = {
        .common =
                {
                        .tag = HARDWARE_MODULE_TAG,
                        .module_api_version = GRALLOC_MODULE_API_VERSION_0_2,
                        .hal_api_version = HARDWARE_HAL_API_VERSION,
                        .id = GRALLOC_HARDWARE_MODULE_ID,
                        .name = "LG C1 graphics memory",
                        .author = "o20n",
                        .methods = &gralloc_methods,
                },
        .registerBuffer = gralloc_register,
        .unregisterBuffer = gralloc_unregister,
        .lock = gralloc_lock,
        .unlock = gralloc_unlock,
        .lock_ycbcr = gralloc_lock_ycbcr,
};
