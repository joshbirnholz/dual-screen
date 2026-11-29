#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#define DSWC_MOTION_STORE "motion.dat"
#define RGB(r,g,b) ((uint16_t)((((unsigned)(r)>>3)<<11)|(((unsigned)(g)>>2)<<5)|((unsigned)(b)>>3)))
static int wup_inflate(void *out,unsigned *size,const void *in,unsigned length) {
    z_stream z={0}; z.next_in=(Bytef *)in; z.avail_in=length; z.next_out=out; z.avail_out=*size;
    if(inflateInit2(&z,-MAX_WBITS)!=Z_OK) return -1;
    int result=inflate(&z,Z_FINISH); *size=(unsigned)z.total_out; inflateEnd(&z); return result==Z_STREAM_END?0:-1;
}
#include "../companion/json.h"
#include "../companion/icon.h"
#include "../companion/motion_store.h"
#include "../companion/brightness.h"
// A 768-byte configuration blob, as returned by the stock service. It is
// physically stored at 0x1100; record offsets below are relative to this blob.
static uint8_t factory_blob[0x300];
#define accel (factory_blob+0x11e)
#define gyro (factory_blob+0x1ac)
static unsigned factory_reads[5],factory_read_count;
static void put16(uint8_t *p,unsigned v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void put32(uint8_t *p,uint32_t v) { for(int i=0;i<4;++i) p[i]=(uint8_t)(v>>(i*8)); }
static int read_factory(unsigned address,uint8_t *p,unsigned n) {
    assert(factory_read_count<5);
    factory_reads[factory_read_count++]=address;
    if(address<0x1100 || address-0x1100+n>sizeof factory_blob) return -1;
    memcpy(p,factory_blob+(address-0x1100),n); return 0;
}
int main(void) {
    assert(dswc_brightness_command((const uint8_t[]){'L',1,5,0},4)==5);
    assert(dswc_brightness_command((const uint8_t[]){'L',1,100,0},4)==100);
    assert(dswc_brightness_command((const uint8_t[]){'L',1,0,0},4)==-1);
    assert(dswc_brightness_command((const uint8_t[]){'L',1,101,0},4)==-1);
    assert(dswc_brightness_command((const uint8_t[]){'L',1,70,1},4)==-1);
    assert(dswc_brightness_command((const uint8_t[]){'L',1,70,0},3)==-1);
    dsj_reader r; dsj_token tokens[64]; char text[64];
    const char json[]="{\"ok\":true,\"games\":[{\"id\":\"g1\",\"title\":\"Test \\\"Game\\\"\",\"played\":123}]}";
    assert(dsj_parse(&r,json,sizeof json-1,tokens,64));
    assert(dsj_is(&r,dsj_get(&r,0,"ok"),"true"));
    int games=dsj_get(&r,0,"games"),game=games+1;
    assert(dsj_string(&r,dsj_get(&r,game,"title"),text,sizeof text) && !strcmp(text,"Test \"Game\""));
    assert(dsj_integer(&r,dsj_get(&r,game,"played"),0)==123);
    for(unsigned n=0;n<sizeof json-1;++n) assert(!dsj_parse(&r,json,(int)n,tokens,64));
    assert(!dsj_parse(&r,"{\"ok\":tru}",10,tokens,64));
    assert(!dsj_parse(&r,"{\"x\":\"\\q\"}",11,tokens,64));
    assert(dsj_quote(text,sizeof text,"g\"\\1") && !strcmp(text,"\"g\\\"\\\\1\""));
    assert(dswc_s24((const uint8_t[]){0,0,128})==-8388608);
    assert(dswc_s24((const uint8_t[]){255,255,255})==-1);
    for(int i=0;i<3;++i) { put16(accel+i*2,10); put16(accel+6+i*2,8202); gyro[9+i*3]=0; gyro[10+i*3]=16; gyro[11+i*3]=0; }
    gyro[18]=90; put16(accel+12,dswc_crc16(accel,12)); put16(gyro+19,dswc_crc16(gyro,19));
    dswc_motion_calibration calibration; dswc_motion_load(&calibration,read_factory);
    assert(calibration.valid==3 && calibration.values[0]==10 && calibration.values[3]==8202 && calibration.values[12]==90);
    // Physical addresses are fixed by the EEPROM map, independently of the
    // loader's offset arithmetic. The previous 0x1000 base must fail this test.
    assert(factory_read_count==4 && factory_reads[0]==0x1313 && factory_reads[1]==0x121e &&
        factory_reads[2]==0x122c && factory_reads[3]==0x12ac);
    // Exercise real file replacement and failure reporting in an isolated folder.
    char directory[]="/tmp/dualscreen-motion-XXXXXX",previous[4096];
    assert(getcwd(previous,sizeof previous) && mkdtemp(directory) && !chdir(directory));
    assert(dswc_crc16((const uint8_t *)"123456789",9)==0x6f91);
    assert(dswc_motion_save(&calibration));
    dswc_motion_calibration persisted;
    assert(dswc_motion_restore(&persisted) && !memcmp(&persisted,&calibration,sizeof persisted));
    assert(!remove(DSWC_MOTION_STORE) && !mkdir(DSWC_MOTION_STORE,0700));
    assert(!dswc_motion_save(&calibration) && errno==EISDIR);
    assert(access(DSWC_MOTION_STORE ".tmp",F_OK)!=0);
    assert(!rmdir(DSWC_MOTION_STORE) && !chdir(previous) && !rmdir(directory));
    uint8_t saved[DSWC_MOTION_RECORD]; dswc_motion_encode(saved,&calibration);
    dswc_motion_calibration loaded; assert(dswc_motion_decode(&loaded,saved));
    assert(!memcmp(&loaded,&calibration,sizeof loaded));
    saved[20]^=1; assert(!dswc_motion_decode(&loaded,saved) && !loaded.valid);
    gyro[19]^=1; factory_read_count=0;
    dswc_motion_load(&calibration,read_factory); assert(calibration.valid==1);
    // The newer primary accelerometer record takes precedence over backups.
    memcpy(factory_blob+0x213,accel,14);
    put16(factory_blob+0x213,20);
    put16(factory_blob+0x21f,dswc_crc16(factory_blob+0x213,12));
    factory_read_count=0; dswc_motion_load(&calibration,read_factory);
    assert(calibration.valid==1 && calibration.values[0]==20 && factory_reads[0]==0x1313);
    // Feed a normal compressed discovery icon, then corrupt its checksum.
    uint8_t rgba[64*64*4];
    for(unsigned i=0;i<sizeof rgba;++i) rgba[i]=(uint8_t)(i*37+(i/256));
    uint8_t compressed[18000]; uLongf length=sizeof compressed;
    assert(compress2(compressed,&length,rgba,sizeof rgba,1)==Z_OK);
    dswc_icon icon={0}; unsigned count=((unsigned)length+1199)/1200; uint8_t packet[1226];
    for(unsigned j=count;j>0;--j) {
        unsigned index=j-1,off=index*1200,n=(unsigned)length-off; if(n>1200) n=1200;
        memset(packet,0,26); put32(packet,0x49535344u); put16(packet+4,DSWC_PROTOCOL); put16(packet+6,47821);
        put32(packet+8,dswc_crc32(compressed,(unsigned)length)); put16(packet+12,64); put16(packet+14,64);
        put16(packet+16,index); put16(packet+18,count); put32(packet+20,(uint32_t)length); put16(packet+24,n);
        memcpy(packet+26,compressed+off,n); dswc_icon_piece(&icon,packet,26+n);
    }
    assert(icon.ready && icon.width==64);
    packet[24]^=1; assert(!dswc_icon_piece(&icon,packet,26+dswc_u16(packet+24)));
    puts("GamePad companion: bounded JSON, factory calibration CRCs and reordered game icons passed");
}
