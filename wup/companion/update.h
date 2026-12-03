// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "wup_https.h"
#include <pthread.h>
#include <time.h>
#include "update_format.h"
// Which channel's release this app updates from: the one it was built for.
// wup/build-apps.sh writes update_channel.h for a Release build; without it,
// as in a build made by hand, it is Nightly. See cmake/channel.cmake.
#if __has_include("update_channel.h")
#include "update_channel.h"
#endif
#ifndef DSWU_CHANNEL
#define DSWU_CHANNEL "nightly"
#endif
#define DSWU_RELEASE "https://github.com/joshbirnholz/dual-screen/releases/download/" DSWU_CHANNEL "/"
static const char *update_title,*update_detail,*update_action;
static unsigned update_bytes,update_total,update_draw_at;
static int update_cancel;
static void dswu_draw(void) {
    gfx_fill(0,0,854,480,RGB(13,15,23));
    gfx_text(&font_picker_title,51,65,"Dualscreen",RGB(235,240,247));
    gfx_text(&font_picker_row,51,150,update_title,RGB(235,240,247));
    gfx_text(&font_picker_detail,51,198,update_detail,RGB(153,166,189));
    if(update_total) {
        char progress[64]; snprintf(progress,sizeof progress,"%u / %u KB",update_bytes/1024,update_total/1024);
        gfx_text(&font_picker_detail,51,244,progress,RGB(153,166,189));
    }
    dswc_guide(update_action); gfx_present_all();
}
static void dswu_idle(void) {
    if((wup_buttons()&(WUP_B|WUP_HOME)) || (dswc_touch_guide(0)&WUP_B)) update_cancel=1;
    if((uint32_t)(wup_us()-update_draw_at)>200000u) { update_draw_at=wup_us(); dswu_draw(); }
}
static int dswu_choice(void) {
    update_action="OK"; dswu_draw();
    unsigned held=wup_buttons();
    for(;;) {
        unsigned buttons=wup_buttons(),pressed=buttons&~held; held=buttons;
        pressed|=dswc_touch_guide("OK");
        if(pressed&(WUP_B|WUP_HOME)) { update_action=0; return 0; }
        if(pressed&WUP_A) { update_action=0; return 1; }
        wup_sleep(10);
    }
}
typedef struct { char text[1024]; unsigned size; } dswu_json;
static int dswu_json_body(void *arg,const uint8_t *data,size_t n,long long total) {
    (void)total; dswu_json *j=arg;
    if(update_cancel || n>sizeof j->text-1-j->size) return 1;
    memcpy(j->text+j->size,data,n); j->size+=(unsigned)n; j->text[j->size]=0; return 0;
}
typedef struct { FILE *file; unsigned size; const dswu_manifest *manifest; } dswu_download;
static int dswu_file_body(void *arg,const uint8_t *data,size_t n,long long total) {
    dswu_download *d=arg;
    if(update_cancel || (total>=0 && (unsigned long long)total!=d->manifest->size) || n>d->manifest->size-d->size ||
       fwrite(data,1,n,d->file)!=n) return 1;
    d->size+=(unsigned)n; update_bytes=d->size; dswu_idle(); return 0;
}
static int dswu_verify(const char *path,const dswu_manifest *manifest) {
    FILE *f=fopen(path,"rb"); if(!f) return 0;
    uint8_t block[1024],digest[32]; br_sha256_context hash; br_sha256_init(&hash);
    unsigned size=0; size_t n; int header=0;
    while((n=fread(block,1,sizeof block,f))!=0) {
        if(!size) header=dswu_package_header(block,(unsigned)n,manifest);
        br_sha256_update(&hash,block,n); size+=(unsigned)n;
    }
    int ok=!ferror(f) && header && size==manifest->size; if(fclose(f)) ok=0;
    br_sha256_out(&hash,digest); return ok && !memcmp(digest,manifest->sha256,32);
}
// The worker only fetches metadata. Graphics, input and installation belong
// to the main thread; a completed offer waits until Home is idle.
static pthread_t update_thread;
static int update_thread_started,update_ready,update_stop;
static char update_current[16],update_report[640];
static dswu_manifest update_found;
static void dswu_background_idle(void) { wup_sleep(1); }
static int dswu_probe_body(void *arg,const uint8_t *data,size_t n,long long total) {
    if(__atomic_load_n(&update_stop,__ATOMIC_RELAXED)) return 1;
    return dswu_json_body(arg,data,n,total);
}
static void *dswu_probe(void *arg) {
    (void)arg;
    // An older menu may launch an app before its own SNTP reply arrives, and
    // some networks block NTP entirely. Bootstrap real network time (SNTP,
    // then a plain HTTP Date header) rather than disabling certificate checks.
    if(!wup_time_known()) {
        wup_net_time();
        for(int i=0;i<100 && !wup_time_known() && !__atomic_load_n(&update_stop,__ATOMIC_RELAXED);++i) wup_sleep(100);
    }
    int sntp_known=wup_time_known();
    wup_https_opts options={0}; options.timeout_ms=15000; options.idle=dswu_background_idle;
    int status=0,found=0;
    unsigned report_size=(unsigned)snprintf(update_report,sizeof update_report,"version=%s clock-known=%d epoch=%lld\n",update_current,sntp_known,(long long)time(0));
    for(int attempt=0;attempt<3 && !__atomic_load_n(&update_stop,__ATOMIC_RELAXED);++attempt) {
        if(!wup_time_known()) {
            int known=wup_https_time();
            if(report_size<sizeof update_report) report_size+=(unsigned)snprintf(update_report+report_size,sizeof update_report-report_size,"http-date=%d epoch=%lld\n",known,(long long)time(0));
        }
        dswu_json json={0};
        status=wup_https_get(DSWU_RELEASE "dualscreen-gamepad.json",&options,dswu_probe_body,&json);
        int valid=status==200 && dswu_manifest_parse(json.text,json.size,&update_found);
        found=valid && dswu_newer(update_found.version,update_current);
        if(report_size<sizeof update_report) report_size+=(unsigned)snprintf(update_report+report_size,sizeof update_report-report_size,"attempt=%d status=%d tls-error=%d bytes=%u valid=%d offered=%d\n",attempt+1,status,wup_https_tls_error(),json.size,valid,found);
        if(status==200) break;
        for(int pause=0;pause<10*(attempt+1) && !__atomic_load_n(&update_stop,__ATOMIC_RELAXED);++pause) wup_sleep(100);
    }
    if(status!=200) printf("GamePad update check failed: status=%d\n",status);
    __atomic_store_n(&update_ready,found?1:2,__ATOMIC_RELEASE);
    return 0;
}
static void dswu_start(void) {
    const char *path=wup_app_path(); uint8_t header[112];
    if(!path || strncmp(path,"/apps/",6) || strlen(path)>160) return;
    FILE *self=fopen(path,"rb"); if(!self) return;
    int ok=fread(header,1,sizeof header,self)==sizeof header && dswc_u32(header)==0x30505557u && memchr(header+96,0,16);
    fclose(self); if(!ok) return;
    memcpy(update_current,header+96,16);
    update_cancel=0;
    __atomic_store_n(&update_stop,0,__ATOMIC_RELAXED);
    __atomic_store_n(&update_ready,0,__ATOMIC_RELAXED);
    pthread_attr_t attributes; pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes,32768);
    update_thread_started=pthread_create(&update_thread,&attributes,dswu_probe,0)==0;
    pthread_attr_destroy(&attributes);
}
static void dswu_stop(void) {
    __atomic_store_n(&update_stop,1,__ATOMIC_RELAXED);
    // On app exit libwup closes sockets and stops all remaining app threads.
    // Do not make Back wait for an outstanding DNS/TLS timeout.
}
// -1: no offer; 0: dismissed/failed; 1: installed (return to Homebrew Menu).
static int dswu_poll(void) {
    int ready=__atomic_load_n(&update_ready,__ATOMIC_ACQUIRE);
    if(!update_thread_started || !ready) return -1;
    pthread_join(update_thread,0); update_thread_started=0;
    // This runs only on idle Home. Never write flash from the network worker
    // while a game may be streaming on the other thread.
    FILE *report=fopen("/apps/dualscreen-update.log","w");
    if(report) { fputs(update_report,report); fclose(report); }
    if(ready!=1) return -1;
    const char *path=wup_app_path(); char temporary[192];
    const dswu_manifest manifest=update_found;
    wup_https_opts options={0}; options.timeout_ms=7000; options.idle=dswu_idle;
    int status,ok;
    char title[96]; snprintf(title,sizeof title,"GamePad Update Available: %s",manifest.version);
    update_title=title; update_detail="Dualscreen will need to be reopened from the Homebrew Menu after it updates."; dswu_draw();
    if(!dswu_choice()) return 0;
    snprintf(temporary,sizeof temporary,"%s.update",path);
    FILE *file=fopen(temporary,"wb");
    if(!file) { update_title="Could Not Save the Update"; update_detail="It will be offered again the next time Dualscreen opens."; dswu_draw(); dswu_choice(); return 0; }
    update_title="Downloading Update..."; update_detail="";
    update_total=manifest.size; update_cancel=0; dswu_draw();
    dswu_download download={file,0,&manifest};
    status=wup_https_get(DSWU_RELEASE "dualscreen-gamepad.wup",&options,dswu_file_body,&download);
    ok=status==200 && download.size==manifest.size && !update_cancel;
    if(fclose(file)) ok=0;
    if(ok) { update_title="Installing Update..."; update_detail=""; dswu_draw(); ok=dswu_verify(temporary,&manifest); }
    if(ok) ok=rename(temporary,path)==0; // LittleFS atomically replaces the old app.
    if(!ok) {
        remove(temporary); update_total=0;
        if(update_cancel) return 0; // Back was pressed: straight to Home.
        update_title="Could Not Install the Update";
        update_detail="It will be offered again the next time Dualscreen opens."; dswu_draw(); dswu_choice(); return 0;
    }
    update_total=0; update_title="Update Installed"; update_detail="Open Dualscreen again from the Homebrew Menu.";
    dswu_draw(); dswu_choice(); return 1;
}
