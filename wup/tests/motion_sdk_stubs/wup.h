#pragma once
#include <stdint.h>
typedef struct { int unused; } font_t;
#define RGB(r,g,b) ((uint16_t)(((r)<<8)|((g)<<3)|(b)))
#define WUP_B 16u
void wup_sleep(int milliseconds);
uint32_t wup_us(void);
unsigned wup_buttons(void);
unsigned wup_irq_off(void);
void wup_irq_restore(unsigned state);
void gfx_fill(int x,int y,int w,int h,uint16_t color);
void gfx_text(const font_t *font,int x,int y,const char *text,uint16_t color);
void gfx_present_all(void);
