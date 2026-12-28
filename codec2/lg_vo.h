//
// SPDX-License-Identifier: GPL-2.0
//
// The part of LG's kdriver/core/vdec/include/vo_kapi.h that is needed: giving a picture to the display hardware
//
#pragma once

#include <sys/ioctl.h>

struct vo_framebuffer_info { int width, height, stride; };
struct vo_output_port { unsigned int wid, connect; };

struct vo_write {
    unsigned long long priv;
    long long pts;               // ns
    int droppable;
    int crop_left, crop_right, crop_top, crop_bottom;
    int interlace;               // 0: progressive
    int display_period;
    int multi_picture_index;     // -1: not 3D
    unsigned int addr_y, addr_cb, addr_cr;
    int flags;                   // 1: show it at once, whatever its time says
    unsigned int extra;          // address of a list about HDR, see Dolby.cpp
    unsigned int decoder_priv;   // with it the kernel finds out how the picture is packed
};
static_assert(sizeof(vo_write) == 72);

#define VO_SET_FRAMEBUFFER_INFO _IOW('v', 3, struct vo_framebuffer_info)
#define VO_SET_FRAMERATE_ES _IO('v', 5)
#define VO_GET_DISPLAYING_QUEUE_SIZE _IOR('v', 9, int)
#define VO_SET_COLOR_SUBSAMPLE _IO('v', 11)
#define VO_SET_FRAMERATE_CONTAINER _IO('v', 15)
#define VO_SET_DE_ID _IO('v', 16)
#define VO_SET_PAR _IO('v', 19)
#define VO_SET_OUTPUT_PORT _IOW('v', 26, struct vo_output_port)
#define VO_SET_FREERUN _IO('v', 27)
#define VO_WRITE_PICTURE _IOW('v', 28, struct vo_write)
#define VO_FLUSH_ALL _IO('v', 34)
#define VO_ADD_FLAGS _IO('v', 40)
constexpr unsigned int kVoDolby = 2;
