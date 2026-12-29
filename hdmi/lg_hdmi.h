/* The parts of LG's linux/v4l2-ext/videodev2-ext.h and v4l2-controls-ext.h that are used here. */
#pragma once

#include <linux/videodev2.h>

#define V4L2_CID_USER_EXT_HDMI_BASE (V4L2_CID_USER_BASE + 0x5000)
#define V4L2_CID_EXT_HDMI_SPD_INFO (V4L2_CID_USER_EXT_HDMI_BASE + 3)
#define V4L2_CID_EXT_HDMI_EDID (V4L2_CID_USER_EXT_HDMI_BASE + 7)
#define V4L2_CID_EXT_HDMI_CONNECTION_STATE (V4L2_CID_USER_EXT_HDMI_BASE + 8)
#define V4L2_CID_EXT_HDMI_HPD (V4L2_CID_USER_EXT_HDMI_BASE + 9)

#define V4L2_CID_USER_EXT_EARC_BASE (V4L2_CID_USER_BASE + 0xB000)
#define V4L2_CID_EXT_EARC (V4L2_CID_USER_EXT_EARC_BASE + 0)
#define V4L2_CID_EXT_EARC_CONNECTION_INFO (V4L2_CID_USER_EXT_EARC_BASE + 1)

enum { V4L2_EXT_HDMI_EDID_SIZE_128, V4L2_EXT_HDMI_EDID_SIZE_256, V4L2_EXT_HDMI_EDID_SIZE_512 };
enum { V4L2_EXT_HDMI_HPD_DISABLE, V4L2_EXT_HDMI_HPD_ENABLE, V4L2_EXT_HDMI_HPD_RESTART };
enum { V4L2_EXT_EARC_IDLE1, V4L2_EXT_EARC_IDLE2, V4L2_EXT_EARC_DISC1, V4L2_EXT_EARC_DISC2, V4L2_EXT_EARC_EARC };

struct v4l2_ext_hdmi_edid {
    __u32 port;
    __u32 size;
    union {
        unsigned char* pData;
        unsigned long long sizer;
    };
};

#define V4L2_EXT_HDMI_SPD_IF_VENDOR_LEN 8
#define V4L2_EXT_HDMI_SPD_IF_DESC_LEN 16
struct v4l2_ext_hdmi_spd_info {
    __u32 port;
    unsigned char vendor_name[V4L2_EXT_HDMI_SPD_IF_VENDOR_LEN + 1];
    unsigned char product_description[V4L2_EXT_HDMI_SPD_IF_DESC_LEN + 1];
    unsigned char source_device_info;
    __u32 packet_status;
    struct {
        unsigned char type, version, length, data_bytes[28];
    } packet;
};

struct v4l2_ext_hdmi_connection_state {
    __u32 port;
    unsigned char state;
};

struct v4l2_ext_hdmi_hpd {
    __u32 port;
    __u32 hpd_state;
};

struct v4l2_ext_earc {
    __u32 port;
    __u32 earc_enable_state;
};

struct v4l2_ext_earc_connection_info {
    __u32 port;
    __u32 status;
    unsigned char capability[256];
    unsigned char erx_latency_req;
    unsigned char erx_latency;
};
