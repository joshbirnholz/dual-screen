// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#define DSWP_DECODER_TELEMETRY_SIZE 52u
static inline unsigned dswp_decoder_telemetry(uint8_t out[DSWP_DECODER_TELEMETRY_SIZE],unsigned aborting,const uint32_t values[12]) {
    out[0]='T'; out[1]=1; out[2]=(uint8_t)aborting; out[3]=0;
    for(unsigned i=0;i<12;++i) for(unsigned j=0;j<4;++j) out[4+i*4+j]=(uint8_t)(values[i]>>(8*j));
    return DSWP_DECODER_TELEMETRY_SIZE;
}
