// Run the actual GamePad discovery/control client against a normal host.
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#define _DEFAULT_SOURCE 1
#include <stdio.h>
#include <assert.h>
#include <unistd.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#define DSWC_REMOTE_STORE "/tmp/dualscreen-gamepad-test-remote-start.dat"
#define WUP_LEFT 32u
#define WUP_RIGHT 64u
#define WUP_X 8u
#define WUP_B 16u
#define WUP_A 1u
#define WUP_UP 2u
#define WUP_DOWN 4u
#define WUP_HOME 0x200u
#define WUP_TV 0x40000u
#define WUP_PLUS 0x1000u
#define WUP_MINUS 0x2000u
static unsigned test_buttons;
static unsigned wup_buttons(void) { return test_buttons; }
#define DSTV_STORE "/tmp/dualscreen-gamepad-test-tv-remote.dat"
static struct { unsigned version; } wupk_stub={8};
#define WUPK (&wupk_stub)
static int ir_proto=-1,ir_addr,ir_code,ir_sends;
static int wup_ir_send_samsung(uint8_t a,uint8_t c) { ir_proto=0; ir_addr=a; ir_code=c; ++ir_sends; return 0; }
static int wup_ir_send_nec(uint16_t a,uint8_t c) { ir_proto=1; ir_addr=a; ir_code=c; ++ir_sends; return 0; }
static int wup_ir_send_sony(int b,uint16_t a,uint8_t c,uint8_t e) { (void)b;(void)e; ir_proto=2; ir_addr=a; ir_code=c; ++ir_sends; return 0; }
#define RGB(r,g,b) ((uint16_t)((((unsigned)(r)>>3)<<11)|(((unsigned)(g)>>2)<<5)|((unsigned)(b)>>3)))
typedef uint16_t px_t;
#define FONT_AA_IMPL
#include "../host/assets/font_aa.h"
#include "../companion/picker_fonts.h"
static uint16_t *preview;
static int gfx_text_w(const font_t *font,const char *s) {
    int width=0; for(;*s;++s) { unsigned ch=(unsigned char)*s; if(ch<32 || ch>126) ch='?'; width+=font->g[ch-32].adv4; } return (width+2)/4;
}
static void pixel(int x,int y,px_t color,unsigned alpha) {
    if(!preview || x<0 || x>=854 || y<0 || y>=480) return;
    unsigned old=preview[y*854+x],r=(((old>>11)&31)*(256-alpha)+((color>>11)&31)*alpha)/256;
    unsigned g=(((old>>5)&63)*(256-alpha)+((color>>5)&63)*alpha)/256,b=((old&31)*(256-alpha)+(color&31)*alpha)/256;
    preview[y*854+x]=(uint16_t)(r<<11|g<<5|b);
}
static void gfx_rrect(int x,int y,int w,int h,int r,px_t c,int a) {
    for(int j=0;preview && j<h;++j) for(int i=0;i<w;++i) {
        int dx=i<r?r-i:i>=w-r?i-(w-r-1):0,dy=j<r?r-j:j>=h-r?j-(h-r-1):0;
        if(!dx || !dy || dx*dx+dy*dy<=r*r) pixel(x+i,y+j,c,(unsigned)a);
    }
}
static void gfx_rrect_outline(int x,int y,int w,int h,int r,int t,px_t c) {
    (void)r;
    for(int j=0;preview && j<h;++j) for(int i=0;i<w;++i) if(i<t || i>=w-t || j<t || j>=h-t) pixel(x+i,y+j,c,256);
}
static void gfx_icon(int x,int y,int s,int r,const px_t *p,int w) {(void)x;(void)y;(void)s;(void)r;(void)p;(void)w;}
static void gfx_fill(int x,int y,int w,int h,px_t c) { gfx_rrect(x,y,w,h,0,c,256); }
static int gfx_text(const font_t *font,int x,int baseline,const char *s,px_t c) {
    int pen=x*4;
    for(;*s;++s) {
        unsigned ch=(unsigned char)*s; if(ch<32 || ch>126) ch='?'; const glyph_t *g=&font->g[ch-32];
        for(unsigned j=0;preview && j<g->h;++j) for(unsigned i=0;i<g->w;++i) {
            unsigned bits=font->bits[g->off+j*((g->w+1)/2)+i/2],alpha=(i&1?bits&15:bits>>4)*17;
            if(alpha) pixel((pen+2)/4+g->x+(int)i,baseline+g->y+(int)j,c,alpha+1);
        }
        pen+=g->adv4;
    }
    return (pen+2)/4;
}
static px_t gfx_mix(px_t a,px_t b,int al) { (void)al; return al>=128?b:a; }
static void gfx_fill_a(int x,int y,int w,int h,px_t c,int a) { gfx_rrect(x,y,w,h,0,c,a); }
static void gfx_circle(int cx,int cy,int r,px_t c,int a) { gfx_rrect(cx-r,cy-r,2*r,2*r,r,c,a); }
static void gfx_text_c(const font_t *f,int cx,int baseline,const char *s,px_t c) { gfx_text(f,cx-gfx_text_w(f,s)/2,baseline,s,c); }
#include <zlib.h>
static int wup_inflate(void *out,unsigned *n,const void *in,unsigned size) {
 z_stream z={0}; z.next_in=(Bytef *)in; z.avail_in=size; z.next_out=out; z.avail_out=*n;
 if(inflateInit2(&z,-MAX_WBITS)!=Z_OK) return -1;
 int result=inflate(&z,Z_FINISH); *n=(unsigned)z.total_out; inflateEnd(&z); return result==Z_STREAM_END?0:-1;
}
#define gfx_present_all(...) ((void)0)
static int test_touch,test_x,test_y;
#define FY_TEST 64
static int wup_touch(int *x,int *y) { *x=test_x; *y=test_y; return test_touch; }
#include "../companion/session.h"
static uint32_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint32_t)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000); }
static unsigned test_string(uint8_t *out,const char *s) {
    unsigned n=(unsigned)strlen(s); out[0]=(uint8_t)n; out[1]=(uint8_t)(n>>8); memcpy(out+2,s,n); return n+2;
}
static int remote_test(const char *id,const char *token) {
    remove(DSWC_REMOTE_STORE); dswc_init();
    uint8_t grant[512]; unsigned n=0;
    n+=test_string(grant+n,id); n+=test_string(grant+n,"Remote Test PC"); n+=test_string(grant+n,"pc");
    grant[n++]=(uint8_t)47826; grant[n++]=(uint8_t)(47826>>8); n+=test_string(grant+n,token); grant[n++]=0;
    dswr_grant(grant,n,inet_addr("127.0.0.1"),ms());
    // Receiving a grant must not perform blocking flash I/O during startup.
    assert(access(DSWC_REMOTE_STORE,F_OK)!=0 && remote_store_dirty);
    dswr_close(); memset(remote_hosts,0,sizeof remote_hosts); dswr_init();
    if(strcmp(remote_hosts[0].token,token)) return 1;
    dswc_poll(ms(),WUP_X,0); assert(remote_page==DSWR_OFF);
    uint32_t begin=ms(); int library=0,icon=0,started=0,tap=0;
    while(ms()-begin<6000) {
        unsigned press=0;
        if(remote_page==DSWR_OFF && home_count) {
            library=home_count==DSWR_HOME_MAX && !strcmp(home_games[0].game.title,"Test \"Game\"");
            icon=home_icons[0].ready;
            if(library && icon && tap==0) { test_touch=1; test_x=DSWR_HOME_X+20; test_y=DSWR_HOME_Y+20; tap=1; }
            else if(tap==1) { test_touch=0; tap=2; }
        }
        if(remote_page==DSWR_START) press=WUP_A;
        if(dswc_poll(ms(),press,0)<0) break;
        if(remote_page==DSWR_ERROR) { fprintf(stderr,"Remote Start: %s\n",remote_note); break; }
        if(welcomed) { started=1; break; }
        struct timespec nap={0,1000000}; nanosleep(&nap,0);
    }
    if(!started) fprintf(stderr,"handoff: page=%d wait=%d control=%d welcomed=%d notice=%s host=%08x seen=%u live=%u\n",remote_page,remote_launch_wait,control,welcomed,session_notice,remote_hosts[remote_host].address,hosts[0].seen,hosts[0].beacon.available);
    dswc_close(); memset(remote_hosts,0,sizeof remote_hosts); dswr_init();
    assert(home_count==DSWR_HOME_MAX && home_icons[0].ready && !strcmp(remote_hosts[home_games[0].host].token,token));
    dswc_close(); remove(DSWC_REMOTE_STORE);
    printf("native home Quick Start: library=%d icon=%d joined-after-launch=%d\n",library,icon,started);
    return library&&icon&&started?0:1;
}
static int startup_test(void) {
    int pair[2]; assert(socketpair(AF_UNIX,SOCK_STREAM,0,pair)==0);
    control=pair[0]; welcomed=1; connect_at=100;
    dswc_control(10101,0);
    assert(control==-1 && !welcomed && strstr(session_notice,"did not start the game"));
    close(pair[1]);
    assert(socketpair(AF_UNIX,SOCK_STREAM,0,pair)==0);
    control=pair[0]; connecting=1; remote_launch_wait=1; remote_page=DSWR_WAIT;
    assert(dswc_poll(101,WUP_B,0)==1 && control==-1 && !connecting);
    assert(!remote_launch_wait && remote_page==DSWR_OFF);
    close(pair[1]);
    home_count=2; home_tiles=2; home_focused=0; home_focus=0; home_first=0;
    memset(hosts,0,sizeof hosts); selected=0;
    assert(dswc_picker_row(100,330)==-1);
    assert(dswr_home_input(WUP_DOWN) && home_focused);
    assert(dswr_home_input(WUP_RIGHT) && home_focus==1);
    assert(dswr_home_input(WUP_LEFT) && home_focus==0);
    assert(dswr_home_input(WUP_UP) && !home_focused);
    home_count=0; memset(home_games,0,sizeof home_games); memset(remote_games,0,sizeof remote_games);
    remote_host=0; remote_count=2;
    strcpy(remote_games[0].id,"a"); remote_games[0].played=1;
    strcpy(remote_games[1].id,"b"); remote_games[1].played=3;
    dswr_home_merge(); assert(home_count==2 && !strcmp(home_games[0].game.id,"b"));
    remote_host=1; remote_count=1; strcpy(remote_games[0].id,"c"); remote_games[0].played=2;
    dswr_home_merge(); assert(home_count==3 && home_games[1].host==1 && !strcmp(home_games[2].game.id,"a"));
    remote_host=0; remote_count=1; strcpy(remote_games[0].id,"b"); remote_games[0].played=4;
    dswr_home_merge(); assert(home_count==2 && !strcmp(home_games[1].game.id,"c"));
    home_icons[0].game=0; home_icons[0].ready=1; dswr_home_merge(); assert(home_icons[0].ready);
    // One tile per game, as the main app's launcher: the same title on two
    // computers is one tile, asked about which; one never played is not shown.
    {
        int count=home_count; dswr_home_entry saved[DSWR_HOME_MAX]; memcpy(saved,home_games,sizeof saved);
        memset(home_games,0,sizeof home_games); home_count=4;
        const char *titles[4]={"Mario Kart 8"," mario kart 8 ","Zelda","Unplayed"}; int hosts_of[4]={0,1,1,0},played[4]={9,7,5,0};
        for(int i=0;i<4;++i) { strcpy(home_games[i].game.title,titles[i]); strcpy(home_games[i].game.system,"wiiu");
            home_games[i].host=hosts_of[i]; home_games[i].game.played=played[i]; }
        dswr_home_group(); assert(home_tiles==2 && home_tile_entry[0]==0 && home_tile_entry[1]==2);
        int places[DSWR_HOSTS]; assert(dswr_home_places(0,places)==2 && places[1]==1 && dswr_home_places(1,places)==1);
        memcpy(home_games,saved,sizeof saved); home_count=count; dswr_home_group();
    }
    strcpy(session_notice,"unchanged"); home_rpc=1; remote_host=0;
    dswr_error("The computer took too long to answer.");
    assert(home_count==1 && home_games[0].host==1 && !strcmp(session_notice,"unchanged") && remote_page==DSWR_OFF && home_changed);
    home_rpc=2; dswr_error("No artwork.");
    assert(home_count==1 && !strcmp(session_notice,"unchanged"));

    home_count=0;
    puts("native startup: no-video timeout and connection cancellation passed");
    return 0;
}
static void tv_tap(int x,int y) {
    test_touch=1; test_x=x; test_y=y; dswc_poll(ms(),0,0);
    test_touch=0; dswc_poll(ms(),0,0);
}
// The TV button opens the remote over Home; keys send the chosen brand's
// codes as the finger goes down; the brand is chosen and kept; B steps back.
static int tv_test(void) {
    remove(DSTV_STORE); tv_brand=-1; browser=remote_query=-1;
    assert(dswc_poll(ms(),WUP_TV,0)==1 && tv_page==DSTV_FACE && tv_brand==4);
    tv_tap(680,FY_TEST+90);                               // Volume +
    assert(ir_sends==1 && ir_proto==0 && ir_addr==7 && ir_code==7);
    tv_tap(60,FY_TEST+90);                                // Power
    assert(ir_sends==2 && ir_code==2);
    tv_tap(dstv_chip_x()+10,30); assert(tv_page==DSTV_BRAND_LIST);
    tv_tap(32+20,64+24+20); assert(tv_page==DSTV_FACE && tv_brand==0);   // Hisense
    tv_tap(60,FY_TEST+90); assert(ir_sends==3 && ir_proto==1 && ir_addr==4 && ir_code==8);
    test_buttons=WUP_PLUS; dswc_poll(ms(),WUP_PLUS,0);                      // the GamePad's + is Volume Up
    assert(ir_sends==4 && ir_code==2 && tv_button==TK_VOLU);
    dswc_poll(ms(),0,0); assert(ir_sends==4);                              // held: no repeat before 400 ms
    test_buttons=0; dswc_poll(ms(),0,0); assert(tv_button==-1);
    test_buttons=WUP_MINUS; dswc_poll(ms(),WUP_MINUS,0); assert(ir_sends==5 && ir_code==3);
    test_buttons=0; dswc_poll(ms(),0,0);
    tv_tap(140+40,FY_TEST+166+40); assert(tv_page==DSTV_NUMBERS);         // 123
    tv_tap(20,20); assert(tv_page==DSTV_FACE);                             // outside the numbers
    assert(dswc_poll(ms(),WUP_B,0)==1 && tv_page==DSTV_OFF);              // B: the remote closes, the app stays
    tv_brand=-1; dstv_load(); assert(tv_brand==0);                         // kept
    wupk_stub.version=7; dswc_poll(ms(),WUP_TV,0); assert(tv_page==DSTV_OLD_MENU);
    tv_tap(427,(480-170)/2+170-30); assert(tv_page==DSTV_OFF && ir_sends==5);
    remove(DSTV_STORE); printf("TV remote: ok\n"); return 0;
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--scratch-test")) {
        memset(remote_json,0x5c,sizeof remote_json);
        dswc_camera_owns_scratch=1;
        int previous_page=remote_page;
        dswr_begin(DSWR_LIST,0,0);
        assert(remote_fd==-1 && remote_page==previous_page && remote_op==0);
        remote_fd=123; // No socket operation is allowed while capture owns it.
        assert(dswr_network(0)==0 && remote_fd==123);
        assert((unsigned char)remote_json[0]==0x5c && (unsigned char)remote_json[DSWR_JSON]==0x5c);
        remote_fd=-1; dswc_camera_owns_scratch=0;
        puts("GamePad shared scratch: Home RPC cannot start or write during capture"); return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--tv-test")) return tv_test();
    if(argc==3 && !strcmp(argv[1],"--popup-preview")) {
        preview=calloc(854*480,sizeof *preview); assert(preview);
        hosts[0].seen=1; hosts[0].beacon.version=DSWC_PROTOCOL; hosts[0].beacon.available=1;
        strcpy(hosts[0].beacon.game,"Nintendo Land"); strcpy(hosts[0].beacon.device,"SteamOS");
        remote_page=DSWR_START; strcpy(remote_note,"Start Nintendo Land on SteamOS?"); dswr_draw();
        FILE *out=fopen(argv[2],"wb"); assert(out); fprintf(out,"P6\n854 480\n255\n");
        for(int i=0;i<854*480;++i) { unsigned c=preview[i]; uint8_t rgb[]={(uint8_t)(((c>>11)&31)*255/31),(uint8_t)(((c>>5)&63)*255/63),(uint8_t)((c&31)*255/31)}; fwrite(rgb,1,3,out); }
        fclose(out); free(preview); return 0;
    }

    if(argc==2 && !strcmp(argv[1],"--startup-test")) return startup_test();
    if(argc==3) return remote_test(argv[1],argv[2]);
    struct sockaddr_in unknown={0};
    if (dswc_allowed(&unknown)) return 1;
    dswc_init(); uint32_t begin=ms(); int joined=0,left=0;
    // Keep this media smoke test on loopback even while real hosts announce
    // themselves on the developer's LAN. Wire discovery is tested separately.
    if(browser>=0) close(browser);
    browser=-1;
    if(remote_query>=0) close(remote_query);
    remote_query=-1;
    hosts[0].seen=begin; hosts[0].address.s_addr=inet_addr("127.0.0.1");
    hosts[0].beacon.version=DSWC_PROTOCOL; hosts[0].beacon.available=1;
    hosts[0].beacon.port=47821;
    while (ms()-begin<7000) {
        unsigned press=hosts[0].seen && control<0 && !joined?WUP_A:0;
        if (dswc_poll(ms(),press,joined)<0) { left=1; break; }
        if (welcomed) joined=1;
        struct timespec nap={0,1000000}; nanosleep(&nap,0);
    }
    dswc_close();
    printf("native control client: joined=%d disconnected=%d\n",joined,left);
    return joined&&left?0:1;
}
