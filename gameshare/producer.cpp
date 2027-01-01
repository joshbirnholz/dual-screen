#include "core/external_frame_link.hpp"
#include <atomic>
#include <mutex>
#include <thread>
#include <cstring>

#ifdef _WIN32
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

namespace {
using namespace ds;
constexpr int pixels = 1280 * 720;
std::mutex guard;
std::atomic<bool> running{false};
std::thread worker;
ExternalInput pad;
bool active;
std::vector<uint32_t> video;
std::vector<int16_t> audio;

void reset() {
    std::lock_guard lock(guard);
    active = false;
    pad = {};
    video.clear();
    audio.clear();
}

void pump() {
    ExternalStreamInfo info{};
    info.top_width = info.bottom_width = 1280;
    info.top_height = info.bottom_height = 720;
    info.frames_per_second = 60;
    info.audio_sample_rate = 48000;
    std::vector<uint32_t> image;
    std::vector<int16_t> samples;
    uint64_t serial = 0;
    std::string error;
    while (running) {
        ExternalFrameProducer link;
        if (link.connect(ExternalFrameLink::default_socket_path()+".gameshare", info, &error)) {
            bool ignored = false;
            while (running && link.poll(ignored, &error)) {
                image.clear();
                samples.clear();
                if (link.requested_screen() == ScreenId::Bottom) {
                    std::lock_guard lock(guard);
                    active = true;
                    pad = link.input();
                    image.swap(video);
                    samples.swap(audio);
                } else reset();
                if (!samples.empty() && !link.send_audio(ScreenId::Bottom, samples.data(),
                                                          samples.size()/2, &error)) break;
                if (!image.empty() && !link.publish(ScreenId::Bottom, ++serial, image.data(),
                                                     1280, 720, 1280, &error)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        reset();
        for (int i=0; running && i<25; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
}

API int ds_start_v1() {
    if (running.exchange(true)) return 1;
    try { worker = std::thread(pump); }
    catch (...) { running = false; return 0; }
    return 1;
}
API void ds_stop_v1() {
    running = false;
    if (worker.joinable()) worker.join();
    reset();
}
API int ds_pad_v1(uint64_t* buttons, int32_t* axes) {
    std::lock_guard lock(guard);
    if (!active) return 0;
    if (buttons) {
        constexpr int map[] = {0,1,2,3,6,7,8,9,10,11,13,15,12,14,4,5};
        *buttons = 0;
        for (int i=0; i<16; ++i)
            if (pad.buttons & (1u<<i)) *buttons |= uint64_t(1)<<map[i];
        axes[0] = pad.left_x;
        axes[1] = -pad.left_y;
        axes[2] = pad.right_x;
        axes[3] = -pad.right_y;
    }
    return 1;
}
API void ds_video_v1(const void* rgba) {
    std::unique_lock lock(guard, std::try_to_lock);
    if (lock && active) {
        video.resize(pixels);
        std::memcpy(video.data(), rgba, pixels*4);
    }
}
API void ds_audio_v1(const int16_t* pcm, int frames) {
    std::unique_lock lock(guard, std::try_to_lock);
    if (lock && active && frames>0 && frames<=480 && audio.size()<4800)
        audio.insert(audio.end(), pcm, pcm+frames*2);
}
