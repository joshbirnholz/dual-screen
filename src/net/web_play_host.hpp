#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "layout/screen_id.hpp"
#include "net/web_play_server.hpp"
#include "video/video_codec.hpp"
#include "core/external_frame_link.hpp"

namespace ds::net {

// Web Play, running: the server and the encoders, on a thread of their own.
//
// The game's frame loop hands screens and sound in and reads the browsers'
// pads out, and never waits on a browser -- TLS, compression and a slow
// friend's connection all happen over here. See WebPlayServer for what goes
// over the wire.
// A picture of the quick menu as a whole Menu message (see WebMessage): no
// bigger than `max_width` x `max_height`, a JPEG where nothing of it is
// see-through and a PNG where something is. Empty if it could not be made.
std::vector<uint8_t> web_menu_message(const uint8_t* rgba, int width, int height, int max_width, int max_height);

class WebPlayHost {
public:
    struct Config {
        uint16_t port = 0;
        TlsIdentity identity;  // empty: plain HTTP, for tests
        std::string device_name;
        std::string game_title;
        // The page, when not the built-in one (tests).
        std::string page;
        // Per screen. Every browser watching it is sent the same stream, so
        // this computer's upload is this times the number of browsers.
        int bitrate_kbps = 6000;
        // The largest picture sent of each screen; a bigger one is scaled
        // down to fit, keeping its shape.
        int max_tv_width = 1280;
        int max_tv_height = 720;
        int max_gamepad_width = 854;
        int max_gamepad_height = 480;
    };

    WebPlayHost() = default;
    ~WebPlayHost();
    WebPlayHost(const WebPlayHost&) = delete;
    WebPlayHost& operator=(const WebPlayHost&) = delete;

    bool start(const Config& config, std::string* error);
    void stop();
    bool running() const { return running_; }
    uint16_t port() const { return port_; }

    // Whether a browser is watching this screen now, so it is worth reading.
    bool screen_watched(ScreenId screen) const;
    // Or listening to it, which needs it sent just the same.
    bool screen_heard(ScreenId screen) const;
    // A frame of a screen. Copied; the latest one waiting replaces any before
    // it that has not been encoded yet.
    void publish_screen(ScreenId screen, const uint32_t* pixels, int width, int height, int stride_pixels,
                        video::PixelOrder order);
    // The quick menu as this computer shows it -- RGBA, top row first, straight
    // alpha -- for browsers to see but not touch; close_menu() once it is gone.
    // Copied, and the latest waiting replaces any before it.
    void publish_menu(const uint8_t* rgba, int width, int height);
    void close_menu();
    // Some of a screen's sound, s16 stereo.
    void publish_audio(ScreenId screen, const int16_t* samples, std::size_t frames, uint32_t rate);

    std::vector<WebViewer> viewers() const;
    std::vector<WebPad> pads() const;
    uint64_t roster_serial() const;

    void set_viewer_screen(uint32_t viewer, ScreenId screen);
    bool camera_supported(bool rear=false) const;
    bool microphone_supported() const;
    void set_camera_request(bool wanted,uint32_t restart,bool rear=false);
    void recover_camera();
    void take_camera(std::vector<ExternalCameraFrame>& out);
    int read_microphone(int16_t* samples,std::size_t frames,uint32_t rate);
    void send_rumble(uint32_t pad_id, uint16_t low, uint16_t high, uint32_t duration_ms);
    // JSON to one browser, or 0 for all.
    void send_text(uint32_t viewer, const std::string& json);

    // What the encoders actually opened as, for the log: "libx264".
    std::string backend(ScreenId screen) const;

private:
    struct PendingScreen {
        std::vector<uint32_t> pixels;
        int width = 0;
        int height = 0;
        video::PixelOrder order = video::PixelOrder::Bgra;
        bool fresh = false;
    };
    struct PendingMenu {
        std::vector<uint8_t> pixels;
        int width = 0;
        int height = 0;
        bool open = false;
        bool fresh = false;
    };
    struct PendingAudio {
        std::vector<int16_t> samples;
        uint32_t rate = 0;
    };
    struct Command {
        enum class Kind { Screen, Rumble, Text } kind = Kind::Text;
        uint32_t target = 0;
        ScreenId screen = ScreenId::Top;
        uint16_t low = 0, high = 0;
        uint32_t duration_ms = 0;
        std::string text;
    };
    void run();
    void service_peripherals();
    void encode(ScreenId screen, PendingScreen& frame);

    Config config_;
    WebPlayServer server_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> quit_{false};
    uint16_t port_ = 0;

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    PendingScreen pending_[2];
    PendingAudio audio_[2];
    PendingMenu menu_;
    std::vector<Command> commands_;
    // What the thread last saw, for the frame loop to read without waiting.
    std::vector<WebViewer> viewers_;
    std::vector<WebPad> pads_;
    uint64_t roster_serial_ = 0;
    bool watched_[2] = {false, false};
    bool heard_[2] = {false, false};
    std::string backend_[2];
    uint32_t peripheral_viewer_=0,peripheral_generation_=1,peripheral_restart_=0,peripheral_restart_sent_=0,peripheral_recovery_=0,peripheral_recovery_sent_=0;
    uint32_t peripheral_capabilities_=0;
    uint8_t peripheral_flags_sent_=0;
    bool camera_wanted_=false,camera_waiting_key_=true,camera_rear_=false;
    std::atomic<uint64_t> microphone_until_{0};
    std::vector<ExternalCameraFrame> camera_frames_;
    std::deque<int16_t> microphone_samples_;
    double microphone_phase_=0;

    struct Encoder;
    Encoder* encoders_[2] = {nullptr, nullptr};
};

}  // namespace ds::net
