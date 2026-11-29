// SPDX-License-Identifier: GPL-3.0-or-later
#include "../probe/menu_state.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    dswp_menu m; dswp_menu_init(&m);
    assert(dswp_menu_step(&m,DSWP_MENU_HOME,0,0,0)==0 && m.open);
    assert(dswp_menu_step(&m,DSWP_MENU_UP,0,0,0)==0 && m.focus==0);
    assert(dswp_menu_step(&m,DSWP_MENU_A,0,0,0)==0 && !m.open);
    for(int i=0;i<1000;++i) {
        dswp_menu_step(&m,DSWP_MENU_HOME,0,0,0); assert(m.open);
        dswp_menu_step(&m,DSWP_MENU_HOME,0,0,0); assert(!m.open);
    }
    dswp_menu_step(&m,DSWP_MENU_HOME,0,0,0);
    dswp_menu_step(&m,DSWP_MENU_DOWN,0,0,0); assert(m.focus==1);
    assert(dswp_menu_step(&m,DSWP_MENU_A,0,0,0)==DSWP_MENU_DISCONNECT);
    dswp_menu_init(&m); dswp_menu_step(&m,DSWP_MENU_HOME,0,0,0);
    dswp_menu_step(&m,0,1,70,160); assert(m.held_row==0);
    dswp_menu_step(&m,0,1,70,310); assert(m.held_row==-1);
    assert(dswp_menu_step(&m,0,0,0,0)==0 && m.open); // sliding off cancels
    dswp_menu_step(&m,0,1,70,235);
    assert(dswp_menu_step(&m,0,0,0,0)==DSWP_MENU_DISCONNECT);
    dswp_menu_init(&m); dswp_menu_step(&m,DSWP_MENU_HOME,1,70,160);
    dswp_menu_step(&m,0,0,0,0); assert(m.open); // pre-existing game touch ignored
    dswp_menu_step(&m,0,1,70,160); dswp_menu_step(&m,0,0,0,0); assert(!m.open);
    puts("GamePad streamed menu: HOME, Continue, Disconnect and touch-cancellation checks passed");
}
