// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>
#include "nfc_wire.h"
#define DSWN_WRITE_RECEIVER 12u
#define DSWN_WRITE_PACKET (8u+2u*DSWN_BYTES)
enum { DSWN_WRITE_IDLE,DSWN_WRITE_WAIT_TAG,DSWN_WRITE_WORKING,DSWN_WRITE_VERIFIED,DSWN_WRITE_FAILED,
       DSWN_WRITE_WRONG_TAG,DSWN_WRITE_AUTH_FAILED,DSWN_WRITE_CHANGED,DSWN_WRITE_CANCELLED };
static inline int dswn_write_terminal(int status) {
    return status==DSWN_WRITE_VERIFIED || status==DSWN_WRITE_FAILED || status==DSWN_WRITE_AUTH_FAILED || status==DSWN_WRITE_CHANGED || status==DSWN_WRITE_CANCELLED;
}
static inline int dswn_writable(unsigned page) { return (page>=4 && page<=12) || (page>=32 && page<=129); }
static inline void dswn_uid(const uint8_t *data,uint8_t uid[7]) {
    uid[0]=data[0]; uid[1]=data[1]; uid[2]=data[2]; for(unsigned i=3;i<7;++i) uid[i]=data[i+1];
}
static inline int dswn_standard(const uint8_t *d) {
    static const uint8_t config[]={1,0,15,0xbd,0,0,0,4,0x5f,0,0,0};
    return d[0]==4 && d[3]==(uint8_t)(d[0]^d[1]^d[2]^0x88) && d[8]==(uint8_t)(d[4]^d[5]^d[6]^d[7]) &&
        d[10]==15 && d[11]==0xe0 && d[12]==0xf1 && d[13]==0x10 && d[14]==0xff && d[15]==0xee && d[16]==0xa5 &&
        !memcmp(d+520,config,sizeof config);
}
static inline int dswn_write_allowed(const uint8_t *before,const uint8_t *after) {
    if(!dswn_standard(before) || !dswn_standard(after)) return 0;
    for(unsigned page=0;page<133;++page) if(!dswn_writable(page) && memcmp(before+page*4,after+page*4,4)) return 0;
    return 1;
}
static inline int dswn_write_resumable(const uint8_t *before,const uint8_t *after,const uint8_t *current) {
    if(!dswn_write_allowed(before,after) || !dswn_standard(current)) return 0;
    for(unsigned page=0;page<133;++page) {
        const uint8_t *c=current+page*4,*b=before+page*4,*a=after+page*4;
        if(memcmp(c,b,4) && (!dswn_writable(page) || memcmp(c,a,4))) return 0;
    }
    return 1;
}
static inline unsigned dswn_write_page(unsigned index) {
    // Data first, then its HMAC, settings and finally the header/counter.
    return index<90?40+index:index<98?32+index-90:index<106?5+index-98:4;
}
static inline void dswn_password(const uint8_t uid[7],uint8_t command[5]) {
    command[0]=0x1b; command[1]=0xaa^uid[1]^uid[3]; command[2]=0x55^uid[2]^uid[4];
    command[3]=0xaa^uid[3]^uid[5]; command[4]=0x55^uid[4]^uid[6];
}
