/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shows finished pictures on /dev/fb0. The composer service uses this through its framebuffer adapter.
 * Every picture is copied: into the half of the framebuffer that is not on screen, then the halves are switched.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <log/log.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

#include "gralloc_priv.h"
#include "video_ticket.h"

struct fb_context_t {
    framebuffer_device_t device;  // first, the framework only knows this part
    int fd;
    fb_var_screeninfo var;
    fb_fix_screeninfo fix;
    uint8_t* mem;
    size_t len;
    unsigned pages;
    unsigned back;
    bool swapRedBlue;
    bool seeThrough;
    std::vector<uint32_t> row;
};

static int show_back(fb_context_t* ctx) {
    if (ctx->pages < 2) return 0;
    fb_var_screeninfo var = ctx->var;
    var.xoffset = 0;
    var.yoffset = ctx->back * ctx->var.yres;
    var.activate = FB_ACTIVATE_VBL;
    if (ioctl(ctx->fd, FBIOPAN_DISPLAY, &var) < 0) {
        const int err = -errno;
        ALOGE("switching the picture failed: %s", strerror(-err));
        return err;
    }
    ctx->back ^= 1;
    return 0;
}

static void fb_set_see_through(framebuffer_device_t* dev, bool on) {
    reinterpret_cast<fb_context_t*>(dev)->seeThrough = on;
}

static int fb_clear(framebuffer_device_t* dev) {
    auto* ctx = reinterpret_cast<fb_context_t*>(dev);
    const size_t page = size_t(ctx->var.yres) * ctx->fix.line_length;
    memset(ctx->mem + ctx->back * page, 0, page);
    return show_back(ctx);
}

static int fb_post(framebuffer_device_t* dev, buffer_handle_t buffer) {
    auto* ctx = reinterpret_cast<fb_context_t*>(dev);
    auto* h = private_handle_t::from(buffer);
    if (!h) return -EINVAL;
    if (h->format != HAL_PIXEL_FORMAT_RGBA_8888 && h->format != HAL_PIXEL_FORMAT_RGBX_8888) {
        ALOGE("can't show format 0x%x", h->format);
        return -EINVAL;
    }

    auto* gralloc = reinterpret_cast<const gralloc_module_t*>(dev->common.module);
    void* src = nullptr;
    if (const int err = gralloc->lock(gralloc, buffer, GRALLOC_USAGE_SW_READ_OFTEN, 0, 0, h->width,
                                      h->height, &src)) {
        return err;
    }

    const unsigned width = std::min<unsigned>(h->width, ctx->var.xres);
    const unsigned height = std::min<unsigned>(h->height, ctx->var.yres);
    uint8_t* dst = ctx->mem + size_t(ctx->back) * ctx->var.yres * ctx->fix.line_length;
    for (unsigned y = 0; y < height; y++) {
        // whole row first: the picture may be in uncached memory, where single reads are very slow
        memcpy(ctx->row.data(), static_cast<const uint32_t*>(src) + size_t(y) * h->stride,
               width * 4);
        auto* out = reinterpret_cast<uint32_t*>(dst + size_t(y) * ctx->fix.line_length);
        const uint32_t* in = ctx->row.data();
        // no transparency when there is no video: whatever is behind this plane on the TV must not shine through
        const uint32_t opaque = ctx->seeThrough ? 0 : 0xff000000u;
        if (ctx->swapRedBlue) {
            for (unsigned x = 0; x < width; x++) {
                const uint32_t p = in[x];
                out[x] = opaque | (p & 0xff00ff00u) | (p & 0xff) << 16 | (p >> 16 & 0xff);
            }
        } else {
            for (unsigned x = 0; x < width; x++) out[x] = opaque | in[x];
        }
    }
    gralloc->unlock(gralloc, buffer);

    return show_back(ctx);
}

static int fb_set_swap_interval(framebuffer_device_t*, int interval) {
    return interval == 1 ? 0 : -EINVAL;
}

static int fb_close(hw_device_t* dev) {
    auto* ctx = reinterpret_cast<fb_context_t*>(dev);
    munmap(ctx->mem, ctx->len);
    close(ctx->fd);
    delete ctx;
    return 0;
}

int fb_device_open(const hw_module_t* module, hw_device_t** device) {
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) fd = open("/dev/graphics/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        const int err = -errno;
        ALOGE("can't open the screen: %s", strerror(-err));
        return err;
    }

    auto* ctx = new fb_context_t{};
    ctx->fd = fd;
    auto fail = [&](const char* what, int err) {
        ALOGE("%s: %s", what, strerror(err));
        close(fd);
        delete ctx;
        return -err;
    };
    if (ioctl(fd, FBIOGET_FSCREENINFO, &ctx->fix) < 0 ||
        ioctl(fd, FBIOGET_VSCREENINFO, &ctx->var) < 0) {
        return fail("can't read the screen settings", errno);
    }
    if (ctx->var.bits_per_pixel != 32) return fail("the screen is not 32 bit", EINVAL);

    ctx->len = ctx->fix.smem_len;
    const size_t page = size_t(ctx->fix.line_length) * ctx->var.yres;
    if (!page || ctx->len < page) return fail("the framebuffer is too small", EINVAL);
    void* mem = mmap(nullptr, ctx->len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) return fail("can't map the framebuffer", errno);
    ctx->mem = static_cast<uint8_t*>(mem);

    const bool twoPages = ctx->var.yres_virtual >= ctx->var.yres * 2 && ctx->len >= page * 2 &&
                          ctx->fix.ypanstep > 0;
    ctx->pages = twoPages ? 2 : 1;
    ctx->back = twoPages && ctx->var.yoffset < ctx->var.yres ? 1 : 0;
    ctx->swapRedBlue = ctx->var.red.offset == 16;
    ctx->row.resize(ctx->var.xres);

    auto& dev = ctx->device;
    dev.common.tag = HARDWARE_DEVICE_TAG;
    dev.common.module = const_cast<hw_module_t*>(module);
    dev.common.close = fb_close;
    dev.setSwapInterval = fb_set_swap_interval;
    dev.post = fb_post;
    dev.reserved_proc[0] = reinterpret_cast<void*>(fb_set_see_through);
    dev.reserved_proc[1] = reinterpret_cast<void*>(fb_clear);
    const_cast<uint32_t&>(dev.width) = ctx->var.xres;
    const_cast<uint32_t&>(dev.height) = ctx->var.yres;
    const_cast<int&>(dev.stride) = ctx->fix.line_length / 4;
    const_cast<int&>(dev.format) = HAL_PIXEL_FORMAT_RGBA_8888;
    const_cast<float&>(dev.xdpi) = 320.0f;
    const_cast<float&>(dev.ydpi) = 320.0f;
    const_cast<float&>(dev.fps) = 60.0f;
    const_cast<int&>(dev.minSwapInterval) = 1;
    const_cast<int&>(dev.maxSwapInterval) = 1;
    ALOGI("%s: %ux%u, %u picture(s), %s", ctx->fix.id, ctx->var.xres, ctx->var.yres, ctx->pages,
          ctx->swapRedBlue ? "BGRA" : "RGBA");
    *device = &dev.common;
    return 0;
}
