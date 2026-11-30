#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#define WUP_NFC_T2T 2
#include "../nfc_wire.h"
#include "../nfc_write.h"
typedef struct { uint8_t protocol,tech,uid_len,sak,atqa[2],uid[10]; } wup_nfc_tag_t;
static struct { unsigned version; } kernel={6};
#define WUPK (&kernel)
static int opens,closes,reads,releases,threads,tag_present=1,pages=135,protocol=2,open_error,read_error_page=-1;
static unsigned sent,last_size; static uint8_t tag_data[DSWN_BYTES],last_packet[8+DSWN_BYTES];
static void (*during_read)(void);
static int authenticated,auth_calls,write_calls,auth_reply=2,cut_after_write,wrong_uid;
static unsigned written_pages[1024];
static int wup_nfc_open(void) { ++opens; assert(kernel.version>=6); return open_error; }
static void wup_nfc_close(void) { ++closes; }
static int wup_nfc_poll(wup_nfc_tag_t *tag) {
    memset(tag,0,sizeof *tag); tag->protocol=(uint8_t)protocol; tag->uid_len=7;
    uint8_t uid[]={4,1,2,3,4,5,6}; memcpy(tag->uid,uid,7); if(wrong_uid) tag->uid[0]^=1; return tag_present;
}
static int wup_nfc_t2_pages(void) { return pages; }
static int wup_nfc_t2_read(int page,int count,void *out) {
    ++reads; assert(page>=0 && count>0 && count<=16 && page+count<=133);
    if(during_read) { void(*fn)(void)=during_read; during_read=0; fn(); }
    if(!tag_present || page==read_error_page) return -2;
    memcpy(out,tag_data+page*4,(unsigned)count*4); return 0;
}
static int wup_nfc_transceive(const void *command,int n,void *reply,int max,int timeout) {
    (void)timeout; const uint8_t expected[]={0x1b,0xaa^1^3,0x55^2^4,0xaa^3^5,0x55^4^6};
    assert(n==5 && max>=2 && !memcmp(command,expected,5)); ++auth_calls;
    if(!tag_present) return -2;
    authenticated=auth_reply==2; memset(reply,0x80,2); return auth_reply;
}
static int wup_nfc_t2_write(int page,const void *data) {
    assert(authenticated && tag_present && dswn_writable((unsigned)page) && !wrong_uid);
    assert(write_calls<(int)(sizeof written_pages/sizeof *written_pages)); written_pages[write_calls++]=(unsigned)page;
    memcpy(tag_data+page*4,data,4);
    if(cut_after_write) { cut_after_write=0; tag_present=0; }
    return 0;
}
static void wup_nfc_release(void) { ++releases; }
static uint32_t wup_us(void) { return 0; }
static void wup_thread_sleep(int ms) { (void)ms; }
static int wup_thread_start(void(*fn)(void*),void *arg,unsigned stack,int priority) {
    (void)fn; assert(!arg && stack>=8192 && priority<0); return ++threads;
}
static void wup_thread_detach(int thread) { assert(thread>0); }
static void dswp_put32(uint8_t *p,uint32_t v) { for(int i=0;i<4;++i) p[i]=(uint8_t)(v>>(8*i)); }
#include "../companion/nfc.h"
static void send_packet(const void *bytes,unsigned n,void *context) {
    (void)context; assert(n==8 || n==8+DSWN_BYTES); ++sent; last_size=n; memcpy(last_packet,bytes,n);
}
static void cancel_read(void) { dswn_set(0); }
static void read_tag(uint32_t now) { for(unsigned i=0;i<12 && !nfc_ready;++i) dswn_step(now+i*10000); }
int main(void) {
    dswn_write_command(0,tag_data,tag_data); dswn_write_cancel(0);
    uint8_t uid[]={4,1,2,0,3,4,5,6}; memcpy(tag_data,uid,8); tag_data[3]=4^1^2^0x88; tag_data[8]=3^4^5^6;
    for(unsigned i=16;i<DSWN_BYTES;++i) tag_data[i]=(uint8_t)i;
    kernel.version=5; dswn_set(1); dswn_step(0); assert(nfc_state==DSWN_KERNEL && !opens && !threads);
    dswn_tick(send_packet,0,1); assert(last_size==8 && last_packet[2]==DSWN_KERNEL);
    dswn_set(0); kernel.version=6; dswn_set(1); assert(threads==1 && !opens);
    unsigned before=(unsigned)reads; dswn_tick(send_packet,0,2); assert((unsigned)reads==before); // no RF calls on the media loop
    read_tag(1000); assert(opens==1 && nfc_ready && nfc_sequence==1 && !memcmp(nfc_tag_bytes,tag_data,DSWN_BYTES));
    dswn_tick(send_packet,0,10); assert(last_size==8+DSWN_BYTES && !memcmp(last_packet+8,tag_data,DSWN_BYTES));
    unsigned count=sent; dswn_tick(send_packet,0,60); assert(sent==count); dswn_tick(send_packet,0,110); assert(sent==count+1);
    dswn_ack(99); dswn_step(300000); assert(nfc_ack!=nfc_sequence);
    dswn_ack(nfc_sequence); for(unsigned i=0;i<12;++i) dswn_step(400000+i*200000); assert(nfc_sequence==1); // held figure, one scan
    tag_present=0; dswn_step(3000000); dswn_step(3200000); assert(!nfc_present && releases==1);
    tag_present=1; read_tag(3400000); // ready flag retains acked data; drive the second read explicitly
    for(unsigned i=0;i<12;++i) dswn_step(3400000+i*10000);
    assert(nfc_sequence==2); dswn_ack(nfc_sequence);
    dswn_set(0); dswn_step(4000000); assert(closes==1 && !nfc_ready);
    dswn_set(1); read_error_page=32; read_tag(4100000);
    assert(!nfc_ready && nfc_state==DSWN_READ_ERROR); dswn_tick(send_packet,0,4200); assert(last_size==8);
    dswn_set(0); dswn_step(5000000); dswn_set(1); read_error_page=-1; during_read=cancel_read;
    dswn_step(5100000); dswn_step(5200000); dswn_step(5300000); assert(!nfc_ready && !nfc_wanted);
    dswn_set(1); protocol=4; dswn_step(6000000); before=(unsigned)reads; dswn_step(6100000);
    assert(nfc_state==DSWN_OTHER_TAG && (unsigned)reads==before);
    dswn_set(0); dswn_step(7000000); dswn_set(1); protocol=2; pages=45;
    dswn_step(7100000); dswn_step(7200000); assert(nfc_state==DSWN_OTHER_TAG);
    dswn_set(0); dswn_step(8000000); dswn_set(1); pages=135; open_error=-3;
    dswn_step(8100000); assert(nfc_state==DSWN_OPEN_ERROR); before=(unsigned)opens;
    dswn_step(9000000); assert((unsigned)opens==before);
    dswn_stop(); assert(nfc_stop && !nfc_wanted);
    puts("GamePad NFC: guarded kernel support, bounded reads, complete tags, RF errors, cancellation, acknowledged retry and held-tag suppression passed");
    return 0;
}
