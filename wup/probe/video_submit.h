// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>

typedef int (*dswp_video_frame_fn)(const void *,unsigned,int);
static inline int dswp_video_submit(dswp_video_frame_fn frame,const void *data,unsigned size,int key) {
    if(!frame || !data || !size) return -1;
    // In the API-5 decoder, a keyframe overwrites ring offset zero before the
    // running decoder is stopped. Its zero-length rejection calls lose()
    // without touching the payload: use that path to quiesce the reader first.
    // Keep video open; closing/reopening it would reclaim the shared screens.
    if(key) (void)frame(NULL,0,1);
    return frame(data,size,key);
}
