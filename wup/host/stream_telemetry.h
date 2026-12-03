// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "../camera_wire.h"
/* Module ABI 7 camera(..., -4); never starts capture. Fixed-size snapshot. */
typedef struct {
    uint32_t sequence,receiver,values[14];
    uint32_t video_send_gap_us,audio_send_gap_us,decoder_aborting;
} dswp_stream_status;
static inline int dswp_stream_status_packet(dswp_stream_status *s,const uint8_t *p,unsigned n) {
    if(n==52 && p[0]=='T' && p[1]==1 && p[2]<=1 && !p[3]) {
        s->decoder_aborting=p[2]; return 1;
    }
    if(n!=60 || p[0]!='D' || p[1]<5 || p[1]>8 || p[2] || p[3]) return 0;
    for(unsigned i=0;i<14;++i) s->values[i]=dswp_camera_status_u32(p+4+i*4);
    ++s->sequence; return 1;
}
