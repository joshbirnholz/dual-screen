#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../motion_setup/eeprom.h"
#include "../companion/motion.h"

typedef struct {
    int begins,ends,writes,reads,phase,fail,busy;
    unsigned elapsed,address;
} fake_uic;
static int begin(void *p) {
    fake_uic *f=p; ++f->begins;
    return f->busy?-3:0;
}
static int write_bytes(void *p,const uint8_t *data,unsigned size) {
    fake_uic *f=p; ++f->writes;
    if(f->fail==f->writes) return -42;
    if(!f->phase) {
        assert(size==1 && data[0]==3);
        f->phase=1;
    } else {
        assert(f->phase==1 && f->elapsed>=60 && size==3 && data[2]==1);
        f->address=(unsigned)data[0]*256+data[1];
        f->phase=2;
    }
    return 0;
}
static void delay(void *p,unsigned us) {
    fake_uic *f=p; assert(f->phase==1); f->elapsed+=us;
}
static int read_byte(void *p,uint8_t *out) {
    fake_uic *f=p; assert(f->phase==2); ++f->reads;
    if(f->fail==3) return -42;
    *out=0x5a; return 0;
}
static void end(void *p) { fake_uic *f=p; ++f->ends; }
static int zeros(unsigned address,uint8_t *out,unsigned size) {
    (void)address; memset(out,0,size); return 0;
}
int main(void) {
    fake_uic fake={0};
    const dswe_bus bus={&fake,begin,write_bytes,delay,read_byte,end};
    uint8_t value=0;
    assert(!dswe_read_byte(&bus,0x1313,&value));
    assert(value==0x5a && fake.begins==1 && fake.ends==1 && fake.writes==2 && fake.reads==1 && fake.address==0x1313);
    for(int fail=1;fail<=3;++fail) {
        memset(&fake,0,sizeof fake); fake.fail=fail; value=0xff;
        assert(dswe_read_byte(&bus,0x12ac,&value)==-42);
        assert(value==0xff && fake.ends==1);
        assert(fake.writes==(fail==1?1:2) && fake.reads==(fail==3?1:0));
    }
    memset(&fake,0,sizeof fake); fake.busy=1;
    assert(dswe_read_byte(&bus,0x1313,&value)==-3);
    assert(fake.begins==1 && !fake.ends && !fake.writes && !fake.reads);
    memset(&fake,0,sizeof fake);
    assert(dswe_read_byte(&bus,0x10ff,&value)==-10);
    assert(dswe_read_byte(&bus,0x1800,&value)==-10);
    assert(dswe_read_byte(&bus,0x1313,NULL)==-10);
    assert(!fake.begins);
    dswc_motion_calibration calibration;
    dswc_motion_load(&calibration,zeros);
    assert(!calibration.valid);
    puts("GamePad EEPROM: staged command timing, bounded address range, cleanup and all-zero rejection passed");
    return 0;
}
