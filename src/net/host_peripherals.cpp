#include "net/host_session.hpp"
#include "util/log.hpp"
namespace ds::net {
void HostSession::publish_peripheral_request() {
    if(!has_companion() || gamepad_ || !companion_peripheral_capabilities_) return;
    if(!++peripheral_request_.generation) ++peripheral_request_.generation;
    peripheral_request_.wanted&=static_cast<uint8_t>(companion_peripheral_capabilities_);
    remote_camera_.clear(); remote_waiting_key_=true;
    { std::lock_guard<std::mutex> lock(remote_microphone_mutex_); remote_microphone_.clear(); remote_microphone_phase_=0; }
    std::vector<uint8_t> bytes; encode_peripheral_request(peripheral_request_,bytes); companion_.send(bytes);
}
void HostSession::set_gamepad_camera(bool wanted,uint32_t restart,bool rear) {
    if(gamepad_) { gamepad_->set_camera(wanted && !rear,restart); return; }
    wanted=wanted && gamepad_camera_supported(rear);
    const auto flags=static_cast<uint8_t>((peripheral_request_.wanted&~(PeripheralCamera|PeripheralRearCamera))|
                                         (wanted?PeripheralCamera:0)|(wanted && rear?PeripheralRearCamera:0));
    if(flags!=peripheral_request_.wanted || (wanted && restart!=remote_camera_restart_)) {
        peripheral_request_.wanted=flags; remote_camera_restart_=restart; publish_peripheral_request();
    }
}
void HostSession::recover_gamepad_camera() {
    if(gamepad_) gamepad_->recover_camera();
    else if(peripheral_request_.wanted&PeripheralCamera) publish_peripheral_request();
}
void HostSession::take_gamepad_camera(std::vector<ExternalCameraFrame>& frames) {
    if(gamepad_) gamepad_->take_camera(frames);
    else { frames.swap(remote_camera_); remote_camera_.clear(); }
}
void HostSession::set_gamepad_nfc(bool wanted) {
    if(gamepad_) { gamepad_->set_nfc(wanted); return; }
    wanted=wanted && (companion_peripheral_capabilities_&PeripheralNfc);
    const auto flags=static_cast<uint8_t>((peripheral_request_.wanted&~PeripheralNfc)|(wanted?PeripheralNfc:0));
    if(flags!=peripheral_request_.wanted) {
        peripheral_request_.wanted=flags; remote_tag_.clear(); remote_nfc_state_=0;
        if(!++peripheral_request_.nfc_generation) ++peripheral_request_.nfc_generation;
        publish_peripheral_request();
    }
}
bool HostSession::take_gamepad_nfc(std::vector<uint8_t>& tag) {
    if(gamepad_) return gamepad_->take_nfc(tag);
    if(remote_tag_.empty()) return false;
    tag.swap(remote_tag_); remote_tag_.clear(); return true;
}
void HostSession::set_gamepad_nfc_write(uint32_t id,const std::vector<uint8_t>& before,const std::vector<uint8_t>& after) {
    if(gamepad_) { gamepad_->set_nfc_write(id,before,after); return; }
    if(!has_companion() || !(companion_peripheral_capabilities_&PeripheralNfcWrite) || id==remote_write_id_) return;
    if(id && (before.size()!=DSWN_BYTES || after.size()!=DSWN_BYTES || !dswn_write_allowed(before.data(),after.data()))) return;
    if(id && !(peripheral_request_.wanted&PeripheralNfc)) set_gamepad_nfc(true);
    remote_tag_.clear();
    remote_write_id_=id; remote_write_state_=id?DSWN_WRITE_WAIT_TAG:DSWN_WRITE_IDLE;
    std::vector<uint8_t> bytes; encode_peripheral_write({id,before,after},bytes); companion_.send(bytes);
}
void HostSession::handle_peripheral_data(const std::vector<uint8_t>& payload) {
    PeripheralDataMessage data;
    if(!decode_peripheral_data(payload.data(),payload.size(),data)) return;
    const bool nfc=data.kind==PeripheralKind::NfcTag || data.kind==PeripheralKind::NfcWriteResult || (data.kind==PeripheralKind::State && data.flags==PeripheralNfc);
    if(data.generation!=(nfc?peripheral_request_.nfc_generation:peripheral_request_.generation)) return;
    switch(data.kind) {
        case PeripheralKind::Camera:
            if(!(peripheral_request_.wanted&PeripheralCamera)) return;
            if(remote_waiting_key_ && !data.flags) return;
            if(remote_camera_.size()>=4) { recover_gamepad_camera(); return; }
            remote_waiting_key_=false;
            remote_camera_.push_back({data.sequence,data.flags!=0,std::move(data.bytes)}); break;
        case PeripheralKind::Microphone: {
            if(!(peripheral_request_.wanted&PeripheralMicrophone)) return;
            std::lock_guard<std::mutex> lock(remote_microphone_mutex_);
            for(std::size_t i=0;i<data.bytes.size();i+=2) remote_microphone_.push_back(static_cast<int16_t>(uint16_t(data.bytes[i])|uint16_t(data.bytes[i+1])<<8));
            while(remote_microphone_.size()>6400) { remote_microphone_.pop_front(); remote_microphone_phase_=0; }
            break;
        }
        case PeripheralKind::NfcTag:
            if((peripheral_request_.wanted&PeripheralNfc) && dswn_standard(data.bytes.data())) { remote_tag_=std::move(data.bytes); remote_nfc_state_=DSWN_TAG; }
            break;
        case PeripheralKind::NfcWriteResult:
            if(remote_write_id_ && data.sequence==remote_write_id_) { remote_write_state_=data.flags; if(data.flags==DSWN_WRITE_VERIFIED) remote_tag_.clear(); }
            break;
        case PeripheralKind::State:
            if(data.flags==PeripheralNfc) {
                // A read that failed is a read error, not a reader that won't
                // open; the reader's sheet closing (Interrupted) is neither.
                const auto state=static_cast<PeripheralState>(data.bytes[0]);
                remote_nfc_state_=state==PeripheralState::Failed?DSWN_READ_ERROR:
                    state==PeripheralState::Unavailable || state==PeripheralState::Denied?DSWN_OPEN_ERROR:0;
            }
            if(data.bytes[0]>=2) log_warn(companion_name_+": "+(data.flags==PeripheralCamera?"camera":data.flags==PeripheralMicrophone?"microphone":"NFC")+" is unavailable or its access was interrupted");
            break;
    }
}
}
