/*
 * LG's own sound modes, equalizer and volume for the TV's speakers: /vendor/etc/sound.bin has what webOS sends to the chip's
 * sound engine for each of them, written down on a PC from LG's own sound library. Optical, headphones and ARC go around
 * the sound engine, in webOS too.
 *
 * All numbers little endian: "O20NSND1", then uint32 controls, states and bytes of data; the controls (struct lgse_control);
 * the volume for webOS's three curves (low, medium, high) and 0 to 100; the equalizer for its two controls, five bands and
 * -10 to 10, five numbers each; where the data of each state's controls is; the data. The controls are in the order in
 * which they have to be sent: tables, then what switches them on.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LGSE_FILE "/vendor/etc/sound.bin"
#define LGSE_MAGIC "O20NSND1"
#define LGSE_BANDS 5
#define LGSE_EQ_MAX 10
#define LGSE_BLOCK 512 /* bytes of the biggest control */
#define LGSE_CONTROLS 64
#define LGSE_STATES 14
#define LGSE_FILE_MAX 262144
#define LGSE_VOLUME_MAX 100
#define LGSE_VOLUME_FULL 0x7f00 /* the high byte is dB, the low one sixteenths of a dB, 0 to 15 */
enum lgse_curve { LGSE_LOW, LGSE_MEDIUM /* webOS's own choice */, LGSE_HIGH };

struct lgse_control {
    char name[36];
    uint8_t block; /* the nth control of that name */
    uint8_t is_int;
    uint16_t values;
};

struct lgse_tables {
    uint8_t* file; /* NULL: nothing there */
    const struct lgse_control* control;
    const uint32_t* gain;
    const int32_t* eq;
    const uint32_t* at;
    const uint8_t* data;
    int controls;
};

/* From the app: "standard,0,1,2,0,0,-3,0": mode, virtual surround, auto volume, equalizer. As in webOS the equalizer and the
 * virtual surround are only for the standard mode. */
struct lgse_mode {
    char name[12];
    int surround, automatic, eq[LGSE_BANDS];
};

static inline int lgse_state(const struct lgse_mode* m) {
    static const char* const names[] = {"standard", "", "movie", "news", "sports", "music", "game"};
    for (int i = 0; i < LGSE_STATES / 2; i++)
        if (!strcmp(m->name, names[i])) return 2 * (i + (i == 0 && m->surround)) + m->automatic;
    return -1;
}

static inline bool lgse_parse_mode(const char* text, struct lgse_mode* mode) {
    struct lgse_mode m;
    int end = 0;
    bool eq = false;
    memset(&m, 0, sizeof(m));
    if (sscanf(text, "%11[a-z],%d,%d,%d,%d,%d,%d,%d%n", m.name, &m.surround, &m.automatic, &m.eq[0], &m.eq[1], &m.eq[2], &m.eq[3],
               &m.eq[4], &end) != 8 || text[end]) return false;
    if (m.surround < 0 || m.surround > 1 || m.automatic < 0 || m.automatic > 1) return false;
    for (int i = 0; i < LGSE_BANDS; i++) {
        if (m.eq[i] < -LGSE_EQ_MAX || m.eq[i] > LGSE_EQ_MAX) return false;
        eq |= m.eq[i] != 0;
    }
    if (lgse_state(&m) < 0 || (strcmp(m.name, "standard") && (eq || m.surround))) return false;
    *mode = m;
    return true;
}

static inline size_t lgse_size(const struct lgse_control* c) { return c->values * (c->is_int ? sizeof(int32_t) : 1); }

/* Everything or nothing */
static inline bool lgse_read(const char* path, struct lgse_tables* t) {
    uint32_t head[3];
    size_t size, need;
    FILE* f = fopen(path, "re");

    memset(t, 0, sizeof(*t));
    if (!f) return false;
    uint8_t* b = calloc(1, LGSE_FILE_MAX + 1);
    size = b ? fread(b, 1, LGSE_FILE_MAX + 1, f) : 0;
    fclose(f);
    if (size < 20 || size > LGSE_FILE_MAX || memcmp(b, LGSE_MAGIC, 8)) goto wrong;
    memcpy(head, b + 8, sizeof(head));
    if (!head[0] || head[0] > LGSE_CONTROLS || head[1] != LGSE_STATES || head[2] > LGSE_FILE_MAX) goto wrong;
    need = 20 + head[0] * sizeof(struct lgse_control);
    t->control = (const struct lgse_control*)(b + 20);
    t->gain = (const uint32_t*)(b + need);
    need += 3 * (LGSE_VOLUME_MAX + 1) * 4;
    t->eq = (const int32_t*)(b + need);
    need += 2 * LGSE_BANDS * (2 * LGSE_EQ_MAX + 1) * 5 * 4;
    t->at = (const uint32_t*)(b + need);
    need += head[0] * LGSE_STATES * 4;
    t->data = b + need;
    if (size != need + head[2]) goto wrong;
    for (uint32_t i = 0; i < head[0]; i++) {
        const struct lgse_control* c = &t->control[i];
        if (!memchr(c->name, 0, sizeof(c->name)) || strncmp(c->name, "LGSE ", 5) || !strcmp(c->name, "LGSE Var Fn009")) goto wrong;
        if (c->block > 3 || !c->values || lgse_size(c) > LGSE_BLOCK) goto wrong;
        for (int s = 0; s < LGSE_STATES; s++) {
            uint32_t at = t->at[s * head[0] + i];
            if (at % 4 || at > head[2] || head[2] - at < lgse_size(c)) goto wrong;
        }
    }
    for (int i = 0; i < 3 * (LGSE_VOLUME_MAX + 1); i++)
        if (t->gain[i] > LGSE_VOLUME_FULL || (t->gain[i] & 0xff) > 15) goto wrong;
    t->controls = head[0];
    t->file = b;
    return true;
wrong:
    free(b);
    memset(t, 0, sizeof(*t));
    return false;
}

static inline bool lgse_parse_curve(const char* text, int* curve) {
    static const char* const names[] = {"low", "medium", "high"};
    for (int i = LGSE_LOW; i <= LGSE_HIGH; i++) {
        if (strcmp(text, names[i])) continue;
        *curve = i;
        return true;
    }
    return false;
}

/* webOS's volume, LGSE_VOLUME_FULL for the full sound. Without the file half a dB for each step. */
static inline uint32_t lgse_gain(const struct lgse_tables* t, int curve, int volume) {
    if (volume <= 0) return 0;
    if (volume > LGSE_VOLUME_MAX) volume = LGSE_VOLUME_MAX;
    if (t->file) return t->gain[curve * (LGSE_VOLUME_MAX + 1) + volume];
    int below = LGSE_VOLUME_MAX - volume; /* half dBs */
    return LGSE_VOLUME_FULL - (below + 1) / 2 * 256 + below % 2 * 8;
}

/* dB, 0 for the full sound */
static inline double lgse_db(uint32_t gain) { return (int)(gain >> 8) - (LGSE_VOLUME_FULL >> 8) + (gain & 0xff) / 16.0; }

/* What one control gets, lgse_size() bytes */
static inline void lgse_value(const struct lgse_tables* t, const struct lgse_mode* m, int control, void* value) {
    const struct lgse_control* c = &t->control[control];
    int which = !strcmp(c->name, "LGSE Var Fn004") ? 0 : !strcmp(c->name, "LGSE Var Fn004_1") ? 1 : -1;
    memcpy(value, t->data + t->at[lgse_state(m) * t->controls + control], lgse_size(c));
    if (which < 0 || strcmp(m->name, "standard") || lgse_size(c) != LGSE_BANDS * 5 * 4) return;
    for (int i = 0; i < LGSE_BANDS; i++)
        memcpy((uint8_t*)value + i * 20, t->eq + ((which * LGSE_BANDS + i) * (2 * LGSE_EQ_MAX + 1) + m->eq[i] + LGSE_EQ_MAX) * 5, 20);
}
