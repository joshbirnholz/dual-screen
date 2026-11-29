// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio_buffer.h"
#include <string.h>
void dswp_audio_reset(dswp_audio *a) {
    for (unsigned i=0;i<DSWP_AUDIO_SLOTS;++i) a->slot[i].known=0;
    a->synced=0; a->last_frames=240;
}
int dswp_audio_push(dswp_audio *a, uint32_t seq, const int16_t *lr, unsigned frames, uint32_t now) {
    if (!frames || frames>DSWP_AUDIO_FRAMES) return 0;
    if (a->synced && (int32_t)(seq-a->next)<0) return 0;
    if (a->synced && seq-a->next>=DSWP_AUDIO_SLOTS) { ++a->overruns; dswp_audio_reset(a); }
    if (!a->synced) { a->next=a->newest=seq; a->head_at=now; a->synced=1; }
    dswp_audio_slot *s=&a->slot[seq%DSWP_AUDIO_SLOTS];
    if (s->known) return 0;
    s->known=1; s->serial=seq; s->frames=frames; s->offset=0;
    memcpy(s->samples,lr,frames*2*sizeof *lr);
    if ((int32_t)(seq-a->newest)>0) a->newest=seq;
    return 1;
}
void dswp_audio_drain(dswp_audio *a, uint32_t now, dswp_audio_room room, dswp_audio_emit emit, void *ctx) {
    if (!a->synced) return;
    for (unsigned i=0;i<DSWP_AUDIO_SLOTS && (int32_t)(a->newest-a->next)>=0;++i) {
        dswp_audio_slot *s=&a->slot[a->next%DSWP_AUDIO_SLOTS];
        if (!s->known) {
            // A later packet proves a gap. Give reordering 8 ms, then keep the
            // sample timeline with silence rather than splicing the next tone
            // packet onto the wrong phase. Large gaps use the bounded reset.
            if (now-a->head_at<8) return;
            s->serial=a->next; s->frames=a->last_frames; s->offset=0;
            memset(s->samples,0,s->frames*2*sizeof(int16_t)); s->known=1; ++a->missing;
        }
        int available=room(ctx);
        if (available<=0) return;
        unsigned n=s->frames-s->offset;
        if (n>(unsigned)available) n=(unsigned)available;
        int taken=emit(s->samples+2*s->offset,(int)n,ctx);
        if (taken<=0) return;
        if ((unsigned)taken>n) taken=(int)n;
        s->offset+=(unsigned)taken;
        if (s->offset<s->frames) return;
        a->last_frames=s->frames; s->known=0; ++a->next; a->head_at=now;
    }
}
