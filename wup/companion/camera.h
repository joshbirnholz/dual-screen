// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdlib.h>
#include <stdio.h>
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
// The pinned SDK's cam_enc_frame walks at most ENC_END - ENC_RING bytes
// (0x291600 - 0x285000), including unit headers. Bare data cannot exceed it.
// Two wire-maximum (64 KiB) buffers consumed almost the entire app heap.
#define DSWC_CAMERA_CAPTURE_MAX 50688u
static uint8_t *camera_bytes,*camera_spare;
static unsigned camera_size,camera_sent,camera_run=~0u;
static uint32_t camera_frame,camera_sending_frame;
static uint8_t camera_sending_run;
static int camera_open;
static int camera_requested,camera_open_result,camera_read_result;
static uint32_t camera_captured,camera_fragments;
static uint32_t camera_open_attempts,camera_read_calls,camera_encoder_starts;
static uint32_t camera_send_refused,camera_room_waits,camera_dropped;
static int camera_last_nonzero_read;
static void dswc_camera_set(int enabled) {
    if(enabled && !camera_requested) {
        camera_open_result=camera_read_result=0; camera_captured=camera_fragments=0;
        camera_open_attempts=camera_read_calls=camera_encoder_starts=0;
        camera_send_refused=camera_room_waits=camera_dropped=0; camera_last_nonzero_read=0;
    }
    camera_requested=enabled;
    if(enabled && !camera_open) {
        ++camera_open_attempts;
        camera_bytes=malloc(DSWC_CAMERA_CAPTURE_MAX); camera_spare=malloc(DSWC_CAMERA_CAPTURE_MAX);
        camera_open_result=camera_bytes && camera_spare?wup_camera_encode_open():-1000;
        if(camera_bytes && camera_spare && camera_open_result==0) {
            camera_open=1; camera_run=~0u; camera_frame=0; camera_size=camera_sent=0;
        } else { free(camera_bytes); free(camera_spare); camera_bytes=camera_spare=0; }
    } else if(!enabled && camera_open) {
        wup_camera_encode_close(); camera_open=0;
        free(camera_bytes); free(camera_spare); camera_bytes=camera_spare=0; camera_size=camera_sent=0;
    }
}
static void dswc_camera_status(void (*send)(const void*,unsigned,void*),void *context) {
    uint8_t packet[DSWP_CAMERA_STATUS_SIZE]={'c',1,(uint8_t)camera_requested,(uint8_t)camera_open};
    const uint32_t values[]={(uint32_t)camera_open_result,(uint32_t)camera_read_result,
        camera_open?wup_camera_encode_starts():0,camera_captured,camera_fragments,0,0};
    for(unsigned i=0;i<7;++i) dswp_put32(packet+4+i*4,values[i]);
    send(packet,sizeof packet,context);
}
// send: 0 when the socket took the packet, < 0 when it had no room.
static void dswc_camera_tick(int (*send)(const void*,unsigned,void*),void* context) {
    if(!camera_open) return;
    for(int reads=0;reads<8;++reads) {
        uint8_t *captured=camera_size?camera_spare:camera_bytes;
        int n=wup_camera_encode_read(captured,DSWC_CAMERA_CAPTURE_MAX);
        ++camera_read_calls; camera_encoder_starts=wup_camera_encode_starts();
        camera_read_result=n;
        if(n) camera_last_nonzero_read=n;
        if(n<=0) break;
        ++camera_captured;
        const unsigned run=camera_encoder_starts;
        if(run!=camera_run) {
            // A decoder fault can restart the encoder without a host K packet.
            // Keep the new keyframe, even if the old run still has parts queued.
            if(captured==camera_spare) {
                camera_spare=camera_bytes; camera_bytes=captured;
            }
            camera_size=camera_sent=0; camera_run=run; camera_frame=0;
        }
        const uint32_t number=camera_frame++;
        if(camera_size || n>(int)DSWC_CAMERA_CAPTURE_MAX) { ++camera_dropped; continue; }
        camera_sending_frame=number; camera_sending_run=(uint8_t)run;
        camera_size=(unsigned)n; camera_sent=0;
    }
    for(int parts=0;parts<4 && camera_sent<camera_size;++parts) {
        if(wup_net_tx_room()<=DSWC_CAMERA_ROOM) { ++camera_room_waits; break; }
        uint8_t packet[8+DSWP_CAMERA_FRAGMENT]={'C',camera_sending_run,
            (uint8_t)(camera_sent/DSWP_CAMERA_FRAGMENT),
            (uint8_t)((camera_size+DSWP_CAMERA_FRAGMENT-1)/DSWP_CAMERA_FRAGMENT)};
        dswp_put32(packet+4,camera_sending_frame);
        unsigned n=camera_size-camera_sent; if(n>DSWP_CAMERA_FRAGMENT) n=DSWP_CAMERA_FRAGMENT;
        memcpy(packet+8,camera_bytes+camera_sent,n);
        if(send(packet,n+8,context)<0) { ++camera_send_refused; break; } // again next tick
        ++camera_fragments; camera_sent+=n;
    }
    if(camera_size && camera_sent==camera_size) camera_size=camera_sent=0;
}
// The host lost a frame: a new start from a keyframe. The frame half sent
// belongs to the old start and is abandoned.
static void dswc_camera_restart(void) {
    if(!camera_open) return;
    wup_camera_encode_restart(); camera_size=camera_sent=0;
}
#ifndef DSWC_CAMERA_REPORT_PATH
#define DSWC_CAMERA_REPORT_PATH "/dualscreen-camera-report.txt"
#endif
// Called only after the session and background workers have stopped. No flash
// writes or filesystem polling happen while the game is streaming.
static int dswc_camera_write_report(unsigned kernel) {
    FILE *report=fopen(DSWC_CAMERA_REPORT_PATH,"w");
    if(!report) return 0;
    int result=fprintf(report,"Dualscreen GamePad camera report v0.8.26\n"
        "kernel=%u\nopen_attempts=%u\nopen_result=%d\nread_calls=%u\nlast_read=%d\nlast_nonzero_read=%d\n"
        "encoder_starts=%u\ncaptured=%u\nfragments_sent=%u\nsend_refused=%u\nradio_waits=%u\ndropped=%u\n"
        "capture_buffer_bytes=%u\nallocation_failure_code=-1000\n",
        kernel,camera_open_attempts,camera_open_result,camera_read_calls,camera_read_result,camera_last_nonzero_read,
        camera_encoder_starts,camera_captured,camera_fragments,camera_send_refused,camera_room_waits,camera_dropped,
        (unsigned)DSWC_CAMERA_CAPTURE_MAX);
    int closed=fclose(report); return result>=0 && closed==0;
}
