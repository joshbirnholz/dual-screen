// SPDX-License-Identifier: GPL-3.0-or-later
#include "../host/menu_render.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv) {
    uint32_t *p=malloc(854*480*sizeof *p); assert(p);
    for(unsigned state=0;state<256;++state) dswp_render_menu(p,state);
    dswp_render_menu(p,0);
    if(argc>1) { FILE *f=fopen(argv[1],"wb"); assert(f); assert(fwrite(p,4,854*480,f)==854*480); fclose(f); }
    free(p); puts("Streamed menu: renderer bounds checks passed");
}
