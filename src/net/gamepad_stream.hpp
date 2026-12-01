#pragma once
#include <SDL.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "../../wup/host/module_api.h"
#include "audio/ui_sounds.hpp"
#include "core/external_frame_link.hpp"

namespace ds::net {
// Owns the private encoder module and the paced stream. Publishing copies into
// bounded storage; a stalled GamePad never blocks the emulation thread.
class GamePadStream {
public:
    ~GamePadStream();
    bool start(const std::string& address, std::string* error);
    void stop();
    bool failed() const { return failed_; }
    bool ready() const { return ready_; }
    bool input(wupstream_input_t& out);
    // The same, for the one reader that acts on presses: a button pressed and
    // let go again since the last time this was asked is held in it, once.
    // The GamePad reports every few milliseconds and a host's frame can take
    // far longer -- pausing a game, blurring it behind a menu -- so a quick
    // tap of + in a menu would otherwise come and go unseen.
    bool take_input(wupstream_input_t& out);
    static std::vector<uint8_t> scale(const void* pixels, int width, int height, int stride,
                                      bool bgra, bool flip, int out_width, int out_height);
    void picture(const void* rgba, int width, int height, int stride, bool bgra, bool flip = false);
    void audio(const int16_t* samples, std::size_t frames, uint32_t rate);
    int microphone(int16_t* samples, std::size_t frames, uint32_t rate);
    void set_camera(bool wanted,uint32_t restart) { camera_wanted_=wanted; camera_restart_=restart; }
    void recover_camera() { camera_recover_=true; }
    void take_camera(std::vector<ExternalCameraFrame>& frames);
    void set_nfc(bool wanted) { nfc_wanted_=wanted; }
    bool take_nfc(std::vector<uint8_t>& tag);
    int nfc_status() const { return nfc_status_.load(); }
    void set_nfc_write(uint32_t id,const std::vector<uint8_t>& before={},const std::vector<uint8_t>& after={});
    int nfc_write_status() const { return nfc_write_status_.load(); }
    void sound(UiSound sound);
    void overlay(const void* rgba,int width,int height);
    static void blend_overlay(uint8_t* rgba,const uint8_t* overlay,std::size_t pixels);
    int brightness();
    void set_brightness(int percent);
    void rumble(bool on) { rumble_ = on; }
    // Maps a touch through the letterbox used by picture().
    static bool touch(int x, int y, int width, int height, int& out_x, int& out_y);
private:
    void run(std::string address);
    void play_audio(wupstream* pad);
    void* module_ = nullptr;
    const dswp_api* api_ = nullptr;
    std::thread worker_;
    std::atomic<bool> quit_{false}, failed_{false}, ready_{false}, rumble_{false};
    std::mutex mutex_;
    wupstream_input_t input_{};
    bool have_input_ = false, fresh_ = false;
    uint32_t buttons_seen_ = 0;
    std::vector<uint8_t> picture_,overlay_;
    bool overlay_fresh_=false;
    std::deque<int16_t> audio_;
    uint32_t audio_rate_ = 0;
    double audio_phase_ = 0;
    std::deque<int16_t> microphone_;
    double microphone_phase_ = 0;
    std::atomic<uint64_t> microphone_until_{0};
    std::atomic<bool> camera_wanted_{false},camera_recover_{false};
    std::atomic<uint32_t> camera_restart_{0};
    std::vector<ExternalCameraFrame> camera_;
    std::atomic<bool> nfc_wanted_{false};
    std::atomic<int> nfc_status_{0};
    std::vector<uint8_t> nfc_tag_,nfc_write_before_,nfc_write_after_;
    uint32_t nfc_write_id_=0;
    std::atomic<int> nfc_write_status_{DSWN_WRITE_IDLE};
    std::atomic<int> brightness_{-1};
    UiSoundPack sound_pack_;
    UiSoundMixer sounds_;
};
}
