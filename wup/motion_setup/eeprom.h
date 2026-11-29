// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

typedef struct {
    void *context;
    int (*begin)(void *);
    int (*write)(void *,const uint8_t *,unsigned);
    void (*delay_us)(void *,unsigned);
    int (*read)(void *,uint8_t *);
    void (*end)(void *);
} dswe_bus;

// The UIC needs time to decode command 03 before receiving its arguments.
// Keep chip select asserted across both writes, as the reference flash tool
// does; a single four-byte write through WUPK->uic omits this interval.
static inline int dswe_read_byte(const dswe_bus *bus,unsigned address,uint8_t *out) {
    if(!out || address<0x1100 || address>=0x1800) return -10;
    int result=bus->begin(bus->context);
    if(result) return result;
    const uint8_t command=3,arguments[3]={(uint8_t)(address>>8),(uint8_t)address,1};
    result=bus->write(bus->context,&command,1);
    if(!result) {
        bus->delay_us(bus->context,60);
        result=bus->write(bus->context,arguments,3);
    }
    if(!result) result=bus->read(bus->context,out);
    bus->end(bus->context);
    return result;
}
int dswe_read_factory_byte(unsigned address,uint8_t *out);
