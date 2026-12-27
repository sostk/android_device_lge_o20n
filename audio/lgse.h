/*
 * LG's own sound modes for the TV's speakers: the tables webOS loads into the chip's sound engine, one file for each mode in
 * /vendor/etc/lgse. A line is "control|block|hex bytes", a table over 512 bytes has several blocks, which are controls of the
 * same name. Optical, headphones and ARC go around the sound engine.
 *
 * Off until persist.vendor.o20n.lgsound is 1. What was loaded stays in the chip until the next start.
 * webOS also sends the sound through Dolby's or LG's AI processing, this doesn't.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LGSE_BANDS 5
#define LGSE_BLOCK 512
#define LGSE_LINE (LGSE_BLOCK * 2 + 64)
#define LGSE_ENTRIES 64

struct lgse_entry {
    char name[32];
    int block;
    size_t size;
    uint8_t data[LGSE_BLOCK];
};

/* From the app: "movie,4,1,0,2,2": the mode, and the bands it uses in its place where LG's tables don't reach */
struct lgse_mode {
    char name[12];
    int usual[LGSE_BANDS];
};

static inline bool lgse_parse_mode(const char* text, struct lgse_mode* mode) {
    static const char* const names[] = {"standard", "movie", "news", "sports", "music", "game"};
    struct lgse_mode m;
    int end = 0;
    memset(&m, 0, sizeof(m));
    if (sscanf(text, "%11[a-z],%d,%d,%d,%d,%d%n", m.name, &m.usual[0], &m.usual[1], &m.usual[2], &m.usual[3], &m.usual[4],
               &end) != 6 || text[end]) return false;
    for (int i = 0; i < LGSE_BANDS; i++)
        if (m.usual[i] < -10 || m.usual[i] > 10) return false;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(m.name, names[i])) continue;
        *mode = m;
        return true;
    }
    return false;
}

static inline int lgse_digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static inline bool lgse_parse_line(const char* line, struct lgse_entry* e) {
    int at = 0;
    if (sscanf(line, "%31[^|]|%d|%n", e->name, &e->block, &at) != 2 || !at || e->block < 0 || e->block > 3) return false;
    if (strncmp(e->name, "LGSE Init Fn", 12) && strncmp(e->name, "LGSE Var Fn", 11)) return false;
    if (!strcmp(e->name, "LGSE Var Fn009")) return false; /* the volume is audio_hw.c's */
    for (e->size = 0; e->size < LGSE_BLOCK; e->size++) {
        int high = lgse_digit(line[at]), low = high < 0 ? -1 : lgse_digit(line[at + 1]);
        if (low < 0) break;
        e->data[e->size] = high << 4 | low;
        at += 2;
    }
    return e->size && e->size % 4 == 0 && (line[at] == '\n' || !line[at]);
}

/* Everything or nothing: how many entries, or -1. The caller has room for LGSE_ENTRIES. */
static inline int lgse_read(const char* path, struct lgse_entry* entries) {
    char line[LGSE_LINE];
    int n = 0;
    FILE* f = fopen(path, "re");
    if (!f) return -1;
    while (n >= 0 && fgets(line, sizeof(line), f)) n = n < LGSE_ENTRIES && lgse_parse_line(line, &entries[n]) ? n + 1 : -1;
    if (ferror(f)) n = -1;
    fclose(f);
    return n ? n : -1;
}
