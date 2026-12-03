// SPDX-License-Identifier: GPL-3.0-or-later
// Hardware-validation app. The isolated probe protocol is deliberately not
// advertised as a normal Dualscreen session until the decoder is verified.
#include "wup.h"
#include "reassembly.h"
#include "audio_buffer.h"
#include "menu_state.h"
#include "video_submit.h"
#include "decoder_guard.h"
#include "../host/decoder_telemetry.h"
#include "wupk.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifdef DSWP_NORMAL_CLIENT
#include "../companion/session.h"
#include "../companion/motion_factory.h"
#include "../companion/motion_record.h"
#include "../companion/brightness.h"
#include "../companion/update.h"
static int stream_brightness;
static dswc_motion_calibration motion_calibration;
static int microphone_open;
static uint32_t microphone_sequence, video_connect_at;
WUP_APP("Dualscreen");
#else
WUP_APP("Dualscreen Hardware Test");
#endif
static dswp_receiver rx;
static dswp_audio audio;
static uint32_t decoder_rejects, decoder_restarts, audio_underruns;
static dswp_decoder_guard decoder_guard;
static int decoder_failed;
static uint32_t loop_at, max_loop_ms, last_video_at, max_video_gap_ms;
static int decoder_needed_key=1, audio_started, audio_empty;
static int audio_room(void *ctx) {
    (void)ctx; int queued=wup_audio_queued();
    return queued<2400?2400-queued:0;
}
static int audio_emit(const int16_t *samples, int frames, void *ctx) {
    (void)ctx; int n=wup_audio_queue(samples,frames);
    if (n>0) audio_started=1;
    return n;
}
static int fd=-1, connected, menu, video_open, audio_open, app_quit, input_gate;
static dswp_menu menu_ui;
static struct sockaddr_in peer;
static uint32_t seen_at, rumble_at, last_input, last_beacon, last_log;
static int motor_on;
static uint32_t clock_previous, clock_ms, clock_fraction;
static uint32_t millis(void) {
    uint32_t now=wup_us(); clock_fraction+=now-clock_previous; clock_previous=now;
    clock_ms+=clock_fraction/1000; clock_fraction%=1000; return clock_ms;
}
static void send_peer(const void *p, unsigned n, void *ctx) {
    (void)ctx; if (connected) sendto(fd,p,n,0,(struct sockaddr *)&peer,sizeof peer);
}
#ifdef DSWP_NORMAL_CLIENT
#include "../companion/camera.h"
#include "../companion/nfc.h"
static void send_camera_peer(const void *p,unsigned n,void *ctx) {
    (void)ctx; if(connected) sendto(fd,p,n,MSG_DONTWAIT,(struct sockaddr *)&peer,sizeof peer);
}
static uint32_t camera_restart_at;
static int send_camera_part(const void *p,unsigned n,void *ctx) {
    (void)ctx;
    return connected && sendto(fd,p,n,MSG_DONTWAIT,(struct sockaddr *)&peer,sizeof peer)==(ssize_t)n ? 0 : -1;
}
#endif
static void draw(void) {
#ifdef DSWP_NORMAL_CLIENT
    dswc_draw();
#else
    gfx_fill(0,0,854,480,RGB(24,27,34));
    gfx_text(&font_title,40,62,"Dualscreen",RGB(245,246,250));
    gfx_text(&font_body,40,100,connected?"Hardware Test / Quick Menu":"GamePad Hardware Test",RGB(180,189,205));
    gfx_text(&font_label,40,172,"Waiting for the hardware test sender",RGB(245,246,250));
    gfx_text(&font_body,40,220,"Start wup/build/host/dualscreen-gamepad-probe on your computer.",RGB(180,189,205));
    gfx_text(&font_body,40,260,"Both devices must use the same network.",RGB(180,189,205));
    gfx_text(&font_small,40,322,"This test does not connect to regular Dualscreen hosts yet.",RGB(180,189,205));
    gfx_text(&font_body,40,434,"B Return to Homebrew Menu",RGB(180,189,205));
    gfx_present_all();
#endif
}
static int start_video(void) {
    if (!video_open) { if (wup_video_open()<0) return -1; video_open=1; decoder_needed_key=1; }
    return 0;
}
static void decoder_telemetry(unsigned aborting) {
    // The decoder's registers are read only while it is open: closed (the
    // TV remote in a game), reading them faults the GamePad (a red screen).
    if (!video_open) return;
    uint8_t packet[DSWP_DECODER_TELEMETRY_SIZE];
    const uint32_t values[]={rx.frames,decoder_rejects,*WUPK->report_seq,
        *(volatile uint32_t *)0xf0008c70u,*(volatile uint32_t *)0xf00084b0u,
        *(volatile uint32_t *)0xf00084b4u,*(volatile uint32_t *)0xf00084b8u,
        *(volatile uint32_t *)0xf00084a4u,*(volatile uint32_t *)0xf00084a8u,
        *(volatile uint32_t *)0xf00084acu,(uint32_t)wup_audio_queued(),(uint32_t)WUPK->report[0]|(uint32_t)WUPK->report[1]<<8};
    send_peer(packet,dswp_decoder_telemetry(packet,aborting,values),0);
}
static void disconnect_peer(void) {
#ifdef DSWP_NORMAL_CLIENT
    dswn_set(0);
    dswc_camera_set(0);
#endif
    send_peer("Q",1,0); connected=0; menu=0; app_quit=1;
    wup_rumble(0); motor_on=0;
    // Return through libwup and the kernel's normal app teardown. HOME never
    // stops/reopens video, and we do not redraw the decoder's shared memory.
}
#ifdef DSWP_NORMAL_CLIENT
// The TV remote in a game: video is closed so the GamePad can draw the remote;
// the stream goes on (sound, input, frames read and dropped). When it closes,
// video reopens and frames are dropped until the host's keyframe arrives.
static int tv_in_game,tv_resume,tv_gate;
static void tv_game_open(void) {
    // The camera's encoder runs beside the decoder: off first, as wupstream's
    // own receiver does. The host's next hello turns it on again.
    dswc_camera_set(0);
    if (video_open) { wup_video_close(); video_open=0; }
    wup_rumble(0); motor_on=0; tv_in_game=1; dstv_open();
}
static void tv_game_close(void) {
    tv_in_game=0; tv_gate=1;
    if (start_video()<0) { disconnect_peer(); return; }
    tv_resume=1;
}
#endif
static int feed(const void *p, unsigned n, int key, void *ctx) {
    (void)ctx;
#ifdef DSWP_NORMAL_CLIENT
    if (!video_open) return 0;
    if (tv_resume) { if (!key) return 0; tv_resume=0; }
#endif
    if (!key && wup_video_waiting()>=3) return 1;
    int result=dswp_video_submit(wup_video_frame,p,n,key);
    if (result<0) { ++decoder_rejects; if(dswp_decoder_failed(&decoder_guard,millis())) decoder_failed=1; decoder_telemetry(0); }
    return result;
}
static void packet(const uint8_t *p, unsigned n, const struct sockaddr_in *from, uint32_t now) {
    const uint8_t hello[8]={'H',1,0,0,'D','S','W','P'};
    int is_hello=n==sizeof hello && !memcmp(p,hello,sizeof hello);
#ifdef DSWP_NORMAL_CLIENT
    is_hello=n==sizeof hello && p[0]=='H' && p[1]==1 && p[2]==1 && p[3]<=7 && !memcmp(p+4,hello+4,4);
    if (!dswc_allowed(from)) return;
#endif
    if (!connected) {
        if (!is_hello || start_video()<0) return;
        peer=*from; connected=1; menu=0; dswp_menu_init(&menu_ui); audio_started=audio_empty=0;
        dswp_audio_reset(&audio); last_video_at=0; loop_at=0;
        audio_open=wup_audio_open()==0; dswp_reset(&rx);
        #ifdef DSWP_NORMAL_CLIENT
        video_connect_at=now;
#endif
        printf("GamePad test sender connected\n");
    }
    if (peer.sin_addr.s_addr!=from->sin_addr.s_addr || peer.sin_port!=from->sin_port) return;
#ifdef DSWP_NORMAL_CLIENT
    if (is_hello) {
        dswn_set((p[3]&4)!=0);
        if (!tv_in_game) dswc_camera_set((p[3]&2)!=0);
        if ((p[3]&1) && !microphone_open) microphone_open=wup_mic_open()==0;
        else if (!(p[3]&1) && microphone_open) { wup_mic_close(); microphone_open=0; }
    }
#endif
    if (is_hello) seen_at=now;
#ifdef DSWP_NORMAL_CLIENT
    else if(n==DSWN_WRITE_PACKET && p[0]=='W' && p[1]==1 && !p[2] && !p[3]) { dswn_write_command(dswp_u32(p+4),p+8,p+8+DSWN_BYTES); return; }
    else if(n==8 && p[0]=='X' && p[1]==1 && !p[2] && !p[3]) { dswn_write_cancel(dswp_u32(p+4)); return; }
    else if(n==8 && p[0]=='J' && p[1]==1 && !p[2] && !p[3]) { dswn_ack(dswp_u32(p+4)); return; }
    else if (n==4 && p[0]=='K') {
        if(now-camera_restart_at>=200u) { dswc_camera_restart(); camera_restart_at=now; }
        return;
    }
#endif
    else if (n==1 && p[0]=='Q') { disconnect_peer(); return; }
    #ifdef DSWP_NORMAL_CLIENT
    else if(dswc_brightness_command(p,n)>=0) {
        stream_brightness=dswc_brightness_command(p,n); wup_backlight(stream_brightness);
    }
#endif
    else if (n>16 && p[0]=='V') {
        if (last_video_at && now-last_video_at>max_video_gap_ms) max_video_gap_ms=now-last_video_at;
        last_video_at=now;
        if (dswp_packet(&rx,p,n,now)) seen_at=now;
    }
    else if (audio_open && n>8 && p[0]=='A' && (n-8)%16==0) {
        dswp_audio_push(&audio,dswp_u32(p+4),(const int16_t *)(p+8),(n-8)/4,now);
    } else if (!menu && n==4 && p[0]=='R' && p[1]<=1
#ifdef DSWP_NORMAL_CLIENT
               && !tv_in_game
#endif
               ) {
        wup_rumble(p[1]); motor_on=p[1]; rumble_at=now;
    }
}
int main(void) {
    clock_previous=wup_us();
#ifdef DSWP_NORMAL_CLIENT
    // Read factory values at every launch before networking/video starts.
    // Keep them in RAM; no setup app or calibration file is involved.
    dswc_motion_factory_load(&motion_calibration);
    printf("GamePad factory motion calibration: accel=%s gyro=%s\n",motion_calibration.valid&1?"ok":"unavailable",motion_calibration.valid&2?"ok":"unavailable");
    uint32_t input_sequence=*WUPK->report_seq;
    int input_live=0;
    for(int i=0;i<20;++i) {
        wup_sleep(5);
        if(*WUPK->report_seq!=input_sequence) { input_live=1; break; }
    }
    if(!input_live) {
        gfx_fill(0,0,854,480,RGB(13,15,23));
        gfx_text(&font_picker_title,40,65,"Dualscreen",RGB(235,240,247));
        gfx_text(&font_picker_row,40,135,"The GamePad's controls stopped responding.",RGB(235,240,247));
        gfx_text(&font_picker_detail,40,185,"Fully power the GamePad off and back on, then try again.",RGB(153,166,189));
        gfx_present_all(); wup_sleep(12000); return 1;
    }
    if((wup_buttons()&(WUP_L|WUP_R))==(WUP_L|WUP_R)) return dswc_motion_record(&motion_calibration);
#endif
    if (wup_net_init()<0) { printf("Join Wi-Fi in the Homebrew Menu first\n"); return 1; }
    fd=socket(AF_INET,SOCK_DGRAM,0);
    struct sockaddr_in me={0}; me.sin_family=AF_INET; me.sin_port=htons(50000);
    int one=1;
    if (fd<0 || setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof one)<0 || bind(fd,(struct sockaddr *)&me,sizeof me)<0) {
        printf("Cannot open GamePad test network socket\n"); if (fd>=0) close(fd); return 1;
    }
#ifdef IP_TOS
    int tos=0xb8; setsockopt(fd,IPPROTO_IP,IP_TOS,&tos,sizeof tos);
#endif
#ifdef DSWP_NORMAL_CLIENT
    stream_brightness=wup_backlight_level();
    dswc_init();
    if(motion_calibration.valid!=3) snprintf(session_notice,sizeof session_notice,"Motion controls are unavailable.");
#endif
    dswp_reset(&rx); draw(); unsigned held=wup_buttons();
#ifdef DSWP_NORMAL_CLIENT
    dswu_start();
#endif
    static uint8_t buf[1536] __attribute__((aligned(4)));
    for (;;) {
        uint32_t now=millis();
        if (connected && !menu && loop_at && now-loop_at>max_loop_ms) max_loop_ms=now-loop_at;
        loop_at=now;
        // Bound each batch so a busy network cannot starve input or the SDK.
        for (int i=0; i<64; ++i) {
            struct sockaddr_in from; socklen_t len=sizeof from;
            int n=(int)recvfrom(fd,buf,sizeof buf,MSG_DONTWAIT,(struct sockaddr *)&from,&len);
            if (n<=0) break;
            packet(buf,(unsigned)n,&from,millis());
            if (app_quit) break;
        }
        now=millis();
        if (app_quit) break;
        unsigned buttons=wup_buttons(), pressed=buttons&~held; held=buttons;
#ifdef DSWP_NORMAL_CLIENT
        int handled=dswc_poll(now,pressed,connected);
        if (handled<0) break;
        if (handled) pressed&=~WUP_B;
        if(!connected && control<0 && remote_page==DSWR_OFF && tv_page==DSTV_OFF) {
            int x,y;
            if(!wup_touch(&x,&y)) {
                int update=dswu_poll();
                if(update==1) break;
                if(update==0) { draw(); held=wup_buttons(); continue; }
            }
        }
#endif
        if (!connected) { if (pressed&WUP_B) break; }
        else {
#ifdef DSWP_NORMAL_CLIENT
            // The TV button opens the TV remote over the game, as on a Wii U.
            if (rx.frames && !tv_in_game && (pressed&WUP_TV)) tv_game_open();
            else if (tv_in_game && !dstv_poll(now,pressed)) tv_game_close();
            if (tv_gate) { int tx,ty; if (!(buttons&~(WUP_HOME|WUP_TV)) && !wup_touch(&tx,&ty)) tv_gate=0; }
#endif
#ifndef DSWP_NORMAL_CLIENT
            unsigned actions=0;
            if (pressed&WUP_HOME) actions|=DSWP_MENU_HOME;
            if (pressed&WUP_UP) actions|=DSWP_MENU_UP;
            if (pressed&WUP_DOWN) actions|=DSWP_MENU_DOWN;
            if (pressed&WUP_A) actions|=DSWP_MENU_A;
            if (pressed&WUP_B) actions|=DSWP_MENU_B;
            int x=0,y=0,down=wup_touch(&x,&y);
            int was_menu=menu;
            int result=dswp_menu_step(&menu_ui,actions,down,x,y);
            menu=menu_ui.open;
            if (menu!=was_menu) input_gate=1;
            if (!menu && !(buttons&~(WUP_HOME|WUP_TV)) && !down) input_gate=0;
            if (menu) { wup_rumble(0); motor_on=0; }
            if (result==DSWP_MENU_DISCONNECT) { disconnect_peer(); break; }
#endif
        }
        #ifdef DSWP_NORMAL_CLIENT
        // The RGB picker remains on screen until the decoder accepts its first
        // frame. Do not leave an apparently frozen picker there indefinitely,
        // or draw over the decoder's shared framebuffer to show an error.
        if (connected && !rx.frames && ((pressed&(WUP_B|WUP_HOME)) || now-video_connect_at>5000)) {
            disconnect_peer(); break;
        }
#endif
        if (connected) {
            if (now-seen_at>2000) disconnect_peer();
            else {
                if (video_open
#ifdef DSWP_NORMAL_CLIENT
                    || tv_in_game
#endif
                    ) {
                    int need=video_open && wup_video_need_key();
                    if (need && !decoder_needed_key) ++decoder_restarts;
                    decoder_needed_key=need;
                    int empty=wup_audio_queued()==0;
                    if (audio_started && empty && !audio_empty) ++audio_underruns;
                    audio_empty=empty;
                    dswp_tick(&rx,now,feed,send_peer,0);
                    if(decoder_failed) { decoder_telemetry(1); disconnect_peer(); break; }
                    if (audio_open) dswp_audio_drain(&audio,now,audio_room,audio_emit,0);
                }
                if (motor_on && now-rumble_at>150) { wup_rumble(0); motor_on=0; }
#ifdef DSWP_NORMAL_CLIENT
                if (microphone_open && now-last_input>=5) {
                    // Bounded chunks on the existing socket; recording and
                    // playback run concurrently in the kernel.
                    uint8_t mic[8+480*2] __attribute__((aligned(4)))={'M',1,0,0};
                    int samples=wup_mic_read((int16_t *)(mic+8),480);
                    if (samples>0) { dswp_put32(mic+4,microphone_sequence++); send_peer(mic,8+(unsigned)samples*2,0); }
                }
#endif
                if (now-last_input>=5) {
#ifdef DSWP_NORMAL_CLIENT
                    uint8_t in[140]={'I',0}; in[5]=DSWN_WRITE_RECEIVER; in[4]=(uint8_t)stream_brightness;
                    dswp_put32(in+136,wup_us());
#else
                    uint8_t in[136]={'I',0}; in[5]=6;
#endif
                    in[6]=(uint8_t)menu; in[7]=(uint8_t)dswp_menu_visual(&menu_ui);
                    in[1]=(uint8_t)((rx.need_key || (video_open && wup_video_need_key())) | ((video_open?wup_video_waiting():0)<<1));
#ifdef DSWP_NORMAL_CLIENT
                    if (tv_resume) in[1]|=1;
#endif
                    unsigned since=wup_us_since_vblank(); in[2]=(uint8_t)since; in[3]=(uint8_t)(since>>8);
                    const volatile uint8_t *report=wup_input_report();
                    for (unsigned i=0;i<128;++i) in[8+i]=report[i];
#ifdef DSWP_NORMAL_CLIENT
                    // The TV remote's buttons and touches are not the game's
                    // (nor the host menu's), until they are all let go.
                    if (tv_in_game || tv_gate) { memset(in+10,0,2); memset(in+44,0,40); in[88]=0;
                        for (int i=0;i<4;++i) { in[14+2*i]=0; in[15+2*i]=8; } }
#endif
                    // HOME controls the streamed menu. While it is open no
                    // game button/touch is sent to the test sender.
#ifndef DSWP_NORMAL_CLIENT
                    in[11]&=(uint8_t)~WUP_HOME;
                    if (menu || input_gate) { memset(in+10,0,2); memset(in+44,0,40); in[88]=0;
                        for (int i=0;i<4;++i) { in[14+2*i]=0; in[15+2*i]=8; } }
#endif
                    send_peer(in,sizeof in,0); last_input=now;
                }
            }
        }
#ifndef DSWP_NORMAL_CLIENT
        else if (now-last_beacon>=1000) {
            uint8_t beacon[4]={'B',1,'D','S'};
            struct sockaddr_in to={0}; to.sin_family=AF_INET; to.sin_port=htons(50001); to.sin_addr.s_addr=INADDR_BROADCAST;
            sendto(fd,beacon,sizeof beacon,0,(struct sockaddr *)&to,sizeof to); last_beacon=now;
        }
#endif
#ifdef DSWP_NORMAL_CLIENT
        if(connected) { dswc_camera_tick(send_camera_part,0); dswn_tick(send_camera_peer,0,now); }
#endif
        if (connected && now-last_log>=1000) {
            // Send to the actual sender, so diagnostics appear live in its
            // terminal without a separate broadcast log collector.
            uint8_t status[60]={'D',6,0,0};
#ifdef DSWP_NORMAL_CLIENT
            status[1]=8;
            dswc_camera_status(send_camera_peer,0);
            uint8_t calibration[56]={'G',1,(uint8_t)motion_calibration.valid,0};
            for(unsigned i=0;i<13;++i) dswp_put32(calibration+4+i*4,(uint32_t)motion_calibration.values[i]);
            send_peer(calibration,sizeof calibration,0);
#endif
            uint32_t values[]={rx.frames,rx.lost,rx.repairs,decoder_rejects,decoder_restarts,
                (uint32_t)(video_open?wup_video_waiting():0),max_loop_ms,audio.missing,audio.overruns,
                audio_underruns,(uint32_t)wup_audio_queued(),max_video_gap_ms,(uint32_t)menu};
            for (unsigned i=0;i<13;++i) dswp_put32(status+4+i*4,values[i]);
            dswp_put32(status+56,WUPK->version);
            send_peer(status,sizeof status,0); decoder_telemetry(0); last_log=now;
        }
        if (app_quit) break;
        wup_sleep(connected?1:16);
    }
    if (connected) disconnect_peer();
#ifdef DSWP_NORMAL_CLIENT
    dswn_stop();
    dswu_stop();
    dswc_close();
    if(!dswc_camera_write_report(WUPK->version)) printf("Could not save the camera report\n");
#endif
    close(fd); return 0;
}
