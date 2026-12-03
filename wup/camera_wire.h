// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#define DSWP_CAMERA_FRAGMENT 1024u
#define DSWP_CAMERA_MAX 65536u
#define DSWP_CAMERA_RECEIVER 10
#define DSWP_CAMERA_STATUS_SIZE 32u
/* camera(..., -3): optional diagnostic snapshot, without starting capture.
 * Older modules return zero. The caller supplies sizeof(dswp_camera_status). */
typedef struct {
    uint32_t receiver, kernel, reported, requested, opened;
    int32_t open_result, read_result;
    uint32_t starts, captured, sent, received, queued;
} dswp_camera_status;
static inline uint32_t dswp_camera_status_u32(const uint8_t *p) {
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static inline int dswp_camera_status_packet(dswp_camera_status *s,const uint8_t *p,unsigned n) {
    if(n!=DSWP_CAMERA_STATUS_SIZE || p[0]!='c' || p[1]!=1 || p[2]>1 || p[3]>1 ||
       dswp_camera_status_u32(p+24) || dswp_camera_status_u32(p+28)) return 0;
    s->reported=1; s->requested=p[2]; s->opened=p[3];
    s->open_result=(int32_t)dswp_camera_status_u32(p+4); s->read_result=(int32_t)dswp_camera_status_u32(p+8);
    s->starts=dswp_camera_status_u32(p+12); s->captured=dswp_camera_status_u32(p+16); s->sent=dswp_camera_status_u32(p+20);
    return 1;
}
