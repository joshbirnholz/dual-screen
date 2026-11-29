// SPDX-License-Identifier: GPL-3.0-or-later
#include "../host/refresh_clock.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static void exercise(double drift) {
    dswp_refresh_clock c={0}; uint32_t rng=1;
    double true_period=DSWP_REFRESH_PERIOD*(1+drift), last_vblank=0;
    for (unsigned i=0;i<20000;++i) {
        double now=1000+i*0.005;
        last_vblank=1000+floor((now-1000)/true_period)*true_period;
        rng=rng*1664525u+1013904223u;
        double delay=0.0002+(rng%3000)*0.000001;
        double previous=c.base; int locked=c.locked;
        dswp_refresh_seen(&c,last_vblank+delay);
        assert(c.period==DSWP_REFRESH_PERIOD);
        if (locked) assert(fabs(remainder(c.base-previous,c.period))<=0.0001001);
    }
    // Follow the display rather than retaining a stale phase. Even after
    // 100 s of drift, a full frame should not be periodically dropped to
    // compensate for an artificial frequency change caused by Wi-Fi noise.
    assert(fabs(remainder(c.base-last_vblank,c.period))<0.0015);
}
int main(void) {
    exercise(0); exercise(0.0001); exercise(-0.0001);
    puts("GamePad refresh clock: jitter and oscillator-drift checks passed");
}
