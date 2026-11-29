// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
typedef struct { uint32_t first; unsigned failures; } dswp_decoder_guard;
static inline int dswp_decoder_failed(dswp_decoder_guard *guard,uint32_t now) {
    if(!guard->failures || (uint32_t)(now-guard->first)>1500u) { guard->first=now; guard->failures=0; }
    return ++guard->failures>=4;
}
