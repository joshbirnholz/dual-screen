#include "peripheral/client_peripherals.hpp"
#include <algorithm>
namespace ds::peripheral {
ClientPeripherals& client() { static auto* owner=new ClientPeripherals; return *owner; }
uint32_t ClientPeripherals::capabilities() const { return platform::capabilities(); }
bool ClientPeripherals::nfc_scan_available() const {
    if(!platform::nfc_requires_tap()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    return nfc_available_;
}
void ClientPeripherals::start_nfc_scan() {
    if(!nfc_scan_available()) return;
    uint8_t flags; uint32_t backend,nfc;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!nfc_available_) return;
        nfc_intent_=true;
        request_.wanted|=net::PeripheralNfc;
        if(!++nfc_backend_generation_) ++nfc_backend_generation_;
        flags=request_.wanted; backend=backend_generation_; nfc=nfc_backend_generation_;
        control_.erase(std::remove_if(control_.begin(),control_.end(),[](const auto& p){
            return p.kind==net::PeripheralKind::NfcTag || p.kind==net::PeripheralKind::NfcWriteResult ||
                   (p.kind==net::PeripheralKind::State && p.flags==net::PeripheralNfc);
        }),control_.end());
    }
    platform::request(flags,backend,nfc);
}
uint32_t ClientPeripherals::generation() const { std::lock_guard<std::mutex> lock(mutex_); return backend_generation_; }
bool ClientPeripherals::wanted(uint32_t flag,uint32_t generation) const {
    std::lock_guard<std::mutex> lock(mutex_); return generation==((flag&net::PeripheralNfc)?nfc_backend_generation_:backend_generation_) && (request_.wanted&flag);
}
void ClientPeripherals::request(const net::PeripheralRequestMessage& value,bool again) {
    uint8_t flags=value.wanted?value.wanted&static_cast<uint8_t>(capabilities()):0;
    const bool camera_off=(flags&net::PeripheralCamera) && camera_choice()==kCameraOff;
    const bool rear_missing=(value.wanted&net::PeripheralRearCamera) && !(flags&net::PeripheralRearCamera);
    if(camera_off || rear_missing) flags&=static_cast<uint8_t>(~(net::PeripheralCamera|net::PeripheralRearCamera));
    uint32_t backend=0,nfc=0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!(value.wanted&net::PeripheralNfc) || asked_.nfc_generation!=value.nfc_generation) nfc_intent_=false;
        asked_=value;
        nfc_available_=(flags&net::PeripheralNfc)!=0;
        if(platform::nfc_requires_tap() && !nfc_intent_) flags&=static_cast<uint8_t>(~net::PeripheralNfc);
        if(!again && request_.generation==value.generation && request_.wanted==flags && request_.nfc_generation==value.nfc_generation) return;
        const bool sameNfc=(request_.wanted&net::PeripheralNfc) && (flags&net::PeripheralNfc) && request_.nfc_generation==value.nfc_generation;
        if(!++backend_generation_) ++backend_generation_;
        if(!sameNfc && !++nfc_backend_generation_) ++nfc_backend_generation_;
        backend=backend_generation_; nfc=nfc_backend_generation_;
        request_={value.generation,flags,value.nfc_generation};
        control_.erase(std::remove_if(control_.begin(),control_.end(),[sameNfc](const auto& packet){
            return !sameNfc || (packet.kind!=net::PeripheralKind::NfcTag && packet.kind!=net::PeripheralKind::NfcWriteResult && !(packet.kind==net::PeripheralKind::State && packet.flags==net::PeripheralNfc));
        }),control_.end()); camera_.clear(); microphone_.clear();
        camera_sequence_=microphone_phase_=0; waiting_key_=true;
        camera_suspended_=microphone_suspended_=false;
        if(!sameNfc) write_={};
    }
    platform::request(flags,backend,nfc);
    // Turned off here: the host is told there is none, as for a camera
    // missing, rather than left waiting for pictures.
    if(camera_off || rear_missing) {
        std::lock_guard<std::mutex> lock(mutex_);
        control_.push_back({request_.generation,0,net::PeripheralKind::State,net::PeripheralCamera,{static_cast<uint8_t>(net::PeripheralState::Unavailable)}});
    }
}
void ClientPeripherals::set_camera_choice(const std::string& choice) {
    net::PeripheralRequestMessage again;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if(camera_choice_==choice) return;
        camera_choice_=choice;
        if(!(asked_.wanted&net::PeripheralCamera)) return;
        again=asked_;
    }
    request(again,true);
}
std::string ClientPeripherals::camera_choice() const { std::lock_guard<std::mutex> lock(mutex_); return camera_choice_; }
void ClientPeripherals::stop() {
    uint32_t next=0;
    { std::lock_guard<std::mutex> lock(mutex_); if(!asked_.wanted && !request_.wanted && !write_.id) { control_.clear(); camera_.clear(); microphone_.clear(); return; } next=request_.generation+1; }
    if(!next) next=1;
    request({next,0});
}
void ClientPeripherals::recover_camera() {
    { std::lock_guard<std::mutex> lock(mutex_); camera_.clear(); waiting_key_=true; }
    platform::keyframe();
}
void ClientPeripherals::write(const net::PeripheralWriteMessage& value) {
    net::PeripheralWriteMessage job;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if(value.id && (!(request_.wanted&net::PeripheralNfc) || value.before.size()!=DSWN_BYTES || value.after.size()!=DSWN_BYTES || !dswn_write_allowed(value.before.data(),value.after.data()))) return;
        write_=value; write_.local_epoch=++write_epoch_; job=write_;
    }
    platform::write(job);
}
bool ClientPeripherals::write_cancelled(uint32_t id,uint64_t epoch) const {
    std::lock_guard<std::mutex> lock(mutex_); return !id || write_.id!=id || write_.local_epoch!=epoch || !(request_.wanted&net::PeripheralNfc);
}
net::PeripheralWriteMessage ClientPeripherals::pending_write() const { std::lock_guard<std::mutex> lock(mutex_); return write_; }
void ClientPeripherals::camera(uint32_t generation,const uint8_t* bytes,std::size_t size,bool keyframe) {
    if(!bytes || size<5 || size>net::kCameraFrameBytes) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if(generation!=backend_generation_ || !(request_.wanted&net::PeripheralCamera) || camera_suspended_) return;
    const uint32_t serial=camera_sequence_++;
    if(camera_.size()>=2) { camera_.clear(); waiting_key_=true; }
    if(waiting_key_ && !keyframe) return;
    waiting_key_=false;
    net::PeripheralDataMessage frame{request_.generation,serial,net::PeripheralKind::Camera,static_cast<uint8_t>(keyframe),{}};
    frame.bytes.assign(bytes,bytes+size); camera_.push_back(std::move(frame));
}
void ClientPeripherals::microphone(uint32_t generation,const int16_t* samples,std::size_t count,uint32_t rate) {
    if(!samples || rate<8000 || rate>192000 || count>rate) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if(generation!=backend_generation_ || !(request_.wanted&net::PeripheralMicrophone) || microphone_suspended_) return;
    for(std::size_t i=0;i<count;++i) {
        microphone_phase_+=net::kPeripheralMicrophoneRate;
        while(microphone_phase_>=rate) { microphone_.push_back(samples[i]); microphone_phase_-=rate; }
    }
    while(microphone_.size()>6400) microphone_.pop_front();
}
void ClientPeripherals::state(uint32_t generation,uint8_t capability,net::PeripheralState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(generation!=(capability==net::PeripheralNfc?nfc_backend_generation_:backend_generation_)) return;
    if(capability==net::PeripheralCamera) {
        camera_suspended_=state!=net::PeripheralState::Active;
        if(camera_suspended_) { camera_.clear(); waiting_key_=true; }
    }
    if(capability==net::PeripheralMicrophone) {
        microphone_suspended_=state!=net::PeripheralState::Active;
        if(microphone_suspended_) { microphone_.clear(); microphone_phase_=0; }
    }
    control_.erase(std::remove_if(control_.begin(),control_.end(),[&](const auto& p){return p.kind==net::PeripheralKind::State && p.flags==capability;}),control_.end());
    control_.push_back({capability==net::PeripheralNfc?request_.nfc_generation:request_.generation,0,net::PeripheralKind::State,capability,{static_cast<uint8_t>(state)}});
}
void ClientPeripherals::tag(uint32_t generation,const std::vector<uint8_t>& bytes) {
    if(bytes.size()!=DSWN_BYTES || !dswn_standard(bytes.data())) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if(generation!=nfc_backend_generation_ || !(request_.wanted&net::PeripheralNfc)) return;
    control_.erase(std::remove_if(control_.begin(),control_.end(),[](const auto& p){return p.kind==net::PeripheralKind::NfcTag;}),control_.end());
    control_.push_back({request_.nfc_generation,++tag_sequence_,net::PeripheralKind::NfcTag,0,bytes});
}
void ClientPeripherals::write_result(uint32_t id,int state,uint64_t epoch) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(write_.id!=id || !id || (epoch && epoch!=write_.local_epoch)) return;
    control_.erase(std::remove_if(control_.begin(),control_.end(),[](const auto& p){return p.kind==net::PeripheralKind::NfcWriteResult;}),control_.end());
    control_.push_back({request_.nfc_generation,id,net::PeripheralKind::NfcWriteResult,static_cast<uint8_t>(state),{}});
}
bool ClientPeripherals::take(net::PeripheralDataMessage& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!control_.empty()) { out=std::move(control_.front()); control_.pop_front(); return true; }
    if(!microphone_.empty()) {
        out={request_.generation,0,net::PeripheralKind::Microphone,0,{}};
        const auto count=std::min<std::size_t>(640,microphone_.size()); out.bytes.reserve(count*2);
        for(std::size_t i=0;i<count;++i) { const auto v=static_cast<uint16_t>(microphone_.front()); microphone_.pop_front(); out.bytes.push_back(v&255); out.bytes.push_back(v>>8); }
        return true;
    }
    if(camera_.empty()) return false;
    out=std::move(camera_.front()); camera_.pop_front(); return true;
}
}
