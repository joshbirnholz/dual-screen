#pragma once
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
#include "net/peripheral_protocol.hpp"
#include "peripheral/amiibo_io.hpp"
namespace ds::peripheral {
// One process-wide capture owner. It outlives asynchronous OS permission
// callbacks; stop() releases devices and queued data when a session ends.
class ClientPeripherals {
public:
    uint32_t capabilities() const;
    bool nfc_scan_available() const;
    void start_nfc_scan();
    void request(const net::PeripheralRequestMessage& request,bool again=false);
    // Which camera this device sends, as Settings > System > Camera says:
    // kCameraAutomatic, kCameraOff or a camera's name. A capture going is
    // started again with it.
    void set_camera_choice(const std::string& choice);
    std::string camera_choice() const;
    void stop();
    void write(const net::PeripheralWriteMessage& write);
    bool take(net::PeripheralDataMessage& out);
    void recover_camera();
    uint32_t generation() const;
    bool wanted(uint32_t capability,uint32_t generation) const;
    bool write_cancelled(uint32_t id,uint64_t epoch) const;
    net::PeripheralWriteMessage pending_write() const;
    void camera(uint32_t generation,const uint8_t* bytes,std::size_t size,bool keyframe);
    void microphone(uint32_t generation,const int16_t* samples,std::size_t count,uint32_t rate);
    void state(uint32_t generation,uint8_t capability,net::PeripheralState state);
    void tag(uint32_t generation,const std::vector<uint8_t>& dump);
    void write_result(uint32_t id,int state,uint64_t epoch=0);
    std::atomic<bool> authentication_blocked{false};
private:
    mutable std::mutex mutex_;
    net::PeripheralRequestMessage request_,asked_;
    std::string camera_choice_;
    net::PeripheralWriteMessage write_;
    std::deque<net::PeripheralDataMessage> control_,camera_;
    std::deque<int16_t> microphone_;
    uint32_t camera_sequence_=0,tag_sequence_=0,microphone_phase_=0;
    bool waiting_key_=true;
    bool camera_suspended_=false,microphone_suspended_=false;
    bool nfc_intent_=false,nfc_available_=false;
    uint32_t backend_generation_=0,nfc_backend_generation_=0;
    uint64_t write_epoch_=0;
};
ClientPeripherals& client();
// What Settings > System > Camera can be: the first camera there is, none,
// or else one by its name.
inline constexpr const char* kCameraAutomatic="";
inline constexpr const char* kCameraOff="off";
namespace platform {
uint32_t capabilities();
// True when discovery puts a system sheet over the game.
bool nfc_requires_tap();
// The names of the cameras connected now, for choosing one. Empty where one
// is not chosen by name -- a phone's is its front camera.
std::vector<std::string> camera_names();
void request(uint8_t flags,uint32_t generation,uint32_t nfc_generation);
void write(const net::PeripheralWriteMessage& write);
void keyframe();
}
}
