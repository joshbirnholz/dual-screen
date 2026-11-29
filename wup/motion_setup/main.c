// SPDX-License-Identifier: GPL-3.0-or-later
#include "wup.h"
#include "../companion/eeprom.h"
#include "../companion/motion_store.h"
#include <errno.h>
WUP_APP("Dualscreen Motion Setup");

typedef struct {
    unsigned address, size, read_size;
    int error;
    uint8_t bytes[21];
} factory_read;
static factory_read reads[5];
static unsigned read_count;
static int read_factory(unsigned address,uint8_t *out,unsigned size) {
    if(read_count>=sizeof reads/sizeof reads[0] || size>sizeof reads[0].bytes) return -1;
    factory_read *r=&reads[read_count++];
    r->address=address; r->size=size;
    // Keep the byte reads used by the flash tools. Record transport failures
    // separately from a complete reply whose checksum or values are invalid.
    for(unsigned i=0;i<size;++i) {
        unsigned a=address+i;
        // A bounded, interrupt-protected staged transaction preserves the
        // command/argument delay missing from the kernel's combined call.
        for(int attempt=0;attempt<3;++attempt) {
            r->error=dswe_read_factory_byte(a,out+i);
            if(r->error!=-3) break;
            wup_sleep(5);
        }
        if(r->error) return -1;
        r->bytes[i]=out[i]; r->read_size=i+1;
        wup_sleep(5);
    }
    return 0;
}
static void line(FILE *log,int y,const char *text) {
    gfx_text(&font_body,40,y,text,RGB(153,166,189));
    printf("%s\n",text);
    if(log) fprintf(log,"%s\n",text);
}
int main(void) {
    gfx_fill(0,0,854,480,RGB(13,15,23));
    gfx_text(&font_title,40,65,"Dualscreen Motion Setup",RGB(235,240,247));
    gfx_text(&font_body,735,65,"v0.8.9",RGB(153,166,189));
    gfx_text(&font_body,40,125,"Reading factory calibration...",RGB(153,166,189));
    gfx_present_all();
    dswc_motion_calibration calibration; dswc_motion_load(&calibration,read_factory);
    errno=0;
    int available=calibration.valid==3;
    int ok=available && dswc_motion_save(&calibration);
    int save_error=errno,verify_failed=0;
    if(ok) {
        dswc_motion_calibration restored;
        if(!dswc_motion_restore(&restored) || memcmp(&restored,&calibration,sizeof restored)) {
            ok=0; verify_failed=1;
        }
    }
    // Keep a report accessible through the menu's FTP server as well as on
    // screen, including raw records for diagnosing a failed checksum.
    FILE *log=fopen("/dualscreen-motion-setup.log","w");
    gfx_fill(0,95,854,385,RGB(13,15,23));
    gfx_text(&font_body,40,120,ok?"Calibration saved.":available?"Could not save calibration.":"Factory calibration is unavailable.",RGB(235,240,247));
    char text[128];
    snprintf(text,sizeof text,"Accelerometer: %s    Gyroscope: %s",
        calibration.valid&1?"OK":"Unavailable",calibration.valid&2?"OK":"Unavailable");
    line(log,155,text);
    if(log) fprintf(log,"Reader: staged UIC command, 60 us command/argument delay (v0.8.9)\n");
    for(unsigned i=0;i<read_count;++i) {
        const factory_read *r=&reads[i];
        if(r->error) snprintf(text,sizeof text,"%04X: Read error %d at %04X",r->address,r->error,r->address+r->read_size);
        else {
            unsigned actual=dswc_crc16(r->bytes,r->size-2),stored=dswc_u16(r->bytes+r->size-2);
            snprintf(text,sizeof text,"%04X: %s (CRC %04X / %04X)",r->address,
                actual!=stored?"Checksum failed":"Checksum OK",stored,actual);
        }
        line(log,190+(int)i*25,text);
        if(log) {
            fprintf(log,"  Bytes:");
            for(unsigned j=0;j<r->read_size;++j) fprintf(log," %02X",r->bytes[j]);
            fprintf(log,"\n");
        }
    }
    if(!available) snprintf(text,sizeof text,"Storage: Not attempted (factory calibration unavailable)");
    else if(verify_failed) snprintf(text,sizeof text,"Storage: Read-back verification failed");
    else if(!ok) snprintf(text,sizeof text,"Storage: Save failed (error %d)",save_error);
    else snprintf(text,sizeof text,"Storage: Saved and verified /dualscreen-motion.dat");
    line(log,330,text);
    int report_ok=log && !ferror(log);
    if(log && fclose(log)) report_ok=0;
    line(NULL,390,report_ok?"Report: /dualscreen-motion-setup.log":"Report could not be saved. Photograph this screen.");
    line(NULL,425,"Fully power off before opening Dualscreen. Returns in 2 minutes.");
    gfx_present_all();
    // EEPROM queries can interrupt button polling; do not require a button.
    wup_sleep(120000);
    return ok?0:1;
}
