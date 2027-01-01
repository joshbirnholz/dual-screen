#include "core/external_frame_link.hpp"
#include <thread>
#include <iostream>
extern "C" int ds_start_v1();
extern "C" void ds_stop_v1();
extern "C" int ds_pad_v1(uint64_t*, int32_t*);
extern "C" void ds_video_v1(const void*);
extern "C" void ds_audio_v1(const int16_t*, int);

int main() {
    using namespace ds;
    ExternalFrameLink link;
    std::string error;
    if (!link.listen(ExternalFrameLink::default_socket_path()+".gameshare", &error)
        || !ds_start_v1()) return 1;
    ExternalInput input;
    input.set(ExternalButton::LeftStick, true);
    input.left_y = 12000;
    std::vector<uint32_t> image(1280*720, 0xff123456);
    int16_t pcm[960] = {132,-81};
    bool video=false, audio=false, released=false;
    for (int i=0; i<1500; ++i) {
        if (!link.poll(&error)) break;
        if (link.connected()) {
            if (video && audio) link.request_screen(std::nullopt);
            else link.request_screen(ScreenId::Bottom, 1280,720, ScreenId::Top);
            link.send_input(input);
            uint64_t buttons=0;
            int32_t axes[4]{};
            if (ds_pad_v1(&buttons,axes)) {
                if (buttons==16 && axes[1]==-12000) {
                    ds_video_v1(image.data());
                    ds_audio_v1(pcm,480);
                }
            } else if (video && audio) { released=true; break; }
            ExternalFrame frame;
            if (link.take_frame(ScreenId::Bottom,frame)) video=frame.pixels==image;
            std::vector<int16_t> samples;
            link.take_audio(ScreenId::Bottom,samples);
            if (samples.size()>=960) audio=samples[0]==132 && samples[1]==-81;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ds_stop_v1();
    std::cerr << error << " video=" << video << " audio=" << audio << " released=" << released << '\n';
    return !released;
}
