// SPDX-License-Identifier: GPL-3.0-or-later
#include "../probe/audio_buffer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static dswp_audio a;
static int capacity, count;
static int16_t output[16000], packet[480];
static int room(void *ctx) { (void)ctx; return capacity; }
static int emit(const int16_t *p, int n, void *ctx) {
    (void)ctx; assert(n<=capacity); assert(count+2*n<16000);
    memcpy(output+count,p,(unsigned)n*2*sizeof *p); count+=n*2; capacity-=n; return n;
}
static void push(unsigned seq,int16_t value,unsigned now) {
    for(unsigned i=0;i<480;++i) packet[i]=value;
    assert(dswp_audio_push(&a,seq,packet,240,now));
}
static void drain(unsigned now) { dswp_audio_drain(&a,now,room,emit,0); }
int main(void) {
    dswp_audio_reset(&a); push(0,10,0);
    capacity=0; drain(1); assert(count==0 && a.next==0); // no samples discarded when SDK full
    capacity=20; drain(2); assert(count==40 && a.next==0);
    capacity=1000; drain(3); assert(count==480 && a.next==1);
    for(int i=0;i<480;++i) assert(output[i]==10);
    push(2,30,4); drain(5); assert(count==480); // wait for reordered packet
    push(1,20,6); drain(6); assert(count==1440 && a.next==3);
    for(int i=480;i<960;++i) assert(output[i]==20);
    for(int i=960;i<1440;++i) assert(output[i]==30);
    assert(!dswp_audio_push(&a,1,packet,240,7)); // late copy
    push(4,50,7); drain(7); assert(a.next==3);
    capacity=1000; drain(15); assert(a.next==5 && a.missing==1);
    for(int i=1440;i<1920;++i) assert(output[i]==0); // silence holds the missing sample interval
    for(int i=1920;i<2400;++i) assert(output[i]==50);
    push(13,60,16); assert(a.overruns==1 && a.next==13);
    assert(!dswp_audio_push(&a,12,packet,240,17));
    assert(!dswp_audio_push(&a,14,packet,DSWP_AUDIO_FRAMES+1,17));
    assert(!dswp_audio_push(&a,14,packet,0,17));
    capacity=1000; drain(17); assert(a.next==14);
    dswp_audio_reset(&a); push(0xffffffffu,70,0xfffffff0u);
    capacity=1000; drain(0xfffffff1u); push(0,80,3); drain(3); assert(a.next==1);
    puts("GamePad audio: backpressure, partial writes, reorder, loss, overflow and wrap checks passed");
}
