// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
enum { DSWP_MENU_UP=1, DSWP_MENU_DOWN=2, DSWP_MENU_A=4, DSWP_MENU_B=8, DSWP_MENU_HOME=16 };
enum { DSWP_MENU_NONE, DSWP_MENU_DISCONNECT };
typedef struct { int open, focus, pointer, held_row, touching, wait_release; } dswp_menu;
static inline void dswp_menu_init(dswp_menu *m) { *m=(dswp_menu){0}; m->held_row=-1; }
// Pure input state: opening/closing this menu never operates the decoder or
// framebuffer. The host renders it into the existing video stream.
static inline int dswp_menu_step(dswp_menu *m, unsigned pressed, int down, int x, int y) {
    if (pressed&DSWP_MENU_HOME) {
        m->open=!m->open; m->focus=0; m->pointer=0; m->held_row=-1;
        m->touching=0; m->wait_release=down; return DSWP_MENU_NONE;
    }
    if (!m->open) return DSWP_MENU_NONE;
    if (pressed&DSWP_MENU_B) { m->open=0; return DSWP_MENU_NONE; }
    if (pressed&(DSWP_MENU_UP|DSWP_MENU_DOWN)) {
        if ((pressed&DSWP_MENU_UP) && m->focus>0) --m->focus;
        if ((pressed&DSWP_MENU_DOWN) && m->focus<1) ++m->focus;
        m->pointer=0; m->held_row=-1;
    }
    if (pressed&DSWP_MENU_A) {
        if (m->focus==1) return DSWP_MENU_DISCONNECT;
        m->open=0; return DSWP_MENU_NONE;
    }
    if (m->wait_release) { if (!down) m->wait_release=0; return DSWP_MENU_NONE; }
    int row=down && x>=36 && x<818 && y>=144 && y<276?(y-144)/72:-1;
    if (row>=0 && y>=144+row*72+60) row=-1;
    if (down) {
        m->pointer=1;
        if (!m->touching) m->held_row=row;
        else if (row!=m->held_row) m->held_row=-1;
        m->touching=1;
    } else if (m->touching) {
        int chosen=m->held_row; m->touching=0; m->held_row=-1;
        if (chosen==1) return DSWP_MENU_DISCONNECT;
        if (chosen==0) m->open=0;
    }
    return DSWP_MENU_NONE;
}
static inline unsigned dswp_menu_visual(const dswp_menu *m) {
    return (unsigned)m->focus | ((unsigned)(m->held_row+1)<<1) | (m->pointer?128u:0u);
}
