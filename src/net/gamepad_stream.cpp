#include "net/gamepad_stream.hpp"
#include "net/gamepad_mic_pipe.hpp"
#include "../../wup/camera_wire.h"
#include "../../wup/host/stream_telemetry.h"
#include "util/log.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include "render/embedded_assets.hpp"
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "stb/stb_image_resize2.h"

namespace ds::net {
namespace {
void log_gamepad_stream_status(const dswp_api* api,wupstream* pad,bool final) {
    dswp_stream_status status{};
    if(api->camera(pad,reinterpret_cast<uint8_t*>(&status),-4)!=static_cast<int>(sizeof status) || !status.sequence) return;
    const auto* v=status.values;
    char message[512];
    std::snprintf(message,sizeof message,"GamePad delivery%s: protocol=%u kernel=%u frames=%u recovery=%u repair=%u decode-reject=%u decoder-stop=%u video-queue=%u loop-gap=%ums video-gap=%ums audio-missing=%u audio-overrun=%u audio-empty=%u audio-queue=%ums menu=%u host-video-gap=%uus host-audio-gap=%uus decoder-aborted=%u",
        final?" at disconnect":"",status.receiver,v[13],v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[11],v[7],v[8],v[9],v[10]/48,v[12],
        status.video_send_gap_us,status.audio_send_gap_us,status.decoder_aborting);
    log_info(message);
}
struct Fit { int x, y, w, h; };
Fit fit(int w, int h) {
    const double scale = std::min(854.0 / w, 480.0 / h);
    const int fw = std::max(1, static_cast<int>(w * scale));
    const int fh = std::max(1, static_cast<int>(h * scale));
    return {(854 - fw) / 2, (480 - fh) / 2, fw, fh};
}
}
GamePadStream::~GamePadStream() { stop(); }
bool GamePadStream::start(const std::string& address, std::string* error) {
    stop();
    const char* requested = SDL_getenv("DUALSCREEN_GAMEPAD_MODULE");
    std::string path;
    if (requested && *requested) path = requested;
    else {
        char* base = SDL_GetBasePath();
        if (base) { path = base; SDL_free(base); }
#if defined(__APPLE__)
        path += "libdualscreen_gamepad.dylib";
#elif defined(_WIN32)
        path += "dualscreen_gamepad.dll";
#else
        path += "libdualscreen_gamepad.so";
#endif
    }
    module_ = SDL_LoadObject(path.c_str());
    if (!module_) { if (error) *error = "This host needs the GamePad encoder module: " + std::string(SDL_GetError()); return false; }
    auto get = reinterpret_cast<const dswp_api* (*)(uint32_t)>(SDL_LoadFunction(module_, "dswp_get_api"));
    api_ = get ? get(DSWP_MODULE_ABI) : nullptr;
    if (!api_ || api_->abi != DSWP_MODULE_ABI || api_->size != sizeof(dswp_api)) {
        if (error) *error = "The GamePad encoder module needs to be updated.";
        stop(); return false;
    }
    brightness_=-1;
    quit_ = false; failed_ = false; ready_ = false; rumble_ = false;
    decode_ui_sound_pack(assets::kUiSounds, assets::kUiSounds_size, sound_pack_, nullptr);
    sounds_.set_pack(&sound_pack_);
    worker_ = std::thread(&GamePadStream::run, this, address);
    return true;
}
void GamePadStream::stop() {
    quit_ = true;
    if (worker_.joinable()) worker_.join();
    ready_ = false;
    if (module_) SDL_UnloadObject(module_);
    module_ = nullptr; api_ = nullptr;
    std::lock_guard<std::mutex> lock(mutex_);
    microphone_.clear(); microphone_phase_=0; microphone_until_=0;
    nfc_tag_.clear(); nfc_write_before_.clear(); nfc_write_after_.clear(); nfc_write_id_=0; nfc_write_status_=0; nfc_wanted_=false; nfc_status_=0;
    camera_.clear(); camera_wanted_=false; camera_recover_=false; camera_restart_=0;
    audio_.clear(); picture_.clear(); overlay_.clear(); overlay_fresh_=false; have_input_ = fresh_ = false; buttons_seen_ = 0;
    audio_rate_ = 0; audio_phase_ = 0; sounds_.stop_all();
}
bool GamePadStream::input(wupstream_input_t& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!have_input_) return false;
    out = input_; return true;
}
bool GamePadStream::take_input(wupstream_input_t& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!have_input_) return false;
    out = input_; out.buttons |= buttons_seen_;
    buttons_seen_ = input_.buttons;
    return true;
}
bool GamePadStream::touch(int x, int y, int width, int height, int& ox, int& oy) {
    if (width <= 0 || height <= 0) return false;
    const Fit f = fit(width, height);
    if (x < f.x || y < f.y || x >= f.x + f.w || y >= f.y + f.h) return false;
    ox = (x - f.x) * width / f.w; oy = (y - f.y) * height / f.h; return true;
}
std::vector<uint8_t> GamePadStream::scale(const void* pixels, int width, int height, int stride,
                                                bool bgra, bool flip, int out_width, int out_height) {
    if (!pixels || width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        stride < width * 4 || out_width <= 0 || out_height <= 0 || out_width > 854 || out_height > 854) return {};
    std::vector<uint8_t> scaled(static_cast<std::size_t>(out_width) * out_height * 4);
    // Area-aware reconstruction: downscaling integrates source pixels rather
    // than dropping strokes from text. Treat XRGB's unused alpha as data.
    if (!stbir_resize_uint8_linear(static_cast<const uint8_t*>(pixels),width,height,stride,
            scaled.data(),out_width,out_height,out_width*4,STBIR_4CHANNEL)) return {};
    if (bgra) for (std::size_t i=0;i<scaled.size();i+=4) std::swap(scaled[i],scaled[i+2]);
    for (std::size_t i=3;i<scaled.size();i+=4) scaled[i]=255;
    if (flip) for (int y=0;y<out_height/2;++y)
        for (int x=0;x<out_width*4;++x) std::swap(scaled[y*out_width*4+x],scaled[(out_height-1-y)*out_width*4+x]);
    return scaled;
}
void GamePadStream::picture(const void* pixels, int width, int height, int stride, bool bgra, bool flip) {
    if (!pixels || width<=0 || height<=0) return;
    const Fit f = fit(width,height);
    const auto scaled=scale(pixels,width,height,stride,bgra,flip,f.w,f.h);
    if (scaled.empty()) return;
    std::vector<uint8_t> next(854*480*4,0);
    for (int y=0;y<f.h;++y) std::memcpy(next.data()+((y+f.y)*854+f.x)*4,scaled.data()+y*f.w*4,f.w*4);
    std::lock_guard<std::mutex> lock(mutex_);
    picture_.swap(next); fresh_=true;
}
void GamePadStream::audio(const int16_t* samples, std::size_t frames, uint32_t rate) {
    if (!samples || !frames || rate < 8000 || rate > 192000 || frames > rate) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (audio_rate_ != rate) { audio_.clear(); audio_phase_ = 0; audio_rate_ = rate; }
    // At most 100 ms: a delayed producer cannot leave old sound playing.
    const std::size_t limit = rate / 10 * 2;
    if (frames * 2 >= limit) { samples += frames * 2 - limit; frames = limit / 2; audio_.clear(); audio_phase_ = 0; }
    while (audio_.size() + frames * 2 > limit) { audio_.pop_front(); audio_.pop_front(); audio_phase_ = 0; }
    audio_.insert(audio_.end(), samples, samples + frames * 2);
}
int GamePadStream::microphone(int16_t* samples,std::size_t frames,uint32_t rate) {
    if (!samples || !frames || frames>192000 || rate<8000 || rate>192000 || !ready_) return 0;
    const auto now=std::chrono::steady_clock::now().time_since_epoch();
    microphone_until_=std::chrono::duration_cast<std::chrono::milliseconds>(now).count()+150;
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count=0;
    const double step=48000.0/rate;
    while (count<frames) {
        const auto at=static_cast<std::size_t>(microphone_phase_);
        if (at+1>=microphone_.size()) break;
        double t=microphone_phase_-at;
        samples[count++]=static_cast<int16_t>(microphone_[at]*(1-t)+microphone_[at+1]*t);
        microphone_phase_+=step;
    }
    const auto used=std::min(static_cast<std::size_t>(microphone_phase_),microphone_.size());
    for(std::size_t i=0;i<used;++i) microphone_.pop_front();
    microphone_phase_-=used;
    return static_cast<int>(count);
}
void GamePadStream::take_camera(std::vector<ExternalCameraFrame>& frames) {
    std::lock_guard<std::mutex> lock(mutex_); frames.swap(camera_); camera_.clear();
}
bool GamePadStream::take_nfc(std::vector<uint8_t>& tag) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(nfc_tag_.empty()) return false;
    tag.swap(nfc_tag_); nfc_tag_.clear(); return true;
}
void GamePadStream::set_nfc_write(uint32_t id,const std::vector<uint8_t>& before,const std::vector<uint8_t>& after) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(id && (before.size()!=DSWN_BYTES || after.size()!=DSWN_BYTES)) return;
    nfc_write_id_=id; nfc_write_before_=before; nfc_write_after_=after; nfc_tag_.clear(); nfc_write_status_=DSWN_WRITE_IDLE;
}
static bool camera_idr(const uint8_t* data,std::size_t n) {
    for(std::size_t i=0;i+4<n;++i) if(data[i]==0 && data[i+1]==0 && data[i+2]==1 && (data[i+3]&31)==5) return true;
    return false;
}
void GamePadStream::overlay(const void* rgba,int width,int height) {
    if(!rgba || width<=0 || height<=0 || width>854 || height>480) return;
    const auto* source=static_cast<const uint8_t*>(rgba);
    bool any=false; for(int i=0;i<width*height;++i) if(source[i*4+3]) { any=true; break; }
    std::vector<uint8_t> next;
    if(any) {
        next.resize(854*480*4,0); const int x=(854-width)/2,y=(480-height)/2;
        for(int j=0;j<height;++j) std::memcpy(next.data()+((y+j)*854+x)*4,source+j*width*4,width*4);
    }
    std::lock_guard<std::mutex> lock(mutex_); overlay_.swap(next); overlay_fresh_=true;
}
void GamePadStream::blend_overlay(uint8_t* rgba,const uint8_t* overlay,std::size_t pixels) {
    for(std::size_t i=0;i<pixels;++i) {
        const unsigned a=overlay[i*4+3];
        if(!a) continue;
        for(unsigned c=0;c<3;++c) rgba[i*4+c]=(uint8_t)((overlay[i*4+c]*a+rgba[i*4+c]*(255-a)+127)/255);
    }
}
int GamePadStream::brightness() {
    wupstream_input_t in{};
    if(!input(in) || in.backlight<0) return -1;
    const int requested=brightness_.load(); return requested>=5?requested:in.backlight;
}
void GamePadStream::set_brightness(int percent) { brightness_=std::clamp(percent,5,100); }
void GamePadStream::sound(UiSound sound) {
    std::lock_guard<std::mutex> lock(mutex_); sounds_.start(sound);
}
void GamePadStream::play_audio(wupstream* pad) {
    using Clock = std::chrono::steady_clock;
    auto next = Clock::now();
    while (!quit_ && !failed_) {
        int16_t out[480] = {};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const double step = audio_rate_ / 48000.0;
            for (int i = 0; i < 240 && step > 0; ++i) {
                const auto frame = static_cast<std::size_t>(audio_phase_);
                if ((frame + 1) * 2 + 1 >= audio_.size()) break;
                const double t = audio_phase_ - frame;
                for (int c = 0; c < 2; ++c)
                    out[i * 2 + c] = static_cast<int16_t>(audio_[frame * 2 + c] * (1 - t) + audio_[(frame + 1) * 2 + c] * t);
                audio_phase_ += step;
            }
            const std::size_t consumed = std::min(static_cast<std::size_t>(audio_phase_), audio_.size() / 2);
            for (std::size_t i = 0; i < consumed * 2; ++i) audio_.pop_front();
            audio_phase_ -= consumed;
            int16_t effects[480]; sounds_.mix(effects, 240);
            for (int i=0;i<480;++i) out[i] = UiSoundMixer::limit(static_cast<int32_t>(out[i])+effects[i]);
        }
        if (api_->audio(pad, out, 240) < 0) { failed_ = true; break; }
        next += std::chrono::milliseconds(5);
        if (Clock::now() - next > std::chrono::milliseconds(20)) next = Clock::now();
        std::this_thread::sleep_until(next);
    }
}
void GamePadStream::run(std::string address) {
    wupstream* pad = api_->open(address.c_str(), 2000, 1);
    if (!pad) { failed_ = true; return; }
    ready_ = true;
    std::thread sound(&GamePadStream::play_audio, this, pad);
    std::vector<uint8_t> pixels(854 * 480 * 4, 0),overlay,composed;
    bool recording=false, microphone_received=false, microphone_signal=false,nfc_recording=false;
    bool camera_recording=false,camera_pending_recovery=false,camera_received=false,camera_slow=false;
    uint64_t camera_requested_at=0; uint32_t camera_sequence=0,camera_restart=0;
    uint64_t camera_reset_at=0,camera_status_at=0,stream_status_at=0;
    std::vector<uint8_t> camera_buffer(100000);
    uint32_t writing_id=0;
    GamePadMicPipe microphone_pipe;
    const bool pipe_enabled=microphone_pipe.open();
    while (!quit_ && !failed_) {
        wupstream_input_t input{};
        if (api_->input(pad, &input) < 0) { failed_ = true; break; }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            input_ = input; have_input_ = true; buttons_seen_ |= input.buttons;
            if (fresh_) { pixels = picture_; fresh_ = false; }
            if(overlay_fresh_) { overlay=overlay_; overlay_fresh_=false; }
        }
        const auto now=std::chrono::steady_clock::now().time_since_epoch();
        const bool wanted=pipe_enabled || static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count())<microphone_until_;
        if (wanted && !recording) log_info("recording the GamePad microphone");
        if (wanted) {
            int16_t samples[1920]; const int count=api_->mic(pad,samples,1920);
            if (count>0) {
                if(!microphone_received) { log_info("the GamePad microphone is sending audio"); microphone_received=true; }
                if(!microphone_signal && std::any_of(samples,samples+count,[](int16_t v){return std::abs(static_cast<int>(v))>256;})) {
                    log_info("sound is reaching the GamePad microphone"); microphone_signal=true;
                }
                if(pipe_enabled) microphone_pipe.write(samples,count);
                std::lock_guard<std::mutex> lock(mutex_);
                while (microphone_.size()+static_cast<std::size_t>(count)>4800) { microphone_.pop_front(); microphone_phase_=0; }
                microphone_.insert(microphone_.end(),samples,samples+count);
            }
        } else if (recording) {
            api_->mic(pad,nullptr,-1);
            std::lock_guard<std::mutex> lock(mutex_); microphone_.clear(); microphone_phase_=0;
        }
        recording=wanted;
        const bool camera_wanted=camera_wanted_.load();
        const uint32_t restart=camera_restart_.load();
        const bool recover=camera_recover_.exchange(false) || restart!=camera_restart;
        camera_restart=restart;
        camera_pending_recovery|=recover;
        const uint64_t camera_now=static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
        if(camera_now-stream_status_at>=3000) {
            log_gamepad_stream_status(api_,pad,false); stream_status_at=camera_now;
        }
        if(camera_wanted && !camera_recording) {
            log_info("asking the GamePad to send camera pictures"); camera_requested_at=camera_now;
            camera_received=camera_slow=false;
            camera_status_at=camera_now;
        }
        if(camera_wanted) {
            if(camera_now-camera_status_at>=3000) {
                dswp_camera_status status{};
                if(api_->camera(pad,reinterpret_cast<uint8_t*>(&status),-3)==static_cast<int>(sizeof status)) {
                    char message[384];
                    std::snprintf(message,sizeof message,"GamePad camera: receiver=%u kernel=%u status=%u requested=%u open=%u open-result=%d read-result=%d encoder-starts=%u captured=%u fragments-sent=%u fragments-received=%u queued=%u",
                        status.receiver,status.kernel,status.reported,status.requested,status.opened,status.open_result,status.read_result,
                        status.starts,status.captured,status.sent,status.received,status.queued);
                    log_info(message);
                    if(status.receiver<DSWP_CAMERA_RECEIVER && !camera_slow)
                        log_warn("the GamePad app needs an update before it can send camera pictures");
                }
                camera_status_at=camera_now;
            }
            if(camera_pending_recovery && camera_now-camera_reset_at>=300) {
                api_->camera(pad,nullptr,-2); camera_reset_at=camera_now; camera_pending_recovery=false;
                std::lock_guard<std::mutex> lock(mutex_); camera_.clear();
            }
            for(int budget=0;budget<4;++budget) {
                const int count=api_->camera(pad,camera_buffer.data(),static_cast<int>(camera_buffer.size()));
                if(count<=0) break;
                if(!camera_received) { log_info("the GamePad camera is sending pictures"); camera_received=true; }
                ExternalCameraFrame frame{camera_sequence++,camera_idr(camera_buffer.data(),static_cast<std::size_t>(count)),
                    std::vector<uint8_t>(camera_buffer.begin(),camera_buffer.begin()+count)};
                bool overflow;
                {
                    std::lock_guard<std::mutex> lock(mutex_); overflow=camera_.size()>=8;
                    if(overflow) camera_.clear(); else camera_.push_back(std::move(frame));
                }
                if(overflow) { api_->camera(pad,nullptr,-2); camera_reset_at=camera_now; break; }
            }
            if(!camera_received && !camera_slow && camera_now-camera_requested_at>3000) {
                log_warn("the GamePad camera has not sent a complete picture yet"); camera_slow=true;
            }
        } else if(camera_recording) {
            log_info("the GamePad camera stopped recording");
            api_->camera(pad,nullptr,-1);
            std::lock_guard<std::mutex> lock(mutex_); camera_.clear();
        }
        camera_recording=camera_wanted;
        if(!camera_wanted) camera_pending_recovery=false;
        uint32_t write_id; std::vector<uint8_t> write_before,write_after;
        { std::lock_guard<std::mutex> lock(mutex_); write_id=nfc_write_id_;
          if(write_id!=writing_id) { write_before=nfc_write_before_; write_after=nfc_write_after_; } }
        const bool nfc_wanted=nfc_wanted_.load() || write_id!=0;
        if(write_id) {
            api_->nfc(pad,nullptr,0);
            int status=api_->nfc_write(pad,write_id,write_before.empty()?nullptr:write_before.data(),write_after.empty()?nullptr:write_after.data());
            { std::lock_guard<std::mutex> lock(mutex_);
              if(nfc_write_id_==write_id) nfc_write_status_=status<0?DSWN_WRITE_FAILED:status; }
        } else if(writing_id) api_->nfc_write(pad,0,nullptr,nullptr);
        writing_id=write_id;
        if(nfc_wanted) {
            bool pending; { std::lock_guard<std::mutex> lock(mutex_); pending=!nfc_tag_.empty(); }
            if(!pending && !write_id) {
                uint8_t bytes[DSWN_BYTES]; const int count=api_->nfc(pad,bytes,sizeof bytes);
                nfc_status_=count<0?-count:0;
                if(count==(int)DSWN_BYTES) {
                    std::lock_guard<std::mutex> lock(mutex_); nfc_tag_.assign(bytes,bytes+count);
                    log_info("a figure was read by the GamePad NFC reader");
                }
            }
        } else if(nfc_recording) {
            api_->nfc(pad,nullptr,-1); nfc_status_=0;
            std::lock_guard<std::mutex> lock(mutex_); nfc_tag_.clear();
        }
        nfc_recording=nfc_wanted;
        const int level=brightness_.load();
        if(level>=5) api_->brightness(pad,level);
        api_->rumble(pad, rumble_);
        const uint8_t* frame=pixels.data();
        if(!overlay.empty()) { composed=pixels; blend_overlay(composed.data(),overlay.data(),854*480); frame=composed.data(); }
        if (api_->frame(pad, frame, 854 * 4, WUPSTREAM_RGBA) < 0) { failed_ = true; break; }
    }
    quit_ = true;
    sound.join();
    log_gamepad_stream_status(api_,pad,true);
    api_->close(pad); ready_ = false;
}
}
