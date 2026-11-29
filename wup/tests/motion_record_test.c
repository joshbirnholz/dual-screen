#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "wup.h"
#include "wupk.h"
#include "../companion/motion_record.h"
#define TEST_PATH "build/tests/motion-record.csv"
const font_t font_picker_title={0},font_picker_row={0},font_picker_detail={0};
static uint32_t clock_us,sequence;
static uint8_t report[128];
static int mode;
static recorder_kernel kernel={5,&sequence,report};
recorder_kernel *WUPK=&kernel;
uint32_t wup_us(void) { clock_us+=3; return clock_us; }
void wup_sleep(int ms) { clock_us+=(uint32_t)ms*1000; if(mode!=2) ++sequence; }
unsigned wup_buttons(void) { return mode==1?WUP_B:0; }
unsigned wup_irq_off(void) { return 123; }
void wup_irq_restore(unsigned state) { assert(state==123); }
void gfx_fill(int x,int y,int w,int h,uint16_t c) { (void)x;(void)y;(void)w;(void)h;(void)c; }
void gfx_text(const font_t *f,int x,int y,const char *s,uint16_t c) { (void)f;(void)x;(void)y;(void)s;(void)c; }
void gfx_present_all(void) {}
static void result(const char *expected,int complete) {
    FILE *f=fopen(TEST_PATH,"r"); assert(f);
    char line[512]; int ending=0,rows=0; unsigned counts[9]={0};
    const char *stages[]={"screen_up","screen_down","upright","upside_down","right_down","left_down","tilt_top_away","turn_screen_left","roll_right"};
    while(fgets(line,sizeof line,f)) {
        if(strstr(line,expected)) ending=1;
        for(unsigned i=0;i<9;++i) if(!strncmp(line,stages[i],strlen(stages[i])) && line[strlen(stages[i])]==',') {
            ++counts[i]; ++rows;
            assert(strstr(line,",-257,0,0,-8388608,0,0\n"));
        }
    }
    fclose(f); assert(ending);
    if(complete) { for(unsigned i=0;i<9;++i) assert(counts[i]>=100 && counts[i]<=125); }
    else assert(!rows);
    assert(!unlink(TEST_PATH));
}
int main(void) {
    dswc_motion_calibration calibration={.valid=3};
    report[15]=0xff; report[16]=0xfe; report[23]=0x80;
    assert(!dswc_motion_record(&calibration)); result("# result=complete",1);
    mode=1; assert(!dswc_motion_record(&calibration)); result("# result=cancelled",0);
    mode=2; assert(dswc_motion_record(&calibration)==1); result("# result=input_stalled",0);
    assert(!mkdir(TEST_PATH,0700));
    assert(dswc_motion_record(&calibration)==1);
    assert(!rmdir(TEST_PATH));
    puts("GamePad guided motion log: all nine stages, signed samples, cancellation, stalled input and save failures passed");
}
