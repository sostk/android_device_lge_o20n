// The device calls of Linux DVB for the TV's tuner, and the sound decoder, for Native.java. The devices are opened by Android:
// frontend (LG's tuner driver) and demux (the TV's chip, kdriver/core/te).
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <linux/dvb/dmx.h>
#include <linux/dvb/frontend.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "sound.h"

#define F(type, name) JNIEXPORT type JNICALL Java_org_o20n_tv_Native_##name

/* LG's own demux setting: where the data comes from (linuxtv-ext-header/linux/dvbv5-ext/dmx-ext.h) */
struct dmx_ext_control {
    __u32 id, size;
    union {
        __s64 value64;
        void *ptr;
    };
};
struct dmx_ext_source {
    __u32 type, number, wires;
};
#define DMX_EXT_S_CTL _IOW('o', 53, struct dmx_ext_control)
enum { DMX_EXT_CID_PLATFORM = 0, DMX_EXT_CID_INPUTSOURCE = 7, PLATFORM_DVB = 1, SOURCE_TV_DEMOD = 0 };

static int result(int r) {
    return r < 0 ? -errno : r;
}

F(jint, tune)(JNIEnv *env, jclass c, jint fd, jlong hz, jint bandwidth, jboolean second) {
    struct dtv_property clear = {.cmd = DTV_CLEAR}, p[] = {
        {.cmd = DTV_DELIVERY_SYSTEM, .u.data = second ? SYS_DVBT2 : SYS_DVBT},
        {.cmd = DTV_FREQUENCY, .u.data = hz},
        {.cmd = DTV_BANDWIDTH_HZ, .u.data = bandwidth},
        {.cmd = DTV_MODULATION, .u.data = QAM_AUTO},
        {.cmd = DTV_INVERSION, .u.data = INVERSION_AUTO},
        {.cmd = DTV_CODE_RATE_HP, .u.data = FEC_AUTO},
        {.cmd = DTV_CODE_RATE_LP, .u.data = FEC_AUTO},
        {.cmd = DTV_TRANSMISSION_MODE, .u.data = TRANSMISSION_MODE_AUTO},
        {.cmd = DTV_GUARD_INTERVAL, .u.data = GUARD_INTERVAL_AUTO},
        {.cmd = DTV_HIERARCHY, .u.data = HIERARCHY_AUTO},
        {.cmd = DTV_TUNE},
    };
    struct dtv_properties first = {1, &clear}, all = {sizeof p / sizeof *p, p};
    struct dvb_frontend_event old;
    int flags = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    while (ioctl(fd, FE_GET_EVENT, &old) == 0) {}
    if (ioctl(fd, FE_SET_PROPERTY, &first) < 0) return -errno;
    return result(ioctl(fd, FE_SET_PROPERTY, &all));
}

F(jint, status)(JNIEnv *env, jclass c, jint fd) {
    fe_status_t s = 0;
    return ioctl(fd, FE_READ_STATUS, &s) < 0 ? -errno : (int)s;
}

/* strength and quality, each 0 to 65535 or in thousandths of a dB, -1: the driver can't tell */
F(jintArray, signal)(JNIEnv *env, jclass c, jint fd) {
    struct dtv_property p[] = {{.cmd = DTV_STAT_SIGNAL_STRENGTH}, {.cmd = DTV_STAT_CNR}};
    struct dtv_properties all = {2, p};
    __u16 v = 0;
    jint r[4] = {-1, -1, 0, 0};    /* value, value, is it dB, is it dB */
    if (ioctl(fd, FE_GET_PROPERTY, &all) == 0) {
        for (int i = 0; i < 2; i++) {
            if (!p[i].u.st.len) continue;
            int scale = p[i].u.st.stat[0].scale;
            if (scale == FE_SCALE_DECIBEL) r[i] = p[i].u.st.stat[0].svalue, r[2 + i] = 1;
            else if (scale == FE_SCALE_RELATIVE) r[i] = p[i].u.st.stat[0].uvalue;
        }
    }
    if (r[0] == -1 && !r[2] && ioctl(fd, FE_READ_SIGNAL_STRENGTH, &v) == 0) r[0] = v;
    if (r[1] == -1 && !r[3] && ioctl(fd, FE_READ_SNR, &v) == 0) r[1] = v;
    jintArray out = (*env)->NewIntArray(env, 4);
    if (out) (*env)->SetIntArrayRegion(env, out, 0, 4, r);
    return out;
}

/* the demux takes the data of the TV's own demodulator, over one wire or eight */
F(jint, source)(JNIEnv *env, jclass c, jint fd, jboolean wires) {
    struct dmx_ext_source s = {SOURCE_TV_DEMOD, 0, wires ? 1 : 0};
    struct dmx_ext_control platform = {.id = DMX_EXT_CID_PLATFORM, .value64 = PLATFORM_DVB},
        source = {.id = DMX_EXT_CID_INPUTSOURCE, .size = sizeof s, .ptr = &s};
    ioctl(fd, DMX_EXT_S_CTL, &platform);
    return result(ioctl(fd, DMX_EXT_S_CTL, &source));
}

static int start(int fd, int cmd, void *p) {
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return -errno;    /* LG's read would wait for a full buffer */
    ioctl(fd, DMX_STOP);
    ioctl(fd, DMX_SET_BUFFER_SIZE, cmd == DMX_SET_PES_FILTER ? 512 << 10 : 64 << 10);
    return result(ioctl(fd, cmd, p));
}

F(jint, sections)(JNIEnv *env, jclass c, jint fd, jint pid, jint table, jint mask) {
    struct dmx_sct_filter_params p = {.pid = pid, .flags = DMX_CHECK_CRC | DMX_IMMEDIATE_START};
    p.filter.filter[0] = table;
    p.filter.mask[0] = mask;
    return start(fd, DMX_SET_FILTER, &p);
}

F(jint, packets)(JNIEnv *env, jclass c, jint fd, jint pid) {
    struct dmx_pes_filter_params p = {pid, DMX_IN_FRONTEND, DMX_OUT_TAP, DMX_PES_OTHER, DMX_IMMEDIATE_START};
    return start(fd, DMX_SET_PES_FILTER, &p);
}

F(jint, stop)(JNIEnv *env, jclass c, jint fd) {
    return result(ioctl(fd, DMX_STOP));
}

/* how many bytes, 0: none came in that time */
F(jint, read)(JNIEnv *env, jclass c, jint fd, jbyteArray buffer, jint ms) {
    jbyte b[64 << 10];
    jsize size = (*env)->GetArrayLength(env, buffer);
    struct pollfd p = {fd, POLLIN | POLLPRI, 0};
    int n = poll(&p, 1, ms);
    if (n == 0 || (n < 0 && errno == EINTR)) return 0;
    if (n < 0) return -errno;
    n = read(fd, b, size < (int)sizeof b ? size : (int)sizeof b);
    if (n < 0) return errno == EAGAIN || errno == EINTR ? 0 : -errno;
    if (n == 0) usleep(5000);
    (*env)->SetByteArrayRegion(env, buffer, 0, n, b);
    return n;
}

F(jlong, soundOpen)(JNIEnv *env, jclass c, jint codec) {
    return (jlong)sound_open(codec);
}

F(void, soundClose)(JNIEnv *env, jclass c, jlong s) {
    sound_close((struct sound *)s);
}

F(void, soundReset)(JNIEnv *env, jclass c, jlong s) {
    sound_reset((struct sound *)s);
}

/* info: rate, time of the first sample */
F(jint, soundDecode)(JNIEnv *env, jclass c, jlong s, jbyteArray data, jint size, jlong pts, jshortArray out, jlongArray info) {
    int rate = 0, max = (*env)->GetArrayLength(env, out) / 2;
    int64_t first = -1;
    int16_t *o = malloc(4 * max + 4);
    jbyte *d = (*env)->GetByteArrayElements(env, data, NULL);
    int n = o && d ? sound_decode((struct sound *)s, (uint8_t *)d, size, pts, o, max, &rate, &first) : 0;
    if (d) (*env)->ReleaseByteArrayElements(env, data, d, JNI_ABORT);
    (*env)->SetShortArrayRegion(env, out, 0, 2 * n, o);
    free(o);
    jlong i[2] = {rate, first};
    (*env)->SetLongArrayRegion(env, info, 0, 2, i);
    return n;
}
