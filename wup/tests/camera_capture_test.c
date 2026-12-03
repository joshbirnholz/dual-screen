#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int opens,closes,restarts,available,open_error,room=16,refuse;
static unsigned run=1,size=9000,sends,last_frame,last_run,last_part,reads;
static uint8_t capture_byte=0x5a;
static int wup_camera_encode_open(void) { ++opens; return open_error; }
static void wup_camera_encode_close(void) { ++closes; }
static void wup_camera_encode_restart(void) { ++restarts; ++run; }
static unsigned wup_camera_encode_starts(void) { return run; }
static int wup_net_tx_room(void) { return room; }
static int wup_camera_encode_read(void *out,int capacity) {
    assert(capacity>=(int)size); if(!available) return 0; --available; ++reads;
    memset(out,capture_byte,size); return (int)size;
}
static void dswp_put32(uint8_t *p,uint32_t v) { for(int i=0;i<4;++i) p[i]=(uint8_t)(v>>(8*i)); }
#define DSWC_CAMERA_REPORT_PATH "build/tests/camera-report.txt"
#include "../companion/camera.h"
#include "../host/stream_telemetry.h"
static int send_packet(const void *bytes,unsigned n,void *context) {
    const uint8_t *p=bytes; assert(context==&sends); assert(p[0]=='C');
    assert(n>8 && n<=1032 && p[2]<p[3]);
    if(refuse) { --refuse; return -1; }
    for(unsigned i=8;i<n;++i) assert(p[i]==capture_byte);
    last_run=p[1]; last_part=p[2]; last_frame=p[4]|p[5]<<8|p[6]<<16|p[7]<<24; ++sends;
    return 0;
}
static dswp_camera_status camera_status;
static void send_status(const void *bytes,unsigned n,void *context) {
    assert(!context); assert(dswp_camera_status_packet(&camera_status,bytes,n));
}
int main(void) {
    dswp_stream_status stream={0}; uint8_t telemetry[60]={'D',8,0,0};
    for(unsigned i=0;i<14;++i) dswp_put32(telemetry+4+i*4,100+i);
    assert(dswp_stream_status_packet(&stream,telemetry,sizeof telemetry));
    assert(stream.sequence==1 && stream.values[0]==100 && stream.values[13]==113);
    assert(!dswp_stream_status_packet(&stream,telemetry,59) && stream.sequence==1);
    telemetry[1]=9; assert(!dswp_stream_status_packet(&stream,telemetry,60));
    uint8_t ending[52]={'T',1,1,0};
    assert(dswp_stream_status_packet(&stream,ending,sizeof ending) && stream.decoder_aborting);
    ending[2]=2; assert(!dswp_stream_status_packet(&stream,ending,sizeof ending));
    dswc_camera_tick(send_packet,&sends); assert(!sends);
    open_error=-1; dswc_camera_set(1); assert(!camera_open && !camera_bytes && !camera_spare);
    assert(!dswc_camera_owns_scratch);
    dswc_camera_status(send_status,0);
    assert(camera_status.reported && camera_status.requested && !camera_status.opened && camera_status.open_result==-1);
    open_error=0; dswc_camera_set(1); dswc_camera_set(1); assert(opens==2 && camera_open);
    assert(dswc_camera_owns_scratch && camera_bytes==dswc_session_scratch.camera[0] && camera_spare==dswc_session_scratch.camera[1]);
    // A 9000-byte frame: 9 parts, at most 4 a tick.
    available=1; dswc_camera_tick(send_packet,&sends); assert(sends==4 && last_frame==0 && last_run==1);
    // The encoder is drained even while a frame is going out: the frame that
    // ends meanwhile is dropped and its number skipped.
    available=1; dswc_camera_tick(send_packet,&sends); assert(reads==2 && sends==8 && last_frame==0);
    dswc_camera_tick(send_packet,&sends); assert(sends==9 && !camera_size);
    size=10; available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==2);
    // No room in the radio's queue: nothing goes out until there is.
    size=3000; available=1; room=DSWC_CAMERA_ROOM; dswc_camera_tick(send_packet,&sends); assert(sends==10 && camera_size);
    room=16; dswc_camera_tick(send_packet,&sends); assert(sends==13 && !camera_size && last_frame==3);
    // A part the socket refuses goes again next tick, not skipped.
    available=1; refuse=1; dswc_camera_tick(send_packet,&sends); assert(sends==13 && camera_sent==0);
    dswc_camera_tick(send_packet,&sends); assert(sends==16 && last_part==2 && last_frame==4);
    // A new encoder start numbers its frames from 0.
    ++run; available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==0 && last_run==2);
    // The host asks for a restart: the half-sent frame is abandoned.
    available=1; size=9000; dswc_camera_tick(send_packet,&sends); assert(camera_size);
    dswc_camera_restart(); assert(restarts==1 && !camera_size);
    available=1; dswc_camera_tick(send_packet,&sends); assert(last_frame==0 && last_run==3);
    // A kernel/decoder restart during a partially sent frame must replace
    // that old frame with the new run's keyframe, retaining its actual bytes.
    ++run; size=10; capture_byte=0xa6; available=1;
    unsigned previous=sends; dswc_camera_tick(send_packet,&sends);
    assert(sends==previous+1 && last_frame==0 && last_run==4 && last_part==0 && !camera_size);
    // The buffers can swap in either direction on successive implicit restarts.
    size=9000; available=1; dswc_camera_tick(send_packet,&sends); assert(camera_size);
    ++run; size=10; capture_byte=0x3c; available=1;
    previous=sends; dswc_camera_tick(send_packet,&sends);
    assert(sends==previous+1 && last_frame==0 && last_run==5 && !camera_size);
    // The complete encoder-ring bound still fits and fragments correctly.
    size=DSWC_CAMERA_CAPTURE_MAX; available=1; previous=sends;
    dswc_camera_tick(send_packet,&sends);
    while(camera_size) dswc_camera_tick(send_packet,&sends);
    assert(sends-previous==(size+DSWP_CAMERA_FRAGMENT-1)/DSWP_CAMERA_FRAGMENT);
    dswc_camera_status(send_status,0);
    assert(camera_status.opened && camera_status.captured==reads && camera_status.sent==sends);
    dswc_camera_set(0); dswc_camera_set(0); assert(closes==1 && !camera_bytes && !camera_spare && !camera_open);
    assert(!dswc_camera_owns_scratch);
    memset(dswc_session_scratch.home_reply,0x42,sizeof dswc_session_scratch.home_reply);
    assert(dswc_camera_write_report(9));
    FILE *report=fopen(DSWC_CAMERA_REPORT_PATH,"r"); assert(report);
    char text[1024]={0}; assert(fread(text,1,sizeof text-1,report)>0); assert(!fclose(report));
    assert(strstr(text,"v0.8.27\n") && strstr(text,"kernel=9\n") && strstr(text,"open_attempts=2\n"));
    assert(strstr(text,"open_result=0\n") && strstr(text,"encoder_starts=5\n"));
    assert(strstr(text,"send_refused=1\n") && strstr(text,"capture_buffer_bytes=50688\n"));
    assert(strstr(text,"storage=shared_home_reply\n"));
    assert(!remove(DSWC_CAMERA_REPORT_PATH));
    // Home may overwrite the whole arena after close; reopening must reset
    // the buffer pointers and capture state, including after earlier swaps.
    dswc_camera_set(1);
    assert(camera_bytes==dswc_session_scratch.camera[0] && camera_spare==dswc_session_scratch.camera[1]);
    size=10; available=1; dswc_camera_tick(send_packet,&sends);
    assert(last_frame==0 && !camera_size && dswc_camera_owns_scratch);
    dswc_camera_set(0); assert(closes==2 && !dswc_camera_owns_scratch);
    puts("GamePad camera capture: on-demand lifecycle, constant draining, radio room, resent parts and restarts passed");
}
