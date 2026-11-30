#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int opens,closes,restarts,available,open_error,change_run;
static unsigned run=1,size=9000,sends,last_frame,last_run;
static int wup_camera_encode_open(void) { ++opens; return open_error; }
static void wup_camera_encode_close(void) { ++closes; }
static void wup_camera_encode_restart(void) { ++restarts; ++run; }
static unsigned wup_camera_encode_starts(void) { return run; }
static int wup_camera_encode_read(void *out,int capacity) {
    assert(capacity>= (int)size); if(!available) return 0; available=0;
    memset(out,0x5a,size); if(change_run) { ++run; change_run=0; } return (int)size;
}
static void dswp_put32(uint8_t *p,uint32_t v) { for(int i=0;i<4;++i) p[i]=(uint8_t)(v>>(8*i)); }
#include "../companion/camera.h"
static void send_packet(const void *bytes,unsigned n,void *context) {
    const uint8_t *p=bytes; assert(context==&sends); assert(p[0]=='C');
    assert(n>8 && n<=1032 && p[2]<p[3]);
    for(unsigned i=8;i<n;++i) assert(p[i]==0x5a);
    last_run=p[1]; last_frame=p[4]|p[5]<<8|p[6]<<16|p[7]<<24; ++sends;
}
int main(void) {
    dswc_camera_tick(send_packet,&sends); assert(!sends);
    open_error=-1; dswc_camera_set(1); assert(!camera_open && !camera_bytes);
    open_error=0; dswc_camera_set(1); dswc_camera_set(1); assert(opens==2 && camera_open);
    available=1; dswc_camera_tick(send_packet,&sends); assert(sends==4 && last_frame==0 && last_run==1);
    dswc_camera_tick(send_packet,&sends); assert(sends==8);
    dswc_camera_tick(send_packet,&sends); assert(sends==9 && !camera_size);
    size=10; available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==1);
    ++run; available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==0 && last_run==2);
    change_run=available=1; unsigned previous=sends; dswc_camera_tick(send_packet,&sends);
    assert(sends==previous && restarts==1);
    dswc_camera_set(0); dswc_camera_set(0); assert(closes==1 && !camera_bytes && !camera_open);
    puts("GamePad camera capture: on-demand lifecycle, bounded fragments and encoder-run recovery passed");
}
