// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "json.h"
#define DSWU_PACKAGE_MAX (2u*1024u*1024u)
typedef struct { char version[16]; uint8_t sha256[32]; unsigned size; } dswu_manifest;
static int dswu_version(const char *text,unsigned out[3]) {
    char tail; return sscanf(text,"%u.%u.%u%c",out,out+1,out+2,&tail)==3 && out[0]<10000 && out[1]<10000 && out[2]<10000;
}
static int dswu_newer(const char *version,const char *current) {
    unsigned a[3],b[3]; if(!dswu_version(version,a) || !dswu_version(current,b)) return 0;
    for(int i=0;i<3;++i) if(a[i]!=b[i]) return a[i]>b[i];
    return 0;
}
static int dswu_hex(char c) { return c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:-1; }
static int dswu_manifest_parse(const char *json,unsigned size,dswu_manifest *out) {
    dsj_reader r; dsj_token t[32]; char hash[65]; unsigned version[3];
    memset(out,0,sizeof *out);
    if(!dsj_parse(&r,json,(int)size,t,32) || !dsj_string(&r,dsj_get(&r,0,"version"),out->version,sizeof out->version) ||
       !dswu_version(out->version,version) || !dsj_string(&r,dsj_get(&r,0,"sha256"),hash,sizeof hash) || strlen(hash)!=64) return 0;
    const int vt=dsj_get(&r,0,"version"), ht=dsj_get(&r,0,"sha256");
    if(vt<0 || ht<0 || t[vt].end-t[vt].start>17 || t[ht].end-t[ht].start!=66) return 0;
    int64_t bytes=dsj_integer(&r,dsj_get(&r,0,"size"),0);
    if(bytes<236 || bytes>DSWU_PACKAGE_MAX) return 0;
    out->size=(unsigned)bytes;
    for(int i=0;i<32;++i) { int a=dswu_hex(hash[i*2]),b=dswu_hex(hash[i*2+1]); if(a<0 || b<0) return 0; out->sha256[i]=(uint8_t)((a<<4)|b); }
    return 1;
}
static int dswu_package_header(const uint8_t *h,unsigned bytes,const dswu_manifest *m) {
    if(bytes<236 || dswc_u32(h)!=0x30505557u || dswc_u32(h+4)<216 || dswc_u32(h+4)>m->size ||
       dswc_u32(h+8)<dswc_u32(h+4) || !dswc_u32(h+12) || dswc_u32(h+8)>m->size ||
       dswc_u32(h+12)>m->size-dswc_u32(h+8) || !(dswc_u32(h+212)&1u)) return 0;
    return !memcmp(h+32,"Dualscreen\0",11) && memchr(h+96,0,16) && !strcmp((const char *)h+96,m->version);
}
