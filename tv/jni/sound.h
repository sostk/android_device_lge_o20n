/* Decodes the sound of TV channels to 16 bit stereo: MPEG layer 2, Dolby Digital (Plus) and AAC. Android has no decoder for the first two. */
#pragma once
#include <stdint.h>

struct sound;
enum { SOUND_MP2, SOUND_AC3, SOUND_EAC3, SOUND_AAC, SOUND_LATM };

struct sound *sound_open(int codec);
void sound_close(struct sound *s);
/* forgets what came before, for a jump */
void sound_reset(struct sound *s);
/* The content of one packet with its time (1/90000 s, -1: none). out gets up to max samples of two channels each. Returns how many,
 * *rate is their rate and *start the time of the first one: it can come from the packet before */
int sound_decode(struct sound *s, const uint8_t *data, int size, int64_t pts, int16_t *out, int max, int *rate, int64_t *start);
