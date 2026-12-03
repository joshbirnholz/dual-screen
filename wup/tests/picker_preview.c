// Render the actual native picker code on a desktop for layout inspection.
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#define _DEFAULT_SOURCE 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#define FONT_AA_IMPL
#include "../host/assets/font_aa.h"
#include "../companion/picker_fonts.h"
#include "../companion/tv_remote_fonts.h"
typedef uint16_t px_t;
#define RGB(r,g,b) ((px_t)(((r)>>3)<<11|((g)>>2)<<5|((b)>>3)))
#define WUP_A 1u
#define WUP_B 2u
#define WUP_UP 4u
#define WUP_DOWN 8u
#define WUP_LEFT 32u
#define WUP_RIGHT 64u
#define WUP_X 16u
#define WUP_HOME 0x200u
#define WUP_TV 0x40000u
#define WUP_PLUS 0x1000u
#define WUP_MINUS 0x2000u
static unsigned test_buttons;
static unsigned wup_buttons(void) { return test_buttons; }
static struct { unsigned version; } wupk_stub={8};
#define WUPK (&wupk_stub)
static int wup_ir_send_samsung(uint8_t a,uint8_t c) {(void)a;(void)c;return 0;}
static int wup_ir_send_nec(uint16_t a,uint8_t c) {(void)a;(void)c;return 0;}
static int wup_ir_send_sony(int b,uint16_t a,uint8_t c,uint8_t e) {(void)b;(void)a;(void)c;(void)e;return 0;}
static px_t screen[854*480];
static void pixel(int x,int y,px_t c) { if(x>=0&&x<854&&y>=0&&y<480) screen[y*854+x]=c; }
static void gfx_fill(int x,int y,int w,int h,px_t c) { for(int j=y;j<y+h;++j) for(int i=x;i<x+w;++i) pixel(i,j,c); }
static void gfx_rrect(int x,int y,int w,int h,int r,px_t c,int alpha) {
    for(int j=0;j<h;++j) for(int i=0;i<w;++i) {
        int dx=i<r?r-i:i>=w-r?i-(w-r-1):0,dy=j<r?r-j:j>=h-r?j-(h-r-1):0;
        if(dx*dx+dy*dy<=r*r) {
            px_t color=c;
            if(alpha<256 && x+i>=0 && x+i<854 && y+j>=0 && y+j<480) {
                px_t old=screen[(y+j)*854+x+i];
                unsigned r0=(((old>>11)&31)*(256-alpha)+((c>>11)&31)*alpha)>>8;
                unsigned g0=(((old>>5)&63)*(256-alpha)+((c>>5)&63)*alpha)>>8;
                unsigned b0=((old&31)*(256-alpha)+(c&31)*alpha)>>8;
                color=(px_t)((r0<<11)|(g0<<5)|b0);
            }
            pixel(x+i,y+j,color);
        }
    }
}
static void gfx_rrect_outline(int x,int y,int w,int h,int r,int t,px_t c) {
    for(int j=0;j<h;++j) for(int i=0;i<w;++i) {
        int dx=i<r?r-i:i>=w-r?i-(w-r-1):0,dy=j<r?r-j:j>=h-r?j-(h-r-1):0;
        if(dx*dx+dy*dy>r*r) continue;
        int ri=r-t,ix=i-t,iy=j-t,iw=w-2*t,ih=h-2*t;
        int inner=ix>=0 && iy>=0 && ix<iw && iy<ih;
        if(inner) { int ax=ix<ri?ri-ix:ix>=iw-ri?ix-(iw-ri-1):0,ay=iy<ri?ri-iy:iy>=ih-ri?iy-(ih-ri-1):0; inner=ax*ax+ay*ay<=ri*ri; }
        if(!inner) pixel(x+i,y+j,c);
    }
}
static int gfx_text_w(const font_t *font,const char *s) {
    int w=0; for(;*s;++s) { unsigned c=(unsigned char)*s; if(c<32||c>126)c='?'; w+=font->g[c-32].adv4; } return (w+2)/4;
}
static int gfx_text(const font_t *font,int x,int baseline,const char *s,px_t color) {
    int pen=x*4;
    for(;*s;++s) {
        unsigned c=(unsigned char)*s; if(c<32||c>126)c='?';
        const glyph_t *g=&font->g[c-32]; const uint8_t *bits=font->bits+g->off;
        for(unsigned y=0;y<g->h;++y) for(unsigned x0=0;x0<g->w;++x0) {
            int xx=(pen+2)/4+g->x+(int)x0,yy=baseline+g->y+(int)y;
            if(xx<0||xx>=854||yy<0||yy>=480)continue;
            unsigned a=bits[y*((g->w+1)/2)+x0/2]; a=(x0&1?a&15:a>>4)*17;
            px_t old=screen[yy*854+xx];
            unsigned r=(((old>>11)&31)*(255-a)+((color>>11)&31)*a+127)/255;
            unsigned g0=(((old>>5)&63)*(255-a)+((color>>5)&63)*a+127)/255;
            unsigned b=((old&31)*(255-a)+(color&31)*a+127)/255;
            pixel(xx,yy,(px_t)((r<<11)|(g0<<5)|b));
        }
        pen+=g->adv4;
    }
    return (pen+2)/4;
}
static void gfx_icon(int x,int y,int size,int r,const px_t *source,int width) {
    (void)r;
    for(int j=0;j<size;++j) for(int i=0;i<size;++i) pixel(x+i,y+j,source[(j*width/size)*width+i*width/size]);
}
static px_t gfx_mix(px_t a,px_t b,int al) {
    if(al<=0) return a; if(al>=256) return b;
    int ar=a>>11,ag=a>>5&63,ab=a&31,br=b>>11,bg=b>>5&63,bb=b&31;
    ar+=((br-ar)*al+128)>>8; ag+=((bg-ag)*al+128)>>8; ab+=((bb-ab)*al+128)>>8;
    return (px_t)(ar<<11|ag<<5|ab);
}
static void gfx_fill_a(int x,int y,int w,int h,px_t c,int al) {
    for(int j=y;j<y+h;++j) for(int i=x;i<x+w;++i) if(i>=0&&i<854&&j>=0&&j<480) screen[j*854+i]=gfx_mix(screen[j*854+i],c,al);
}
static void gfx_circle(int cx,int cy,int r,px_t c,int al) { gfx_rrect(cx-r,cy-r,2*r,2*r,r,c,al); }
static void gfx_text_c(const font_t *f,int cx,int baseline,const char *s,px_t c) { gfx_text(f,cx-gfx_text_w(f,s)/2,baseline,s,c); }
static void gfx_present_all(void) {}
static int wup_touch(int *x,int *y) { *x=*y=0; return 0; }
static int wup_inflate(void *out,unsigned *n,const void *in,unsigned length) {(void)out;(void)n;(void)in;(void)length;return -1;}
#define DSTV_STORE "/tmp/dualscreen-preview-tv.dat"
#define DSWC_REMOTE_STORE "/tmp/dualscreen-preview-unused.dat"
#include "../companion/session.h"
int main(int argc,char **argv) {
    if(argc<2)return 1;
    for(int i=0;i<3;++i) {
        hosts[i].seen=1; hosts[i].beacon.version=DSWC_PROTOCOL; hosts[i].beacon.available=1;
        snprintf(hosts[i].beacon.device,sizeof hosts[i].beacon.device,"%s",i==0?"SteamOS PC":i==1?"Steam Deck":"Living Room PC");
        snprintf(hosts[i].beacon.game,sizeof hosts[i].beacon.game,"%s",i==0?"Mario Kart 8":i==1?"The Legend of Zelda: The Wind Waker HD":"Super Mario 3D World");
        host_icons[i].width=host_icons[i].height=64; host_icons[i].ready=1;
        for(int p=0;p<64*64;++p) host_icons[i].pixels[p]=RGB(35+i*45,75+i*20,150-i*30);
        if(argc>3) { FILE *f=fopen(argv[3],"rb"); if(f) { if(fread(host_icons[i].pixels,sizeof host_icons[i].pixels,1,f)!=1)return 2; fclose(f); } }
    }
    selected=0;
    home_count=3; home_focused=1;
    snprintf(remote_hosts[0].name,sizeof remote_hosts[0].name,"SteamOS PC");
    for(int i=0;i<3;++i) {
        snprintf(home_games[i].game.title,sizeof home_games[i].game.title,"%s",hosts[i].beacon.game);
        snprintf(home_games[i].game.system,sizeof home_games[i].game.system,"Wii U");
        home_games[i].host=0; home_icons[i].game=i; home_icons[i].ready=1; home_games[i].game.played=10-i;
        memcpy(home_icons[i].pixels,host_icons[i].pixels,sizeof home_icons[i].pixels);
    }
    dswr_home_group();
    if(argc>2 && !strcmp(argv[2],"remote")) {
        remote_page=DSWR_START;
        snprintf(remote_note,sizeof remote_note,"Start %s on SteamOS PC?",home_games[0].game.title);
    }
    if(argc>2 && !strncmp(argv[2],"tv",2)) {
        dstv_load(); dstv_pad_init(); tv_page=DSTV_FACE; tv_pointer=1;
        if(!strcmp(argv[2],"tv-numbers")) tv_page=DSTV_NUMBERS;
        if(!strcmp(argv[2],"tv-remotes")) { tv_page=DSTV_BRAND_LIST; tv_focus=tv_brand; tv_pointer=0; }
        if(!strcmp(argv[2],"tv-old")) { tv_page=DSTV_OLD_MENU; tv_pointer=0; }
        if(!strcmp(argv[2],"tv-held")) { tv_held=TK_VOLU; tv_held_down=1; }
        dstv_draw();
    } else dswc_draw();
    FILE *f=fopen(argv[1],"wb"); if(!f)return 1;
    fprintf(f,"P6\n854 480\n255\n");
    for(int i=0;i<854*480;++i) { unsigned c=screen[i]; uint8_t rgb[]={(uint8_t)(((c>>11)&31)*255/31),(uint8_t)(((c>>5)&63)*255/63),(uint8_t)((c&31)*255/31)}; fwrite(rgb,3,1,f); }
    fclose(f); return 0;
}
