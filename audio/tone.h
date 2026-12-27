/*
 * The sound settings (tuning/): equaliser, balance, night mode and a delay for lip sync, for every output of audio_hw.c.
 * As text: five bands in dB (-10 to 10), balance (-10 left to 10 right), night (0 or 1), delay in ms (0 to 300),
 * for example "3,0,-1,1,3,0,0,0". With all of them 0 the sound goes through untouched.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TONE_RATE 48000
#define TONE_BANDS 5
#define TONE_MAX_DB 10
#define TONE_MAX_DELAY 300 /* ms */
#define TONE_DELAY_FRAMES (TONE_RATE / 1000 * TONE_MAX_DELAY)

struct tone_settings {
    int db[TONE_BANDS], balance, night, delay;
};

struct tone {
    struct tone_settings now;
    struct { float b0, b1, b2, a1, a2; } band[TONE_BANDS];
    float state[TONE_BANDS][2][2];
    float side[2]; /* balance */
    float level;   /* night mode: how loud it is, slowly following */
    float limit;   /* gain of the limiter, 1 = nothing to do */
    float line[TONE_DELAY_FRAMES][2];
    unsigned int at;
};

static inline bool tone_parse(const char* text, struct tone_settings* s) {
    struct tone_settings n;
    int end = 0;
    if (sscanf(text, "%d,%d,%d,%d,%d,%d,%d,%d%n", &n.db[0], &n.db[1], &n.db[2], &n.db[3], &n.db[4], &n.balance, &n.night,
               &n.delay, &end) != 8 || text[end]) return false;
    for (int i = 0; i < TONE_BANDS; i++)
        if (n.db[i] < -TONE_MAX_DB || n.db[i] > TONE_MAX_DB) return false;
    if (n.balance < -10 || n.balance > 10 || n.night < 0 || n.night > 1 || n.delay < 0 || n.delay > TONE_MAX_DELAY) return false;
    *s = n;
    return true;
}

/* after a break: nothing old may come out of the delay */
static inline void tone_clear(struct tone* t) {
    memset(t->state, 0, sizeof(t->state));
    memset(t->line, 0, sizeof(t->line));
    t->level = 0;
    t->limit = 1;
}

/* 100 Hz and 10 kHz are shelves, the ones between are bells (R. Bristow-Johnson's cookbook) */
static inline void tone_set(struct tone* t, const struct tone_settings* s) {
    static const float hz[TONE_BANDS] = {100, 300, 1000, 3000, 10000};
    if (s->delay != t->now.delay) memset(t->line, 0, sizeof(t->line));
    for (int i = 0; i < TONE_BANDS; i++) {
        float a = powf(10, s->db[i] / 40.0f), w = 2 * (float)M_PI * hz[i] / TONE_RATE, c = cosf(w), a0;
        if (i == 0 || i == TONE_BANDS - 1) {
            float d = i ? -1 : 1, r = 2 * sqrtf(a) * sinf(w) * (float)M_SQRT1_2;
            a0 = (a + 1) + d * (a - 1) * c + r;
            t->band[i].b0 = a * ((a + 1) - d * (a - 1) * c + r) / a0;
            t->band[i].b1 = d * 2 * a * ((a - 1) - d * (a + 1) * c) / a0;
            t->band[i].b2 = a * ((a + 1) - d * (a - 1) * c - r) / a0;
            t->band[i].a1 = -d * 2 * ((a - 1) + d * (a + 1) * c) / a0;
            t->band[i].a2 = ((a + 1) + d * (a - 1) * c - r) / a0;
        } else {
            float r = sinf(w) / 2; /* Q = 1 */
            a0 = 1 + r / a;
            t->band[i].b0 = (1 + r * a) / a0;
            t->band[i].b1 = t->band[i].a1 = -2 * c / a0;
            t->band[i].b2 = (1 - r * a) / a0;
            t->band[i].a2 = (1 - r / a) / a0;
        }
    }
    t->side[0] = s->balance > 0 ? 1 - s->balance / 10.0f : 1;
    t->side[1] = s->balance < 0 ? 1 + s->balance / 10.0f : 1;
    t->now = *s;
}

static inline void tone_run(struct tone* t, const int16_t* in, int16_t* out, size_t frames) {
    static const struct tone_settings nothing;
    const unsigned int delay = t->now.delay * (TONE_RATE / 1000);
    float night = 1;

    if (!memcmp(&t->now, &nothing, sizeof(nothing))) {
        memcpy(out, in, frames * 4);
        return;
    }
    for (size_t n = 0; n < frames; n++) {
        float x[2], peak = 0;
        for (int c = 0; c < 2; c++) {
            x[c] = in[2 * n + c] / 32768.0f;
            for (int i = 0; i < TONE_BANDS; i++) {
                float* z = t->state[i][c];
                float y = t->band[i].b0 * x[c] + z[0];
                z[0] = t->band[i].b1 * x[c] - t->band[i].a1 * y + z[1];
                z[1] = t->band[i].b2 * x[c] - t->band[i].a2 * y;
                x[c] = y;
            }
            peak = fmaxf(peak, fabsf(x[c]));
        }
        if (t->now.night) {
            /* above -30 dB four times less difference, then everything 10 dB louder */
            t->level += (peak - t->level) * (peak > t->level ? 0.004f : 0.00005f);
            if (n % 16 == 0) night = 3.16f * (t->level > 0.0316f ? powf(t->level / 0.0316f, -0.75f) : 1);
            x[0] *= night;
            x[1] *= night;
            peak *= night;
        }
        /* never over the top, back up in about 0.1 seconds */
        t->limit += (1 - t->limit) * 0.0002f;
        if (peak * t->limit > 0.98f) t->limit = 0.98f / peak;
        for (int c = 0; c < 2; c++) {
            float y = x[c] * t->limit * t->side[c];
            if (delay) {
                float late = t->line[(t->at + TONE_DELAY_FRAMES - delay) % TONE_DELAY_FRAMES][c];
                t->line[t->at][c] = y;
                y = late;
            }
            out[2 * n + c] = (int16_t)lrintf(y * 32767);
        }
        t->at = (t->at + 1) % TONE_DELAY_FRAMES;
    }
}
