// SPDX-License-Identifier: GPL-3.0-or-later
// Offsets are relative to the configuration blob beginning at EEPROM 0x1100.
// Physical map: https://kuribo64.net/wup/doku.php?id=uic#command_03
// Factory record offsets/CRC are documented by libdrc's device-config.cpp:
// https://github.com/opencma/libdrc/blob/master/src/device-config.cpp
#pragma once
#include "wire.h"
typedef struct { int32_t values[13]; unsigned valid; } dswc_motion_calibration;
static inline uint16_t dswc_crc16(const uint8_t *p,unsigned size) {
    uint16_t c=0xffff;
    while(size--) { c^=*p++; for(int i=0;i<8;++i) c=(uint16_t)((c>>1)^((c&1)?0x8408:0)); }
    return c;
}
static inline int32_t dswc_s24(const uint8_t *p) {
    uint32_t v=(uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16;
    return v&0x800000?(int32_t)(v|0xff000000u):(int32_t)v;
}
static inline void dswc_motion_load(dswc_motion_calibration *c,int (*read)(unsigned,uint8_t *,unsigned)) {
    memset(c,0,sizeof *c);
    const unsigned base=0x1100;
    const unsigned accel[]={base+0x213,base+0x11e,base+0x19e},gyro[]={base+0x12c,base+0x1ac};
    uint8_t b[21];
    for(unsigned j=0;j<3;++j) if (!read(accel[j],b,14) && dswc_crc16(b,12)==dswc_u16(b+12)) {
        int valid=1;
        for(int i=0;i<3;++i) {
            c->values[i]=(int16_t)dswc_u16(b+i*2); c->values[3+i]=(int16_t)dswc_u16(b+6+i*2);
            int delta=c->values[3+i]-c->values[i]; if(delta>-1000 && delta<1000) valid=0;
        }
        if(valid) { c->valid|=1; break; }
    }
    for(unsigned j=0;j<2;++j) if (!read(gyro[j],b,21) && dswc_crc16(b,19)==dswc_u16(b+19)) {
        int valid=b[18]!=0;
        for(int i=0;i<3;++i) {
            c->values[6+i]=dswc_s24(b+i*3); c->values[9+i]=dswc_s24(b+9+i*3);
            int delta=c->values[9+i]-c->values[6+i]; if(delta>-1000 && delta<1000) valid=0;
        }
        if(valid) { c->values[12]=b[18]; c->valid|=2; break; }
    }
}
