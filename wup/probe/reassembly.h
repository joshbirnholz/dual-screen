// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>
#define DSWP_PIECE 1400u
#define DSWP_FRAME_MAX (150u * 1024u)
#define DSWP_SLOTS 4u
// Fixed storage: no allocations from network-controlled lengths.
typedef struct {
    uint32_t serial, length, pieces, count, got[4], received_at, requested_at;
    int known, key;
    uint8_t data[DSWP_FRAME_MAX];
} dswp_slot;
typedef struct {
    dswp_slot slot[DSWP_SLOTS];
    uint32_t next, newest, head_at, frames, lost, repairs;
    int synced, need_key;
} dswp_receiver;
// feed: 0 accepted, 1 wait (decoder full), -1 invalid; repair: UDP 'N' packet.
typedef int (*dswp_feed)(const void *, unsigned, int, void *);
typedef void (*dswp_send)(const void *, unsigned, void *);
void dswp_reset(dswp_receiver *r);
int dswp_packet(dswp_receiver *r, const uint8_t *p, size_t n, uint32_t now);
void dswp_tick(dswp_receiver *r, uint32_t now, dswp_feed feed, dswp_send repair, void *ctx);
static inline uint32_t dswp_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static inline void dswp_put32(uint8_t *p, uint32_t v) {
    for (int i=0; i<4; ++i) p[i]=(uint8_t)(v>>(8*i));
}
