// SPDX-License-Identifier: GPL-3.0-or-later
// H.264 reconstruction follows ravensclawx/wup-cemu d709d344's wupstream_camera:
// 640x480 Main/CABAC, QP32, constrained intra prediction and deblocking enabled.
#pragma once
#include <stdint.h>
#include <string.h>
#include "../camera_wire.h"
#define DSWP_CAMERA_QUEUE 4
struct dswp_camera_raw { uint8_t bytes[DSWP_CAMERA_MAX]; unsigned size; int key; };
typedef struct {
    uint8_t assembly[DSWP_CAMERA_MAX];
    struct dswp_camera_raw frames[DSWP_CAMERA_QUEUE];
    uint64_t parts;
    uint32_t frame,expected;
    unsigned count,size,read,queued,frame_num,idr;
    int assembling_run,run,waiting,restart;
} dswp_camera_rx;
static inline uint32_t dswp_camera_u32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static inline void dswp_camera_reset(dswp_camera_rx *r) {
    memset(r,0,sizeof *r); r->run=r->assembling_run=-1;
}
static inline void dswp_camera_recover(dswp_camera_rx *r) {
    r->waiting=r->restart=1; r->queued=r->read=0; r->parts=0; r->count=0;
}
static inline void dswp_camera_packet(dswp_camera_rx *r,const uint8_t *p,unsigned n) {
    if(n<9 || n>8+DSWP_CAMERA_FRAGMENT || p[0]!='C' || !p[3] || p[3]>64 || p[2]>=p[3] ||
       (p[2]+1u<p[3] && n!=8+DSWP_CAMERA_FRAGMENT)) return;
    uint32_t frame=dswp_camera_u32(p+4); int run=p[1];
    if(r->run>=0 && run!=r->run && (uint8_t)(run-r->run)>=128) return;
    if(run==r->run && (int32_t)(frame-r->expected)<0) return; // late/duplicate completed frame
    if(r->assembling_run!=run || r->frame!=frame || r->count!=p[3]) {
        r->assembling_run=run; r->frame=frame; r->count=p[3]; r->parts=0; r->size=0;
    }
    memcpy(r->assembly+p[2]*DSWP_CAMERA_FRAGMENT,p+8,n-8);
    r->parts|=UINT64_C(1)<<p[2];
    if(p[2]+1u==p[3]) r->size=p[2]*DSWP_CAMERA_FRAGMENT+n-8;
    if(r->parts!=(p[3]==64?UINT64_MAX:(UINT64_C(1)<<p[3])-1) || !r->size) return;
    r->parts=0;
    if(run!=r->run) {
        if(frame) { r->restart=1; return; }
        r->run=run; r->expected=0; r->waiting=r->restart=0; r->queued=r->read=0;
    }
    if(frame!=r->expected || r->queued==DSWP_CAMERA_QUEUE) { dswp_camera_recover(r); return; }
    if(r->waiting) return;
    struct dswp_camera_raw *out=&r->frames[(r->read+r->queued++)%DSWP_CAMERA_QUEUE];
    memcpy(out->bytes,r->assembly,r->size); out->size=r->size; out->key=frame==0; r->expected=frame+1;
}
typedef struct { uint8_t bytes[8]; unsigned bits; } dswp_camera_bits;
static inline void dswp_camera_putbits(dswp_camera_bits *b,unsigned n,unsigned value) {
    for(unsigned i=n;i;--i,++b->bits) if((value>>(i-1))&1u) b->bytes[b->bits/8]|=(uint8_t)(128u>>(b->bits%8));
}
static inline void dswp_camera_ue(dswp_camera_bits *b,unsigned v) {
    unsigned n=0; for(unsigned t=v+1;t>1;t>>=1) ++n;
    dswp_camera_putbits(b,n,0); dswp_camera_putbits(b,n+1,v+1);
}
static inline int dswp_camera_read(dswp_camera_rx *r,uint8_t *out,unsigned capacity) {
    static const uint8_t sets[]={0,0,0,1,0x67,0x4d,0,0x1f,0xda,2,0x80,0xf6,0x40,0,0,0,1,0x68,0xee,6,0x7a};
    if(!r->queued) return 0;
    struct dswp_camera_raw *f=&r->frames[r->read];
    if(!out || capacity<sizeof sets+5+(f->size+8)*3/2) { dswp_camera_recover(r); return 0; }
    if(f->key) { r->frame_num=0; ++r->idr; }
    dswp_camera_bits h={{0},0};
    dswp_camera_ue(&h,0); dswp_camera_ue(&h,f->key?7:5); dswp_camera_ue(&h,0); dswp_camera_putbits(&h,4,r->frame_num&15);
    if(f->key) { dswp_camera_ue(&h,r->idr&1); dswp_camera_putbits(&h,2,0); }
    else { dswp_camera_putbits(&h,3,0); dswp_camera_ue(&h,0); }
    for(int i=0;i<4;++i) dswp_camera_ue(&h,0);
    while(h.bits%8) dswp_camera_putbits(&h,1,1);
    memcpy(out,sets,sizeof sets); unsigned n=sizeof sets,z=0;
    out[n++]=0; out[n++]=0; out[n++]=0; out[n++]=1; out[n++]=f->key?0x65:0x61;
    for(unsigned i=0;i<h.bits/8+f->size;++i) {
        uint8_t c=i<h.bits/8?h.bytes[i]:f->bytes[i-h.bits/8];
        if(z>=2 && c<=3) { out[n++]=3; z=0; }
        out[n++]=c; z=c?0:z+1;
    }
    ++r->frame_num; r->read=(r->read+1)%DSWP_CAMERA_QUEUE; --r->queued;
    return (int)n;
}
