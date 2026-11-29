// SPDX-License-Identifier: GPL-3.0-or-later
#include "reassembly.h"
#include <string.h>
void dswp_reset(dswp_receiver *r) {
    // Do not clear the payloads: metadata invalidates them and clearing 600 KB
    // on recovery would delay the network loop on the GamePad's small CPU.
    for (unsigned i=0; i<DSWP_SLOTS; ++i) r->slot[i].known=0;
    r->synced=0; r->need_key=1;
}
int dswp_packet(dswp_receiver *r, const uint8_t *p, size_t n, uint32_t now) {
    if (n<=16 || n>16+DSWP_PIECE || p[0]!='V' || (p[1]&~1u) || p[2] || p[3]) return 0;
    uint32_t f=dswp_u32(p+4), off=dswp_u32(p+8), total=dswp_u32(p+12);
    size_t bytes=n-16;
    if (!total || total>DSWP_FRAME_MAX || off>=total || off%DSWP_PIECE ||
        bytes>total-off || bytes!=(total-off<DSWP_PIECE ? total-off : DSWP_PIECE)) return 0;
    int key=p[1]&1;
    if (r->synced && (int32_t)(f-r->next)<0) return 0;
    if (key && (!r->synced || f!=r->next || !r->slot[f%DSWP_SLOTS].known)) {
        dswp_reset(r); r->synced=1; r->next=r->newest=f; r->head_at=now;
    }
    if (!r->synced) return 0;
    unsigned distance=f-r->next;
    if (distance>=DSWP_SLOTS) { ++r->lost; dswp_reset(r); return 0; }
    if ((int32_t)(f-r->newest)>0) r->newest=f;
    dswp_slot *s=&r->slot[f%DSWP_SLOTS];
    if (!s->known) {
        s->serial=f; s->length=total; s->pieces=(total+DSWP_PIECE-1)/DSWP_PIECE;
        s->count=0; memset(s->got,0,sizeof s->got); s->key=key;
        s->requested_at=now-8; s->known=1;
    }
    if (s->serial!=f || s->length!=total || s->key!=key) return 0;
    unsigned piece=off/DSWP_PIECE;
    if (!(s->got[piece/32] & (1u<<(piece%32)))) {
        memcpy(s->data+off,p+16,bytes); s->got[piece/32]|=1u<<(piece%32); ++s->count;
        s->received_at=now;
    }
    return 1;
}
void dswp_tick(dswp_receiver *r, uint32_t now, dswp_feed feed, dswp_send repair, void *ctx) {
    if (!r->synced) return;
    for (unsigned i=0; i<DSWP_SLOTS; ++i) {
        dswp_slot *s=&r->slot[r->next%DSWP_SLOTS];
        if (!s->known || s->serial!=r->next || s->count!=s->pieces) break;
        int result=feed(s->data,s->length,s->key,ctx);
        if (result>0) return;
        if (result<0) { ++r->lost; dswp_reset(r); return; }
        r->need_key=0; ++r->frames; s->known=0; ++r->next; r->head_at=now;
    }
    if ((int32_t)(r->newest-r->next)<0) return;
    if ((uint32_t)(now-r->head_at)>45) { ++r->lost; dswp_reset(r); return; }
    uint8_t packet[4+8*40]={'N',0,0,0}; unsigned count=0;
    for (unsigned i=0; i<DSWP_SLOTS && count<40 && (int32_t)(r->newest-(r->next+i))>=0; ++i) {
        uint32_t f=r->next+i;
        dswp_slot *s=&r->slot[f%DSWP_SLOTS];
        if (s->known && s->count==s->pieces) continue;
        if (s->known && ((uint32_t)(now-s->requested_at)<8 ||
            (f==r->newest && (uint32_t)(now-s->received_at)<6))) continue;
        // Missing whole frames have no metadata to hold their request time.
        // Only request them once per tick interval, like the known frames.
        if (!s->known && (uint32_t)(now-s->requested_at)<8) continue;
        for (unsigned k=0; k<(s->known?s->pieces:1u) && count<40; ++k) {
            if (s->known && (s->got[k/32]&(1u<<(k%32)))) continue;
            uint8_t *q=packet+4+8*count++;
            dswp_put32(q,f); unsigned index=s->known?k:0xffff;
            q[4]=(uint8_t)index; q[5]=(uint8_t)(index>>8); q[6]=q[7]=0;
        }
        s->requested_at=now;
    }
    if (count) { packet[1]=(uint8_t)count; r->repairs+=count; repair(packet,4+8*count,ctx); }
}
