// SPDX-License-Identifier: GPL-3.0-or-later
#include "../probe/reassembly.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static dswp_receiver r;
static unsigned feeds, nacks, last_size; static int blocked, failed, last_key;
static uint8_t received[DSWP_FRAME_MAX], repair_packet[324];
static int feed(const void *p,unsigned n,int key,void *ctx) {
    (void)ctx; if (blocked) return 1; if (failed) return -1;
    ++feeds; last_size=n; last_key=key; memcpy(received,p,n); return 0;
}
static void repair(const void *p,unsigned n,void *ctx) {
    (void)ctx; ++nacks; assert(n<=sizeof repair_packet); memcpy(repair_packet,p,n);
}
static void fresh(void) {
    memset(&r,0,sizeof r); dswp_reset(&r); feeds=nacks=0; blocked=failed=0;
}
static unsigned make(uint8_t *p,uint32_t serial,int key,unsigned off,unsigned total) {
    memset(p,0,16); p[0]='V'; p[1]=(uint8_t)key;
    dswp_put32(p+4,serial); dswp_put32(p+8,off); dswp_put32(p+12,total);
    unsigned n=total-off; if(n>DSWP_PIECE) n=DSWP_PIECE;
    memset(p+16,(int)(off/DSWP_PIECE+1),n); return 16+n;
}
static void tick(unsigned now) { dswp_tick(&r,now,feed,repair,0); }
int main(void) {
    uint8_t p[16+DSWP_PIECE]; unsigned n;
    fresh(); n=make(p,0,0,0,32); assert(!dswp_packet(&r,p,n,1)); assert(r.need_key);
    n=make(p,0,1,0,3000); assert(dswp_packet(&r,p,n,1));
    assert(dswp_packet(&r,p,n,2)); assert(r.slot[0].count==1); // duplicates
    n=make(p,0,1,2800,3000); assert(dswp_packet(&r,p,n,3)); tick(10);
    assert(feeds==0 && nacks==1 && repair_packet[8]==1); // missing middle
    n=make(p,0,1,1400,3000); assert(dswp_packet(&r,p,n,11)); tick(11);
    assert(feeds==1 && last_size==3000 && last_key && !r.need_key);
    assert(received[0]==1 && received[1400]==2 && received[2800]==3);
    assert(!dswp_packet(&r,p,n,12)); // late frame
    // Two future frames arrive out of order; neither is presented early.
    n=make(p,2,0,0,20); assert(dswp_packet(&r,p,n,13)); tick(20);
    assert(feeds==1 && repair_packet[8]==255 && repair_packet[9]==255);
    n=make(p,1,0,0,20); assert(dswp_packet(&r,p,n,21)); tick(21); assert(feeds==3);
    // Hold complete frames while the hardware queue is full.
    blocked=1; n=make(p,3,0,0,20); assert(dswp_packet(&r,p,n,22)); tick(23); assert(feeds==3);
    blocked=0; tick(24); assert(feeds==4);
    // Conflicting metadata and malformed fragment lengths cannot overwrite a frame.
    n=make(p,4,0,0,3000); assert(dswp_packet(&r,p,n,25));
    dswp_put32(p+12,2999); assert(!dswp_packet(&r,p,n,26));
    dswp_put32(p+12,3000); assert(!dswp_packet(&r,p,n-1,26));
    dswp_put32(p+8,1); assert(!dswp_packet(&r,p,n,26));
    dswp_put32(p+8,0); dswp_put32(p+12,DSWP_FRAME_MAX+1); assert(!dswp_packet(&r,p,n,26));
    tick(80); assert(r.need_key && !r.synced); // lost reference invalidates the chain
    n=make(p,5,0,0,20); assert(!dswp_packet(&r,p,n,81));
    n=make(p,7,1,0,20); assert(dswp_packet(&r,p,n,82)); tick(82); assert(feeds==5 && !r.need_key);
    failed=1; n=make(p,8,0,0,20); assert(dswp_packet(&r,p,n,83)); tick(83); assert(r.need_key && !r.synced);
    // Sequence and deadline arithmetic survive wraparound.
    fresh(); n=make(p,0xffffffffu,1,0,20); assert(dswp_packet(&r,p,n,0xfffffff0u)); tick(0xfffffff0u);
    n=make(p,0,0,0,20); assert(dswp_packet(&r,p,n,2)); tick(2); assert(feeds==2);
    // Furthest supported frame is bounded; going beyond it requests a keyframe.
    n=make(p,5,0,0,20); assert(!dswp_packet(&r,p,n,3)); assert(r.need_key && !r.synced);
    // Every possible datagram truncation, and all out-of-range lengths.
    fresh(); n=make(p,1,1,0,1400);
    for(unsigned i=0;i<n;++i) assert(!dswp_packet(&r,p,i,0));
    assert(!dswp_packet(&r,p,sizeof p+1,0));
    puts("GamePad reassembly: all checks passed"); return 0;
}
