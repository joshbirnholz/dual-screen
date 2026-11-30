// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "wup_https.h"
#include "update_format.h"
#define DSWU_RELEASE "https://github.com/joshbirnholz/dual-screen/releases/download/nightly/"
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
static int dswu_choice(int install) {
    update_action=install?"Update":"OK"; dswu_draw();
    unsigned held=wup_buttons();
    for(;;) {
        unsigned buttons=wup_buttons(),pressed=buttons&~held; held=buttons;
        pressed|=dswc_touch_guide(install?"Update":"OK");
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
// Startup only: never run HTTPS or flash writes during a streaming session.
// Returns 1 after installing so main returns to the Homebrew Menu.
static int dswu_check(void) {
    const char *path=wup_app_path(); char current[16]={0},temporary[192]; uint8_t header[112];
    if(!path || strncmp(path,"/apps/",6) || strlen(path)>160) {
        snprintf(session_notice,sizeof session_notice,"Update checks need an installed app launched from the Homebrew Menu."); return 0;
    }
    FILE *self=fopen(path,"rb"); if(!self) {
        snprintf(session_notice,sizeof session_notice,"Could not read the installed app to check for updates."); return 0;
    }
    int ok=fread(header,1,sizeof header,self)==sizeof header && dswc_u32(header)==0x30505557u && memchr(header+96,0,16);
    fclose(self); if(!ok) return 0; memcpy(current,header+96,16);
    update_title="Checking for Updates..."; update_detail="You can go back and connect without updating.";
    update_total=update_bytes=0; update_cancel=0; dswu_draw();
    wup_https_opts options={0}; options.timeout_ms=7000; options.idle=dswu_idle;
    dswu_json json={0}; int status=wup_https_get(DSWU_RELEASE "dualscreen-gamepad.json",&options,dswu_json_body,&json);
    if(update_cancel) return 0;
    dswu_manifest manifest;
    if(status!=200 || !dswu_manifest_parse(json.text,json.size,&manifest)) {
        printf("GamePad update check failed: status=%d\n",status);
        snprintf(session_notice,sizeof session_notice,status==WUP_HTTPS_ENOTIME?
            "Set the Homebrew Menu's clock to check for updates.":"Could not check for GamePad updates. You can still connect."); return 0;
    }
    if(!dswu_newer(manifest.version,current)) return 0;
    char title[96]; snprintf(title,sizeof title,"GamePad Update Available: %s",manifest.version);
    update_title=title; update_detail="Update Dualscreen, then reopen it from the Homebrew Menu."; dswu_draw();
    if(!dswu_choice(1)) return 0;
    snprintf(temporary,sizeof temporary,"%s.update",path);
    FILE *file=fopen(temporary,"wb");
    if(!file) { update_title="Could Not Save the Update"; update_detail="The installed app has not changed."; dswu_draw(); dswu_choice(0); return 0; }
    update_title="Downloading Update..."; update_detail="Keep the GamePad powered on. Back cancels the download.";
    update_total=manifest.size; update_cancel=0; dswu_draw();
    dswu_download download={file,0,&manifest};
    status=wup_https_get(DSWU_RELEASE "dualscreen-gamepad.wup",&options,dswu_file_body,&download);
    ok=status==200 && download.size==manifest.size && !update_cancel;
    if(fclose(file)) ok=0;
    if(ok) { update_title="Verifying Update..."; update_detail="Checking the saved download before installing it."; dswu_draw(); ok=dswu_verify(temporary,&manifest); }
    if(ok) ok=rename(temporary,path)==0; // LittleFS atomically replaces the old app.
    if(!ok) {
        remove(temporary); update_total=0;
        update_title=update_cancel?"Update Cancelled":"Could Not Install the Update";
        update_detail="The installed app has not changed. Try again next time."; dswu_draw(); dswu_choice(0); return 0;
    }
    update_total=0; update_title="Update Installed"; update_detail="Open Dualscreen again from the Homebrew Menu.";
    dswu_draw(); dswu_choice(0); return 1;
}
