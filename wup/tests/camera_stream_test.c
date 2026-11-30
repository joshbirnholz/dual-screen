#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "../host/camera_stream.h"
static dswp_camera_rx rx;
static void part(unsigned run,uint32_t frame,unsigned index,unsigned count,unsigned bytes) {
    uint8_t p[1032]={'C',(uint8_t)run,(uint8_t)index,(uint8_t)count};
    for(int i=0;i<4;++i) p[4+i]=(uint8_t)(frame>>(8*i));
    memset(p+8,0,bytes); dswp_camera_packet(&rx,p,bytes+8);
}
int main(void) {
    uint8_t out[100000]; dswp_camera_reset(&rx);
    part(1,0,1,2,9); part(1,0,0,2,1024); // out of order, complete keyframe
    assert(rx.queued==1); int n=dswp_camera_read(&rx,out,sizeof out);
    assert(n>1033 && out[4]==0x67 && out[25]==0x65); // SPS and IDR; escaped zeros
    part(1,0,0,2,1024); part(1,0,1,2,9); assert(!rx.queued && !rx.restart); // duplicate
    part(1,1,0,1,7); assert(dswp_camera_read(&rx,out,sizeof out)>0 && out[25]==0x61);
    part(1,3,0,1,7); assert(rx.restart && !rx.queued); // dropped dependent frame
    part(1,4,0,1,7); assert(!rx.queued);
    part(2,0,0,1,7); assert(!rx.restart && dswp_camera_read(&rx,out,sizeof out)>0 && out[25]==0x65);
    part(1,0,0,1,7); assert(!rx.queued); // delayed frame from the previous run
    for(unsigned i=1;i<7;++i) part(2,i,0,1,7);
    assert(rx.restart && !rx.queued); // slow consumer cannot retain an unbounded chain
    part(3,0,0,1,7); assert(!dswp_camera_read(&rx,out,1) && rx.restart);
    dswp_camera_reset(&rx); part(4,0,0,2,2); assert(!rx.queued); // truncated middle fragment
    part(4,0,63,64,1024); part(4,0,64,64,1024); assert(!rx.queued);
    puts("GamePad camera: ordered H.264 reconstruction, duplication, loss recovery and bounded backlog passed");
}
