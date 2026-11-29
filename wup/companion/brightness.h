// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
static inline int dswc_brightness_command(const uint8_t *p,unsigned n) {
    return n==4 && p[0]=='L' && p[1]==1 && p[2]>=5 && p[2]<=100 && !p[3] ? p[2] : -1;
}
