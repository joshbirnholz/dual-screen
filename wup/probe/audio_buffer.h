// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#define DSWP_AUDIO_SLOTS 8u
#define DSWP_AUDIO_FRAMES 352u
// Keep a small, bounded reorder queue outside the SDK's playback ring. A full
// playback queue defers samples instead of throwing away part of the waveform.
typedef struct {
    uint32_t serial;
    unsigned frames, offset;
    int known;
    int16_t samples[DSWP_AUDIO_FRAMES*2];
} dswp_audio_slot;
typedef struct {
    dswp_audio_slot slot[DSWP_AUDIO_SLOTS];
    uint32_t next, newest, head_at, missing, overruns;
    unsigned last_frames;
    int synced;
} dswp_audio;
typedef int (*dswp_audio_room)(void *ctx);
typedef int (*dswp_audio_emit)(const int16_t *, int, void *ctx);
void dswp_audio_reset(dswp_audio *a);
int dswp_audio_push(dswp_audio *a, uint32_t seq, const int16_t *lr, unsigned frames, uint32_t now);
void dswp_audio_drain(dswp_audio *a, uint32_t now, dswp_audio_room room, dswp_audio_emit emit, void *ctx);
