//
// SPDX-License-Identifier: Apache-2.0
//
// codec-test <codec name> <file.264, .265 or .ivf> <width> <height> [checksums|speed] [flush after n pictures]: decodes a stream with access unit delimiters through Android's
// MediaCodec. One line per picture: number, time, checksum of the picture as NV12, like "ffmpeg -pix_fmt nv12 -f framecrc".
// With a file of such checksums it says how many are right. "speed": no checksums, they take longer than the decoder.
// VP9 and AV1 come from an IVF file and go in as an app reads them from a video file: with "csd-0", AV1 without temporal delimiters.
// MPEG-2 and MPEG-4: .m2v and .m4v, the headers in front of the first picture go in as "csd-0". Their decoders may round differently,
// so no checksums: SAVEALL=<file> writes all pictures as NV12, to compare on the PC.
// With a flush: after n pictures everything is thrown away and the file starts again, like a jump in a video.
//
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <fstream>
#include <string>
#include <vector>
#include <media/NdkMediaCodec.h>

static double now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static void adler(const uint8_t* d, int n, int step, uint32_t& a, uint32_t& b) {
    while (n--) { a = (a + *d) % 65521; b = (b + a) % 65521; d += step; }
}

// "image-data" of the output format, MediaImage2 in media/hardware/VideoAPI.h
struct Image {
    uint32_t type, planes, width, height, bits, bitsAllocated;
    struct { uint32_t offset; int32_t colInc, rowInc; uint32_t horiz, vert; } plane[4];
};

// a picture ends where the next one, or the headers in front of it, start. *head: where the first picture starts
static size_t mpegNext(const std::vector<uint8_t>& es, size_t at, bool four, size_t* head) {
    bool picture = false;
    for (size_t k = at; k + 4 <= es.size(); k++) {
        if (es[k] || es[k + 1] || es[k + 2] != 1) continue;
        const int x = es[k + 3];
        if (picture && (four ? x == 0xb6 || x == 0xb0 || x == 0xb3 || x == 0xb5 || x < 0x30 : x == 0 || x == 0xb3 || x == 0xb8)) return k;
        if (!picture && x == (four ? 0xb6 : 0)) { picture = true; *head = k; }
    }
    return es.size();
}

int main(int c, char** v) {
    if (c < 5) { fprintf(stderr, "usage: codec-test <codec> <file.264> <width> <height> [checksums]\n"); return 2; }
    std::ifstream in(v[2], std::ios::binary);
    const std::vector<uint8_t> es((std::istreambuf_iterator<char>(in)), {});
    std::vector<uint32_t> want;
    const bool speed = c > 5 && !strcmp(v[5], "speed");
    const bool hevc = strstr(v[1], "hevc");
    const bool vp9 = strstr(v[1], "vp9"), av1 = strstr(v[1], "av1"), ivf = vp9 || av1;
    const bool mpeg2 = strstr(v[1], "mpeg2"), mpeg4 = strstr(v[1], "mpeg4"), mpeg = mpeg2 || mpeg4;
    size_t begin = ivf ? 32 : 0;
    if (es.size() < begin + 12) { printf("no stream\n"); return 2; }
    int flushAt = c > 6 ? atoi(v[6]) : 0;
    if (c > 5 && !speed) for (std::ifstream f(v[5]); f;) { std::string s; if (std::getline(f, s) && !s.empty()) want.push_back(strtoul(s.c_str(), nullptr, 16)); }
    setvbuf(stdout, nullptr, _IOLBF, 0);

    AMediaCodec* codec = AMediaCodec_createCodecByName(v[1]);
    if (!codec) { printf("no codec %s\n", v[1]); return 1; }
    AMediaFormat* format = AMediaFormat_new();
    AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mpeg2 ? "video/mpeg2" : mpeg4 ? "video/mp4v-es" : vp9 ? "video/x-vnd.on2.vp9" : av1 ? "video/av01" : hevc ? "video/hevc" : "video/avc");
    static const uint8_t csdVp9[] = {1, 1, 0, 2, 1, 41, 3, 1, 8, 4, 1, 1}, csdAv1[] = {0x81, 0x09, 0x0c, 0};    // profile, level, bits, colors
    if (vp9) AMediaFormat_setBuffer(format, "csd-0", csdVp9, sizeof(csdVp9));
    if (av1) AMediaFormat_setBuffer(format, "csd-0", csdAv1, sizeof(csdAv1));
    if (mpeg) {
        size_t head = 0;
        mpegNext(es, 0, mpeg4, &head);
        AMediaFormat_setBuffer(format, "csd-0", es.data(), head);
        if (mpeg4) begin = head;    // MP4 files have the headers only there, MPEG-2 has them in the stream as well
    }
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, atoi(v[3]));
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, atoi(v[4]));
    AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_COLOR_FORMAT, 0x7f420888);    // YUV420Flexible
    media_status_t e = AMediaCodec_configure(codec, format, nullptr, nullptr, 0);
    if (e == AMEDIA_OK) e = AMediaCodec_start(codec);
    if (e != AMEDIA_OK) { printf("configure or start: %d\n", e); return 1; }

    size_t at = begin;
    int fed = 0, got = 0, right = 0;
    bool sentEnd = false, end = false;
    const double start = now();
    double last = start;
    std::vector<uint8_t> chroma;
    while (!end && now() - last < 5) {
        ssize_t i = sentEnd ? -1 : AMediaCodec_dequeueInputBuffer(codec, 2000);
        if (i >= 0) {
            size_t room, next = at + 5;
            uint8_t* to = AMediaCodec_getInputBuffer(codec, i, &room);
            if (ivf) {
                uint32_t len = 0;
                if (at + 12 <= es.size()) memcpy(&len, es.data() + at, 4);
                at += 12;
                next = at + len;
                if (!len || next > es.size()) { printf("broken IVF file\n"); break; }
                if (av1 && len > 2 && es[at] == 0x12 && !es[at + 1]) at += 2;
            }
            else if (mpeg) { size_t head; next = mpegNext(es, at, mpeg4, &head); }
            else while (next + 5 < es.size() && !(!es[next] && !es[next + 1] && !es[next + 2] && es[next + 3] == 1 && (hevc ? es[next + 4] >> 1 == 35 : (es[next + 4] & 31) == 9))) next++;
            if (!ivf && !mpeg && next + 5 >= es.size()) next = es.size();
            const size_t n = next - at;
            if (n > room) { printf("input buffer too small\n"); break; }
            memcpy(to, es.data() + at, n);
            at = next;
            sentEnd = at + (ivf ? 12 : 0) >= es.size();
            AMediaCodec_queueInputBuffer(codec, i, 0, n, fed++ * 33333ll, sentEnd ? AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM : 0);
        }
        AMediaCodecBufferInfo info;
        ssize_t o = AMediaCodec_dequeueOutputBuffer(codec, &info, 2000);
        if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) { AMediaFormat* f = AMediaCodec_getOutputFormat(codec); printf("# %s\n", AMediaFormat_toString(f)); AMediaFormat_delete(f); }
        if (o < 0) continue;
        last = now();
        if (info.size > 0) {
            uint32_t a = 0, b = 0;    // ffmpeg starts at 0
            size_t size, n = 0;
            const uint8_t* p = AMediaCodec_getOutputBuffer(codec, o, &size);
            void* d = nullptr;
            int32_t l = 0, t = 0, r = -1, bo = -1;
            Image m = {};
            AMediaFormat* f = AMediaCodec_getBufferFormat(codec, o);    // the first pictures may have another layout than the later ones
            AMediaFormat_getRect(f, AMEDIAFORMAT_KEY_DISPLAY_CROP, &l, &t, &r, &bo);
            if (AMediaFormat_getBuffer(f, "image-data", &d, &n) && n >= sizeof(m)) memcpy(&m, d, sizeof(m));
            AMediaFormat_delete(f);
            const int w = r - l + 1, h = bo - t + 1;
            bool readable = p && m.planes == 3 && w > 0 && h > 0;
            for (int k = 0; readable && k < 3; k++) {
                const int s = k ? 2 : 1;
                readable = info.offset + m.plane[k].offset + (size_t)m.plane[k].rowInc * (h / s - 1) + (size_t)m.plane[k].colInc * (w / s - 1) < size;
            }
            if (!readable) { printf("picture %d cannot be read: %u planes, %dx%d, %zu bytes\n", got, m.planes, w, h, size); }
            else if (!speed) {
                p += info.offset;
                if (getenv("SAVEALL")) if (FILE* s = fopen(getenv("SAVEALL"), got ? "ab" : "wb")) {
                    std::vector<uint8_t> row(w);
                    for (int y = 0; y < h; y++) { for (int x = 0; x < w; x++) row[x] = p[m.plane[0].offset + (size_t)y * m.plane[0].rowInc + x * m.plane[0].colInc]; fwrite(row.data(), 1, w, s); }
                    for (int y = 0; y < h / 2; y++) { for (int x = 0; x < w; x++) { const auto& q = m.plane[1 + (x & 1)]; row[x] = p[q.offset + (size_t)y * q.rowInc + x / 2 * q.colInc]; } fwrite(row.data(), 1, w, s); }
                    fclose(s);
                }
                for (int y = 0; y < h; y++) adler(p + m.plane[0].offset + (size_t)y * m.plane[0].rowInc, w, m.plane[0].colInc, a, b);
                chroma.resize(w);
                for (int y = 0; y < h / 2; y++) {
                    for (int k = 0; k < 2; k++) {
                        const uint8_t* q = p + m.plane[k + 1].offset + (size_t)y * m.plane[k + 1].rowInc;
                        for (int x = 0; x < w / 2; x++) chroma[2 * x + k] = q[x * m.plane[k + 1].colInc];
                    }
                    adler(chroma.data(), w, 1, a, b);
                }
            }
            const uint32_t sum = b << 16 | a;
            const bool ok = got < (int)want.size() && want[got] == sum;
            right += ok;
            static int saved = 0;
            if (!ok && !speed && readable && got < (int)want.size() && getenv("SAVE") && saved < 2) {    // the wrong picture, as NV12
                if (FILE* s = fopen(getenv("SAVE"), saved++ ? "ab" : "wb")) {
                    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) fputc(p[m.plane[0].offset + (size_t)y * m.plane[0].rowInc + x * m.plane[0].colInc], s);
                    for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) for (int k = 1; k < 3; k++) fputc(p[m.plane[k].offset + (size_t)y * m.plane[k].rowInc + x * m.plane[k].colInc], s);
                    fclose(s);
                    printf("# saved picture %d %dx%d\n", got, w, h);
                }
            }
            if (speed) got++;
            else printf("%d ts %lld 0x%08x%s %.3f\n", got++, (long long)info.presentationTimeUs, sum, want.empty() ? "" : ok ? " right" : " WRONG", last - start);
        }
        end = info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM;
        AMediaCodec_releaseOutputBuffer(codec, o, false);
        if (flushAt && got >= flushAt) {
            printf("# flush after %d pictures, %d right, %d fed\n", got, right, fed);
            if ((e = AMediaCodec_flush(codec)) != AMEDIA_OK) { printf("flush: %d\n", e); break; }
            at = begin; fed = got = right = flushAt = 0;
            sentEnd = end = false;
        }
    }
    printf("# %s: fed %d, got %d pictures, %d right, end %s, %.3f s\n", v[1], fed, got, right, end ? "seen" : "NOT seen", now() - start);
    AMediaCodec_stop(codec);
    AMediaCodec_delete(codec);
    AMediaFormat_delete(format);
    return !(end && got == fed && (want.empty() || (right == got && got == (int)want.size())));
}
