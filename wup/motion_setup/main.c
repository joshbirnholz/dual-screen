// SPDX-License-Identifier: GPL-3.0-or-later
#include "wup.h"
#include "wupk.h"
#include "../companion/motion_store.h"
WUP_APP("Dualscreen Motion Setup");
static int read_factory(unsigned address,uint8_t *out,unsigned size) {
    // The flash tools use byte reads: long UIC EEPROM replies are unreliable.
    for(unsigned i=0;i<size;++i) {
        unsigned a=address+i;
        uint8_t q[4]={3,(uint8_t)(a>>8),(uint8_t)a,1};
        if(WUPK->uic(q,4,out+i,1)) return -1;
        wup_sleep(5);
    }
    return 0;
}
int main(void) {
    gfx_fill(0,0,854,480,RGB(13,15,23));
    gfx_text(&font_title,40,65,"Dualscreen Motion Setup",RGB(235,240,247));
    gfx_text(&font_body,40,125,"Reading factory calibration...",RGB(153,166,189));
    gfx_present_all();
    dswc_motion_calibration calibration; dswc_motion_load(&calibration,read_factory);
    int ok=dswc_motion_save(&calibration);
    gfx_fill(0,95,854,385,RGB(13,15,23));
    gfx_text(&font_body,40,135,ok?"Calibration saved.":"Could not save calibration.",RGB(235,240,247));
    gfx_text(&font_body,40,185,ok?"Fully power the GamePad off and back on.":"Factory values were unavailable or storage failed.",RGB(153,166,189));
    gfx_text(&font_body,40,230,ok?"Then open Dualscreen to use motion input.":"Motion will remain disabled; Dualscreen still works.",RGB(153,166,189));
    gfx_present_all();
    // No button is required if EEPROM access has interrupted input polling.
    wup_sleep(12000);
    return ok?0:1;
}
