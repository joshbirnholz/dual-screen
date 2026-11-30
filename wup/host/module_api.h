// SPDX-License-Identifier: GPL-3.0-or-later
// The only exported symbol is dswp_get_api. No x264 ABI crosses this boundary.
#pragma once
#include <stdint.h>
#include "../third_party/wupstream/wupstream.h"
#include "../nfc_wire.h"
#include "../nfc_write.h"
#define DSWP_MODULE_ABI 6u
typedef struct {
    uint32_t abi, size;
    wupstream *(*open)(const char *, int, int);
    int (*frame)(wupstream *, const void *, int, int);
    int (*audio)(wupstream *, const int16_t *, int);
    int (*input)(wupstream *, wupstream_input_t *);
    int (*mic)(wupstream *, int16_t *, int);
    void (*rumble)(wupstream *, int);
    void (*close)(wupstream *);
    void (*brightness)(wupstream *, int);
    int (*camera)(wupstream *, uint8_t *, int);
    int (*nfc)(wupstream *, uint8_t *, int);
    int (*nfc_write)(wupstream *, uint32_t, const uint8_t *, const uint8_t *);
} dswp_api;
#ifdef __cplusplus
extern "C" {
#endif
const dswp_api *dswp_get_api(uint32_t abi);
#ifdef __cplusplus
}
#endif
