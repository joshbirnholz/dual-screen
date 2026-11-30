// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <pthread.h>
#include "../nfc_wire.h"
#include "../nfc_write.h"
static pthread_mutex_t nfc_lock=PTHREAD_MUTEX_INITIALIZER;
static int nfc_wanted,nfc_stop,nfc_worker_started,nfc_state,nfc_opened,nfc_failed,nfc_present,nfc_reading,nfc_misses;
static unsigned nfc_generation,nfc_read_generation,nfc_page,nfc_ready,nfc_worker_generation;
static uint32_t nfc_sequence,nfc_ack,nfc_probe_at,nfc_retry_at,nfc_sent_at;
static int nfc_sent_state=-1;
static wup_nfc_tag_t nfc_tag;
static uint8_t nfc_reading_bytes[DSWN_BYTES],nfc_tag_bytes[DSWN_BYTES];
static uint8_t nfc_write_before[DSWN_BYTES],nfc_write_after[DSWN_BYTES],nfc_write_current[DSWN_BYTES];
static uint8_t nfc_write_queued_before[DSWN_BYTES],nfc_write_queued_after[DSWN_BYTES];
static uint32_t nfc_worker_write_id;
static uint32_t nfc_write_id,nfc_write_sent_at;
static int nfc_write_state,nfc_write_active,nfc_write_stage,nfc_write_auth_blocked;
static unsigned nfc_write_page_at,nfc_write_index;
static int dswn_write_busy(void) { return __atomic_load_n(&nfc_write_active,__ATOMIC_ACQUIRE); }
static void dswn_write_publish(int state) { // nfc_lock held
    __atomic_store_n(&nfc_write_state,state,__ATOMIC_RELEASE);
    if(dswn_write_terminal(state)) __atomic_store_n(&nfc_write_active,0,__ATOMIC_RELEASE);
}
static void dswn_write_result(int state) {
    pthread_mutex_lock(&nfc_lock);
    if(nfc_worker_write_id==__atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE) && dswn_write_busy()) dswn_write_publish(state);
    pthread_mutex_unlock(&nfc_lock);
}
static void dswn_write_command(uint32_t id,const uint8_t *before,const uint8_t *after) {
    if(!id || !__atomic_load_n(&nfc_wanted,__ATOMIC_ACQUIRE) || WUPK->version<6) return;
    pthread_mutex_lock(&nfc_lock);
    if(id!=__atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE) && !dswn_write_busy()) {
        __atomic_store_n(&nfc_write_id,id,__ATOMIC_RELEASE);
        memcpy(nfc_write_queued_before,before,DSWN_BYTES); memcpy(nfc_write_queued_after,after,DSWN_BYTES);
        __atomic_store_n(&nfc_write_active,1,__ATOMIC_RELEASE);
        dswn_write_publish(dswn_write_allowed(before,after)?DSWN_WRITE_WAIT_TAG:DSWN_WRITE_CHANGED);
    }
    pthread_mutex_unlock(&nfc_lock);
}
static void dswn_write_cancel(uint32_t id) {
    pthread_mutex_lock(&nfc_lock);
    if(id==__atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE) && dswn_write_busy()) dswn_write_publish(DSWN_WRITE_CANCELLED);
    pthread_mutex_unlock(&nfc_lock);
}
static int dswn_write_is_current(uint32_t id,unsigned generation) {
    return __atomic_load_n(&nfc_wanted,__ATOMIC_ACQUIRE) && generation==__atomic_load_n(&nfc_generation,__ATOMIC_ACQUIRE) && dswn_write_busy() && __atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE)==id;
}
static void dswn_write_wait(void) {
    wup_nfc_release(); nfc_write_stage=0; nfc_write_page_at=0; dswn_write_result(DSWN_WRITE_WAIT_TAG);
}
static void dswn_write_step(unsigned generation) {
    pthread_mutex_lock(&nfc_lock);
    uint32_t id=__atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE);
    if(nfc_worker_write_id!=id) {
        memcpy(nfc_write_before,nfc_write_queued_before,DSWN_BYTES); memcpy(nfc_write_after,nfc_write_queued_after,DSWN_BYTES);
        nfc_worker_write_id=id; nfc_write_stage=0; nfc_write_page_at=nfc_write_index=0;
    }
    pthread_mutex_unlock(&nfc_lock);
    uint8_t expected[7]; dswn_uid(nfc_write_before,expected);
    wup_nfc_tag_t tag; int found=wup_nfc_poll(&tag);
    if(!dswn_write_is_current(id,generation)) return;
    if(found<=0) { nfc_write_stage=0; nfc_write_page_at=0; dswn_write_result(DSWN_WRITE_WAIT_TAG); return; }
    if(tag.protocol!=WUP_NFC_T2T || tag.uid_len!=7 || memcmp(tag.uid,expected,7)) {
        wup_nfc_release(); nfc_write_stage=0; nfc_write_page_at=0; dswn_write_result(DSWN_WRITE_WRONG_TAG); return;
    }
    if(nfc_write_stage==0) {
        if(wup_nfc_t2_pages()!=135) { dswn_write_result(DSWN_WRITE_CHANGED); return; }
        nfc_write_page_at=0; nfc_write_stage=1; dswn_write_result(DSWN_WRITE_WORKING);
    }
    if(nfc_write_stage==1 || nfc_write_stage==4) {
        unsigned count=133-nfc_write_page_at; if(count>16) count=16;
        int result=wup_nfc_t2_read((int)nfc_write_page_at,(int)count,nfc_write_current+nfc_write_page_at*4);
        if(!dswn_write_is_current(id,generation)) return;
        if(result<0) { dswn_write_wait(); return; }
        nfc_write_page_at+=count; if(nfc_write_page_at<133) return;
        if(!dswn_write_resumable(nfc_write_before,nfc_write_after,nfc_write_current)) { dswn_write_result(DSWN_WRITE_CHANGED); return; }
        if(!memcmp(nfc_write_current,nfc_write_after,DSWN_BYTES)) {
            pthread_mutex_lock(&nfc_lock);
            if(dswn_write_is_current(id,generation)) { nfc_ready=0; nfc_present=1; nfc_reading=0; dswn_write_publish(DSWN_WRITE_VERIFIED); }
            pthread_mutex_unlock(&nfc_lock); return;
        }
        if(nfc_write_stage==4) { dswn_write_result(DSWN_WRITE_FAILED); return; }
        nfc_write_stage=2;
    }
    if(nfc_write_stage==2) {
        if(nfc_write_auth_blocked) { dswn_write_result(DSWN_WRITE_AUTH_FAILED); return; }
        uint8_t command[5],reply[8]; dswn_password(expected,command);
        int result=wup_nfc_transceive(command,5,reply,sizeof reply,100);
        if(result!=2) nfc_write_auth_blocked=1;
        if(!dswn_write_is_current(id,generation)) return;
        // An unsuccessful/ambiguous authentication is never retried in this
        // app session: tags can limit failed password attempts.
        if(result!=2) { nfc_write_auth_blocked=1; dswn_write_result(DSWN_WRITE_AUTH_FAILED); return; }
        nfc_write_index=0; nfc_write_stage=3;
    }
    if(nfc_write_stage==3) {
        while(nfc_write_index<107) {
            unsigned page=dswn_write_page(nfc_write_index);
            if(!memcmp(nfc_write_current+page*4,nfc_write_after+page*4,4)) { ++nfc_write_index; continue; }
            int result=wup_nfc_t2_write((int)page,nfc_write_after+page*4);
            if(!dswn_write_is_current(id,generation)) return;
            if(result==-2 || result==-3) { dswn_write_wait(); return; }
            if(result<0) { dswn_write_result(DSWN_WRITE_FAILED); return; }
            uint8_t verify[4]; result=wup_nfc_t2_read((int)page,1,verify);
            if(!dswn_write_is_current(id,generation)) return;
            if(result<0) { dswn_write_wait(); return; }
            if(memcmp(verify,nfc_write_after+page*4,4)) { dswn_write_result(DSWN_WRITE_FAILED); return; }
            memcpy(nfc_write_current+page*4,verify,4); ++nfc_write_index; return;
        }
        nfc_write_stage=4; nfc_write_page_at=0;
    }
}
static void dswn_status(int state) { __atomic_store_n(&nfc_state,state,__ATOMIC_RELEASE); }
static int dswn_active(unsigned generation) {
    return __atomic_load_n(&nfc_wanted,__ATOMIC_ACQUIRE) && generation==__atomic_load_n(&nfc_generation,__ATOMIC_ACQUIRE);
}
// One bounded reader operation per turn. The worker, never the AV/input loop,
// owns the NFC hardware, including its startup and RF timeouts.
static void dswn_step(uint32_t us) {
    unsigned generation=__atomic_load_n(&nfc_generation,__ATOMIC_ACQUIRE);
    if(nfc_worker_generation!=generation) {
        if(nfc_opened) wup_nfc_close();
        nfc_opened=nfc_failed=nfc_present=nfc_reading=nfc_misses=0; nfc_retry_at=0;
        nfc_worker_generation=generation;
    }
    if(!__atomic_load_n(&nfc_wanted,__ATOMIC_ACQUIRE)) {
        if(nfc_opened) wup_nfc_close();
        nfc_opened=nfc_failed=nfc_present=nfc_reading=nfc_misses=0; nfc_retry_at=0;
        return;
    }
    if(!dswn_active(generation) || WUPK->version<6 || nfc_failed) return;
    if(!nfc_opened) {
        dswn_status(DSWN_STARTING);
        int result=wup_nfc_open();
        if(!dswn_active(generation)) { if(!result) wup_nfc_close(); return; }
        if(result<0) { nfc_failed=1; dswn_status(DSWN_OPEN_ERROR); return; }
        nfc_opened=1; dswn_status(DSWN_SEARCHING); return;
    }
    if(dswn_write_busy()) { dswn_write_step(generation); return; }
    if(nfc_retry_at && (int32_t)(us-nfc_retry_at)<0) return;
    nfc_retry_at=0;
    pthread_mutex_lock(&nfc_lock);
    int pending=nfc_ready && nfc_ack!=nfc_sequence;
    pthread_mutex_unlock(&nfc_lock);
    if(pending) return;
    if(nfc_present) {
        if((uint32_t)(us-nfc_probe_at)<150000u) return;
        nfc_probe_at=us; uint8_t probe[4];
        int result=wup_nfc_t2_read(0,1,probe);
        if(!dswn_active(generation)) return;
        if(result==0) { nfc_misses=0; return; }
        if(++nfc_misses<2) return;
        wup_nfc_release(); nfc_present=nfc_misses=0; dswn_status(DSWN_SEARCHING); return;
    }
    if(!nfc_reading) {
        wup_nfc_tag_t tag; int result=wup_nfc_poll(&tag);
        if(!dswn_active(generation)) return;
        if(result<=0) { if(result<0) dswn_status(DSWN_READ_ERROR); return; }
        if(tag.tech || tag.protocol!=WUP_NFC_T2T || tag.uid_len!=7 || wup_nfc_t2_pages()!=135) {
            wup_nfc_release(); dswn_status(DSWN_OTHER_TAG); nfc_retry_at=us+1000000u; return;
        }
        if(!dswn_active(generation)) return;
        nfc_tag=tag; nfc_reading=1; nfc_page=0; nfc_read_generation=generation;
    }
    if(nfc_read_generation!=generation) { wup_nfc_release(); nfc_reading=0; return; }
    unsigned count=DSWN_BYTES/4-nfc_page; if(count>16) count=16;
    int result=wup_nfc_t2_read((int)nfc_page,(int)count,nfc_reading_bytes+nfc_page*4);
    if(!dswn_active(generation)) { nfc_reading=0; return; }
    if(result<0) {
        wup_nfc_release(); nfc_reading=0; dswn_status(DSWN_READ_ERROR); nfc_retry_at=us+500000u; return;
    }
    nfc_page+=count;
    if(nfc_page<DSWN_BYTES/4) return;
    uint8_t uid[7]={nfc_reading_bytes[0],nfc_reading_bytes[1],nfc_reading_bytes[2],nfc_reading_bytes[4],nfc_reading_bytes[5],nfc_reading_bytes[6],nfc_reading_bytes[7]};
    nfc_reading=0;
    if(memcmp(uid,nfc_tag.uid,7)) { wup_nfc_release(); dswn_status(DSWN_READ_ERROR); return; }
    pthread_mutex_lock(&nfc_lock);
    if(dswn_active(generation)) {
        memcpy(nfc_tag_bytes,nfc_reading_bytes,DSWN_BYTES); ++nfc_sequence; nfc_ready=1;
        nfc_present=1; nfc_misses=0; nfc_probe_at=us; dswn_status(DSWN_TAG);
    }
    pthread_mutex_unlock(&nfc_lock);
}
static void dswn_worker(void *context) {
    (void)context;
    while(!__atomic_load_n(&nfc_stop,__ATOMIC_ACQUIRE)) { dswn_step(wup_us()); wup_thread_sleep(10); }
    if(nfc_opened) wup_nfc_close();
}
static void dswn_set(int wanted) {
    if(wanted==__atomic_load_n(&nfc_wanted,__ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&nfc_wanted,wanted,__ATOMIC_RELEASE);
    __atomic_add_fetch(&nfc_generation,1,__ATOMIC_ACQ_REL);
    pthread_mutex_lock(&nfc_lock); nfc_ready=0; if(!wanted && dswn_write_busy()) dswn_write_publish(DSWN_WRITE_CANCELLED); pthread_mutex_unlock(&nfc_lock);
    dswn_status(wanted?DSWN_STARTING:DSWN_OFF); nfc_sent_state=-1;
    if(wanted && WUPK->version<6) { dswn_status(DSWN_KERNEL); return; }
    if(wanted && !nfc_worker_started) {
        int thread=wup_thread_start(dswn_worker,0,16384,-1);
        if(thread<0) dswn_status(DSWN_OPEN_ERROR);
        else { nfc_worker_started=1; wup_thread_detach(thread); }
    }
}
static void dswn_ack(uint32_t sequence) {
    pthread_mutex_lock(&nfc_lock); if(nfc_ready && sequence==nfc_sequence) nfc_ack=sequence; pthread_mutex_unlock(&nfc_lock);
}
static void dswn_tick(void (*send)(const void*,unsigned,void*),void *context,uint32_t now) {
    if(!__atomic_load_n(&nfc_wanted,__ATOMIC_ACQUIRE)) return;
    if(__atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE) && now-nfc_write_sent_at>=100u) {
        uint8_t feedback[12]={'Z',1,(uint8_t)__atomic_load_n(&nfc_write_state,__ATOMIC_ACQUIRE),0};
        dswp_put32(feedback+4,__atomic_load_n(&nfc_write_id,__ATOMIC_ACQUIRE)); dswp_put32(feedback+8,0);
        send(feedback,sizeof feedback,context); nfc_write_sent_at=now;
    }
    uint8_t packet[8+DSWN_BYTES]={'F',1,0,0}; unsigned size=8;
    pthread_mutex_lock(&nfc_lock);
    int state=__atomic_load_n(&nfc_state,__ATOMIC_ACQUIRE); packet[2]=(uint8_t)state;
    if(nfc_ready && nfc_ack!=nfc_sequence) { memcpy(packet+8,nfc_tag_bytes,DSWN_BYTES); size+=DSWN_BYTES; }
    dswp_put32(packet+4,nfc_sequence);
    pthread_mutex_unlock(&nfc_lock);
    if(state==nfc_sent_state && now-nfc_sent_at<(size>8?100u:1000u)) return;
    send(packet,size,context); nfc_sent_at=now; nfc_sent_state=state;
}
static void dswn_stop(void) { dswn_set(0); __atomic_store_n(&nfc_stop,1,__ATOMIC_RELEASE); }
