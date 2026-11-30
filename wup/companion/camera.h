// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdlib.h>
#include "../camera_wire.h"
static uint8_t *camera_bytes;
static unsigned camera_size,camera_sent,camera_run=~0u;
static uint32_t camera_frame,camera_sending_frame;
static int camera_open;
static void dswc_camera_set(int enabled) {
    if(enabled && !camera_open) {
        camera_bytes=malloc(DSWP_CAMERA_MAX);
        if(camera_bytes && wup_camera_encode_open()==0) { camera_open=1; camera_run=~0u; camera_size=camera_sent=0; }
        else { free(camera_bytes); camera_bytes=0; }
    } else if(!enabled && camera_open) {
        wup_camera_encode_close(); camera_open=0;
        free(camera_bytes); camera_bytes=0; camera_size=camera_sent=0;
    }
}
static void dswc_camera_tick(void (*send)(const void*,unsigned,void*),void* context) {
    if(!camera_open) return;
    if(!camera_size) {
        unsigned before=wup_camera_encode_starts();
        int n=wup_camera_encode_read(camera_bytes,DSWP_CAMERA_MAX);
        if(n<=0) return;
        unsigned run=wup_camera_encode_starts();
        if(before!=run || n>(int)DSWP_CAMERA_MAX) { wup_camera_encode_restart(); return; }
        if(run!=camera_run) { camera_run=run; camera_frame=0; }
        camera_sending_frame=camera_frame++; camera_size=(unsigned)n; camera_sent=0;
    }
    // Input/audio and display servicing run first. Never burst an entire
    // camera frame through this loop at the expense of the receiving video.
    for(int budget=0;budget<4 && camera_sent<camera_size;++budget) {
        uint8_t packet[8+DSWP_CAMERA_FRAGMENT]={'C',(uint8_t)camera_run,
            (uint8_t)(camera_sent/DSWP_CAMERA_FRAGMENT),
            (uint8_t)((camera_size+DSWP_CAMERA_FRAGMENT-1)/DSWP_CAMERA_FRAGMENT)};
        dswp_put32(packet+4,camera_sending_frame);
        unsigned n=camera_size-camera_sent; if(n>DSWP_CAMERA_FRAGMENT) n=DSWP_CAMERA_FRAGMENT;
        memcpy(packet+8,camera_bytes+camera_sent,n); send(packet,n+8,context); camera_sent+=n;
    }
    if(camera_sent==camera_size) camera_size=camera_sent=0;
}
