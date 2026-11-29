// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "wire.h"
#define DSWC_ICON_BYTES 18000
#define DSWC_ICON_SIDE 64
typedef struct {
    uint32_t id, total, pieces;
    uint16_t width,height,count;
    int ready;
    uint8_t compressed[DSWC_ICON_BYTES];
    uint16_t pixels[DSWC_ICON_SIDE*DSWC_ICON_SIDE];
} dswc_icon;
static uint8_t icon_rgba[DSWC_ICON_SIDE*DSWC_ICON_SIDE*4];
static inline uint32_t dswc_crc32(const uint8_t *p,unsigned n) {
    uint32_t crc=~0u;
    while(n--) { crc^=*p++; for(int j=0;j<8;++j) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u); }
    return ~crc;
}
static inline int dswc_icon_piece(dswc_icon *icon,const uint8_t *p,unsigned n) {
    if (n<26 || dswc_u32(p)!=0x49535344u || dswc_u16(p+4)!=DSWC_PROTOCOL) return 0;
    unsigned w=dswc_u16(p+12),h=dswc_u16(p+14),index=dswc_u16(p+16),count=dswc_u16(p+18);
    unsigned total=dswc_u32(p+20),len=dswc_u16(p+24),off=index*1200;
    if (!w || !h || w>64 || h>64 || !total || total>DSWC_ICON_BYTES ||
        count!=(total+1199)/1200 || index>=count || len!=((total-off)<1200?total-off:1200) || n!=26+len) return 0;
    uint32_t id=dswc_u32(p+8);
    if (icon->id!=id || icon->width!=w || icon->height!=h || icon->total!=total || icon->count!=count) {
        memset(icon,0,sizeof *icon); icon->id=id; icon->width=w; icon->height=h; icon->total=total; icon->count=count;
    }
    if (icon->ready) return 0;
    memcpy(icon->compressed+off,p+26,len); icon->pieces|=1u<<index;
    if (icon->pieces!=((1u<<count)-1) || total<6) return 0;
    if (dswc_crc32(icon->compressed,total)!=id || (icon->compressed[0]&15)!=8 ||
        ((unsigned)icon->compressed[0]*256+icon->compressed[1])%31 || (icon->compressed[1]&32)) return 0;
    unsigned size=w*h*4;
    if (wup_inflate(icon_rgba,&size,icon->compressed+2,total-6) || size!=w*h*4) return 0;
    unsigned a=1,b=0;
    for (unsigned i=0;i<size;++i) { a=(a+icon_rgba[i])%65521; b=(b+a)%65521; }
    const uint8_t *end=icon->compressed+total-4;
    if (((b<<16)|a)!=((uint32_t)end[0]<<24|(uint32_t)end[1]<<16|(uint32_t)end[2]<<8|end[3])) return 0;
    for(unsigned y=0;y<h;++y) for(unsigned x=0;x<w;++x) {
        const uint8_t *c=icon_rgba+(y*w+x)*4;
        unsigned alpha=c[3];
        icon->pixels[y*w+x]=RGB((c[0]*alpha+13*(255-alpha))/255,
            (c[1]*alpha+15*(255-alpha))/255,(c[2]*alpha+23*(255-alpha))/255);
    }
    icon->ready=1; return 1;
}
