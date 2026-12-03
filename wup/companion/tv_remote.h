// SPDX-License-Identifier: GPL-3.0-or-later
// The TV remote: the GamePad's TV button opens it, on Home or in a game
// (probe/main.c closes video for it); TV, B, HOME or the close
// button closes it. Its keys are touch only, like the Wii U's own TV remote.
// It sends with the IR port on the GamePad's top edge (libwup wup_ir_send_*,
// kernel API version 8, Homebrew Menu 2.5.0 or later).
//
// Adapted from ravensclawx/wup-homebrew menu/app/remote.c (GPL-3.0-or-later):
// the layout, the brands and their codes. Codes: IRDB
// (github.com/probonopd/irdb, codes/<brand>/TV) and Flipper-IRDB
// (github.com/Lucaslhm/Flipper-IRDB, TVs/<brand>), as noted on each.
#pragma once
#include "tv_remote_icons.h"
#include "tv_remote_fonts.h"
#include <stdio.h>
#include <string.h>
#ifndef DSTV_STORE
#define DSTV_STORE "/dualscreen-tv-remote.dat"
#endif

enum { TK_POWER,TK_INPUT,TK_MUTE,TK_MENU,TK_UP,TK_DOWN,TK_LEFT,TK_RIGHT,TK_OK,TK_BACK,TK_HOME,TK_VOLU,TK_VOLD,TK_CHU,TK_CHD,
       TK_0,TK_1,TK_2,TK_3,TK_4,TK_5,TK_6,TK_7,TK_8,TK_9,TK_DASH,TK_ENTER,TK_CODES,
       TK_NUM=TK_CODES,TK_CHIP,TK_CLOSE,TK_PAD_CLOSE };   // (the last four send nothing)

enum { TP_SAMSUNG,TP_NEC,TP_SONY12 };
typedef struct { const char *name; int proto,addr; short code[TK_CODES]; } dstv_brand;
#define N -1
#define ROKU { 0x97, N, 0x20, N, 0x19, 0x33, 0x1e, 0x2d, 0x2a, 0x66, 0x03, 0x0f, 0x10, N, N, N, N, N, N, N, N, N, N, N, N, N, N }
static const dstv_brand dstv_brands[]={
    /*                              power input mute menu  up  down left right  ok  back home vol+ vol- ch+ ch-   0 .. 9                     dash enter */
    { "Hisense",  TP_NEC, 4,      {  8, 0x0b,  9, 0x43, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x04, 0x4a, 2, 3, 0, 1,   N, N, N, N, N, N, N, N, N, N,  N, N } },   /* Flipper-IRDB Hisense_55U6K */
    { "Insignia", TP_NEC, 0x0586, { 15,  29, 14,  20,  66,  67,  22,  21,  24,  27,   N, 12, 13, 10, 11,   9, 0, 1, 2, 3, 4, 5, 6, 7, 8,  N, 24 } },   /* IRDB Insignia/TV/134,5 */
    { "LG",       TP_NEC, 4,      {  8,  11,  9,  67,  64,  65,   7,   6,  68,  40,   N,  2,  3,  0,  1,  16, 17, 18, 19, 20, 21, 22, 23, 24, 25, N, 68 } },  /* IRDB LG/TV/4,-1 */
    { "Roku",     TP_NEC, 0xc7ea, ROKU },                                                                                      /* Flipper-IRDB TCL_Roku_TV (every Roku TV) */
    { "Samsung",  TP_SAMSUNG, 7,  {  2,   1, 15,  26,  96,  97, 101,  98, 104,  88, 121,  7, 11, 18, 16,  17, 4, 5, 6, 8, 9, 10, 12, 13, 14, N, 104 } }, /* IRDB Samsung/TV/7,7 */
    { "Sony",     TP_SONY12, 1,   { 21,  37, 20,  96, 116, 117,  52,  51, 101,  99,   N, 18, 19, 16, 17,   9, 0, 1, 2, 3, 4, 5, 6, 7, 8,  N, 11 } },   /* IRDB Sony/TV/1,-1 */
    { "TCL",      TP_NEC, 0xc7ea, ROKU },                                                                                      /* (US TCL sets: Roku TVs) */
    { "Toshiba",  TP_NEC, 64,     { 18,  15, 16, 128,   N,   N,   N,   N,   N,  88,   N, 26, 30, 27, 31,   0, 1, 2, 3, 4, 5, 6, 7, 8, 9,  N, 23 } },   /* IRDB Toshiba/TV/64,-1 */
    { "Vizio",    TP_NEC, 4,      {  8, 0x2f,  9, 0x4f, 0x45, 0x46, 0x47, 0x48, 0x44, 0x4a, 0x2d, 2, 3, 0, 1,
                                     0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, N, 0x44 } },                    /* Flipper-IRDB Vizio */
};
#undef ROKU
#undef N
#define DSTV_BRANDS ((int)(sizeof dstv_brands/sizeof dstv_brands[0]))

enum { DSTV_OFF,DSTV_FACE,DSTV_NUMBERS,DSTV_BRAND_LIST,DSTV_OLD_MENU };
static int tv_page=DSTV_OFF,tv_brand=-1,tv_focus,tv_pointer;
static int tv_held=-1,tv_held_down,tv_was_touch;   // key or tile under a finger (TK_* or tile index), still on it
static uint32_t tv_held_at,tv_repeat_at,tv_button_at,tv_button_repeat_at;
static int tv_button=-1;
static int tv_save_pending;                         // a brand chosen in a game: saved back on Home (no flash during a stream)                           // TK_VOLU/TK_VOLD while + or - is held

static int dstv_has(int k) { return k>=TK_CODES || dstv_brands[tv_brand].code[k]>=0; }
static void dstv_load(void) {
    if(tv_brand>=0) return;
    tv_brand=4;                                    // Samsung, as upstream's default
    FILE *f=fopen(DSTV_STORE,"rb"); if(!f) return;
    char name[32]={0}; size_t n=fread(name,1,sizeof name-1,f); fclose(f); name[n]=0;
    for(int i=0;i<DSTV_BRANDS;++i) if(!strcmp(name,dstv_brands[i].name)) tv_brand=i;
}
static void dstv_save(void) {
    FILE *f=fopen(DSTV_STORE ".tmp","wb"); if(!f) return;
    int ok=fputs(dstv_brands[tv_brand].name,f)>=0; ok&=fclose(f)==0;
    if(ok) rename(DSTV_STORE ".tmp",DSTV_STORE); else remove(DSTV_STORE ".tmp");
}
static int dstv_send(int k) {
    if(k<0 || k>=TK_CODES) return 0;
    const dstv_brand *b=&dstv_brands[tv_brand]; int c=b->code[k];
    if(c<0) return 0;
    switch(b->proto) {
    case TP_SAMSUNG: return wup_ir_send_samsung((uint8_t)b->addr,(uint8_t)c);
    case TP_NEC: return wup_ir_send_nec((uint16_t)b->addr,(uint8_t)c);
    default: return wup_ir_send_sony(12,(uint16_t)b->addr,(uint8_t)c,0);
    }
}
static int dstv_repeats(int k) { return k==TK_VOLU||k==TK_VOLD||k==TK_CHU||k==TK_CHD||k==TK_UP||k==TK_DOWN||k==TK_LEFT||k==TK_RIGHT; }

// ---- the look: the Home screen's colours, keys a step lighter, wells a step darker
#define TV_BG RGB(13,15,23)
#define TV_BAR RGB(20,22,30)
#define TV_KEY RGB(52,56,64)
#define TV_KEY2 RGB(61,66,74)
#define TV_WELL RGB(32,35,42)
#define TV_EDGE RGB(70,75,84)
#define TV_INK RGB(235,240,247)
#define TV_SUB RGB(153,166,189)
#define TV_POWER RGB(229,72,77)
#define TV_BLUE RGB(33,150,243)
#define TV_RING RGB(92,184,255)

static void dstv_icon_draw(const dstv_icon *ic,int cx,int cy,px_t c) {
    int x0=cx-ic->w/2,y0=cy-ic->h/2;
    for(int y=0;y<ic->h;++y) for(int x=0;x<ic->w;++x) {
        int a=ic->a[y*ic->w+x];
        if(a) gfx_fill_a(x0+x,y0+y,1,1,c,a+(a>>7));
    }
}
// A key's frame with a 1 px edge, as the menu's are.
static void dstv_frame(int x,int y,int w,int h,int r,px_t fill,px_t edge,int border) {
    if(border) { gfx_rrect(x,y,w,h,r,edge,256); gfx_rrect(x+border,y+border,w-2*border,h-2*border,r>border?r-border:0,fill,256); }
    else gfx_rrect(x,y,w,h,r,fill,256);
}

enum { KS_PLAIN,KS_ROW,KS_FLAT,KS_RING };   // icon over label, beside it; no key until pressed; a ring around
typedef struct { int k,x,y,w,h,r,kind; const dstv_icon *icon; const char *label; const font_t *font; } dstv_key;
#define FY 64                                       // the face starts below the bar
#define CX 432
#define CY (FY+176)
#define DR 122
static const dstv_key dstv_face[]={
    { TK_POWER,40,FY+66,84,84,42,KS_PLAIN,&tvi_power,0,0 },
    { TK_INPUT,140,FY+66,84,84,22,KS_PLAIN,&tvi_input,"Input",0 },
    { TK_MUTE,40,FY+166,84,84,22,KS_PLAIN,&tvi_mute,"Mute",0 },
    { TK_NUM,140,FY+166,84,84,22,KS_PLAIN,0,"123",&font_tv_label },
    { TK_MENU,40,FY+266,184,84,22,KS_PLAIN,&tvi_menu,"Menu",0 },
    { TK_UP,CX-34,CY-84-34,68,68,34,KS_FLAT,&tvi_chev_up,0,0 },
    { TK_DOWN,CX-34,CY+84-34,68,68,34,KS_FLAT,&tvi_chev_down,0,0 },
    { TK_LEFT,CX-84-34,CY-34,68,68,34,KS_FLAT,&tvi_chev_left,0,0 },
    { TK_RIGHT,CX+84-34,CY-34,68,68,34,KS_FLAT,&tvi_chev_right,0,0 },
    { TK_OK,CX-48,CY-48,96,96,48,KS_RING,0,"OK",&font_tv_label },
    { TK_BACK,CX-122,CY+DR+16,116,48,24,KS_ROW,&tvi_back,"Back",0 },
    { TK_HOME,CX+6,CY+DR+16,116,48,24,KS_ROW,&tvi_home,"Home",0 },
    { TK_VOLU,640+9,FY+58+9,62,62,31,KS_PLAIN,&tvi_plus,0,0 },
    { TK_VOLD,640+9,FY+58+300-71,62,62,31,KS_PLAIN,&tvi_minus,0,0 },
    { TK_CHU,742+9,FY+58+9,62,62,31,KS_PLAIN,&tvi_chev_up,0,0 },
    { TK_CHD,742+9,FY+58+300-71,62,62,31,KS_PLAIN,&tvi_chev_down,0,0 },
};
#define PAD_X 262
#define PAD_Y 102
#define PAD_W 340
#define PAD_H 352
static dstv_key dstv_pad[12];
static void dstv_pad_init(void) {
    static const int ks[12]={ TK_1,TK_2,TK_3,TK_4,TK_5,TK_6,TK_7,TK_8,TK_9,TK_DASH,TK_0,TK_ENTER };
    static const char *const ls[12]={ "1","2","3","4","5","6","7","8","9","-","0","OK" };
    for(int i=0;i<12;++i) dstv_pad[i]=(dstv_key){ ks[i],PAD_X+20+(i%3)*102,PAD_Y+52+(i/3)*74,94,64,16,KS_PLAIN,0,ls[i],i==11?&font_tv_label:&font_tv_label };
}

static void dstv_key_draw(const dstv_key *key) {
    int live=dstv_has(key->k),held=(tv_held==key->k && tv_held_down) || tv_button==key->k,power=key->k==TK_POWER;
    px_t fill=!live?TV_WELL:power?TV_POWER:key->kind==KS_RING?TV_KEY2:TV_KEY;
    if(held) fill=TV_BLUE;
    if(key->kind==KS_RING) { gfx_circle(key->x+key->w/2,key->y+key->h/2,key->w/2,TV_WELL,256); gfx_circle(key->x+key->w/2,key->y+key->h/2,key->w/2-6,fill,256); }
    else if(key->kind!=KS_FLAT || held) dstv_frame(key->x,key->y,key->w,key->h,key->r,fill,TV_EDGE,held||key->kind==KS_FLAT||(power&&live)?0:1);
    px_t ink=held||(power&&live)?RGB(255,255,255):live?TV_INK:gfx_mix(TV_WELL,TV_SUB,154);
    px_t sub=held?ink:live?TV_SUB:ink;
    const font_t *font=key->font?key->font:&font_picker_row;
    int cx=key->x+key->w/2,cy=key->y+key->h/2;
    if(key->icon && key->label && key->kind==KS_ROW) {
        int w=key->icon->w+8+gfx_text_w(font,key->label),x=cx-w/2;
        dstv_icon_draw(key->icon,x+key->icon->w/2,cy,ink);
        gfx_text(font,x+key->icon->w+8,cy+6,key->label,ink);
    } else if(key->icon && key->label) {
        int h=key->icon->h+4+14,top=cy-h/2;
        dstv_icon_draw(key->icon,cx,top+key->icon->h/2,ink);
        gfx_text_c(font,cx,top+key->icon->h+4+13,key->label,sub);
    } else if(key->icon) dstv_icon_draw(key->icon,cx,cy,ink);
    else gfx_text_c(font,cx,cy+font->size*3/8,key->label,ink);
}
static void dstv_round(int x,int y,int d,const dstv_icon *icon,int held) {
    gfx_circle(x+d/2,y+d/2,d/2,held?TV_BLUE:TV_KEY2,256); dstv_icon_draw(icon,x+d/2,y+d/2,TV_INK);
}
// The bar: a title, the brand chip after it (Remote) or a back button before it (Remotes), close at the right.
#define CHIP_Y 15
#define CHIP_H 34
static int dstv_chip_x(void) { return 33+gfx_text_w(&font_tv_title,"TV Remote")+16; }
static int dstv_chip_w(void) { return 14+tvi_tv.w+8+gfx_text_w(&font_picker_row,dstv_brands[tv_brand].name)+gfx_text_w(&font_picker_row," TV")+8+tvi_small_down.w+14; }
static void dstv_bar(const char *title,int back) {
    gfx_fill(0,0,854,64,TV_BAR);
    int x=33;
    if(back) { dstv_round(20,10,44,&tvi_back_title,tv_held==TK_CLOSE && tv_held_down); x=80; }
    gfx_text(&font_tv_title,x,44,title,TV_INK);
    if(!back) {
        int cx=dstv_chip_x(),w=dstv_chip_w();
        gfx_rrect(cx,CHIP_Y,w,CHIP_H,CHIP_H/2,tv_held==TK_CHIP && tv_held_down?TV_BLUE:TV_KEY2,256);
        int px=cx+14; dstv_icon_draw(&tvi_tv,px+tvi_tv.w/2,CHIP_Y+CHIP_H/2,TV_SUB); px+=tvi_tv.w+8;
        char name[32]; snprintf(name,sizeof name,"%s TV",dstv_brands[tv_brand].name);
        px=gfx_text(&font_picker_row,px,CHIP_Y+CHIP_H/2+6,name,TV_INK)+8;
        dstv_icon_draw(&tvi_small_down,px+tvi_small_down.w/2,CHIP_Y+CHIP_H/2,TV_SUB);
        dstv_round(790,10,44,&tvi_close,tv_held==TK_CLOSE && tv_held_down);
    }
}
static void dstv_face_draw(void) {
    gfx_fill(0,64,854,416,TV_BG);
    dstv_bar("TV Remote",0);
    gfx_circle(CX,CY,DR,TV_EDGE,256); gfx_circle(CX,CY,DR-1,TV_WELL,256);
    for(int i=0;i<2;++i) {
        int x=640+i*102,y=FY+58;
        dstv_frame(x,y,80,300,40,TV_WELL,TV_EDGE,1);
        gfx_text_c(&font_picker_row,x+40,y+150+6,i?"CH":"VOL",TV_SUB);
    }
    for(unsigned i=0;i<sizeof dstv_face/sizeof dstv_face[0];++i) dstv_key_draw(&dstv_face[i]);
}
static void dstv_pad_draw(void) {
    gfx_fill_a(0,0,854,480,RGB(0,0,0),120);
    dstv_frame(PAD_X,PAD_Y,PAD_W,PAD_H,24,RGB(40,43,48),TV_EDGE,1);
    gfx_text(&font_picker_row,PAD_X+22,PAD_Y+30,"Numbers",TV_SUB);
    gfx_circle(PAD_X+PAD_W-26,PAD_Y+26,16,tv_held==TK_PAD_CLOSE && tv_held_down?TV_BLUE:TV_KEY2,256);
    dstv_icon_draw(&tvi_close,PAD_X+PAD_W-26,PAD_Y+26,TV_INK);
    for(int i=0;i<12;++i) dstv_key_draw(&dstv_pad[i]);
}
// Remotes: one tile per brand, three across, the one in use outlined and checked.
#define TILE_X0 32
#define TILE_Y0 (64+24)
#define TILE_W 252
#define TILE_H 112
#define TILE_GAP 16
static int dstv_tile_at(int x,int y) {
    for(int i=0;i<DSTV_BRANDS;++i) {
        int tx=TILE_X0+(i%3)*(TILE_W+TILE_GAP),ty=TILE_Y0+(i/3)*(TILE_H+TILE_GAP);
        if(x>=tx && x<tx+TILE_W && y>=ty && y<ty+TILE_H) return i;
    }
    return -1;
}
static void dstv_list_draw(void) {
    gfx_fill(0,64,854,416,TV_BG);
    dstv_bar("Remotes",1);
    for(int i=0;i<DSTV_BRANDS;++i) {
        int tx=TILE_X0+(i%3)*(TILE_W+TILE_GAP),ty=TILE_Y0+(i/3)*(TILE_H+TILE_GAP),cur=i==tv_brand;
        int held=tv_held==100+i && tv_held_down;
        dstv_frame(tx,ty,TILE_W,TILE_H,20,held?RGB(38,72,102):TV_KEY,cur?TV_BLUE:TV_EDGE,cur?3:1);
        dstv_icon_draw(&tvi_tv_tile,tx+TILE_W/2,ty+38,cur?TV_BLUE:TV_INK);
        gfx_text_c(&font_tv_label,tx+TILE_W/2,ty+86,dstv_brands[i].name,TV_INK);
        if(cur) { gfx_circle(tx+TILE_W-22,ty+22,13,TV_BLUE,256); dstv_icon_draw(&tvi_check_small,tx+TILE_W-22,ty+22,RGB(255,255,255)); }
        if(i==tv_focus && !tv_pointer) gfx_rrect_outline(tx-4,ty-4,TILE_W+8,TILE_H+8,24,3,TV_RING);
    }
}
// An alert, as the Home screen's popups: the message and one OK button.
static void dstv_old_draw(void) {
    dstv_face_draw();
    gfx_fill_a(0,0,854,480,RGB(0,0,0),140);
    int w=560,h=170,x=(854-w)/2,y=(480-h)/2;
    dstv_frame(x,y,w,h,16,RGB(40,43,48),TV_EDGE,1);
    gfx_text_c(&font_picker_row,427,y+52,"Update the Homebrew Menu to use the TV remote.",TV_INK);
    gfx_fill(x,y+h-64,w,1,TV_EDGE);
    int held=tv_held==TK_OK && tv_held_down;
    if(held) gfx_rrect(x+8,y+h-58,w-16,50,10,RGB(38,72,102),256);
    else if(!tv_pointer) gfx_rrect_outline(x+8,y+h-58,w-16,50,10,2,TV_RING);
    gfx_text_c(&font_picker_row,427,y+h-27,"OK",TV_INK);
}
static void dstv_draw(void) {
    if(tv_page==DSTV_BRAND_LIST) dstv_list_draw();
    else if(tv_page==DSTV_OLD_MENU) dstv_old_draw();
    else { dstv_face_draw(); if(tv_page==DSTV_NUMBERS) dstv_pad_draw(); }
    gfx_present_all();
}

static int dstv_hit(const dstv_key *keys,int n,int x,int y) {
    for(int i=0;i<n;++i) if(x>=keys[i].x && x<keys[i].x+keys[i].w && y>=keys[i].y && y<keys[i].y+keys[i].h) return keys[i].k;
    return -1;
}
// What a finger at x, y is on, on this page: a key (TK_*), a tile (100 + brand), or -1.
static int dstv_target(int x,int y) {
    if(tv_page==DSTV_OLD_MENU) { int w=560,h=170,bx=(854-w)/2,by=(480-h)/2; return x>=bx+8 && x<bx+w-8 && y>=by+h-58 && y<by+h-8?TK_OK:-1; }
    if(tv_page==DSTV_BRAND_LIST) { if(x<72 && y<64) return TK_CLOSE; int t=dstv_tile_at(x,y); return t<0?-1:100+t; }
    if(tv_page==DSTV_NUMBERS) {
        if(x>=PAD_X+PAD_W-48 && x<PAD_X+PAD_W && y>=PAD_Y && y<PAD_Y+52) return TK_PAD_CLOSE;
        if(x<PAD_X || x>=PAD_X+PAD_W || y<PAD_Y || y>=PAD_Y+PAD_H) return TK_PAD_CLOSE;   // (outside the box: closes it)
        return dstv_hit(dstv_pad,12,x,y);
    }
    if(x>=780 && y<64) return TK_CLOSE;
    if(y<64 && x>=dstv_chip_x() && x<dstv_chip_x()+dstv_chip_w()) return TK_CHIP;
    return dstv_hit(dstv_face,(int)(sizeof dstv_face/sizeof dstv_face[0]),x,y);
}

static void dstv_open(void) {
    dstv_load(); dstv_pad_init();
    tv_page=WUPK->version>=8?DSTV_FACE:DSTV_OLD_MENU;
    tv_held=-1; tv_held_down=0; tv_pointer=wup_touch(&(int){0},&(int){0}); tv_was_touch=tv_pointer;
    dstv_draw();
}
static void dstv_close(void) { tv_page=DSTV_OFF; tv_held=-1; tv_held_down=0; tv_button=-1; }
// A finger lifted on what it went down on: buttons act now (keys sent as it went down).
static void dstv_tap(int target) {
    if(tv_page==DSTV_OLD_MENU) { if(target==TK_OK) dstv_close(); return; }
    if(target==TK_CLOSE) { if(tv_page==DSTV_BRAND_LIST) tv_page=DSTV_FACE; else dstv_close(); }
    else if(target==TK_CHIP) { tv_page=DSTV_BRAND_LIST; tv_focus=tv_brand; }
    else if(target==TK_NUM) tv_page=DSTV_NUMBERS;
    else if(target==TK_PAD_CLOSE) tv_page=DSTV_FACE;
    else if(target>=100) { tv_brand=target-100; tv_save_pending=1; tv_page=DSTV_FACE; }
}
// Runs while the remote is open, instead of Home. Returns 0 once it closes.
static int dstv_poll(uint32_t now,unsigned pressed) {
    int changed=0;
    if(pressed&(WUP_B|WUP_TV|WUP_HOME)) {
        if(pressed&(WUP_TV|WUP_HOME)) dstv_close();
        else if(tv_page==DSTV_NUMBERS || tv_page==DSTV_BRAND_LIST) tv_page=DSTV_FACE;
        else dstv_close();
        if(tv_page==DSTV_OFF) return 0;
        tv_held=-1; tv_held_down=0; changed=1;
    }
    if(tv_page==DSTV_BRAND_LIST || tv_page==DSTV_OLD_MENU) {
        unsigned moves=pressed&(WUP_UP|WUP_DOWN|WUP_LEFT|WUP_RIGHT|WUP_A);
        if(moves && tv_pointer) { tv_pointer=0; changed=1; moves&=WUP_A; }   // (the first press shows the ring where it was)
        if(tv_page==DSTV_BRAND_LIST) {
            if((moves&WUP_LEFT) && tv_focus%3) --tv_focus;
            if((moves&WUP_RIGHT) && tv_focus%3<2 && tv_focus+1<DSTV_BRANDS) ++tv_focus;
            if((moves&WUP_UP) && tv_focus>=3) tv_focus-=3;
            if((moves&WUP_DOWN) && tv_focus+3<DSTV_BRANDS) tv_focus+=3;
            if(moves&WUP_A) dstv_tap(100+tv_focus);
        } else if(moves&WUP_A) dstv_tap(TK_OK);
        if(moves) changed=1;
        if(tv_page==DSTV_OFF) return 0;
    }
    // The GamePad's own + and - are Volume Up and Down, repeating while held.
    if(tv_page==DSTV_FACE || tv_page==DSTV_NUMBERS) {
        unsigned held=wup_buttons();
        int want=held&WUP_PLUS?TK_VOLU:held&WUP_MINUS?TK_VOLD:-1;
        if(pressed&WUP_PLUS) want=TK_VOLU; else if(pressed&WUP_MINUS) want=TK_VOLD;
        if(want!=tv_button) {
            tv_button=want; tv_button_at=tv_button_repeat_at=now;
            if(want>=0 && tv_page==DSTV_FACE && dstv_has(want)) { dstv_draw(); dstv_send(want); }
            else if(want>=0) dstv_send(want);
            changed=1;
        } else if(want>=0 && now-tv_button_at>=400 && now-tv_button_repeat_at>=150) { tv_button_repeat_at=now; dstv_send(want); }
    }
    int x=0,y=0,down=wup_touch(&x,&y);
    int target=down?dstv_target(x,y):-1;
    if(down && !tv_was_touch) {
        tv_held=target; tv_held_down=target>=0; tv_held_at=tv_repeat_at=now; tv_pointer=1; changed=1;
        if(target>=0 && target<TK_CODES && tv_page!=DSTV_OLD_MENU && dstv_has(target)) dstv_draw(), dstv_send(target), changed=0;
        else if(target>=0 && target<TK_CODES && !dstv_has(target)) tv_held_down=0;
    } else if(down && tv_held>=0) {
        int on=target==tv_held;
        if(on!=tv_held_down) { tv_held_down=on; changed=1; }
        if(on && tv_held<TK_CODES && dstv_repeats(tv_held) && now-tv_held_at>=400 && now-tv_repeat_at>=150) {
            tv_repeat_at=now; dstv_send(tv_held);   // (held: again, as a remote repeats)
        }
    } else if(!down && tv_was_touch) {
        if(tv_held>=0 && tv_held_down) dstv_tap(tv_held);
        tv_held=-1; tv_held_down=0; changed=1;
    }
    tv_was_touch=down;
    if(tv_page==DSTV_OFF) return 0;
    if(changed) dstv_draw();
    return 1;
}
#undef FY
#undef CX
#undef CY
#undef DR
