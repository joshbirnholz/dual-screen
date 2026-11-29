// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <math.h>
#define DSWP_REFRESH_PERIOD 0.0166833
// Phase is learned from the earliest sample in a window, since network delay
// can only make a vblank look late. Keep the nominal period: estimating its
// frequency from a short, jittery Wi-Fi window feeds arrival noise into the
// video rate. Slewing the phase also accommodates small oscillator drift.
typedef struct {
    double base, period, minimum;
    unsigned samples;
    int locked;
} dswp_refresh_clock;
static inline void dswp_refresh_seen(dswp_refresh_clock *c, double vblank) {
    if (!c->period) { c->period=DSWP_REFRESH_PERIOD; c->base=vblank; }
    double error=remainder(vblank-c->base,c->period);
    if (!c->samples || error<c->minimum) c->minimum=error;
    if (++c->samples<64) return;
    double correction=c->minimum;
    if (c->locked) {
        correction*=0.25;
        if (correction>0.0001) correction=0.0001;
        if (correction< -0.0001) correction= -0.0001;
    }
    c->base+=correction;
    c->base+=floor((vblank-c->base)/c->period)*c->period;
    c->samples=0; c->locked=1;
}
