// SPDX-License-Identifier: GPL-3.0-or-later
// Small control-only client. Media keeps the validated probe receiver unchanged.
#pragma once
#include "wire.h"
#include "icon.h"
#include "picker_fonts.h"
#include "guide_symbols.h"
#include "tv_remote.h"
#include <sys/ioctl.h>
#include <errno.h>
#define DSWC_HOSTS 6
static struct { dswc_beacon beacon; struct in_addr address; uint32_t seen; } hosts[DSWC_HOSTS];
static dswc_icon host_icons[DSWC_HOSTS];
static int picker_first, picker_pointer, picker_held=-1;
static int browser=-1, control=-1, selected, connecting, welcomed, hello_sent, header_bytes;
static unsigned hello_offset, remaining, prefix_bytes;
static uint8_t header[6], prefix[1024], hello_bytes[64];
static uint32_t connect_at;
static struct in_addr selected_address;
static char session_notice[192], connect_name[64];
enum { PICKER_X=51,PICKER_W=752,PICKER_TOP=67,PICKER_ROW=67,PICKER_STEP=69,PICKER_VISIBLE=5,HOME_HOST_ROWS=3 };
static int dswc_home_rows(void);
static int dswc_picker_row(int x,int y) {
    if (x<PICKER_X || x>=PICKER_X+PICKER_W || y<PICKER_TOP) return -1;
    int row=(y-PICKER_TOP)/PICKER_STEP;
    if (row>=dswc_home_rows() || (y-PICKER_TOP)%PICKER_STEP>=PICKER_ROW) return -1;
    return picker_first+row;
}
static void dswc_text_fit(const font_t *font,int x,int y,const char *text,int width,px_t color) {
    char shown[192]; snprintf(shown,sizeof shown,"%s",text);
    if (gfx_text_w(font,shown)<=width) { gfx_text(font,x,y,shown,color); return; }
    unsigned n=(unsigned)strlen(shown);
    while (n && gfx_text_w(font,shown)>width-gfx_text_w(font,"...")) shown[--n]=0;
    while (n && ((unsigned char)shown[n]&192)==128) shown[--n]=0;
    snprintf(shown+n,sizeof shown-n,"..."); gfx_text(font,x,y,shown,color);
}
static int dswc_prompt_width(const char *label) { return 24+8+gfx_text_w(&font_picker_row,label); }
static void dswc_prompt(int x,int baseline,const char *symbol,const char *label) {
    const px_t fg=RGB(235,240,247);
    gfx_text(&font_guide_symbols,x,baseline,symbol,fg);
    gfx_text(&font_picker_row,x+32,baseline-1,label,fg);
}
// Right-aligned along the bottom in the main app's order: B, then A at the
// right-hand end. Returns where Back starts, so the status line can stop short.
static int dswc_guide_ok_x(const char *action) { return action?803-dswc_prompt_width(action):803; }
static int dswc_guide_back_x(const char *action) {
    return dswc_guide_ok_x(action)-(action?24:0)-dswc_prompt_width("Back");
}
static void dswc_guide(const char *action) {
    if(action) dswc_prompt(dswc_guide_ok_x(action),466,"A",action);
    dswc_prompt(dswc_guide_back_x(action),466,"B","Back");
}
static unsigned dswc_touch_guide(const char *action) {
    static int was_touch; static unsigned held;
    int x=0,y=0,down=wup_touch(&x,&y); unsigned button=0,result=0;
    int back=dswc_guide_back_x(action),ok=dswc_guide_ok_x(action);
    if(down && y>=440 && y<478) {
        if(x>=back && x<back+dswc_prompt_width("Back")) button=WUP_B;
        else if(action && x>=ok && x<803) button=WUP_A;
    }
    if(down) { if(!was_touch) held=button; else if(held!=button) held=0; }
    else if(was_touch) { result=held; held=0; }
    was_touch=down; return result;
}
static void dswc_home_paint(void);
#include "remote_start.h"
static int dswc_home_rows(void) { return home_tiles?HOME_HOST_ROWS:PICKER_VISIBLE; }
static void dswc_home_paint(void) {
    const px_t bg=RGB(13,15,23),fg=RGB(235,240,247),dim=RGB(153,166,189),rule=RGB(51,56,65);
    gfx_fill(0,0,854,480,bg);
    gfx_text(&font_picker_title,PICKER_X,49,"Dualscreen",fg);
    gfx_fill(PICKER_X,60,PICKER_W,1,rule); gfx_fill(PICKER_X,438,PICKER_W,1,rule);
    if (selected<picker_first) picker_first=selected;
    if (selected>=picker_first+dswc_home_rows()) picker_first=selected-dswc_home_rows()+1;
    int any=0;
    for (int j=0;j<dswc_home_rows() && picker_first+j<DSWC_HOSTS;++j) {
        int i=picker_first+j,y=PICKER_TOP+j*PICKER_STEP;
        if (!hosts[i].seen) continue;
        any=1;
        if (picker_held==i) gfx_rrect(PICKER_X,y,PICKER_W,PICKER_ROW,5,RGB(38,72,102),256);
        if (i==selected && !picker_pointer && !home_focused) gfx_rrect_outline(PICKER_X,y,PICKER_W,PICKER_ROW,5,2,RGB(92,184,255));
        else gfx_fill(PICKER_X+6,y,PICKER_W-12,1,rule);
        if (host_icons[i].ready) {
            // gfx_icon takes a square; preserve a non-square source's aspect by padding.
            static uint16_t tile[64*64];
            for (unsigned k=0;k<64*64;++k) tile[k]=bg;
            const dswc_icon *icon=&host_icons[i];
            for(unsigned iy=0;iy<icon->height;++iy) for(unsigned ix=0;ix<icon->width;++ix)
                tile[(iy+(64-icon->height)/2)*64+ix+(64-icon->width)/2]=icon->pixels[iy*icon->width+ix];
            gfx_icon(PICKER_X+17,y+17,32,4,tile,64);
        } else gfx_rrect(PICKER_X+17,y+17,32,32,4,RGB(54,59,69),256);
        int available=hosts[i].beacon.version==DSWC_PROTOCOL && hosts[i].beacon.available;
        dswc_text_fit(&font_picker_row,PICKER_X+62,y+29,
            hosts[i].beacon.game[0]?hosts[i].beacon.game:"(no game)",PICKER_W-85,available?fg:dim);
        char detail[128]; snprintf(detail,sizeof detail,"%s%s",hosts[i].beacon.device,
            hosts[i].beacon.version!=DSWC_PROTOCOL?" - Needs Update":!hosts[i].beacon.available?" - Already Connected":"");
        dswc_text_fit(&font_picker_detail,PICKER_X+62,y+47,detail,PICKER_W-85,dim);
    }
    if (!any) {
        gfx_text(&font_picker_row,PICKER_X,91,"No devices found yet. Make sure a game is running on the other",dim);
        gfx_text(&font_picker_row,PICKER_X,114,"device, and that both are on the same network.",dim);
    }
    dswr_home_draw();
    // On the guide's line at the left, as the main app's page status is.
    dswc_text_fit(&font_picker_row,PICKER_X,465,session_notice,dswc_guide_back_x("OK")-24-PICKER_X,dim);
    dswc_guide("OK");
}
static void dswc_draw(void) {
    if(tv_page!=DSTV_OFF) return;   // (the TV remote draws itself)
    if(remote_page!=DSWR_OFF) dswr_draw();
    else { dswc_home_paint(); gfx_present_all(); }
}
static void dswc_reset_control(const char *notice) {
    if (control>=0) close(control);
    control=-1; welcomed=connecting=hello_sent=header_bytes=0;
    remaining=prefix_bytes=hello_offset=0;
    snprintf(session_notice,sizeof session_notice,"%s",notice);
}
// Says what happened to the connection, naming the device as every other
// message does: "Could not connect to " + name + ".".
static void dswc_drop(const char *before,const char *after) {
    char notice[192]; snprintf(notice,sizeof notice,"%s%s%s",before,connect_name,after);
    dswc_reset_control(notice);
}
static void dswc_init(void) {
    dstv_load();                    // (the TV remote's brand read now, never from flash during a stream)
    dswr_init();
    browser=socket(AF_INET,SOCK_DGRAM,0);
    struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(DSWC_DISCOVERY_PORT);
    if (browser<0 || bind(browser,(struct sockaddr *)&a,sizeof a)<0) {
        if (browser>=0) close(browser);
        browser=-1;
        snprintf(session_notice,sizeof session_notice,"Could not look for devices on the network.");
    }
}
static int dswc_allowed(const struct sockaddr_in *from) {
    return welcomed && from->sin_addr.s_addr==selected_address.s_addr;
}
static void dswc_connect(uint32_t now) {
    if (!hosts[selected].seen || hosts[selected].beacon.version!=DSWC_PROTOCOL || !hosts[selected].beacon.available) return;
    dswr_cancel(); home_rpc=0;
    dswc_reset_control("");
    snprintf(connect_name,sizeof connect_name,"%s",hosts[selected].beacon.device);
    control=socket(AF_INET,SOCK_STREAM,0);
    int one=1;
    if (control<0 || ioctl(control,FIONBIO,&one)<0) { dswc_drop("Could not connect to ","."); return; }
    struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(hosts[selected].beacon.port);
    a.sin_addr=hosts[selected].address; selected_address=a.sin_addr;
    snprintf(session_notice,sizeof session_notice,"Connecting to %s...",connect_name);
    dswc_draw();
    if (connect(control,(struct sockaddr *)&a,sizeof a)<0 && errno!=EINPROGRESS) {
        dswc_drop("Could not connect to ","."); return;
    }
    connecting=1; connect_at=now; hello_sent=(int)dswc_hello(hello_bytes);
}
static int dswc_control(uint32_t now, int video_active) {
    if (control<0) return 0;
    if (!video_active && now-connect_at>(welcomed?10000u:5000u)) {
        dswc_drop("",welcomed?" did not start the game.":" did not answer."); return 0;
    }
    if (connecting) {
        fd_set writes; FD_ZERO(&writes); FD_SET(control,&writes); struct timeval timeout={0};
        if (select(control+1,0,&writes,0,&timeout)<=0) return 0;
        int error=0; socklen_t size=sizeof error;
        if (getsockopt(control,SOL_SOCKET,SO_ERROR,&error,&size)<0 || error) {
            dswc_drop("Could not connect to ","."); return 0;
        }
        connecting=0;
    }
    if (hello_offset<(unsigned)hello_sent) {
        int n=send(control,hello_bytes+hello_offset,(unsigned)hello_sent-hello_offset,MSG_DONTWAIT);
        if (n>0) hello_offset+=(unsigned)n;
        else if (n==0 || (errno!=EAGAIN && errno!=EWOULDBLOCK)) {
            dswc_drop("Disconnected from ","."); return video_active?-1:0;
        }
        if (hello_offset<(unsigned)hello_sent) return 0;
    }
    // Drain arbitrary host UI metadata incrementally, without ever allocating
    // an icon or save-state-sized TCP message on the GamePad.
    for (int batch=0;batch<32;++batch) {
        uint8_t discard[1024];
        unsigned want=remaining?remaining:6-(unsigned)header_bytes;
        if (want>sizeof discard) want=sizeof discard;
        int n=recv(control,remaining?discard:header+header_bytes,want,MSG_DONTWAIT);
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) break;
        if (n<=0) { dswc_drop("Disconnected from ","."); return video_active?-1:0; }
        if (!remaining) {
            header_bytes+=n;
            if (header_bytes<6) continue;
            remaining=dswc_u32(header); prefix_bytes=0;
            if (remaining>8*1024*1024) { dswc_drop("Disconnected from ","."); return video_active?-1:0; }
            if (remaining) continue;
        } else {
            unsigned copy=(unsigned)n;
            if (copy>sizeof prefix-prefix_bytes) copy=sizeof prefix-prefix_bytes;
            memcpy(prefix+prefix_bytes,discard,copy); prefix_bytes+=copy; remaining-=(unsigned)n;
            if (remaining) continue;
        }
        unsigned type=dswc_u16(header+4); header_bytes=0;
        if (type==10) {
            if (prefix_bytes<2 || dswc_u16(prefix)!=DSWC_PROTOCOL) { dswc_drop(""," is on a different build of Dualscreen than this GamePad."); return video_active?-1:0; }
            welcomed=1;
        } else if (type==11) {
            const uint8_t *p=prefix; unsigned size=prefix_bytes; char reason[192];
            if (!dswc_string(&p,&size,reason,sizeof reason)) snprintf(reason,sizeof reason,"%s could not take the GamePad.",connect_name);
            dswc_reset_control(reason); return video_active?-1:0;
        } else if (type==31 && welcomed) {
            dswr_grant(prefix,prefix_bytes,selected_address.s_addr,now);
        } else if (type==3) { dswc_drop(""," ended the session."); return video_active?-1:0; }
    }
    return 0;
}
static int dswc_poll(uint32_t now, unsigned pressed, int video_active) {
    int changed=0,remote_handled=0;
    if(video_active && remote_launch_wait) { remote_launch_wait=0; remote_page=DSWR_OFF; }
    if (!video_active && control>=0 && (pressed&WUP_B)) {
        dswc_reset_control("");
        remote_launch_wait=0; remote_page=DSWR_OFF; home_launch=home_pending_launch=0;
        dswc_draw(); return 1;
    }
    if (!video_active && control<0) {
        if(tv_save_pending) { tv_save_pending=0; dstv_save(); }
        // The TV button opens the TV remote over Home; while it is open it
        // takes every button and touch, and Home keeps finding hosts behind it.
        if(tv_page==DSTV_OFF && remote_page==DSWR_OFF && (pressed&WUP_TV)) { dstv_open(); remote_handled=1; }
        else if(tv_page!=DSTV_OFF) { if(!dstv_poll(now,pressed)) changed=1; remote_handled=1; }
        if(remote_handled) pressed=0;
        else {
        pressed|=dswc_touch_guide(remote_page==DSWR_WAIT?0:"OK");
        if(remote_page==DSWR_OFF && (pressed&WUP_B)) {
            if(home_focused) { home_focused=0; dswc_draw(); return 1; }
            return -1;
        }
        int was_remote=remote_page!=DSWR_OFF;
        changed|=dswr_poll(now,pressed);
        remote_handled=was_remote || remote_page!=DSWR_OFF;
        if(!remote_handled) { int had_focus=home_focused; remote_handled=dswr_home_input(pressed); if(remote_handled || had_focus!=home_focused) changed=1; }
        if(remote_handled) pressed=0;
        }
        for (int batch=0;browser>=0 && batch<16;++batch) {
            uint8_t p[1500]; struct sockaddr_in from; socklen_t size=sizeof from;
            int n=recvfrom(browser,p,sizeof p,MSG_DONTWAIT,(struct sockaddr *)&from,&size);
            if (n<=0) break;
            dswc_beacon b={0};
            if (!dswc_parse_beacon(p,(unsigned)n,&b)) {
                if (n>=26 && dswc_u32(p)==0x49535344u) for(int i=0;i<DSWC_HOSTS;++i)
                    if (hosts[i].seen && hosts[i].address.s_addr==from.sin_addr.s_addr && hosts[i].beacon.port==dswc_u16(p+6))
                        changed|=dswc_icon_piece(&host_icons[i],p,(unsigned)n);
                continue;
            }
            int slot=-1;
            for (int i=0;i<DSWC_HOSTS;++i) if (hosts[i].seen && hosts[i].address.s_addr==from.sin_addr.s_addr && hosts[i].beacon.port==b.port) slot=i;
            if (slot<0) for (int i=0;i<DSWC_HOSTS;++i) if (!hosts[i].seen) { slot=i; memset(&host_icons[i],0,sizeof host_icons[i]); break; }
            if (slot>=0) {
                if (memcmp(&hosts[slot].beacon,&b,sizeof b)) changed=1;
                hosts[slot].beacon=b; hosts[slot].address=from.sin_addr; hosts[slot].seen=now?now:1;
                if(dswr_matches(&b,from.sin_addr.s_addr)) {
                    selected=slot; dswc_connect(now); changed=1;
                }
            }
        }
        for (int i=0;i<DSWC_HOSTS;++i) if (hosts[i].seen && now-hosts[i].seen>4000) { hosts[i].seen=0; changed=1; }
        if(!remote_handled) {
        if (pressed&WUP_UP) { do { if (selected>0) --selected; else break; } while(!hosts[selected].seen); picker_pointer=0; changed=1; }
        if (pressed&WUP_DOWN) { int next=selected+1; while(next<DSWC_HOSTS && !hosts[next].seen) ++next; if(next<DSWC_HOSTS) selected=next; picker_pointer=0; changed=1; }
        int x=0,y=0;
        static int was_touch, pressed_row=-1;
        int down=wup_touch(&x,&y);
        int row=dswc_picker_row(x,y);
        if (down) {
            if (!was_touch) { pressed_row=row; picker_pointer=1; }
            else if (row!=pressed_row) pressed_row=-1;
            picker_held=pressed_row; changed=1;
        } else if (was_touch) {
            if (pressed_row>=0 && hosts[pressed_row].seen) { selected=pressed_row; pressed|=WUP_A; }
            pressed_row=picker_held=-1; changed=1;
        }
        was_touch=down;
        }
        if (pressed&WUP_A) { dswc_connect(now); changed=1; }
    }
    // The SDK shares a small packet pool among sockets. Discovery icons must
    // not accumulate in an unread socket while TCP/video is connecting.
    if(control>=0 || video_active) {
        uint8_t discard[1500];
        int sockets[2]={browser,remote_query};
        for(unsigned i=0;i<2;++i) for(int batch=0;sockets[i]>=0 && batch<16;++batch)
            if(recvfrom(sockets[i],discard,sizeof discard,MSG_DONTWAIT,0,0)<=0) break;
    }
    int had=control>=0,was_welcomed=welcomed;
    if (dswc_control(now,video_active)<0) return -1;
    if ((had && control<0) || was_welcomed!=welcomed) changed=1;
    if (changed && !video_active) dswc_draw();
    return remote_handled;
}
static void dswc_close(void) {
    dswr_close();
    if (browser>=0) close(browser);
    if (control>=0) close(control);
}
