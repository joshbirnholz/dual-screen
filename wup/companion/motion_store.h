// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "motion.h"
#include <stdio.h>
#include <errno.h>
#ifndef DSWC_MOTION_STORE
#define DSWC_MOTION_STORE "/dualscreen-motion.dat"
#endif
#define DSWC_MOTION_RECORD 62
static inline void dswc_motion_encode(uint8_t out[DSWC_MOTION_RECORD],const dswc_motion_calibration *c) {
    memset(out,0,DSWC_MOTION_RECORD); memcpy(out,"DSMC",4); out[4]=1; out[5]=(uint8_t)c->valid;
    for(unsigned i=0;i<13;++i) for(unsigned j=0;j<4;++j) out[8+i*4+j]=(uint8_t)((uint32_t)c->values[i]>>(8*j));
    uint16_t crc=dswc_crc16(out,60); out[60]=(uint8_t)crc; out[61]=(uint8_t)(crc>>8);
}
static inline int dswc_motion_decode(dswc_motion_calibration *c,const uint8_t in[DSWC_MOTION_RECORD]) {
    memset(c,0,sizeof *c);
    if(memcmp(in,"DSMC",4) || in[4]!=1 || in[5]!=3 || in[6] || in[7] || dswc_u16(in+60)!=dswc_crc16(in,60)) return 0;
    for(unsigned i=0;i<13;++i) c->values[i]=(int32_t)dswc_u32(in+8+i*4);
    c->valid=in[5]; return 1;
}
static inline int dswc_motion_restore(dswc_motion_calibration *c) {
    uint8_t record[DSWC_MOTION_RECORD]; memset(c,0,sizeof *c);
    FILE *f=fopen(DSWC_MOTION_STORE,"rb"); if(!f) return 0;
    int ok=fread(record,1,sizeof record,f)==sizeof record && fgetc(f)==EOF; fclose(f);
    return ok && dswc_motion_decode(c,record);
}
static inline int dswc_motion_save(const dswc_motion_calibration *c) {
    if(c->valid!=3) return 0;
    uint8_t record[DSWC_MOTION_RECORD]; dswc_motion_encode(record,c);
    FILE *f=fopen(DSWC_MOTION_STORE ".tmp","wb"); if(!f) return 0;
    int ok=fwrite(record,1,sizeof record,f)==sizeof record;
    if(fclose(f)) ok=0;
    if(ok && !rename(DSWC_MOTION_STORE ".tmp",DSWC_MOTION_STORE)) return 1;
    int saved_errno=errno;
    remove(DSWC_MOTION_STORE ".tmp"); errno=saved_errno; return 0;
}
