// SPDX-License-Identifier: GPL-3.0-or-later
#include "wup.h"
#include "motion_factory.h"
#include "eeprom.h"

static int read_factory(unsigned address,uint8_t *out,unsigned size) {
    for(unsigned i=0;i<size;++i) {
        int result=-3;
        for(int attempt=0;attempt<3;++attempt) {
            result=dswe_read_factory_byte(address+i,out+i);
            if(result!=-3) break;
            wup_sleep(5);
        }
        if(result) return -1;
        // Let normal input polling run between completed transactions.
        wup_sleep(5);
    }
    return 0;
}
void dswc_motion_factory_load(dswc_motion_calibration *calibration) {
    dswc_motion_load(calibration,read_factory);
}
