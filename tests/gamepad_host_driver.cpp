// Launched by wup/tests/session_smoke.py with a fake GamePad on loopback.
#include "net/host_session.hpp"
#include "core/amiibo_dump.hpp"
#include <SDL.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
using namespace ds; using namespace ds::net;
int main() {
    SDL_Init(SDL_INIT_EVENTS|SDL_INIT_TIMER);
    HostSession host; HostSession::Config config; config.device_name="Loopback host"; config.game_title="GamePad integration";
    std::string error;
    if (!host.start(config,&error)) { std::cerr<<error<<'\n'; return 1; }
    std::vector<uint32_t> pixels(256*192,0xff40a0e0u);
    HostSession::ScreenPixels image{pixels.data(),256,192,256,PixelChannelOrder::Rgba};
    HostSession::SharedState state;
    bool raw_menu_button=false;
    const bool legacy_camera=std::getenv("DSWP_TEST_LEGACY_CAMERA")!=nullptr;
    const bool kernel5=std::getenv("DSWP_TEST_NFC_KERNEL5")!=nullptr;
    const bool legacy_nfc=std::getenv("DSWP_TEST_LEGACY_NFC")!=nullptr;
    const bool read_only_nfc=std::getenv("DSWP_TEST_READ_ONLY_NFC")!=nullptr;
    unsigned nfc_tags=0; bool nfc_kernel_notice=false,nfc_write_done=false;
    bool camera_key=false,camera_delta=false,camera_recovered=false; unsigned camera_keys=0;
    bool joined=false, button=false, opened=false, confirm=false, left=false, microphone=false,settings=false,brightness=false;
    uint64_t serial=0; double phase=0;
    const uint64_t begin=monotonic_millis(); uint64_t last_audio=begin;
    while (monotonic_millis()-begin<6500) {
        const uint64_t now=monotonic_millis(); host.poll(now);
        if (host.has_companion()) {
            joined=true;
            host.set_gamepad_nfc(now-begin>500 && now-begin<2200);
            std::vector<uint8_t> tag;
            if(host.take_gamepad_nfc(tag)) { if(tag.size()!=532 || !is_amiibo_dump(tag)) return 4; ++nfc_tags;
                if(host.gamepad_nfc_write_supported()) { auto after=tag; after[160]^=0x5a; host.set_gamepad_nfc_write(777,tag,after); } }
            if(!nfc_write_done && host.gamepad_nfc_write_status()==DSWN_WRITE_VERIFIED) { nfc_write_done=true; host.set_gamepad_nfc_write(0); }
            nfc_kernel_notice|=host.gamepad_nfc_status()==DSWN_KERNEL;
            const bool capture=now-begin>400 && now-begin<2300;
            host.set_gamepad_camera(capture,0);
            std::vector<ExternalCameraFrame> camera; host.take_gamepad_camera(camera);
            for(const auto& frame:camera) {
                if(frame.bytes.size()<26 || frame.bytes[4]!=0x67) return 3;
                if(frame.keyframe) { camera_key=true; camera_recovered=++camera_keys>=2; } else camera_delta=true;
            }
            if(host.gamepad_brightness()) host.set_gamepad_brightness(35);
            if(host.gamepad_brightness()==std::optional<int>(35)) brightness=true;
            int16_t mic[160]; int count=host.read_gamepad_microphone(mic,160,16000);
            for(int i=0;i<count;++i) if(std::abs(mic[i])>1000) microphone=true;
            button |= host.companion_input().pressed(DsButton::A);
            if (host.take_menu_open_request()) { opened=true; state.menu_open=true; host.set_session_state(state); }
            HostSession::MenuPress press;
            while (host.take_menu_press(press)) if (press.has_action && press.action==MenuAction::Settings) { settings=true; } else if (press.has_action && press.action==MenuAction::Confirm) {
                confirm=true; state.menu_open=false; host.set_session_state(state);
            }
            if (host.streams_gamepad_menu()) {
                if (host.gamepad_pressing()) {
                    raw_menu_button=true;
                    if (host.companion_input().buttons) return 2;
                }
                host.publish_gamepad_menu(pixels.data(),256,192);
            }
            host.publish_screens(image,image,++serial);
            if (now-last_audio>=5) {
                int16_t pcm[480];
                for(int i=0;i<240;++i) { const auto v=static_cast<int16_t>(std::sin(phase)*5000); pcm[i*2]=pcm[i*2+1]=v; phase+=2*3.141592653589793*440/48000; }
                host.publish_audio(AudioStreamId::Shared,pcm,240,48000); last_audio=now;
            }
        } else if (joined) { left=true; break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    host.stop(); SDL_Quit();
    std::cout<<"joined="<<joined<<" game-button="<<button<<" host-menu="<<opened<<" confirm="<<confirm<<" brightness="<<brightness<<" settings="<<settings<<" microphone="<<microphone<<" camera-key="<<camera_key<<" camera-delta="<<camera_delta<<" camera-recovered="<<camera_recovered<<" nfc-tags="<<nfc_tags<<" nfc-kernel-notice="<<nfc_kernel_notice<<" nfc-write="<<nfc_write_done<<" disconnected="<<left<<'\n';
    const bool camera_ok=legacy_camera?!camera_key&&!camera_delta:camera_key&&camera_delta&&camera_recovered;
    const bool nfc_ok=legacy_camera||legacy_nfc ? nfc_tags==0 : kernel5 ? nfc_tags==0&&nfc_kernel_notice : nfc_tags==1;
    const bool write_ok=legacy_camera||legacy_nfc||kernel5||read_only_nfc?!nfc_write_done:nfc_write_done;
    return write_ok&&nfc_ok&&camera_ok&&raw_menu_button&&joined&&button&&opened&&confirm&&settings&&brightness&&microphone&&left?0:1;
}
