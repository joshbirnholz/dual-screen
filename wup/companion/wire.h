// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>
#define DSWC_PROTOCOL 28
#define DSWC_DISCOVERY_PORT 47820
static inline unsigned dswc_u16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static inline uint32_t dswc_u32(const uint8_t *p) { return dswc_u16(p)|(uint32_t)dswc_u16(p+2)<<16; }
typedef struct { char device[64], game[128]; uint16_t version, port; int available; } dswc_beacon;
static inline int dswc_string(const uint8_t **p, unsigned *n, char *out, unsigned cap) {
    if (*n<2) return 0;
    unsigned len=dswc_u16(*p); *p+=2; *n-=2;
    if (len>*n) return 0;
    if (cap) { unsigned copy=len<cap-1?len:cap-1; memcpy(out,*p,copy); out[copy]=0; }
    *p+=len; *n-=len; return 1;
}
static inline int dswc_parse_beacon(const uint8_t *p, unsigned n, dswc_beacon *b) {
    if (n<6 || dswc_u32(p)!=0x48535344u) return 0;
    b->version=(uint16_t)dswc_u16(p+4); p+=6; n-=6;
    if (!dswc_string(&p,&n,b->device,sizeof b->device) ||
        !dswc_string(&p,&n,b->game,sizeof b->game) || !dswc_string(&p,&n,0,0) || n<4) return 0;
    b->port=(uint16_t)dswc_u16(p); b->available=p[3]!=0;
    return b->port!=0;
}
static inline unsigned dswc_hello(uint8_t out[64]) {
    static const char name[]="Wii U GamePad";
    const unsigned payload=4+2+2+sizeof(name)-1+4;
    memset(out,0,64); out[0]=(uint8_t)payload; out[4]=1;
    out[6]='D'; out[7]='S'; out[8]='S'; out[9]='H'; out[10]=DSWC_PROTOCOL;
    out[12]=sizeof(name)-1; memcpy(out+14,name,sizeof(name)-1);
    unsigned i=14+sizeof(name)-1;
    out[i++]=1; // Bottom screen, screen_to_wire(Bottom).
    out[i++]=0; // The hardware does not decode standard H.264.
    out[i++]=0; // No mouse pointer.
    out[i++]=1; // Private GamePad media profile.
    return payload+6;
}
