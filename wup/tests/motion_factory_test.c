#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../companion/motion_factory.h"

static uint8_t eeprom[0x300];
static unsigned reads,sleeps;
static int busy;
void wup_sleep(int milliseconds) { assert(milliseconds==5); ++sleeps; }
int dswe_read_factory_byte(unsigned address,uint8_t *out) {
    ++reads;
    if(busy) { if(busy>0) --busy; return -3; }
    assert(address>=0x1200 && address-0x1100<sizeof eeprom);
    *out=eeprom[address-0x1100]; return 0;
}
static void put16(unsigned offset,unsigned value) {
    eeprom[offset]=(uint8_t)value; eeprom[offset+1]=(uint8_t)(value>>8);
}
static void crc(unsigned offset,unsigned size) { put16(offset+size,dswc_crc16(eeprom+offset,size)); }
int main(void) {
    for(unsigned i=0;i<3;++i) {
        put16(0x219+i*2,8192);
        eeprom[0x12c+9+i*3+1]=16;
    }
    eeprom[0x13e]=90; crc(0x213,12); crc(0x12c,19);
    dswc_motion_calibration calibration;
    busy=2; dswc_motion_factory_load(&calibration);
    assert(calibration.valid==3 && calibration.values[0]==0 && calibration.values[3]==8192);
    assert(reads==14+21+2 && sleeps==reads);
    // Every launch reads the hardware again; no persisted record or previous
    // in-memory result can mask a changed factory record or a failed read.
    put16(0x213,20); crc(0x213,12);
    unsigned previous=reads; dswc_motion_factory_load(&calibration);
    assert(calibration.valid==3 && calibration.values[0]==20 && reads==previous+35);
    memset(eeprom,0,sizeof eeprom); dswc_motion_factory_load(&calibration);
    assert(!calibration.valid);
    busy=-1; reads=0; dswc_motion_factory_load(&calibration);
    assert(!calibration.valid && reads==15);
    puts("GamePad motion startup: live factory reads, changed values, busy retries and no-file initialization passed");
    return 0;
}
