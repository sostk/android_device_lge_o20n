#include "sound.h"

#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct sound {
    AVCodecContext *codec;
    AVCodecParserContext *parser;
    AVFrame *frame;
    AVPacket *packet;
};

struct sound *sound_open(int codec) {
    static const enum AVCodecID ids[] = {AV_CODEC_ID_MP2, AV_CODEC_ID_AC3, AV_CODEC_ID_EAC3, AV_CODEC_ID_AAC, AV_CODEC_ID_AAC_LATM};
    if (codec < 0 || codec > SOUND_LATM) return NULL;
    av_log_set_level(AV_LOG_QUIET);
    const AVCodec *c = avcodec_find_decoder(ids[codec]);
    struct sound *s = calloc(1, sizeof *s);
    if (!c || !s) goto bad;
    s->codec = avcodec_alloc_context3(c);
    s->parser = av_parser_init(ids[codec]);
    s->frame = av_frame_alloc();
    s->packet = av_packet_alloc();
    if (!s->codec || !s->parser || !s->frame || !s->packet) goto bad;
    s->codec->thread_count = 1;
    if (avcodec_open2(s->codec, c, NULL) < 0) goto bad;
    return s;
bad:
    sound_close(s);
    return NULL;
}

void sound_close(struct sound *s) {
    if (!s) return;
    if (s->parser) av_parser_close(s->parser);
    avcodec_free_context(&s->codec);
    av_frame_free(&s->frame);
    av_packet_free(&s->packet);
    free(s);
}

void sound_reset(struct sound *s) {
    avcodec_flush_buffers(s->codec);
    int id = s->codec->codec_id;
    av_parser_close(s->parser);    /* it can't be emptied */
    s->parser = av_parser_init(id);
}

static float sample(const AVFrame *f, int channel, int i) {
    switch (f->format) {
    case AV_SAMPLE_FMT_FLTP: return ((const float *)f->extended_data[channel])[i];
    case AV_SAMPLE_FMT_FLT: return ((const float *)f->extended_data[0])[i * f->ch_layout.nb_channels + channel];
    case AV_SAMPLE_FMT_S16P: return ((const int16_t *)f->extended_data[channel])[i] / 32768.f;
    case AV_SAMPLE_FMT_S16: return ((const int16_t *)f->extended_data[0])[i * f->ch_layout.nb_channels + channel] / 32768.f;
    default: return 0;
    }
}

/* how much of a speaker goes to the left and the right, as in ITU-R BS.775 */
static void share(enum AVChannel c, float *l, float *r) {
    const float half = 0.7071f;
    *l = *r = 0;
    switch (c) {
    case AV_CHAN_FRONT_LEFT: *l = 1; break;
    case AV_CHAN_FRONT_RIGHT: *r = 1; break;
    case AV_CHAN_FRONT_CENTER: *l = *r = half; break;
    case AV_CHAN_SIDE_LEFT: case AV_CHAN_BACK_LEFT: *l = half; break;
    case AV_CHAN_SIDE_RIGHT: case AV_CHAN_BACK_RIGHT: *r = half; break;
    case AV_CHAN_BACK_CENTER: *l = *r = .5f; break;
    default: break;    /* no bass channel */
    }
}

static int stereo(const AVFrame *f, int16_t *out, int max) {
    int channels = f->ch_layout.nb_channels, n = f->nb_samples < max ? f->nb_samples : max;
    float l[8] = {1}, r[8] = {1}, sum = 0, right = 0;
    if (channels < 1 || channels > 8) return 0;
    for (int c = 0; c < channels && channels > 1; c++) {
        share(av_channel_layout_channel_from_index(&f->ch_layout, c), &l[c], &r[c]);
        sum += l[c];
        right += r[c];
    }
    if (right > sum) sum = right;
    if (channels > 1 && sum == 0) l[0] = r[1] = 1;    /* unknown order */
    float gain = 32767 / (sum > 1 ? sum : 1);
    for (int i = 0; i < n; i++) {
        float a = 0, b = 0;
        for (int c = 0; c < channels; c++) {
            float v = sample(f, c, i);
            a += l[c] * v;
            b += r[c] * v;
        }
        out[2 * i] = av_clip_int16(lrintf(a * gain));
        out[2 * i + 1] = av_clip_int16(lrintf(b * gain));
    }
    return n;
}

int sound_decode(struct sound *s, const uint8_t *data, int size, int64_t pts, int16_t *out, int max, int *rate, int64_t *start) {
    if (!s || !s->parser) return 0;
    int n = 0;
    int64_t time = pts < 0 ? AV_NOPTS_VALUE : pts;
    *start = -1;
    /* the decoders may read a little further than the end */
    uint8_t *copy = calloc(1, size + AV_INPUT_BUFFER_PADDING_SIZE), *p = copy;
    if (!copy) return 0;
    memcpy(copy, data, size);
    while (size > 0) {
        int used = av_parser_parse2(s->parser, s->codec, &s->packet->data, &s->packet->size, p, size, time, AV_NOPTS_VALUE, 0);
        if (used < 0) break;
        time = AV_NOPTS_VALUE;
        p += used;
        size -= used;
        s->packet->pts = s->parser->pts;
        if (s->packet->size > 0 && avcodec_send_packet(s->codec, s->packet) >= 0) {
            while (avcodec_receive_frame(s->codec, s->frame) >= 0) {
                *rate = s->frame->sample_rate;
                if (*start < 0 && s->frame->pts != AV_NOPTS_VALUE && *rate > 0) *start = s->frame->pts - n * 90000LL / *rate;
                n += stereo(s->frame, out + 2 * n, max - n);
            }
        }
        if (used == 0 && s->packet->size == 0) break;
    }
    free(copy);
    return n;
}
