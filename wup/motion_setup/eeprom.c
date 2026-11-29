// SPDX-License-Identifier: GPL-3.0-or-later
// SPI/DMA sequence derived from wup-homebrew/kernel/src/spi.c and the staged
// UIC command in wup-menu/tools/flash/wuptool/source/wup/uic.c (GPL-3.0-or-later).
#include "wup.h"
#include "armcpu.h"
#include "eeprom.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define SPI(o) REG(0xf0004400u+(o))
#define DMA(o) REG(0xf0004040u+(o))
#define UIC_CS 0xf00050fcu
#define FLASH_CS 0xf00050f8u
#define TIMER REG(0xf0000408u)
#define TIMEOUT_US 20000u
static uint8_t buffer[32] __attribute__((aligned(32)));
typedef struct { unsigned irq; } spi_state;

static void delay(void *unused,unsigned us) {
    (void)unused;
    uint32_t start=TIMER;
    while((uint32_t)(TIMER-start)<us) {}
}
static int begin(void *context) {
    spi_state *state=context;
    state->irq=wup_irq_off();
    // Never steal an in-progress kernel transaction. With interrupts masked
    // no input poll or flash transaction can start during this short read.
    if(!(SPI(0x04)&0x200) || !(REG(UIC_CS)&0x100) || !(REG(FLASH_CS)&0x100) || (DMA(0)&1)) {
        wup_irq_restore(state->irq);
        return -3;
    }
    REG(0xf0004000u)|=0x8003;
    SPI(0)=0x8018;
    REG(UIC_CS)=0xc200;
    SPI(0x04)&=~0x200u;
    SPI(0x04)&=~2u;
    return 0;
}
static int dma(unsigned mode,unsigned count) {
    DMA(0)=2; DMA(4)=mode; DMA(8)=0; DMA(12)=0;
    DMA(16)=count-1; DMA(20)=(uint32_t)buffer; DMA(0)=1;
    uint32_t start=TIMER;
    while(DMA(0)&1) {
        if((uint32_t)(TIMER-start)>TIMEOUT_US) { DMA(0)=2; return -4; }
    }
    DMA(0)=2;
    return 0;
}
static int write_bytes(void *unused,const uint8_t *data,unsigned size) {
    (void)unused;
    memcpy(buffer,data,size);
    cache_flush(buffer,sizeof buffer);
    SPI(0x18)|=0x80;
    int error=dma(5,size);
    uint32_t start=TIMER;
    while(!error && !(SPI(8)&0x80)) {
        if((uint32_t)(TIMER-start)>TIMEOUT_US) error=-5;
    }
    SPI(8)=0x80; SPI(0x18)&=~0x80u;
    return error;
}
__attribute__((target("arm"),noinline)) static void invalidate(void) {
    __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" :: "r"(buffer) : "memory");
}
static int read_byte(void *unused,uint8_t *out) {
    (void)unused;
    SPI(4)|=0x40; delay(NULL,60); SPI(4)&=~0x40u;
    SPI(4)|=2; SPI(0x20)=1;
    cache_flush(buffer,sizeof buffer);
    int error=dma(4,1);
    SPI(0x20)=0;
    invalidate();
    if(!error) *out=buffer[0];
    return error;
}
static void end(void *context) {
    spi_state *state=context;
    DMA(0)=2; SPI(0x20)=0;
    SPI(4)|=0x200; REG(UIC_CS)=0xc300;
    wup_irq_restore(state->irq);
}
int dswe_read_factory_byte(unsigned address,uint8_t *out) {
    spi_state state={0};
    const dswe_bus bus={&state,begin,write_bytes,delay,read_byte,end};
    return dswe_read_byte(&bus,address,out);
}
