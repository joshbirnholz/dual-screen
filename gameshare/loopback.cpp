// Run alongside the relay in an isolated test environment without a real game.
#include "net/companion_session.hpp"
#include <iostream>
#include <thread>
extern "C" int ds_start_v1();
extern "C" void ds_stop_v1();
extern "C" int ds_pad_v1(uint64_t*, int32_t*);
extern "C" void ds_video_v1(const void*);
extern "C" void ds_audio_v1(const int16_t*, int);

int main() {
    using namespace ds;
    using namespace ds::net;
    bool audio=false, video=false, input=false;
    CompanionSession client;
    client.set_audio_callback([&](const int16_t* p, size_t n, uint32_t rate){
        if (n && rate==48000 && p[0]!=0) audio=true;
    });
    std::string error;
    if (!client.begin_search("Test", ScreenId::Top, &error)) return 1;
    DiscoveredHost host;
    host.address="127.0.0.1";
    client.connect_to(host);
    if (!ds_start_v1()) return 1;
    DsInputState state{};
    state.set(DsButton::A,true);
    std::vector<uint32_t> pixels(1280*720,0xff2288aa);
    int16_t samples[960];
    for (int i=0; i<960; ++i) samples[i]=i%2 ? -2000 : 2000;
    for (int i=0; i<1000; ++i) {
        client.poll(monotonic_millis());
        client.send_input(state);
        uint64_t buttons=0;
        int32_t axes[4]{};
        if (ds_pad_v1(&buttons,axes)) {
            input |= buttons==1;
            if (i%2==0) {
                ds_video_v1(pixels.data());
                ds_audio_v1(samples,480);
            }
        }
        auto frame=client.screen_pixels(ScreenId::Bottom);
        video=frame.valid() && frame.width==1280 && frame.height==720 &&
              client.granted_screen()==ScreenId::Bottom && !client.has_screen(ScreenId::Top);
        if (video && audio && input) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::cerr << client.status_detail() << " video=" << video << " audio=" << audio << " input=" << input << '\n';
    client.disconnect();
    ds_stop_v1();
    return !(video && audio && input);
}
