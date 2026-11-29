// SPDX-License-Identifier: GPL-3.0-or-later
#include "menu_render.h"
#include "assets/font_aa.h"
#define W 854
#define H 480
#define RGB(r,g,b) ((uint32_t)(r)|((uint32_t)(g)<<8)|((uint32_t)(b)<<16))
static void fill(uint32_t *p,int x,int y,int w,int h,uint32_t c) {
    for(int j=y;j<y+h;++j) for(int i=x;i<x+w;++i) p[j*W+i]=c;
}
static void text(uint32_t *p,const font_t *font,int x,int baseline,const char *s,uint32_t c) {
    int pen=x*4;
    for(;*s;++s) {
        unsigned ch=(unsigned char)*s;
        if(ch<FONT_FIRST || ch>FONT_LAST) ch='?';
        const glyph_t *g=&font->g[ch-FONT_FIRST];
        int gx=(pen+2)/4+g->x, gy=baseline+g->y, stride=(g->w+1)/2;
        const unsigned char *bits=font->bits+g->off;
        for(unsigned j=0;j<g->h;++j) for(unsigned i=0;i<g->w;++i) {
            int xx=gx+(int)i, yy=gy+(int)j;
            if(xx<0 || xx>=W || yy<0 || yy>=H) continue;
            unsigned a=bits[j*stride+i/2]; a=(i&1?a&15:a>>4)*17;
            if(!a) continue;
            uint32_t old=p[yy*W+xx], result=0;
            for(unsigned shift=0;shift<24;shift+=8)
                result|=((((old>>shift)&255)*(255-a)+((c>>shift)&255)*a+127)/255)<<shift;
            p[yy*W+xx]=result;
        }
        pen+=g->adv4;
    }
}
void dswp_render_menu(uint32_t *p,unsigned state) {
    uint32_t bg=RGB(24,27,34), fg=RGB(245,246,250), muted=RGB(180,189,205);
    fill(p,0,0,W,H,bg);
    text(p,&font_title,40,62,"Dualscreen",fg);
    text(p,&font_body,40,100,"Hardware Test / Quick Menu",muted);
    int focus=state&1, pointer=(state&128)!=0, held=((state>>1)&3)-1;
    const char *rows[]={"Continue","Disconnect to Homebrew Menu"};
    for(int i=0;i<2;++i) {
        int y=144+i*72;
        if(i==held) fill(p,40,y+4,774,52,RGB(55,95,130));
        if(!pointer && focus==i) {
            uint32_t ring=RGB(90,180,255);
            fill(p,36,y,782,3,ring); fill(p,36,y+57,782,3,ring);
            fill(p,36,y,3,60,ring); fill(p,815,y,3,60,ring);
        }
        text(p,&font_label,60,y+39,rows[i],fg);
    }
    text(p,&font_small,40,340,"The menu uses the same video stream as the game.",muted);
    text(p,&font_body,40,434,"A Select     B Continue     HOME Continue",muted);
}
