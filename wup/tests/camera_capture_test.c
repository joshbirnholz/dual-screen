#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int opens,closes,restarts,available,open_error,change_run;
static unsigned run=1,size=9000,sends,last_frame,last_run;
static int read_error;
static int wup_camera_encode_open(void) { ++opens; return open_error; }
static void wup_camera_encode_close(void) { ++closes; }
static void wup_camera_encode_restart(void) { ++restarts; ++run; }
static unsigned wup_camera_encode_starts(void) { return run; }
static int wup_camera_encode_read(void *out,int capacity) {
    assert(capacity>= (int)size); if(read_error) return read_error; if(!available) return 0; available=0;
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
static uint8_t status[DSWP_CAMERA_STATUS_SIZE];
static void send_status(const void *bytes,unsigned n,void *context) {
    assert(!context && n==sizeof status); memcpy(status,bytes,n);
}
static uint32_t value(unsigned offset) {
    return (uint32_t)status[offset]|(uint32_t)status[offset+1]<<8|
        (uint32_t)status[offset+2]<<16|(uint32_t)status[offset+3]<<24;
}
int main(void) {
    dswc_camera_tick(send_packet,&sends); assert(!sends);
    open_error=-1; dswc_camera_set(1); assert(!camera_open && !camera_bytes);
    dswc_camera_status(send_status,0);
    assert(status[0]=='c' && status[1]==1 && status[2]==1 && !status[3]);
    assert((int32_t)value(4)==-1 && value(12)==0);
    open_error=0; dswc_camera_set(1); dswc_camera_set(1); assert(opens==2 && camera_open);
    available=1; dswc_camera_tick(send_packet,&sends); assert(sends==4 && last_frame==0 && last_run==1);
    dswc_camera_tick(send_packet,&sends); assert(sends==8);
    dswc_camera_tick(send_packet,&sends); assert(sends==9 && !camera_size);
    size=10; available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==1);
    ++run; available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==0 && last_run==2);
    change_run=available=1; unsigned previous=sends; dswc_camera_tick(send_packet,&sends);
    assert(sends==previous && restarts==1);
    read_error=-1; dswc_camera_tick(send_packet,&sends);
    dswc_camera_status(send_status,0);
    assert(status[2]==1 && status[3]==1 && value(4)==0 && (int32_t)value(8)==-1);
    assert(value(12)==run && value(16)==4 && value(20)==sends);
    dswp_camera_status snapshot={0};
    snapshot.receiver=12; snapshot.received=123;
    assert(dswp_camera_status_packet(&snapshot,status,sizeof status));
    assert(snapshot.reported && snapshot.requested && snapshot.opened && snapshot.open_result==0 && snapshot.read_result==-1);
    assert(snapshot.starts==run && snapshot.captured==4 && snapshot.sent==sends);
    assert(snapshot.receiver==12 && snapshot.received==123);
    status[1]=2; assert(!dswp_camera_status_packet(&snapshot,status,sizeof status)); status[1]=1;
    status[2]=2; assert(!dswp_camera_status_packet(&snapshot,status,sizeof status)); status[2]=1;
    status[24]=1; assert(!dswp_camera_status_packet(&snapshot,status,sizeof status)); status[24]=0;
    assert(!dswp_camera_status_packet(&snapshot,status,sizeof status-1));
    dswc_camera_set(0); dswc_camera_set(0); assert(closes==1 && !camera_bytes && !camera_open);
    dswc_camera_status(send_status,0); assert(!status[2] && !status[3]);
    puts("GamePad camera capture: on-demand lifecycle, bounded fragments and encoder-run recovery passed");
}
