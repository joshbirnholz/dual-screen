#define main dswn_reader_tests_main
#include "nfc_test.c"
#undef main
static uint8_t before[DSWN_BYTES],after[DSWN_BYTES];
static uint32_t next_id=100;
static void fixture(void) {
    memset(before,0,sizeof before); uint8_t uid[]={4,1,2,4^1^2^0x88,3,4,5,6,3^4^5^6}; memcpy(before,uid,sizeof uid);
    before[10]=15; before[11]=0xe0; before[12]=0xf1; before[13]=0x10; before[14]=0xff; before[15]=0xee; before[16]=0xa5;
    const uint8_t config[]={1,0,15,0xbd,0,0,0,4,0x5f,0,0,0}; memcpy(before+520,config,sizeof config);
    memcpy(after,before,sizeof after); after[160]=22; after[128]=33; after[20]=44; after[17]=1;
    assert(dswn_write_allowed(before,after));
    dswn_set(0); dswn_step(0); dswn_set(1); dswn_step(100);
    memcpy(tag_data,before,sizeof before); tag_present=1; wrong_uid=0; authenticated=0; write_calls=0; read_error_page=-1; protocol=2; pages=135;
}
static void drive(unsigned count) { for(unsigned i=0;i<count && !dswn_write_terminal(nfc_write_state);++i) dswn_step(1000+i*10000); }
int main(void) {
    fixture(); dswn_write_command(++next_id,before,after); drive(200);
    assert(nfc_write_state==DSWN_WRITE_VERIFIED && !memcmp(tag_data,after,DSWN_BYTES) && write_calls==4);
    assert(written_pages[0]==40 && written_pages[1]==32 && written_pages[2]==5 && written_pages[3]==4);
    int writes=write_calls; dswn_write_command(next_id,before,after); drive(200); assert(write_calls==writes); // repeated packet, no repeated write
    unsigned protected[]={0,1,2,3,13,20,21,24,31,130,131,132};
    for(unsigned i=0;i<sizeof protected/sizeof *protected;++i) {
        uint8_t bad[DSWN_BYTES]; memcpy(bad,after,sizeof bad); bad[protected[i]*4]^=1;
        dswn_write_command(++next_id,before,bad); assert(nfc_write_state==DSWN_WRITE_CHANGED && write_calls==writes);
    }
    fixture(); wrong_uid=1; dswn_write_command(++next_id,before,after); drive(5);
    assert(nfc_write_state==DSWN_WRITE_WRONG_TAG && !write_calls);
    wrong_uid=0; drive(200); assert(nfc_write_state==DSWN_WRITE_VERIFIED && !memcmp(tag_data,after,sizeof after));
    fixture(); cut_after_write=1; dswn_write_command(++next_id,before,after); drive(50);
    assert(nfc_write_state==DSWN_WRITE_WAIT_TAG && write_calls==1 && nfc_write_active);
    assert(dswn_write_resumable(before,after,tag_data)); tag_present=1; drive(200);
    assert(nfc_write_state==DSWN_WRITE_VERIFIED && write_calls==4 && !memcmp(tag_data,after,sizeof after));
    fixture(); dswn_write_command(++next_id,before,after);
    while(!write_calls) dswn_step(1000);
    dswn_write_cancel(next_id); drive(10);
    assert(nfc_write_state==DSWN_WRITE_CANCELLED && write_calls==1);
    dswn_write_command(++next_id,before,after); drive(200); assert(nfc_write_state==DSWN_WRITE_VERIFIED && write_calls==4);
    fixture(); tag_data[200]=99; int authentications=auth_calls;
    dswn_write_command(++next_id,before,after); drive(100);
    assert(nfc_write_state==DSWN_WRITE_CHANGED && !write_calls && auth_calls==authentications);
    fixture(); auth_reply=1; dswn_write_command(++next_id,before,after); drive(100);
    assert(nfc_write_state==DSWN_WRITE_AUTH_FAILED && !write_calls); authentications=auth_calls;
    dswn_write_command(++next_id,before,after); drive(100);
    assert(nfc_write_state==DSWN_WRITE_AUTH_FAILED && auth_calls==authentications); // never burn through password retries
    // A fresh application with an ambiguous timeout also refuses another auth.
    nfc_write_auth_blocked=0; fixture(); auth_reply=-3;
    dswn_write_command(++next_id,before,after); drive(100);
    assert(nfc_write_state==DSWN_WRITE_AUTH_FAILED && !write_calls); authentications=auth_calls;
    dswn_write_command(++next_id,before,after); drive(100);
    assert(nfc_write_state==DSWN_WRITE_AUTH_FAILED && auth_calls==authentications);
    dswn_stop(); puts("GamePad NFC write: same-UID auth, protected pages, changed data, packet duplication, partial resume, cancellation and full read-back passed");
}
