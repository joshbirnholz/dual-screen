// SPDX-License-Identifier: GPL-3.0-or-later
#include "wup.h"
#include "wupk.h"
#include "picker_fonts.h"
#include "motion_record.h"
#include <stdio.h>
#ifndef DSWC_MOTION_RECORD_PATH
#define DSWC_MOTION_RECORD_PATH "/dualscreen-motion-test.csv"
#endif

static const struct { const char *id,*instruction,*action; } stages[]={
    {"screen_up","Hold the GamePad flat, screen facing up.","Keep it still."},
    {"screen_down","Hold it flat, screen facing down.","Keep it still."},
    {"upright","Hold it upright, screen facing you, top edge up.","Keep it still."},
    {"upside_down","Hold it upright, screen facing you, top edge down.","Keep it still."},
    {"right_down","Hold it upright, with the right grip pointing down.","Keep it still."},
    {"left_down","Hold it upright, with the left grip pointing down.","Keep it still."},
    {"tilt_top_away","Start upright, screen facing you.","Tilt the top edge away once, then hold it there."},
    {"turn_screen_left","Start upright, screen facing you.","Turn the screen to face left once, then hold."},
    {"roll_right","Start upright, screen facing you.","Roll right (right grip down) once, then hold."}
};
static void screen(unsigned stage,int recording,unsigned seconds) {
    gfx_fill(0,0,854,480,RGB(13,15,23));
    char title[80]; snprintf(title,sizeof title,"Motion Test - %u of %u",stage+1,(unsigned)(sizeof stages/sizeof stages[0]));
    gfx_text(&font_picker_title,40,65,title,RGB(235,240,247));
    gfx_text(&font_picker_row,40,145,stages[stage].instruction,RGB(235,240,247));
    gfx_text(&font_picker_row,40,190,!recording && stage>=6?"Hold still. Move only when Recording starts.":stages[stage].action,RGB(235,240,247));
    snprintf(title,sizeof title,"%s: %u seconds",recording?"Recording":"Get ready",seconds);
    gfx_text(&font_picker_row,40,265,title,RGB(153,166,189));
    gfx_text(&font_picker_detail,40,425,"B Cancel - no game connection is needed for this test",RGB(153,166,189));
    gfx_present_all();
}
static void sample(FILE *log,unsigned stage,uint32_t start,uint32_t *last_seq,uint32_t *last_input) {
    uint8_t report[128];
    unsigned irq=wup_irq_off();
    uint32_t seq=*WUPK->report_seq;
    for(unsigned i=0;i<sizeof report;++i) report[i]=WUPK->report[i];
    wup_irq_restore(irq);
    uint32_t now=wup_us();
    if(seq==*last_seq) return;
    *last_seq=seq; *last_input=now;
    fprintf(log,"%s,%u,%u,%d,%d,%d,%d,%d,%d\n",stages[stage].id,(unsigned)((now-start)/1000),seq,
        (int16_t)dswc_u16(report+15),(int16_t)dswc_u16(report+17),(int16_t)dswc_u16(report+19),
        (int)dswc_s24(report+21),(int)dswc_s24(report+24),(int)dswc_s24(report+27));
}
int dswc_motion_record(const dswc_motion_calibration *calibration) {
    FILE *log=fopen(DSWC_MOTION_RECORD_PATH,"w");
    int good=log!=NULL,cancelled=0,stalled=0;
    if(log) {
        fprintf(log,"# Dualscreen GamePad motion test v0.8.11\n# factory_valid=%u\n# factory",calibration->valid);
        for(unsigned i=0;i<13;++i) fprintf(log,",%d",(int)calibration->values[i]);
        fprintf(log,"\n# Kernel API=%u; input is recorded without video, audio or networking\n",WUPK->version);
        fprintf(log,"stage,elapsed_ms,input_sequence,accel_0,accel_1,accel_2,gyro_0,gyro_1,gyro_2\n");
        uint32_t start=wup_us(),last_seq=*WUPK->report_seq,last_input=start;
        for(unsigned stage=0;stage<sizeof stages/sizeof stages[0] && good && !cancelled && !stalled;++stage) {
            for(int recording=0;recording<2 && good && !cancelled && !stalled;++recording) {
                uint32_t begin=wup_us(),length=recording?6000000u:4000000u,last_sample=begin-50000u;
                unsigned shown=0;
                while((uint32_t)(wup_us()-begin)<length) {
                    uint32_t now=wup_us(),elapsed=now-begin;
                    unsigned seconds=elapsed>=length?0:(length-elapsed+999999u)/1000000u;
                    if(seconds!=shown) { screen(stage,recording,seconds); shown=seconds; }
                    if(wup_buttons()&WUP_B) { cancelled=1; break; }
                    if(*WUPK->report_seq!=last_seq && !recording) { last_seq=*WUPK->report_seq; last_input=now; }
                    if(recording && (uint32_t)(now-last_sample)>=50000u) {
                        sample(log,stage,start,&last_seq,&last_input); last_sample=now;
                        if(ferror(log)) { good=0; break; }
                    }
                    if((uint32_t)(wup_us()-last_input)>250000u) { stalled=1; break; }
                    wup_sleep(10);
                }
            }
            if(fflush(log)) good=0;
        }
        fprintf(log,"# result=%s\n",!good?"write_failed":stalled?"input_stalled":cancelled?"cancelled":"complete");
        if(fclose(log)) good=0;
    }
    gfx_fill(0,0,854,480,RGB(13,15,23));
    gfx_text(&font_picker_title,40,65,"Motion Test",RGB(235,240,247));
    const char *result=!good?"The motion test log could not be saved.":stalled?"Input polling stopped during the test.":cancelled?"Motion test cancelled; partial log saved.":"Motion test complete.";
    gfx_text(&font_picker_row,40,145,result,RGB(235,240,247));
    if(good) gfx_text(&font_picker_row,40,200,"Send /dualscreen-motion-test.csv using the menu's FTP server.",RGB(153,166,189));
    gfx_text(&font_picker_detail,40,425,"Returning to the Homebrew Menu in 12 seconds.",RGB(153,166,189));
    gfx_present_all(); wup_sleep(12000);
    return good && !stalled?0:1;
}
