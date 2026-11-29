/* sketch: draw on the GamePad with your finger; the computer holds the picture and streams it back.
 *   build/host/sketch [pad IP]        Dualscreen Hardware Test must be open on the GamePad; HOME opens the streamed menu
 * Touch draws (a steady 440 Hz tone sounds while touching). Left/Right: the colour. Up/Down: the brush.
 * X: a clean page (with a short rumble). Everything the GamePad shows is this program's picture: the line appears
 * under your finger after a trip to the computer and back. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE 1
#else
#define _POSIX_C_SOURCE 200809L
#endif
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wupstream.h"
#include "media_priority.h"
#include "menu_render.h"
#ifndef M_PI
#define M_PI 3.14159265358979
#endif
#define RGB(r, g, b) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16)   /* (WUPSTREAM_RGBA, little-endian) */

static const uint32_t ink[] = { RGB(28, 28, 30), RGB(255, 59, 48), RGB(255, 149, 0), RGB(255, 204, 0), RGB(52, 199, 89), RGB(0, 122, 255), RGB(175, 82, 222) };
#define NINK (int)(sizeof ink / sizeof ink[0])
#define PAPER RGB(250, 248, 244)
static uint32_t page[WUPSTREAM_W * WUPSTREAM_H], screen[WUPSTREAM_W * WUPSTREAM_H];

static void dot(uint32_t *px, int x, int y, int r, uint32_t c) {
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r && x + i >= 0 && x + i < WUPSTREAM_W && y + j >= 0 && y + j < WUPSTREAM_H) px[(y + j) * WUPSTREAM_W + x + i] = c;
}
static void line(int x0, int y0, int x1, int y1, int r, uint32_t c) {      /* (a dot every pixel: smooth at any speed) */
    int n = abs(x1 - x0) > abs(y1 - y0) ? abs(x1 - x0) : abs(y1 - y0);
    for (int k = 0; k <= n; k++) dot(page, x0 + (x1 - x0) * k / (n ? n : 1), y0 + (y1 - y0) * k / (n ? n : 1), r, c);
}

// Sound has its own sample clock. A video frame may be repeated, skipped or
// delayed; none of those changes the number of samples a 48 kHz DAC consumes.
static _Atomic int sound_quit, touching;
static unsigned audio_hitches;
static double seconds(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec+t.tv_nsec/1e9;
}
static void *sound(void *arg) {
    dswp_media_thread_priority();
    wupstream *pad=arg;
    double phase=0, level=0, next=seconds();
    const double step=2*M_PI*440/48000;
    while (!atomic_load(&sound_quit)) {
        int16_t samples[240*2];
        double target=atomic_load(&touching)?0.18:0;
        for (int i=0; i<240; ++i) {
            level+=(target-level)*0.002;
            samples[i*2]=samples[i*2+1]=(int16_t)(sin(phase)*level*32767*0.5);
            phase+=step; if (phase>=2*M_PI) phase-=2*M_PI;
        }
        if (wupstream_audio(pad,samples,240)) break;
        next+=0.005;
        double wait=next-seconds();
        if (wait>0) {
            struct timespec t={0,(long)(wait*1e9)}; nanosleep(&t,NULL);
        } else if (wait< -0.020) {
            // Bound catch-up after a suspended Mac, rather than building a
            // long queue of audio describing an old input state.
            next=seconds(); level=0; ++audio_hitches;
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    printf("looking for a GamePad...\n");
    wupstream *pad = wupstream_open(argc > 1 ? argv[1] : NULL, 30000);
    if (!pad) { printf("none found: is Dualscreen Hardware Test open on the GamePad, on the same network?\n"); return 1; }
    printf("connected: draw on the GamePad; HOME opens the streamed menu\n");
    for (int i = 0; i < WUPSTREAM_W * WUPSTREAM_H; i++) page[i] = PAPER;
    int colour = 0, size = 6, lastx = -1, lasty = -1, rumble = 0;
    pthread_t audio_thread;
    if (pthread_create(&audio_thread,NULL,sound,pad)) {
        fprintf(stderr,"Cannot start the audio sample clock\n");
        wupstream_close(pad); return 1;
    }
    unsigned produced=0;
    const char *stall_setting=getenv("DSWP_PROBE_STALL_MS");
    int stall_ms=stall_setting?atoi(stall_setting):0;
    if (stall_ms<0 || stall_ms>1000) stall_ms=0;
    uint32_t was = 0;
    wupstream_input_t in;
    while (wupstream_input(pad, &in) == 0) {
        // Regression hook: pause picture production while the sound clock and
        // sender keep running. This is also what a host loading a game does.
        if (++produced==30 && stall_ms) {
            struct timespec t={stall_ms/1000,(stall_ms%1000)*1000000L};
            nanosleep(&t,NULL);
        }
        if (in.menu_open) {
            atomic_store(&touching,0); lastx=-1; was=0;
            dswp_render_menu(screen,in.menu_state);
            if (wupstream_frame(pad,screen,WUPSTREAM_W*4,WUPSTREAM_RGBA)) break;
            continue;
        }
        uint32_t press = in.buttons & ~was; was = in.buttons;
        if (press & WUPSTREAM_RIGHT) colour = (colour + 1) % NINK;
        if (press & WUPSTREAM_LEFT) colour = (colour + NINK - 1) % NINK;
        if (press & WUPSTREAM_UP && size < 24) size += 3;
        if (press & WUPSTREAM_DOWN && size > 3) size -= 3;
        if (press & WUPSTREAM_X) { for (int i = 0; i < WUPSTREAM_W * WUPSTREAM_H; i++) page[i] = PAPER; rumble = 8; }
        wupstream_rumble(pad, rumble > 0); if (rumble) rumble--;

        atomic_store(&touching,in.touched);
        if (in.touched) {                                   /* the pen */
            if (lastx < 0) { lastx = in.tx; lasty = in.ty; }
            line(lastx, lasty, in.tx, in.ty, size, ink[colour]);
            lastx = in.tx; lasty = in.ty;

        } else lastx = -1;

        memcpy(screen, page, sizeof page);
        // Both stick positions are shown independently, plus all game buttons.
        dot(screen, 730 + in.lx * 44 / 1100, 70 - in.ly * 44 / 1100, 5, RGB(0,122,255));
        dot(screen, 730 + in.rx * 44 / 1100, 180 - in.ry * 44 / 1100, 5, RGB(175,82,222));
        for (int bit=0; bit<19; ++bit)
            dot(screen, 22+bit*42, 454, 8, in.buttons&(1u<<bit) ? RGB(52,199,89) : RGB(180,180,180));                  /* the page, and on it the brush: its colour and size */
        dot(screen, 36, 36, size + 4, RGB(200, 198, 194)); dot(screen, 36, 36, size, ink[colour]);

        if (wupstream_frame(pad, screen, WUPSTREAM_W * 4, WUPSTREAM_RGBA)) break;
    }
    atomic_store(&sound_quit,1); pthread_join(audio_thread,NULL);
    printf("done: %u audio scheduling hitches\n",audio_hitches);
    wupstream_close(pad);
    return 0;
}
