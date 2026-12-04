#include "peripheral/client_peripherals.hpp"
#if defined(__SWITCH__)
#include <switch.h>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <thread>

namespace ds::peripheral::platform {
bool nfc_requires_tap() { return false; }
std::vector<std::string> camera_names() { return {}; }
void keyframe() {}
void write(const net::PeripheralWriteMessage&) {} // Scanning only; no write capability advertised.
#if DS_SWITCH_NFC
namespace {
class SwitchNfc {
public:
    SwitchNfc():worker_([this]{run();}) {}
    void request(uint8_t flags,uint32_t generation) {
        { std::lock_guard<std::mutex> lock(mutex_); generation_=generation; wanted_=(flags&net::PeripheralNfc)!=0; }
        wake_.notify_one();
    }
private:
    struct Reader { NfcDeviceHandle handle{}; bool read=false; };
    void run() {
        bool open=false; uint32_t previous=0;
        std::vector<Reader> readers;
        for(;;) {
            uint32_t generation; bool wanted;
            { std::lock_guard<std::mutex> lock(mutex_); generation=generation_; wanted=wanted_; }
            if(previous!=generation) {
                if(open) {
                    for(const auto& reader:readers) nfcStopDetection(&reader.handle);
                    nfcExit(); open=false;
                }
                readers.clear(); previous=generation;
                if(wanted) {
                    open=R_SUCCEEDED(nfcInitialize(NfcServiceType_User));
                    bool enabled=false;
                    if(open && (R_FAILED(nfcIsNfcEnabled(&enabled)) || !enabled)) { nfcExit(); open=false; }
                    client().state(generation,net::PeripheralNfc,open?net::PeripheralState::Active:net::PeripheralState::Unavailable);
                }
            }
            if(open && wanted) {
                // Enumerate again so a Joy-Con or Pro Controller connected
                // after the game starts can supply its reader too.
                std::array<NfcDeviceHandle,9> handles{}; s32 count=0;
                if(R_SUCCEEDED(nfcListDevices(&count,handles.data(),handles.size()))) {
                    std::vector<Reader> current;
                    for(s32 i=0;i<count && i<static_cast<s32>(handles.size());++i) {
                        Reader reader{handles[i],false};
                        for(const auto& old:readers)
                            if(!std::memcmp(&old.handle,&reader.handle,sizeof reader.handle)) reader.read=old.read;
                        NfcDeviceState state;
                        if(R_FAILED(nfcGetDeviceState(&reader.handle,&state))) continue;
                        if(state==NfcDeviceState_Initialized || state==NfcDeviceState_TagRemoved) {
                            reader.read=false;
                            nfcStartDetection(&reader.handle,NfcProtocol_TypeA);
                        } else if(state==NfcDeviceState_TagFound && !reader.read) {
                            reader.read=true;
                            NfcTagInfo info{}; std::vector<uint8_t> dump;
                            bool valid=R_SUCCEEDED(nfcGetTagInfo(&reader.handle,&info)) && info.uid.uid_length==7;
                            if(valid && R_SUCCEEDED(nfcKeepPassThroughSession(&reader.handle))) {
                                const auto exchange=[&](const uint8_t* cmd,std::size_t size,uint8_t* reply,std::size_t capacity)->int {
                                    if(!client().wanted(net::PeripheralNfc,generation)) return -1;
                                    u64 received=0;
                                    const Result result=nfcSendCommandByPassThrough(&reader.handle,1000000000ULL,cmd,size,reply,capacity,&received);
                                    return R_SUCCEEDED(result) && received<=capacity?static_cast<int>(received):-1;
                                };
                                valid=read_amiibo(exchange,dump);
                                nfcReleasePassThroughSession(&reader.handle);
                            } else valid=false;
                            if(valid) {
                                uint8_t uid[7]; dswn_uid(dump.data(),uid);
                                valid=!std::memcmp(uid,info.uid.uid,7);
                            }
                            if(valid) client().tag(generation,dump);
                            else client().state(generation,net::PeripheralNfc,net::PeripheralState::Failed);
                        }
                        current.push_back(reader);
                    }
                    readers=std::move(current);
                }
            }
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait_for(lock,std::chrono::milliseconds(wanted?100:1000),[&]{return generation_!=generation;});
        }
    }
    std::mutex mutex_; std::condition_variable wake_;
    uint32_t generation_=0; bool wanted_=false;
    std::thread worker_;
};
SwitchNfc& scanner() { static auto* instance=new SwitchNfc; return *instance; }
}
uint32_t capabilities() { return net::PeripheralNfc; }
void request(uint8_t flags,uint32_t,uint32_t nfc) { scanner().request(flags,nfc); }
#else
// libounce does not currently expose the Switch NFC services.
uint32_t capabilities() { return 0; }
void request(uint8_t,uint32_t,uint32_t) {}
#endif
}
#endif
