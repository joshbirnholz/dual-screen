#include "net/web_play_host.hpp"
#include "util/log.hpp"
#include <algorithm>
#include <chrono>
namespace ds::net {
namespace { uint64_t peripheral_now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); } }
bool WebPlayHost::camera_supported(bool rear) const { std::lock_guard<std::mutex> lock(mutex_); return (peripheral_capabilities_&PeripheralCamera) && (!rear || (peripheral_capabilities_&PeripheralRearCamera)); }
bool WebPlayHost::microphone_supported() const { std::lock_guard<std::mutex> lock(mutex_); return peripheral_capabilities_&PeripheralMicrophone; }
void WebPlayHost::set_camera_request(bool wanted,uint32_t restart,bool rear) {
    std::lock_guard<std::mutex> lock(mutex_); if(camera_rear_!=rear || camera_wanted_!=wanted) {
        camera_frames_.clear(); camera_waiting_key_=true;
    }
    camera_wanted_=wanted; camera_rear_=rear; peripheral_restart_=restart; wake_.notify_one();
}
void WebPlayHost::recover_camera() {
    std::lock_guard<std::mutex> lock(mutex_); ++peripheral_recovery_; camera_frames_.clear(); camera_waiting_key_=true; wake_.notify_one();
}
void WebPlayHost::take_camera(std::vector<ExternalCameraFrame>& out) {
    std::lock_guard<std::mutex> lock(mutex_); out.swap(camera_frames_); camera_frames_.clear();
}
int WebPlayHost::read_microphone(int16_t* samples,std::size_t frames,uint32_t rate) {
    if(!samples || !frames || frames>192000 || rate<8000 || rate>192000) return 0;
    std::lock_guard<std::mutex> lock(mutex_); if(!(peripheral_capabilities_&PeripheralMicrophone)) return 0;
    microphone_until_=peripheral_now()+150; wake_.notify_one();
    std::size_t count=0; const double step=32000.0/rate;
    while(count<frames) {
        const auto at=static_cast<std::size_t>(microphone_phase_); if(at+1>=microphone_samples_.size()) break;
        const double fraction=microphone_phase_-at;
        samples[count++]=static_cast<int16_t>(microphone_samples_[at]*(1-fraction)+microphone_samples_[at+1]*fraction); microphone_phase_+=step;
    }
    const auto used=std::min(static_cast<std::size_t>(microphone_phase_),microphone_samples_.size());
    for(std::size_t i=0;i<used;++i) microphone_samples_.pop_front(); microphone_phase_-=used;
    return static_cast<int>(count);
}
void WebPlayHost::service_peripherals() {
    uint32_t selected=0,capabilities=0;
    for(const auto& viewer:server_.viewers()) if(viewer.screen==ScreenId::Bottom) { selected=viewer.id; capabilities=viewer.peripheral_capabilities&(PeripheralCamera|PeripheralMicrophone|PeripheralRearCamera); break; }
    bool camera=false,rear=false; uint32_t restart=0,recovery=0;
    { std::lock_guard<std::mutex> lock(mutex_); camera=camera_wanted_; rear=camera_rear_; restart=peripheral_restart_; recovery=peripheral_recovery_; peripheral_capabilities_=capabilities; }
    const uint8_t flags=static_cast<uint8_t>((camera?1u:0u)|(camera && rear?16u:0u)|(microphone_until_>peripheral_now()?2u:0u))&capabilities;
    if(selected!=peripheral_viewer_ || flags!=peripheral_flags_sent_ || restart!=peripheral_restart_sent_ || recovery!=peripheral_recovery_sent_) {
        if(!++peripheral_generation_) ++peripheral_generation_;
        if(peripheral_viewer_ && selected!=peripheral_viewer_) server_.set_peripheral_request(peripheral_viewer_,{peripheral_generation_,0});
        peripheral_viewer_=selected; peripheral_flags_sent_=flags; peripheral_restart_sent_=restart; peripheral_recovery_sent_=recovery;
        if(selected) server_.set_peripheral_request(selected,{peripheral_generation_,flags});
        std::lock_guard<std::mutex> lock(mutex_); camera_frames_.clear(); camera_waiting_key_=true; microphone_samples_.clear(); microphone_phase_=0;
    }
    PeripheralDataMessage packet;
    while(selected && server_.take_peripheral_data(selected,packet)) {
        if(packet.generation!=peripheral_generation_) continue;
        std::lock_guard<std::mutex> lock(mutex_);
        if(packet.kind==PeripheralKind::Camera) {
            if(camera_frames_.size()>=4) { camera_frames_.clear(); camera_waiting_key_=true; }
            if(camera_waiting_key_ && !packet.flags) continue;
            camera_waiting_key_=false; camera_frames_.push_back({packet.sequence,packet.flags!=0,std::move(packet.bytes)});
        } else if(packet.kind==PeripheralKind::Microphone) {
            for(std::size_t i=0;i<packet.bytes.size();i+=2) microphone_samples_.push_back(static_cast<int16_t>(uint16_t(packet.bytes[i])|uint16_t(packet.bytes[i+1])<<8));
            while(microphone_samples_.size()>6400) { microphone_samples_.pop_front(); microphone_phase_=0; }
        } else if(packet.kind==PeripheralKind::State && packet.bytes[0]>=2) log_warn("Web Play: camera, microphone or permission unavailable");
    }
}
}
