/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * The GPU draws the whole picture into memory that the display can show, so nothing is copied. That is the normal way
 * with the Mali, androidboot.o20n.fb_mode=blocks or raw copies instead. The kernel driver of the screen gives the
 * memory out (fbdev_kapi.h in our kernel).
 */
#pragma once

#include <cutils/properties.h>
#include <linux/ioctl.h>
#include <stdint.h>
#include <string.h>

struct screenbuf_flip {
    int32_t fd;
    uint32_t stride;  // bytes
    uint32_t flags;
};
#define SCREENBUF_RGBA 0x1
#define SCREENBUF_SEE_THROUGH 0x2

#define FBDEV_IO_SCREENBUF_ALLOC _IO('F', 0x20 + 60)  // size in bytes, returns a dma-buf
#define FBDEV_IOW_SCREENBUF_FLIP _IOW('F', 0x20 + 61, struct screenbuf_flip)

// The display reads a few rows more than the picture has, to move it against burn-in
static constexpr int kScreenExtraRows = 8;

static inline bool screenbuf_wanted() {
    char v[PROPERTY_VALUE_MAX];
    property_get("ro.boot.o20n.fb_mode", v, "");
    if (v[0]) return !strcmp(v, "direct");
    property_get("ro.hardware.vulkan", v, "");
    return !strcmp(v, "o20n");
}
