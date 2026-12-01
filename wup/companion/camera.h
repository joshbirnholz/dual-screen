// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdlib.h>
#include "../camera_wire.h"
// The camera through the GamePad's hardware encoder, sent in 1024-byte parts.
//
// The kernel's encoder writes into a ring and expects to be read constantly:
// a read returns everything from the last read to the newest frame's end, so
// a pause while a big frame goes out would glue several frames into one, and
// a ring left unread overflows into an encoder error. Every tick therefore
// drains it; a frame that ends while the previous one is still going out is
// dropped, and its number is skipped so the host sees the gap and asks for a
// new keyframe ('K').
//
// Parts go out only while the radio's send queue keeps DSWC_CAMERA_ROOM of
// its 16 places free, at most four a tick, and a part the socket refuses is
// sent again next tick. Sent as fast as the queue took them, the parts
// crowded out input and video repair requests and lost pieces of nearly every
// frame, so the host never assembled a whole picture.
#define DSWC_CAMERA_ROOM 6
static uint8_t *camera_bytes,*camera_spare;
static unsigned camera_size,camera_sent,camera_run=~0u;
static uint32_t camera_frame,camera_sending_frame;
static uint8_t camera_sending_run;
static int camera_open;
static void dswc_camera_set(int enabled) {
    if(enabled && !camera_open) {
        camera_bytes=malloc(DSWP_CAMERA_MAX); camera_spare=malloc(DSWP_CAMERA_MAX);
        if(camera_bytes && camera_spare && wup_camera_encode_open()==0) {
            camera_open=1; camera_run=~0u; camera_frame=0; camera_size=camera_sent=0;
        } else { free(camera_bytes); free(camera_spare); camera_bytes=camera_spare=0; }
    } else if(!enabled && camera_open) {
        wup_camera_encode_close(); camera_open=0;
        free(camera_bytes); free(camera_spare); camera_bytes=camera_spare=0; camera_size=camera_sent=0;
    }
}
// send: 0 when the socket took the packet, < 0 when it had no room.
static void dswc_camera_tick(int (*send)(const void*,unsigned,void*),void* context) {
    if(!camera_open) return;
    for(int reads=0;reads<8;++reads) {
        int n=wup_camera_encode_read(camera_size?camera_spare:camera_bytes,DSWP_CAMERA_MAX);
        if(n<=0) break;
        const unsigned run=wup_camera_encode_starts();
        if(run!=camera_run) { camera_run=run; camera_frame=0; }   // a new start: numbered from 0, a keyframe
        const uint32_t number=camera_frame++;
        if(camera_size || n>(int)DSWP_CAMERA_MAX) continue;      // dropped: the host sees the skipped number
        camera_sending_frame=number; camera_sending_run=(uint8_t)run;
        camera_size=(unsigned)n; camera_sent=0;
    }
    for(int parts=0;parts<4 && camera_sent<camera_size && wup_net_tx_room()>DSWC_CAMERA_ROOM;++parts) {
        uint8_t packet[8+DSWP_CAMERA_FRAGMENT]={'C',camera_sending_run,
            (uint8_t)(camera_sent/DSWP_CAMERA_FRAGMENT),
            (uint8_t)((camera_size+DSWP_CAMERA_FRAGMENT-1)/DSWP_CAMERA_FRAGMENT)};
        dswp_put32(packet+4,camera_sending_frame);
        unsigned n=camera_size-camera_sent; if(n>DSWP_CAMERA_FRAGMENT) n=DSWP_CAMERA_FRAGMENT;
        memcpy(packet+8,camera_bytes+camera_sent,n);
        if(send(packet,n+8,context)<0) break;                       // again next tick
        camera_sent+=n;
    }
    if(camera_size && camera_sent==camera_size) camera_size=camera_sent=0;
}
// The host lost a frame: a new start from a keyframe. The frame half sent
// belongs to the old start and is abandoned.
static void dswc_camera_restart(void) {
    if(!camera_open) return;
    wup_camera_encode_restart(); camera_size=camera_sent=0;
}
