// Launched by wup/tests/session_smoke.py with a fake GamePad on loopback.
#include "net/host_session.hpp"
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
    bool joined=false, button=false, opened=false, confirm=false, left=false, microphone=false,settings=false,brightness=false;
    uint64_t serial=0; double phase=0;
    const uint64_t begin=monotonic_millis(); uint64_t last_audio=begin;
    while (monotonic_millis()-begin<6500) {
        const uint64_t now=monotonic_millis(); host.poll(now);
        if (host.has_companion()) {
            joined=true;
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
    std::cout<<"joined="<<joined<<" game-button="<<button<<" host-menu="<<opened<<" confirm="<<confirm<<" brightness="<<brightness<<" settings="<<settings<<" microphone="<<microphone<<" disconnected="<<left<<'\n';
    return raw_menu_button&&joined&&button&&opened&&confirm&&settings&&brightness&&microphone&&left?0:1;
}
