#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#define OPENSSL_SUPPRESS_DEPRECATED
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#include <time.h>
#include "wup_https.h"
#include "../companion/wire.h"
#define WUP_A 1u
#define WUP_B 2u
#define WUP_HOME 4u
#define RGB(r,g,b) ((uint16_t)((r)+(g)+(b)))
static int font_picker_title,font_picker_row,font_picker_detail;
static char session_notice[192],directory[256];
static uint8_t package[300];
static char manifest[512];
static unsigned draws;
static pthread_mutex_t probe_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t probe_condition=PTHREAD_COND_INITIALIZER;
static int probe_block,probe_entered,probe_failure,probe_transient,clock_known=1,clock_requests,sntp_blocked,http_date_requests;
static int wup_time_known(void) { return clock_known; }
static void wup_net_time(void) { ++clock_requests; if(!sntp_blocked) clock_known=1; }
int wup_https_time(void) { ++http_date_requests; clock_known=1; return 1; }
int wup_https_tls_error(void) { return 0; }
static int phase,button_tick,cancel_download,truncate_download,write_failure,rename_failure,calls;
static const char *wup_app_path(void) { return "/apps/dualscreen.wup"; }
static uint32_t wup_us(void) { static uint32_t us; return us+=1000; }
static void wup_sleep(int ms) { (void)ms; }
static unsigned wup_buttons(void) { if(phase==2 && cancel_download) return WUP_B; return (++button_tick%2)?0:WUP_A; }
#define gfx_fill(...) ((void)0)
#define gfx_present_all(...) ((void)0)
static void gfx_text(const void *font,int x,int y,const char *text,uint16_t color) { (void)font;(void)x;(void)y;(void)text;(void)color; ++draws; }
static void dswc_guide(const char *action) { (void)action; }
static unsigned dswc_touch_guide(const char *action) { (void)action; return 0; }
static void mapped(char *out,size_t size,const char *path) { assert(!strncmp(path,"/apps/",6)); snprintf(out,size,"%s/%s",directory,path+6); }
static FILE *test_open(const char *path,const char *mode) { char p[512]; mapped(p,sizeof p,path); return fopen(p,mode); }
static int test_remove(const char *path) { char p[512]; mapped(p,sizeof p,path); return remove(p); }
static int test_rename(const char *from,const char *to) { if(rename_failure) return -1; char a[512],b[512]; mapped(a,sizeof a,from); mapped(b,sizeof b,to); return rename(a,b); }
static size_t test_write(const void *p,size_t n,size_t count,FILE *f) { return write_failure && phase==2?0:fwrite(p,n,count,f); }
#define fopen test_open
#define remove test_remove
#define rename test_rename
#define fwrite test_write
#include "../companion/update.h"
int wup_https_get(const char *url,const wup_https_opts *options,wup_https_body_fn body,void *arg) {
    ++calls; int result=0;
    if(strstr(url,".json")) {
        pthread_mutex_lock(&probe_lock); probe_entered=1; pthread_cond_signal(&probe_condition);
        while(probe_block) pthread_cond_wait(&probe_condition,&probe_lock);
        pthread_mutex_unlock(&probe_lock);
        if(probe_failure || !clock_known) return WUP_HTTPS_ENOTIME;
        if(probe_transient>0) { --probe_transient; return -7; }
        phase=1; result=body(arg,(const uint8_t *)manifest,strlen(manifest),(long long)strlen(manifest));
    }
    else {
        assert(strstr(url,"/dualscreen-gamepad.wup")); phase=2;
        unsigned size=truncate_download?sizeof package-5:sizeof package;
        for(unsigned at=0;at<size;) {
            unsigned n=size-at; if(n>37) n=37;
            if(options->idle) options->idle();
            if(body(arg,package+at,n,sizeof package)) { result=1; break; } at+=n;
        }
    }
    phase=0; return result?-9:200;
}
static void put32(uint8_t *p,unsigned v) { for(int i=0;i<4;++i) p[i]=(uint8_t)(v>>(i*8)); }
static void prepare(int wrong_app,int bad_hash,const char *version) {
    memset(package,0,sizeof package); put32(package,0x30505557u); put32(package+4,236); put32(package+8,236); put32(package+12,64); put32(package+212,1);
    strcpy((char *)package+32,wrong_app?"Other app":"Dualscreen"); strcpy((char *)package+96,version);
    br_sha256_context hash; uint8_t digest[32]; char hex[65]; br_sha256_init(&hash); br_sha256_update(&hash,package,sizeof package); br_sha256_out(&hash,digest);
    if(bad_hash) digest[0]^=1;
    for(int i=0;i<32;++i) snprintf(hex+i*2,3,"%02x",digest[i]);
    snprintf(manifest,sizeof manifest,"{\"version\":\"%s\",\"size\":%u,\"sha256\":\"%s\"}",version,(unsigned)sizeof package,hex);
    FILE *f=fopen(wup_app_path(),"wb"); assert(f); uint8_t old[112]={0}; put32(old,0x30505557u); strcpy((char *)old+96,"0.8.12"); assert(fwrite(old,1,sizeof old,f)==sizeof old); assert(!fclose(f));
    draws=0; probe_entered=probe_failure=probe_transient=0;
    phase=calls=button_tick=cancel_download=truncate_download=write_failure=rename_failure=0;
}
static void kept_old(void) {
    FILE *f=fopen(wup_app_path(),"rb"); uint8_t old[112]; assert(f && fread(old,1,sizeof old,f)==sizeof old); assert(!strcmp((char *)old+96,"0.8.12")); assert(fgetc(f)==EOF); fclose(f);
    char p[512]; mapped(p,sizeof p,"/apps/dualscreen.wup.update"); assert(access(p,F_OK)!=0);
}
static int finish_update(void) {
    while(!__atomic_load_n(&update_ready,__ATOMIC_ACQUIRE)) { struct timespec pause={0,1000000}; nanosleep(&pause,0); }
    int result=dswu_poll(); return result<0?0:result;
}
static int check_update(void) { dswu_start(); return finish_update(); }
int main(void) {
    alarm(10); char temp[]="/tmp/dualscreen-update-test-XXXXXX"; assert(mkdtemp(temp)); snprintf(directory,sizeof directory,"%s",temp);
    assert(dswu_newer("0.8.13","0.8.12")); assert(!dswu_newer("0.8.12","0.8.13")); assert(!dswu_newer("garbage","0.8.12"));
    prepare(0,0,"0.8.13");
    pthread_mutex_lock(&probe_lock); probe_block=1; pthread_mutex_unlock(&probe_lock);
    dswu_start();
    pthread_mutex_lock(&probe_lock);
    while(!probe_entered) pthread_cond_wait(&probe_condition,&probe_lock);
    // A pending HTTPS request neither blocks the main loop nor draws a status
    // screen. Home can continue to paint and process its normal work.
    assert(draws==0 && dswu_poll()==-1 && calls==1);
    gfx_text(&font_picker_row,0,0,"Home",0); assert(draws==1);
    probe_block=0; pthread_cond_signal(&probe_condition); pthread_mutex_unlock(&probe_lock);
    assert(finish_update()==1 && calls==2);
    FILE *f=fopen(wup_app_path(),"rb"); uint8_t got[300]; assert(f && fread(got,1,sizeof got,f)==sizeof got && !memcmp(got,package,sizeof got)); fclose(f);
    draws=0; assert(check_update()==0 && calls==3 && draws==0); // Already current: no repeated download.
    prepare(0,1,"0.8.13"); assert(!check_update()); kept_old();
    prepare(1,0,"0.8.13"); assert(!check_update()); kept_old();
    prepare(0,0,"0.8.13"); truncate_download=1; assert(!check_update()); kept_old();
    prepare(0,0,"0.8.13"); cancel_download=1; assert(!check_update()); kept_old();
    prepare(0,0,"0.8.13"); write_failure=1; assert(!check_update()); kept_old();
    write_failure=0; prepare(0,0,"0.8.13"); rename_failure=1; assert(!check_update()); kept_old();
    rename_failure=0; prepare(0,0,"0.8.13"); probe_failure=1;
    strcpy(session_notice,"unchanged"); assert(!check_update() && !draws && !strcmp(session_notice,"unchanged")); kept_old();
    prepare(0,0,"0.8.16"); clock_known=0; probe_transient=1;
    assert(check_update()==1 && clock_requests==1 && !http_date_requests && calls==3); // clock bootstrap, failed check, retry, download
    // NTP blocked: the clock comes from an HTTP Date header instead of giving up.
    prepare(0,0,"0.8.17"); clock_known=0; sntp_blocked=1;
    assert(check_update()==1 && http_date_requests==1 && calls==2);
    sntp_blocked=0;
    // Shutdown signals an in-flight check without waiting for its timeout.
    prepare(0,0,"0.8.13");
    pthread_mutex_lock(&probe_lock); probe_block=1; pthread_mutex_unlock(&probe_lock);
    dswu_start();
    pthread_mutex_lock(&probe_lock); while(!probe_entered) pthread_cond_wait(&probe_condition,&probe_lock);
    dswu_stop(); assert(__atomic_load_n(&update_stop,__ATOMIC_RELAXED));
    probe_block=0; pthread_cond_signal(&probe_condition); pthread_mutex_unlock(&probe_lock);
    assert(!finish_update() && !draws); kept_old();
    dswu_manifest parsed; assert(!dswu_manifest_parse("{}",2,&parsed));
    assert(!dswu_manifest_parse("{\"size\":9999999999}",19,&parsed));
    remove(wup_app_path()); remove("/apps/dualscreen-update.log"); assert(!rmdir(directory));
    puts("GamePad update: verified install, no repeat, cancellation, blocked NTP, corruption, wrong app, truncation and storage failures passed");
}
