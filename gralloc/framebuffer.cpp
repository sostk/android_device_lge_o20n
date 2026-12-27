/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shows finished pictures on /dev/fb0. The composer service uses this through its framebuffer adapter.
 * Every picture is copied: into the half of the framebuffer that is not on screen, then the halves are switched.
 * With androidboot.o20n.fb_mode=direct the GPU has drawn into screen memory already, and it is only shown (screenbuf.h).
 */
#include <cutils/properties.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <log/log.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <vector>

#include "afbc.h"
#include "gralloc_priv.h"
#include "screenbuf.h"
#include "video_ticket.h"

// for pan_display, from the TV's kernel (fbdev_kapi.h)
#define FB_ACCELF_LG_AFBC 0x02

struct fb_context_t {
    framebuffer_device_t device;  // first, the framework only knows this part
    int fd;
    fb_var_screeninfo var;
    fb_fix_screeninfo fix;
    uint8_t* mem;
    size_t len;
    size_t line;    // bytes from one row to the next, as the display reads them
    size_t page;    // bytes from one picture to the next
    unsigned pages;
    unsigned back;
    bool swapRedBlue;
    bool seeThrough;
    bool direct;  // show the GPU's memory, no copy
    bool told;
    bool afbc;  // pictures in Arm's block format, see afbc.h
    std::vector<uint32_t> row;
    std::vector<uint32_t> band;  // 16 rows
};

// androidboot.o20n.measure=1: how many pictures a second, and how long one takes here
struct Measure {
    using Clock = std::chrono::steady_clock;
    const bool on = property_get_bool("ro.boot.o20n.measure", false);
    Clock::time_point from = Clock::now();
    int pictures = 0, copied = 0;
    double all = 0, copy = 0;

    static double ms(Clock::time_point a, Clock::time_point b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    }
    void add(Clock::time_point begin, Clock::time_point copyEnd, bool wasCopied) {
        if (!on) return;
        const auto now = Clock::now();
        pictures++;
        all += ms(begin, now);
        if (wasCopied) {
            copied++;
            copy += ms(begin, copyEnd);
        }
        const double t = ms(from, now);
        if (t < 2000) return;
        ALOGI("measure: %.1f pictures/s, %.1f ms each in here, %d of %d copied, a copy %.1f ms", pictures * 1000 / t,
              all / pictures, copied, pictures, copied ? copy / copied : 0.0);
        from = now;
        pictures = copied = 0;
        all = copy = 0;
    }
};
static Measure gMeasure;

static int show_back(fb_context_t* ctx) {
    if (ctx->pages < 2) return 0;
    fb_var_screeninfo var = ctx->var;
    var.xoffset = 0;
    var.yoffset = ctx->back * ctx->var.yres;
    var.activate = FB_ACTIVATE_VBL;
    if (ctx->afbc) var.accel_flags = FB_ACCELF_LG_AFBC;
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
    uint8_t* dst = ctx->mem + ctx->back * ctx->page;
    if (ctx->afbc) {
        memset(dst + afbc::headerSize(ctx->var.xres, ctx->var.yres), 0,
               afbc::blocks(ctx->var.xres) * afbc::blocks(ctx->var.yres) * 1024);
    } else {
        memset(dst, 0, ctx->line * ctx->var.yres);
    }
    return show_back(ctx);
}

// 0: it is on the screen, and the picture before it is not any more
static int show_direct(fb_context_t* ctx, const private_handle_t* h) {
    if (h->width != int(ctx->var.xres) || h->height != int(ctx->var.yres)) return -EINVAL;
    const size_t line = size_t(h->stride) * 4;
    // the size of the dma-buf, h->size is only the picture. Normal memory has no room for more rows
    const off_t size = lseek(h->fd, 0, SEEK_END);
    if (size < off_t(line * (h->height + kScreenExtraRows))) return -EINVAL;

    // the rows below the picture: the last one again, like with the block format
    const off_t last = off_t(line) * (h->height - 1);
    const off_t from = last & ~off_t(4095);
    void* map = mmap(nullptr, size - from, PROT_READ | PROT_WRITE, MAP_SHARED, h->fd, from);
    if (map == MAP_FAILED) return -errno;
    auto* rows = static_cast<uint8_t*>(map) + (last - from) + line;
    memcpy(ctx->row.data(), rows - line, ctx->row.size() * 4);
    for (int i = 0; i < kScreenExtraRows; i++) memcpy(rows + i * line, ctx->row.data(), ctx->row.size() * 4);
    munmap(map, size - from);

    screenbuf_flip flip = {h->fd, uint32_t(line), SCREENBUF_RGBA};
    if (ctx->seeThrough) flip.flags |= SCREENBUF_SEE_THROUGH;
    return ioctl(ctx->fd, FBDEV_IOW_SCREENBUF_FLIP, &flip) < 0 ? -errno : 0;
}

static int fb_post(framebuffer_device_t* dev, buffer_handle_t buffer) {
    auto* ctx = reinterpret_cast<fb_context_t*>(dev);
    auto* h = private_handle_t::from(buffer);
    if (!h) return -EINVAL;
    if (h->format != HAL_PIXEL_FORMAT_RGBA_8888 && h->format != HAL_PIXEL_FORMAT_RGBX_8888) {
        ALOGE("can't show format 0x%x", h->format);
        return -EINVAL;
    }

    const auto begin = Measure::Clock::now();
    auto* gralloc = reinterpret_cast<const gralloc_module_t*>(dev->common.module);
    if (ctx->direct) {
        const int err = show_direct(ctx, h);
        if (!ctx->told) ALOGI("pictures from the GPU without a copy: %s", err ? strerror(-err) : "yes");
        ctx->told = true;
        if (!err) {
            gMeasure.add(begin, begin, false);
            return 0;
        }
    }
    void* src = nullptr;
    if (const int err = gralloc->lock(gralloc, buffer, GRALLOC_USAGE_SW_READ_OFTEN, 0, 0, h->width,
                                      h->height, &src)) {
        return err;
    }

    const unsigned width = std::min<unsigned>(h->width, ctx->var.xres);
    const unsigned height = std::min<unsigned>(h->height, ctx->var.yres);
    uint8_t* dst = ctx->mem + ctx->back * ctx->page;
    auto read_row = [&](unsigned y, uint32_t* out) {
        // whole row first: the picture may be in uncached memory, where single reads are very slow
        memcpy(ctx->row.data(), static_cast<const uint32_t*>(src) + size_t(y) * h->stride,
               width * 4);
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
    };
    if (ctx->afbc) {
        const unsigned w = afbc::blocks(ctx->var.xres) * 16;
        uint8_t* out = dst + afbc::headerSize(ctx->var.xres, ctx->var.yres);
        for (unsigned y = 0; y < ctx->var.yres; y += 16, out += size_t(w) * 64) {
            for (unsigned i = 0; i < 16; i++) {
                uint32_t* line = ctx->band.data() + size_t(i) * w;
                // the display takes a few rows more than the panel has: repeat the last one
                read_row(std::min(y + i, height - 1), line);
            }
            afbc::writeBlocks(out, ctx->band.data(), w);
        }
    } else {
        for (unsigned y = 0; y < height; y++) {
            read_row(y, reinterpret_cast<uint32_t*>(dst + size_t(y) * ctx->line));
        }
    }
    gralloc->unlock(gralloc, buffer);

    const auto copyEnd = Measure::Clock::now();
    const int err = show_back(ctx);
    gMeasure.add(begin, copyEnd, true);
    return err;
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
    ctx->line = ctx->fix.line_length;
    ctx->page = ctx->line * ctx->var.yres;
    char mode[PROPERTY_VALUE_MAX];
    property_get("ro.boot.o20n.fb_mode", mode, "afbc");
    const bool tv = !strcmp(ctx->fix.id, "osd0_fb");
    ctx->direct = tv && screenbuf_wanted();
    if (ctx->direct) {
        // rows, like the GPU's pictures, also when one has to be copied. With the burn-in protection set right they are
        // as long as the driver says
        ctx->page = ctx->len / 2;
    } else if (tv && strcmp(mode, "raw") && ctx->var.xres % 16 == 0 &&
        afbc::pictureSize(ctx->var.xres, ctx->var.yres) <= ctx->len / 2) {
        ctx->afbc = true;
        ctx->page = ctx->len / 2;
    } else if (tv) {
        // The TV's display steps 1940 pixels from row to row, not the 1920 that the driver tells (its picture is a bit bigger than
        // the panel, 3860 instead of 3840, to move it against burn-in). And the second picture starts in the middle of the memory.
        const size_t line = property_get_int32("ro.boot.o20n.fb_line", 1940) * 4;
        if (line >= size_t(ctx->var.xres) * 4 && line * ctx->var.yres <= ctx->len / 2) {
            ctx->line = line;
            ctx->page = ctx->len / 2;
        }
    }
    const size_t page = ctx->page;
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
    if (ctx->afbc) {
        ctx->band.resize(afbc::blocks(ctx->var.xres) * 16 * 16);
        for (unsigned i = 0; i < ctx->pages; i++) {
            afbc::writeHeader(ctx->mem + i * ctx->page, ctx->var.xres, ctx->var.yres);
        }
    }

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
    ALOGI("%s: %ux%u, %u picture(s), %s, %s", ctx->fix.id, ctx->var.xres, ctx->var.yres, ctx->pages,
          ctx->swapRedBlue ? "BGRA" : "RGBA", ctx->direct ? "direct" : ctx->afbc ? "blocks" : "rows");
    *device = &dev.common;
    return 0;
}
