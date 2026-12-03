// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "json.h"
#include "session_scratch.h"
#include <stdlib.h>
#ifndef DSWC_REMOTE_STORE
#define DSWC_REMOTE_STORE "/dualscreen-remote-start.dat"
#endif
#define DSWR_HOSTS 6
#define DSWR_GAMES 32
#define DSWR_ID 512
enum { DSWR_OFF,DSWR_WAIT,DSWR_ERROR,DSWR_REPLACE,DSWR_START,DSWR_WHICH };
enum { DSWR_LIST=1,DSWR_LAUNCH,DSWR_ICON };
typedef struct {
    char id[96],name[64],token[96];
    uint32_t address,seen;
    uint16_t port;
    uint8_t macs[6][6],mac_count;
} dswr_host;
typedef struct { char id[DSWR_ID],title[128],system[24]; int64_t played; int tried_icon; } dswr_game;
static dswr_host remote_hosts[DSWR_HOSTS];
static dswr_game remote_games[DSWR_GAMES];
#define DSWR_HOME_MAX 16
#define DSWR_HOME_VISIBLE 6
// Along the left of the page under the hosts, centred in the room between
// them and the rule above the guide -- as the main app's launcher lays it out.
#define DSWR_HOME_X PICKER_X
#define DSWR_HOME_Y 307
#define DSWR_HOME_TILE 96
#define DSWR_HOME_STEP 120
typedef struct { dswr_game game; int host; } dswr_home_entry;
static dswr_home_entry home_games[DSWR_HOME_MAX];
static struct { int game,ready; uint16_t pixels[64*64]; } home_icons[DSWR_HOME_VISIBLE];
static int home_count,home_focus,home_first,home_focused,home_held=-1;
// The tiles: one per game, from where it was played last, as many as fit.
// home_tile_entry[] is that entry's index in home_games.
static int home_tiles,home_tile_entry[DSWR_HOME_VISIBLE];
// The computers a chosen tile's game could start on, its own first.
static int home_which[DSWR_HOSTS],home_which_count;
static int home_changed;
static int home_rpc,home_rpc_index,home_launch,home_pending_launch;
static uint32_t home_list_at[DSWR_HOSTS],home_icon_at[DSWR_HOME_MAX];
static void dswr_home_poll(uint32_t now);
static void dswr_home_merge(void);
static void dswr_home_hide(void);
static void dswr_home_group(void);
static struct { int game,ready; uint16_t pixels[64*64]; } remote_icons[1];
static int remote_page,remote_focus,remote_first,remote_host,remote_count,remote_launch_wait;
static int remote_query=-1,remote_fd=-1,remote_connecting,remote_op;
static uint32_t remote_query_at,remote_deadline;
static int remote_icon_game;
static uint32_t remote_wake_deadline;
static uint8_t remote_header[8];
static unsigned remote_header_have,remote_size,remote_have,remote_sent,remote_send_size;
#define remote_json dswc_session_scratch.home_reply
static char remote_request[2048],remote_note[192];
static dsj_token remote_tokens[4096];
static int remote_store_dirty;
static int remote_popup_focus=1,remote_popup_held=-1;
enum { DSWR_POP_X=162,DSWR_POP_W=530,DSWR_POP_BUTTON_H=52 };
// Asking which computer: one button per computer, one above the other, and
// Cancel under them. Otherwise side by side, or OK alone.
static int dswr_popup_buttons(void) {
    return remote_page==DSWR_WHICH?home_which_count+1:remote_page==DSWR_START || remote_page==DSWR_REPLACE?2:1;
}
static int dswr_popup_buttons_height(void) {
    return remote_page==DSWR_WHICH?DSWR_POP_BUTTON_H*dswr_popup_buttons():DSWR_POP_BUTTON_H;
}
static int dswr_popup_height(void) {
    char words[192],line[192]={0},*context=0; snprintf(words,sizeof words,"%s",remote_note); int rows=1;
    for(char *word=strtok_r(words," ",&context);word;word=strtok_r(0," ",&context)) {
        char next[192]; snprintf(next,sizeof next,"%s%s%s",line,line[0]?" ":"",word);
        if(line[0] && gfx_text_w(&font_picker_row,next)>442) {
            if(++rows>=5) break;
            snprintf(line,sizeof line,"%s",word);
        } else snprintf(line,sizeof line,"%s",next);
    }
    return 66+rows*24+dswr_popup_buttons_height();
}
#define DSWR_POP_Y ((480-dswr_popup_height())/2)
#define DSWR_POP_BOTTOM (DSWR_POP_Y+dswr_popup_height())
#define DSWR_POP_BUTTON_Y (DSWR_POP_BOTTOM-dswr_popup_buttons_height())
// Flash writes can erase sectors for seconds. Keep them out of the media
// handshake/main loop; persist new grants once the app leaves the session.
static void dswr_save(void) {
    if(!remote_store_dirty) return;
    FILE *f=fopen(DSWC_REMOTE_STORE ".tmp","wb"); if(!f) { printf("Could not save Remote Start pairing\n"); return; }
    uint32_t header[3]={0x31525344u,sizeof remote_hosts,dswc_crc32((const uint8_t *)remote_hosts,sizeof remote_hosts)};
    int ok=fwrite(header,sizeof header,1,f)==1 && fwrite(remote_hosts,sizeof remote_hosts,1,f)==1;
    uint32_t extra[4]={0x31485344u,(uint32_t)home_count,dswc_crc32((const uint8_t *)home_games,sizeof home_games),dswc_crc32((const uint8_t *)home_icons,sizeof home_icons)};
    if(ok) ok=fwrite(extra,sizeof extra,1,f)==1 && fwrite(home_games,sizeof home_games,1,f)==1 && fwrite(home_icons,sizeof home_icons,1,f)==1;
    if(fclose(f)) ok=0;
    if(ok && rename(DSWC_REMOTE_STORE ".tmp",DSWC_REMOTE_STORE)==0) remote_store_dirty=0;
    else { remove(DSWC_REMOTE_STORE ".tmp"); printf("Could not save Remote Start pairing\n"); }
}
static int dswr_slot(const char *id) {
    for(int i=0;i<DSWR_HOSTS;++i) if(!strcmp(remote_hosts[i].id,id)) return i;
    for(int i=0;i<DSWR_HOSTS;++i) if(!remote_hosts[i].id[0]) return i;
    return -1;
}
static int dswr_mac(const char *s,uint8_t out[6]) {
    unsigned b[6]; char extra;
    if(sscanf(s,"%2x:%2x:%2x:%2x:%2x:%2x%c",b,b+1,b+2,b+3,b+4,b+5,&extra)!=6) return 0;
    for(int i=0;i<6;++i) out[i]=(uint8_t)b[i];
    return 1;
}
static void dswr_grant(const uint8_t *p,unsigned n,uint32_t address,uint32_t now) {
    dswr_host h={0}; char kind[32];
    if(!dswc_string(&p,&n,h.id,sizeof h.id) || !dswc_string(&p,&n,h.name,sizeof h.name) ||
        !dswc_string(&p,&n,kind,sizeof kind) || n<2) return;
    h.port=(uint16_t)dswc_u16(p); p+=2; n-=2;
    if(!h.port || !h.id[0] || !dswc_string(&p,&n,h.token,sizeof h.token) || !h.token[0]) return;
    h.address=address; h.seen=now?now:1;
    if(n) { unsigned count=*p++; --n; if(count>16) return;
        for(unsigned j=0;j<count;++j) { char mac[32]; if(!dswc_string(&p,&n,mac,sizeof mac)) return;
            if(h.mac_count<6 && dswr_mac(mac,h.macs[h.mac_count])) ++h.mac_count;
        }
    }
    int slot=dswr_slot(h.id); if(slot<0) return;
    remote_hosts[slot]=h; remote_store_dirty=1;
}
static void dswr_cancel(void) { if(remote_fd>=0) close(remote_fd); remote_fd=-1; remote_op=0; }
static void dswr_error(const char *note);
// Names the computer, as the rest of Dualscreen does: before + name + after.
static void dswr_error_named(const char *before,const char *after) {
    char note[192]; snprintf(note,sizeof note,"%s%s%s",before,remote_hosts[remote_host].name,after);
    dswr_error(note);
}
static void dswr_error(const char *note) { if(home_rpc) { if(home_rpc==1) dswr_home_hide(); dswr_cancel(); home_rpc=0; return; } home_pending_launch=0; remote_launch_wait=0; remote_wake_deadline=0; dswr_cancel(); snprintf(remote_note,sizeof remote_note,"%s",note); remote_page=DSWR_ERROR; }
static void dswr_init(void) {
    home_count=home_rpc=home_launch=home_pending_launch=home_focused=0;
    memset(home_games,0,sizeof home_games); memset(home_list_at,0,sizeof home_list_at);
    memset(home_icons,0,sizeof home_icons);
    for(int i=0;i<DSWR_HOME_VISIBLE;++i) home_icons[i].game=-1;
    FILE *f=fopen(DSWC_REMOTE_STORE,"rb");
    if(f) {
        uint32_t h[3];
        if(fread(h,sizeof h,1,f)==1 && h[0]==0x31525344u && h[1]==sizeof remote_hosts &&
            fread(remote_hosts,sizeof remote_hosts,1,f)==1 && h[2]==dswc_crc32((const uint8_t *)remote_hosts,sizeof remote_hosts)) {
            for(int i=0;i<DSWR_HOSTS;++i) {
                remote_hosts[i].id[95]=0; remote_hosts[i].name[63]=0; remote_hosts[i].token[95]=0;
                remote_hosts[i].seen=0; if(remote_hosts[i].mac_count>6) remote_hosts[i].mac_count=0;
            }
        } else memset(remote_hosts,0,sizeof remote_hosts);
        uint32_t extra[4];
        if(fread(extra,sizeof extra,1,f)==1 && extra[0]==0x31485344u && extra[1]<=DSWR_HOME_MAX &&
            fread(home_games,sizeof home_games,1,f)==1 && fread(home_icons,sizeof home_icons,1,f)==1 &&
            extra[2]==dswc_crc32((const uint8_t *)home_games,sizeof home_games) &&
            extra[3]==dswc_crc32((const uint8_t *)home_icons,sizeof home_icons)) {
            home_count=(int)extra[1];
            for(int i=0;i<home_count;++i) {
                home_games[i].game.id[DSWR_ID-1]=0; home_games[i].game.title[127]=0; home_games[i].game.system[23]=0;
                int host=home_games[i].host;
                if(host<0 || host>=DSWR_HOSTS || !remote_hosts[host].token[0]) { home_count=0; break; }
            }
        }
        if(!home_count) for(int i=0;i<DSWR_HOME_VISIBLE;++i) home_icons[i].ready=0;
        dswr_home_group();
        fclose(f);
    }
    remote_query=socket(AF_INET,SOCK_DGRAM,0);
    if(remote_query>=0) { int one=1; setsockopt(remote_query,SOL_SOCKET,SO_BROADCAST,&one,sizeof one); }
    remote_icons[0].game=-1;
}
static void dswr_wake(const dswr_host *host) {
    uint8_t packet[102]; memset(packet,255,6);
    struct sockaddr_in to={0}; to.sin_family=AF_INET; to.sin_port=htons(9); to.sin_addr.s_addr=INADDR_BROADCAST;
    for(unsigned i=0;i<host->mac_count;++i) {
        for(int j=0;j<16;++j) memcpy(packet+6+j*6,host->macs[i],6);
        sendto(remote_query,packet,sizeof packet,0,(struct sockaddr *)&to,sizeof to);
    }
}
static void dswr_query(uint32_t now) {
    if(remote_query<0 || now-remote_query_at<1500) return;
    remote_query_at=now;
    const char query[]="DSLQ{\"v\":1}";
    struct sockaddr_in to={0}; to.sin_family=AF_INET; to.sin_port=htons(47825); to.sin_addr.s_addr=INADDR_BROADCAST;
    sendto(remote_query,query,sizeof query-1,0,(struct sockaddr *)&to,sizeof to);
    for(int i=0;i<DSWR_HOSTS;++i) if(remote_hosts[i].id[0] && remote_hosts[i].address) {
        to.sin_addr.s_addr=remote_hosts[i].address; sendto(remote_query,query,sizeof query-1,0,(struct sockaddr *)&to,sizeof to);
    }
}
static int dswr_discovery(uint32_t now) {
    int changed=0;
    for(int batch=0;remote_query>=0 && batch<12;++batch) {
        char p[2048]; struct sockaddr_in from; socklen_t size=sizeof from;
        int n=recvfrom(remote_query,p,sizeof p,MSG_DONTWAIT,(struct sockaddr *)&from,&size);
        if(n<=0) break;
        if(n<5 || memcmp(p,"DSLR",4)) continue;
        dsj_reader r; dsj_token tokens[128]; char id[96],name[64];
        if(!dsj_parse(&r,p+4,n-4,tokens,128) || dsj_integer(&r,dsj_get(&r,0,"v"),0)!=1 ||
            !dsj_string(&r,dsj_get(&r,0,"id"),id,sizeof id) || !id[0] ||
            !dsj_string(&r,dsj_get(&r,0,"name"),name,sizeof name)) continue;
        int64_t port=dsj_integer(&r,dsj_get(&r,0,"port"),0); if(port<=0 || port>65535) continue;
        int slot=dswr_slot(id); if(slot<0) continue;
        dswr_host *h=&remote_hosts[slot];
        if(!h->id[0] || strcmp(h->name,name) || h->address!=from.sin_addr.s_addr || !h->seen) changed=1;
        snprintf(h->id,sizeof h->id,"%s",id); snprintf(h->name,sizeof h->name,"%s",name);
        h->port=(uint16_t)port; h->address=from.sin_addr.s_addr; h->seen=now?now:1;
    }
    return changed;
}
static void dswr_begin(int op,uint32_t now,int replace) {
    if(dswc_camera_owns_scratch) return;
    dswr_cancel(); if(op!=DSWR_ICON) remote_wake_deadline=0; dswr_host *h=&remote_hosts[remote_host];
    if(!h->token[0]) { dswr_error_named("Join a game on "," from this GamePad once, with Remote Start enabled there."); return; }
    char token[200],game[DSWR_ID*2+4];
    if(!dsj_quote(token,sizeof token,h->token) || !dsj_quote(game,sizeof game,remote_games[op==DSWR_ICON?remote_icon_game:remote_focus].id)) {
        dswr_error("The saved Remote Start information could not be read."); return;
    }
    int length=snprintf(remote_request+8,sizeof remote_request-8,
        "{\"op\":\"%s\",\"token\":%s,\"game\":%s,\"replace\":%s,\"limit\":32}",
        op==DSWR_LIST?"list":op==DSWR_LAUNCH?"launch":"icon",token,game,replace?"true":"false");
    if(length<0 || length>=(int)sizeof remote_request-8) { dswr_error("Could not start this game."); return; }
    memcpy(remote_request,"DSLV",4);
    for(int i=0;i<4;++i) remote_request[4+i]=(char)((unsigned)length>>(i*8));
    remote_send_size=(unsigned)length+8; remote_sent=remote_header_have=remote_size=remote_have=0;
    remote_fd=socket(AF_INET,SOCK_STREAM,0); int one=1;
    if(remote_fd<0 || ioctl(remote_fd,FIONBIO,&one)<0) { dswr_error_named("Could not connect to ","."); return; }
    struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(h->port); a.sin_addr.s_addr=h->address;
    if(connect(remote_fd,(struct sockaddr *)&a,sizeof a)<0 && errno!=EINPROGRESS) { dswr_error_named(""," did not answer."); return; }
    remote_connecting=1; remote_op=op; remote_deadline=now+10000;

    if(!home_rpc && op!=DSWR_ICON) { remote_page=DSWR_WAIT; 
        if(op==DSWR_LIST) snprintf(remote_note,sizeof remote_note,"Loading games from %.60s...",h->name);
        else snprintf(remote_note,sizeof remote_note,"Starting %.95s on %.60s...",remote_games[remote_focus].title,h->name);
    }
}
static int dswr_base64(const char *s,unsigned n,uint8_t *out,unsigned cap) {
    unsigned bits=0,have=0,size=0;
    for(unsigned i=0;i<n;++i) {
        unsigned char c=(unsigned char)s[i]; if(c=='=') break;
        int v=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='+'?62:c=='/'?63:-1;
        if(v<0) return -1;
        bits=(bits<<6)|(unsigned)v; have+=6;
        if(have>=8) { have-=8; if(size>=cap) return -1; out[size++]=(uint8_t)(bits>>have); }
    }
    return (int)size;
}
static void dswr_icon_reply(dsj_reader *r) {
    int w=(int)dsj_integer(r,dsj_get(r,0,"w"),0),h=(int)dsj_integer(r,dsj_get(r,0,"h"),0);
    int at=dsj_get(r,0,"rgba");
    if(w<=0 || h<=0 || w>128 || h>128 || at<0 || r->tokens[at].type!='"') return;
    const dsj_token *t=&r->tokens[at]; unsigned encoded=(unsigned)(t->end-t->start-2);
    uint8_t *compressed=malloc(encoded*3/4+3),*rgba=malloc((unsigned)w*h*4);
    if(!compressed || !rgba) { free(compressed); free(rgba); return; }
    int n=dswr_base64(r->s+t->start+1,encoded,compressed,encoded*3/4+3);
    unsigned size=(unsigned)w*h*4;
    if(n>=6 && !wup_inflate(rgba,&size,compressed+2,(unsigned)n-6) && size==(unsigned)w*h*4) {
        int slot=0; remote_icons[slot].game=remote_icon_game; remote_icons[slot].ready=1;
        for(int y=0;y<64;++y) for(int x=0;x<64;++x) {
            // Icons are UI assets. Average covered source texels when reduced.
            unsigned sum[4]={0}; int x0=x*w/64,x1=(x+1)*w/64,y0=y*h/64,y1=(y+1)*h/64;
            if(x1<=x0) x1=x0+1;
            if(y1<=y0) y1=y0+1;
            unsigned count=(unsigned)((x1-x0)*(y1-y0));
            for(int sy=y0;sy<y1;++sy) for(int sx=x0;sx<x1;++sx) for(int c=0;c<4;++c) sum[c]+=rgba[(sy*w+sx)*4+c];
            for(int c=0;c<4;++c) sum[c]/=count;
            remote_icons[slot].pixels[y*64+x]=RGB((sum[0]*sum[3]+13*(255-sum[3]))/255,
                (sum[1]*sum[3]+15*(255-sum[3]))/255,(sum[2]*sum[3]+23*(255-sum[3]))/255);
        }
    }
    free(compressed); free(rgba);
}
static void dswr_reply(uint32_t now,int op) {
    dsj_reader r;
    if(!dsj_parse(&r,remote_json,(int)remote_size,remote_tokens,4096)) { if(op!=DSWR_ICON || home_rpc) dswr_error_named("Could not read ","'s reply."); return; }
    if(!dsj_is(&r,dsj_get(&r,0,"ok"),"true")) {
        if(home_rpc) {
            if(dsj_is(&r,dsj_get(&r,0,"unpaired"),"true")) {
                remote_hosts[remote_host].token[0]=0; remote_store_dirty=1;
            }
            if(op==DSWR_LIST || !remote_hosts[remote_host].token[0]) dswr_home_hide();
            home_rpc=0; return;
        }
        if(op==DSWR_ICON) return;
        if(dsj_is(&r,dsj_get(&r,0,"unpaired"),"true")) { remote_hosts[remote_host].token[0]=0; remote_store_dirty=1; }
        dsj_string(&r,dsj_get(&r,0,"error"),remote_note,sizeof remote_note);
        if(!remote_note[0]) snprintf(remote_note,sizeof remote_note,"%.60s could not start the game.",remote_hosts[remote_host].name);
        remote_page=dsj_get(&r,0,"running")>=0 && op==DSWR_LAUNCH?DSWR_REPLACE:DSWR_ERROR;
        char running[96];
        if(remote_page==DSWR_REPLACE && dsj_string(&r,dsj_get(&r,0,"running"),running,sizeof running))
            snprintf(remote_note,sizeof remote_note,"%.48s is running on %.32s. It will be closed, and %.48s started in its place.",
                running,remote_hosts[remote_host].name,remote_games[remote_focus].title);
        return;
    }
    if(op==DSWR_LIST) {
        // Do not replace the tile under a finger or a pad's current focus.
        int tx=0,ty=0;
        if(home_focused || wup_touch(&tx,&ty)) { home_list_at[remote_host]=0; home_rpc=0; return; }
        int games=dsj_get(&r,0,"games"); remote_count=0;
        if(games<0 || r.tokens[games].type!='[') { dswr_error_named("Could not read ","'s reply."); return; }
        for(int i=games+1;i<r.tokens[games].next && remote_count<DSWR_GAMES;i=r.tokens[i].next) {
            dswr_game *g=&remote_games[remote_count]; memset(g,0,sizeof *g);
            if(dsj_string(&r,dsj_get(&r,i,"id"),g->id,sizeof g->id) && g->id[0] &&
                dsj_string(&r,dsj_get(&r,i,"title"),g->title,sizeof g->title)) {
                dsj_string(&r,dsj_get(&r,i,"system"),g->system,sizeof g->system);
                g->played=dsj_integer(&r,dsj_get(&r,i,"played"),0); ++remote_count;
            }
        }
        for(int i=1;i<remote_count;++i) { dswr_game g=remote_games[i]; int j=i; while(j>0 && remote_games[j-1].played<g.played) { remote_games[j]=remote_games[j-1]; --j; } remote_games[j]=g; }
        dswr_home_merge();
        home_rpc=0; return;
    } else if(op==DSWR_LAUNCH) {
        remote_launch_wait=1; remote_deadline=now+120000; remote_page=DSWR_WAIT;
        snprintf(remote_note,sizeof remote_note,"Waiting for %.95s to start on %.60s...",remote_games[remote_focus].title,remote_hosts[remote_host].name);
    } else {
        dswr_icon_reply(&r);
        if(home_rpc) {
            int slot=home_rpc_index%DSWR_HOME_VISIBLE;
            if(remote_icons[0].ready) {
                home_icons[slot].game=home_rpc_index; home_icons[slot].ready=1;
                memcpy(home_icons[slot].pixels,remote_icons[0].pixels,sizeof home_icons[slot].pixels);
                remote_store_dirty=1;
            }
            home_rpc=0;
        }
    }
}
static int dswr_network(uint32_t now) {
    if(dswc_camera_owns_scratch) return 0;
    if(remote_fd<0) return 0;
    if((int32_t)(now-remote_deadline)>=0) { int op=remote_op; dswr_cancel(); if(op!=DSWR_ICON || home_rpc) dswr_error_named(""," did not answer."); return 1; }
    if(remote_connecting) {
        fd_set writes; FD_ZERO(&writes); FD_SET(remote_fd,&writes); struct timeval tv={0};
        if(select(remote_fd+1,0,&writes,0,&tv)<=0) return 0;
        int error=0; socklen_t size=sizeof error;
        if(getsockopt(remote_fd,SOL_SOCKET,SO_ERROR,&error,&size)<0 || error) { dswr_error_named("Could not connect to ","."); return 1; }
        remote_connecting=0;
    }
    if(remote_sent<remote_send_size) {
        int n=send(remote_fd,remote_request+remote_sent,remote_send_size-remote_sent,MSG_DONTWAIT);
        if(n>0) remote_sent+=(unsigned)n;
        else if(n==0 || (errno!=EAGAIN && errno!=EWOULDBLOCK)) { dswr_error_named("Disconnected from ","."); return 1; }
        if(remote_sent<remote_send_size) return 0;
    }
    for(int batch=0;batch<12;++batch) {
        void *out=remote_header_have<8?(void *)(remote_header+remote_header_have):(void *)(remote_json+remote_have);
        unsigned want=remote_header_have<8?8-remote_header_have:remote_size-remote_have;
        if(want>4096) want=4096;
        int n=recv(remote_fd,out,want,MSG_DONTWAIT);
        if(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) return 0;
        if(n<=0) { int op=remote_op; dswr_cancel(); if(op!=DSWR_ICON || home_rpc) dswr_error_named("Disconnected from ","."); return 1; }
        if(remote_header_have<8) {
            remote_header_have+=(unsigned)n; if(remote_header_have<8) continue;
            remote_size=dswc_u32(remote_header+4);
            if(memcmp(remote_header,"DSLV",4) || !remote_size || remote_size>DSWR_JSON) { dswr_error_named("Could not read ","'s reply."); return 1; }
        } else remote_have+=(unsigned)n;
        if(remote_header_have==8 && remote_have==remote_size) {
            int op=remote_op; dswr_cancel(); remote_json[remote_size]=0; dswr_reply(now,op); return 1;
        }
    }
    return 0;
}
// The same game on two computers: the same system and title, ignoring case
// and spaces around it -- as the main app's same_launchable_game().
static int dswr_title_key(const char *title,char *key,unsigned size) {
    while(*title==' ' || *title=='\t') ++title;
    unsigned n=(unsigned)strlen(title); while(n && (title[n-1]==' ' || title[n-1]=='\t')) --n;
    if(n>=size) n=size-1;
    for(unsigned i=0;i<n;++i) key[i]=(char)(title[i]>='A' && title[i]<='Z'?title[i]-'A'+'a':title[i]);
    key[n]=0; return n!=0;
}
static int dswr_same_game(const dswr_game *a,const dswr_game *b) {
    char ka[128],kb[128];
    return dswr_title_key(a->title,ka,sizeof ka) && dswr_title_key(b->title,kb,sizeof kb) &&
        !strcmp(a->system,b->system) && !strcmp(ka,kb);
}
// One tile per game played somewhere, newest first; a game never played is
// not shown, as on the main app's launcher.
static void dswr_home_group(void) {
    home_tiles=0;
    for(int i=0;i<home_count && home_tiles<DSWR_HOME_VISIBLE;++i) {
        if(home_games[i].game.played<=0) continue;
        int shown=0;
        for(int t=0;t<home_tiles && !shown;++t) shown=dswr_same_game(&home_games[home_tile_entry[t]].game,&home_games[i].game);
        if(!shown) home_tile_entry[home_tiles++]=i;
    }
    if(home_focus>=home_tiles) home_focus=home_tiles?home_tiles-1:0;
    if(!home_tiles) home_focused=0;
}
// Every computer the tile's game could start on, once each: the tile's own
// first, then the others newest first.
static int dswr_home_places(int tile,int *out) {
    int first=home_tile_entry[tile],n=0; out[n++]=first;
    for(int j=0;j<home_count && n<DSWR_HOSTS;++j) {
        if(j==first || home_games[j].host==home_games[first].host || !dswr_same_game(&home_games[j].game,&home_games[first].game)) continue;
        int counted=0; for(int k=0;k<n;++k) counted|=home_games[out[k]].host==home_games[j].host;
        if(!counted) out[n++]=j;
    }
    return n;
}
static const char *dswr_system_label(const char *system) {
    return !strcmp(system,"ds")?"DS":!strcmp(system,"3ds")?"3DS":!strcmp(system,"wiiu")?"Wii U":system;
}
// Not heard from lately: choosing it wakes it first.
static uint32_t remote_now;
static int dswr_asleep(int host) {
    return !remote_hosts[host].seen || remote_now-remote_hosts[host].seen>4000;
}
static void dswr_home_merge(void) {
    dswr_game focused; int had_focus=home_tiles>0 && home_focus<home_tiles;
    if(had_focus) focused=home_games[home_tile_entry[home_focus]].game;
    dswr_home_entry next[DSWR_HOME_MAX]; memset(next,0,sizeof next); int count=0;
    for(int i=0;i<home_count;++i) if(home_games[i].host!=remote_host) next[count++]=home_games[i];
    for(int i=0;i<remote_count;++i) {
        dswr_home_entry entry; memset(&entry,0,sizeof entry); entry.game=remote_games[i]; entry.host=remote_host; entry.game.tried_icon=0;
        int at=0; while(at<count && next[at].game.played>=entry.game.played) ++at;
        if(at>=DSWR_HOME_MAX) continue;
        if(count<DSWR_HOME_MAX) ++count;
        for(int j=count-1;j>at;--j) next[j]=next[j-1];
        next[at]=entry;
    }
    if(count==home_count && !memcmp(next,home_games,sizeof next)) return;
    memcpy(home_games,next,sizeof next); home_count=count;
    dswr_home_group();
    if(had_focus) for(int t=0;t<home_tiles;++t) if(dswr_same_game(&home_games[home_tile_entry[t]].game,&focused)) { home_focus=t; break; }
    home_first=0;
    for(int i=0;i<DSWR_HOME_VISIBLE;++i) { home_icons[i].game=-1; home_icons[i].ready=0; }
    memset(home_icon_at,0,sizeof home_icon_at);
    remote_store_dirty=1;
}
static void dswr_home_hide(void) {
    // Invalidate the unavailable host's section without touching other PCs.
    remote_count=0; dswr_home_merge(); home_changed=1;
}
static void dswr_home_poll(uint32_t now) {
    if(remote_fd>=0) return;
    home_rpc=0;
    for(int i=0;!home_focused && i<DSWR_HOSTS;++i) if(remote_hosts[i].token[0] && remote_hosts[i].address &&
        (!home_list_at[i] || now-home_list_at[i]>=15000)) {
        remote_host=i; home_list_at[i]=now?now:1; home_rpc=1; dswr_begin(DSWR_LIST,now,0); return;
    }
    for(int slot=0;slot<home_tiles;++slot) {
        int i=home_tile_entry[slot],host=home_games[i].host;
        if(home_icons[slot].game!=i) { home_icons[slot].game=i; home_icons[slot].ready=0; home_icon_at[i]=0; }
        if(home_icons[slot].ready || !remote_hosts[host].token[0] || !remote_hosts[host].address) continue;
        if(home_icon_at[i] && now-home_icon_at[i]<15000) continue;
        home_icon_at[i]=now?now:1;
        remote_host=host; remote_games[0]=home_games[i].game; remote_icon_game=0;
        remote_icons[0].ready=0; home_rpc=2; home_rpc_index=i;
        dswr_begin(DSWR_ICON,now,0); return;
    }
}
// The tile's game, on the computer at home_games[entry], is the one to start.
static void dswr_home_target(int entry) {
    remote_host=home_games[entry].host; remote_games[0]=home_games[entry].game;
    remote_count=1; remote_focus=remote_first=0;
}
static void dswr_home_choose(void) {
    if(home_focus<0 || home_focus>=home_tiles) return;
    dswr_cancel(); home_rpc=0; home_launch=1;
    home_which_count=dswr_home_places(home_focus,home_which);
    dswr_home_target(home_which[0]);
    remote_popup_held=-1;
    if(home_which_count>1) {
        // Asked which, the one it was played on last first, as the main app asks.
        remote_popup_focus=0; remote_page=DSWR_WHICH;
        snprintf(remote_note,sizeof remote_note,"Which device do you want to start %.120s on?",remote_games[0].title);
        return;
    }
    if(!remote_hosts[remote_host].token[0]) { dswr_error_named("Join a game on "," from this GamePad once, with Remote Start enabled there."); return; }
    remote_popup_focus=1; remote_page=DSWR_START;
    snprintf(remote_note,sizeof remote_note,"Start %.95s on %.60s?",remote_games[0].title,remote_hosts[remote_host].name);
}
static int dswr_home_input(unsigned pressed) {
    if(remote_page!=DSWR_OFF || !home_tiles) return 0;
    int x=0,y=0,down=wup_touch(&x,&y); static int touching,owned;
    int column=(x-DSWR_HOME_X)/DSWR_HOME_STEP;
    int hit=x>=DSWR_HOME_X && y>=DSWR_HOME_Y && y<DSWR_HOME_Y+DSWR_HOME_TILE &&
        column<home_tiles && (x-DSWR_HOME_X)%DSWR_HOME_STEP<DSWR_HOME_TILE?column:-1;
    if(down) {
        if(!touching) { owned=hit>=0; if(owned) { picker_pointer=1; home_focused=1; home_focus=hit; home_held=hit; } else home_focused=0; }
        else if(hit!=home_held) home_held=-1;
    } else if(touching && owned) {
        if(home_held>=0) { home_focus=home_held; dswr_home_choose(); }
        home_held=-1; touching=0; owned=0; return 1;
    }
    touching=down; if(owned) return 1;
    if(home_focused && picker_pointer && (pressed&(WUP_LEFT|WUP_RIGHT|WUP_A))) { picker_pointer=0; return 1; }
    if(pressed&(WUP_UP|WUP_DOWN|WUP_LEFT|WUP_RIGHT)) picker_pointer=0;
    if(!home_focused) {
        int next=selected+1; while(next<DSWC_HOSTS && !hosts[next].seen) ++next;
        if((pressed&WUP_DOWN) && next>=DSWC_HOSTS) { home_focused=1; return 1; }
        return 0;
    }
    if(pressed&WUP_UP) home_focused=0;
    if((pressed&WUP_LEFT) && home_focus>0) --home_focus;
    if((pressed&WUP_RIGHT) && home_focus+1<home_tiles) ++home_focus;
    if(pressed&WUP_A) dswr_home_choose();
    return pressed!=0;
}
// Icons alone, as on the main app's launcher: each in a dark rounded tile,
// or the system's name in its middle until the icon comes in.
static void dswr_home_draw(void) {
    for(int j=0;j<home_tiles;++j) {
        int i=home_tile_entry[j],x=DSWR_HOME_X+j*DSWR_HOME_STEP;
        gfx_rrect(x,DSWR_HOME_Y,DSWR_HOME_TILE,DSWR_HOME_TILE,10,RGB(43,48,61),256);
        if(home_icons[j].game==i && home_icons[j].ready) gfx_icon(x+9,DSWR_HOME_Y+9,DSWR_HOME_TILE-18,6,home_icons[j].pixels,64);
        else {
            const char *system=dswr_system_label(home_games[i].game.system);
            gfx_text(&font_picker_detail,x+(DSWR_HOME_TILE-gfx_text_w(&font_picker_detail,system))/2,DSWR_HOME_Y+54,system,RGB(153,166,189));
        }
        if(home_held==j) gfx_rrect(x,DSWR_HOME_Y,DSWR_HOME_TILE,DSWR_HOME_TILE,10,RGB(92,184,255),82);
        else if(home_focused && !picker_pointer && home_focus==j) gfx_rrect_outline(x-3,DSWR_HOME_Y-3,DSWR_HOME_TILE+6,DSWR_HOME_TILE+6,13,2,RGB(92,184,255));
    }
}
// Start the chosen game, waking its computer first if it has gone quiet.
static void dswr_start_chosen(uint32_t now) {
    if(dswr_asleep(remote_host)) {
        dswr_wake(&remote_hosts[remote_host]); remote_page=DSWR_WAIT; home_pending_launch=1;
        remote_wake_deadline=now+45000;
        snprintf(remote_note,sizeof remote_note,"Waking %s...",remote_hosts[remote_host].name);
    } else dswr_begin(DSWR_LAUNCH,now,0);
}
static int dswr_poll(uint32_t now,unsigned pressed) {
    remote_now=now;
    dswr_query(now); int changed=dswr_discovery(now); changed|=dswr_network(now);
    if(remote_page==DSWR_OFF) {
        dswr_home_poll(now);
        changed|=home_changed; home_changed=0;
        return changed;
    }
    {
        static int popup_touch;
        int x=0,y=0,down=wup_touch(&x,&y),hit=-1;
        const int choices=remote_page==DSWR_START || remote_page==DSWR_REPLACE;
        const int which=remote_page==DSWR_WHICH,buttons=dswr_popup_buttons();
        if(!which && (pressed&(WUP_LEFT|WUP_RIGHT))) { remote_popup_focus=(pressed&WUP_RIGHT)?1:0; picker_pointer=0; changed=1; }
        if(which && (pressed&(WUP_UP|WUP_DOWN))) {
            // One above the other: no wrapping off either end.
            if((pressed&WUP_UP) && remote_popup_focus>0) --remote_popup_focus;
            if((pressed&WUP_DOWN) && remote_popup_focus+1<buttons) ++remote_popup_focus;
            picker_pointer=0; changed=1;
        }
        if(down && y>=DSWR_POP_BUTTON_Y && y<DSWR_POP_BOTTOM && x>=DSWR_POP_X && x<DSWR_POP_X+DSWR_POP_W)
            hit=which?(y-DSWR_POP_BUTTON_Y)/DSWR_POP_BUTTON_H:choices?(x>=DSWR_POP_X+DSWR_POP_W/2):0;
        if(down) { picker_pointer=1; if(!popup_touch) remote_popup_held=hit; else if(remote_popup_held!=hit) remote_popup_held=-1; changed=1; }
        else if(popup_touch) {
            if(remote_popup_held>=0) {
                if(which) { remote_popup_focus=remote_popup_held; pressed|=WUP_A; }
                else pressed|=choices?(remote_popup_held?WUP_A:WUP_B):remote_page==DSWR_ERROR?WUP_A:WUP_B;
            }
            remote_popup_held=-1; changed=1;
        } else if((pressed&WUP_A) && choices && !remote_popup_focus) { pressed=(pressed&~WUP_A)|WUP_B; }
        // Cancel, under the computers.
        if(which && (pressed&WUP_A) && remote_popup_focus>=buttons-1) pressed=(pressed&~WUP_A)|WUP_B;
        popup_touch=down;
    }
    if(pressed&WUP_B) {
        dswr_cancel(); remote_launch_wait=0; remote_wake_deadline=0; remote_note[0]=0;
        remote_page=DSWR_OFF;
        home_launch=home_pending_launch=0;
        remote_focus=remote_first=0; return 1;
    }
    if(remote_launch_wait && (int32_t)(now-remote_deadline)>=0) { remote_launch_wait=0; { char note[192]; snprintf(note,sizeof note,"%.95s did not start on %.60s.",remote_games[remote_focus].title,remote_hosts[remote_host].name); dswr_error(note); } changed=1; }
    if(remote_page==DSWR_ERROR) { if(pressed&WUP_A) { remote_page=DSWR_OFF; home_launch=0; remote_focus=remote_first=0; changed=1; } return changed; }
    if(remote_page==DSWR_START) {
        if(pressed&WUP_A) { dswr_start_chosen(now); return 1; }
        return changed;
    }
    if(remote_page==DSWR_WHICH) {
        if(!(pressed&WUP_A)) return changed;
        dswr_home_target(home_which[remote_popup_focus]);
        if(!remote_hosts[remote_host].token[0]) { dswr_error_named("Join a game on "," from this GamePad once, with Remote Start enabled there."); return 1; }
        dswr_start_chosen(now); return 1;
    }
    if(remote_page==DSWR_REPLACE) { if(pressed&WUP_A) { dswr_begin(DSWR_LAUNCH,now,1); changed=1; } return changed; }
    if(remote_page==DSWR_WAIT) {
        if(remote_wake_deadline && (int32_t)(now-remote_wake_deadline)>=0) {
            remote_wake_deadline=0; dswr_error_named(""," did not wake up. Wake-on-LAN has to be turned on for it, and it usually needs a wired connection."); return 1;
        }
        if(!remote_launch_wait && remote_fd<0 && remote_hosts[remote_host].seen && now-remote_hosts[remote_host].seen<4000) { remote_wake_deadline=0; int op=home_pending_launch?DSWR_LAUNCH:DSWR_LIST; home_pending_launch=0; dswr_begin(op,now,0); changed=1; }
        return changed;
    }
    return changed;
}
static void dswr_draw(void) {
    int pointer=picker_pointer,held=picker_held,home_hold=home_held;
    picker_pointer=1; picker_held=home_held=-1;
    dswc_home_paint();
    picker_pointer=pointer; picker_held=held; home_held=home_hold;
    const px_t fg=RGB(235,240,247);
    gfx_rrect(0,0,854,480,0,RGB(0,0,0),144);
    gfx_rrect(DSWR_POP_X,DSWR_POP_Y,DSWR_POP_W,DSWR_POP_BOTTOM-DSWR_POP_Y,6,RGB(37,38,40),256);
    gfx_rrect_outline(DSWR_POP_X,DSWR_POP_Y,DSWR_POP_W,DSWR_POP_BOTTOM-DSWR_POP_Y,6,1,RGB(77,79,82));
    char words[192]; snprintf(words,sizeof words,"%s",remote_note);
    char line[192]={0}; unsigned used=0; int y=DSWR_POP_Y+43;
    for(char *word=strtok(words," ");word;word=strtok(0," ")) {
        unsigned n=(unsigned)strlen(word);
        char candidate[192]; snprintf(candidate,sizeof candidate,"%s%s%s",line,used?" ":"",word);
        if(used && gfx_text_w(&font_picker_row,candidate)>442) {
            dswc_text_fit(&font_picker_row,206,y,line,442,fg); y+=24; used=0; line[0]=0;
            if(y>DSWR_POP_BUTTON_Y-23) break;
        }
        if(used && used+1<sizeof line) line[used++]=' ';
        unsigned room=(unsigned)sizeof line-used-1; if(n>room) n=room;
        memcpy(line+used,word,n); used+=n; line[used]=0;
    }
    if(used && y<=DSWR_POP_BUTTON_Y-23) dswc_text_fit(&font_picker_row,206,y,line,442,fg);
    if(remote_page==DSWR_WHICH) {
        // Each computer by its name -- one asleep says it will be woken --
        // and Cancel under them, a rule along the top of each.
        const int buttons=dswr_popup_buttons();
        for(int i=0;i<buttons;++i) {
            int top=DSWR_POP_BUTTON_Y+i*DSWR_POP_BUTTON_H,held=remote_popup_held==i;
            gfx_fill(DSWR_POP_X,top,DSWR_POP_W,1,RGB(77,79,82));
            if(held) gfx_rrect(DSWR_POP_X,top+1,DSWR_POP_W,DSWR_POP_BUTTON_H-1,3,RGB(38,72,102),256);
            else if(!picker_pointer && remote_popup_focus==i) gfx_rrect_outline(DSWR_POP_X-2,top-2,DSWR_POP_W+4,DSWR_POP_BUTTON_H+4,4,2,RGB(92,184,255));
            const int place=i<home_which_count?home_which[i]:-1,host=place>=0?home_games[place].host:-1;
            int room=DSWR_POP_W-48;
            if(host>=0 && dswr_asleep(host)) {
                const int w=gfx_text_w(&font_picker_detail,"Asleep");
                gfx_text(&font_picker_detail,DSWR_POP_X+DSWR_POP_W-24-w,top+31,"Asleep",RGB(153,166,189));
                room-=w+24;
            }
            dswc_text_fit(&font_picker_row,DSWR_POP_X+24,top+32,host>=0?remote_hosts[host].name:"Cancel",room,held?RGB(92,184,255):fg);
        }
        dswc_guide("OK");
        gfx_present_all();
        return;
    }
    gfx_fill(DSWR_POP_X,DSWR_POP_BUTTON_Y,DSWR_POP_W,1,RGB(77,79,82));
    int choices=remote_page==DSWR_START || remote_page==DSWR_REPLACE;
    if(choices) gfx_fill(DSWR_POP_X+DSWR_POP_W/2,DSWR_POP_BUTTON_Y,1,DSWR_POP_BOTTOM-DSWR_POP_BUTTON_Y,RGB(77,79,82));
    for(int i=0;i<(choices?2:1);++i) {
        int x=DSWR_POP_X+(choices?i*DSWR_POP_W/2:0),w=choices?DSWR_POP_W/2:DSWR_POP_W;
        int held=remote_popup_held==i;
        if(held) gfx_rrect(x,DSWR_POP_BUTTON_Y+1,w,DSWR_POP_BOTTOM-DSWR_POP_BUTTON_Y-1,3,RGB(38,72,102),256);
        else if(!picker_pointer && (choices?remote_popup_focus==i:1)) gfx_rrect_outline(x-2,DSWR_POP_BUTTON_Y-2,w+4,DSWR_POP_BOTTOM-DSWR_POP_BUTTON_Y+4,4,2,RGB(92,184,255));
        const char *label=choices?(i?(remote_page==DSWR_REPLACE?"Close It":"Start"):"Cancel"):remote_page==DSWR_ERROR?"OK":"Cancel";
        gfx_text(&font_picker_row,x+(w-gfx_text_w(&font_picker_row,label))/2,DSWR_POP_BUTTON_Y+32,label,held?RGB(92,184,255):fg);
    }
    // Button artwork belongs in the same bottom-right guide as every page.
    dswc_guide(remote_page==DSWR_WAIT?0:"OK");
    gfx_present_all();
}
static int dswr_matches(const dswc_beacon *beacon,uint32_t address) {
    return remote_launch_wait && remote_page==DSWR_WAIT && address==remote_hosts[remote_host].address &&
        beacon->version==DSWC_PROTOCOL && beacon->available;
}
static void dswr_close(void) { dswr_cancel(); if(remote_query>=0) close(remote_query); remote_query=-1; dswr_save(); }
