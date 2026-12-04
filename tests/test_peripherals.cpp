#include "test_support.hpp"
#include "net/protocol.hpp"
#include "net/host_session.hpp"
#include "net/companion_session.hpp"
#include <chrono>
#include <thread>
#include "peripheral/client_peripherals.hpp"
#include "peripheral/front_camera.hpp"
#include "ui/nfc_scan_button.hpp"
#include <algorithm>
#include <cstring>
using namespace ds::net;
using namespace ds::peripheral;
namespace { uint32_t backend=0,nfcBackend=0; uint8_t asked=0; bool nfcTap=false; uint32_t availableCapabilities=kPeripheralCapabilities; }
namespace ds::peripheral::platform {
uint32_t capabilities() { return availableCapabilities; }
bool nfc_requires_tap() { return nfcTap; }
void request(uint8_t flags,uint32_t generation,uint32_t nfc) { asked=flags; backend=generation; nfcBackend=nfc; }
std::vector<std::string> camera_names() { return {"Desk Camera"}; }
void write(const PeripheralWriteMessage&) {}
void keyframe() {}
}
namespace {
std::vector<uint8_t> fixture() {
    std::vector<uint8_t> d(DSWN_BYTES);
    d[0]=4; d[1]=0x11; d[2]=0x22; d[3]=d[0]^d[1]^d[2]^0x88;
    d[4]=0x33; d[5]=0x44; d[6]=0x55; d[7]=0x66; d[8]=d[4]^d[5]^d[6]^d[7];
    d[10]=15; d[11]=0xe0; d[12]=0xf1; d[13]=0x10; d[14]=0xff; d[15]=0xee; d[16]=0xa5;
    const uint8_t config[]={1,0,15,0xbd,0,0,0,4,0x5f,0,0,0};
    std::copy(std::begin(config),std::end(config),d.begin()+520); return d;
}
std::vector<uint8_t> payload(const std::vector<uint8_t>& wire) { return {wire.begin()+6,wire.end()}; }
void codecs() {
    PeripheralRequestMessage request{8,7,9},decoded;
    std::vector<uint8_t> wire; encode_peripheral_request(request,wire); auto body=payload(wire);
    CHECK(decode_peripheral_request(body.data(),body.size(),decoded)); CHECK_EQ(decoded.nfc_generation,9u);
    for(std::size_t n=0;n<body.size();++n) CHECK(!decode_peripheral_request(body.data(),n,decoded));
    body[4]=8; CHECK(!decode_peripheral_request(body.data(),body.size(),decoded));
    body[4]=PeripheralCamera|PeripheralRearCamera;
    CHECK(decode_peripheral_request(body.data(),body.size(),decoded));
    CHECK(decoded.wanted&PeripheralRearCamera);
    body[4]=PeripheralRearCamera; CHECK(!decode_peripheral_request(body.data(),body.size(),decoded));
    body[4]=32; CHECK(!decode_peripheral_request(body.data(),body.size(),decoded));
    PeripheralDataMessage sent{8,2,PeripheralKind::Camera,1,{0,0,0,1,0x65}},got;
    wire.clear(); encode_peripheral_data(sent,wire); body=payload(wire);
    CHECK(decode_peripheral_data(body.data(),body.size(),got)); CHECK(got.bytes==sent.bytes);
    body[5]=2; CHECK(!decode_peripheral_data(body.data(),body.size(),got));
    body[4]=2; body[5]=0; CHECK(!decode_peripheral_data(body.data(),body.size(),got)); // odd PCM size
    body.push_back(0); CHECK(decode_peripheral_data(body.data(),body.size(),got));
    body.resize(6411); CHECK(!decode_peripheral_data(body.data(),body.size(),got));
    body.resize(100011); body[4]=1; CHECK(!decode_peripheral_data(body.data(),body.size(),got));
    auto before=fixture(),after=before; after[160]=9;
    wire.clear(); encode_peripheral_write({2,before,after},wire); body=payload(wire);
    PeripheralWriteMessage write; write.local_epoch=99;
    CHECK(decode_peripheral_write(body.data(),body.size(),write)); CHECK_EQ(write.local_epoch,0u);
    body[4+DSWN_BYTES+80]^=1; CHECK(!decode_peripheral_write(body.data(),body.size(),write));
    HelloMessage hello; hello.peripheral_capabilities=15; wire.clear(); encode_hello(hello,wire); body=payload(wire);
    HelloMessage old; CHECK(decode_hello(body.data(),body.size(),old)); CHECK_EQ(old.peripheral_capabilities,15u);
    hello.peripheral_capabilities=kPeripheralCapabilities;
    wire.clear(); encode_hello(hello,wire); auto rearHello=payload(wire);
    CHECK(decode_hello(rearHello.data(),rearHello.size(),old)); CHECK(old.peripheral_capabilities&PeripheralRearCamera);
    for(unsigned n=1;n<4;++n) CHECK(!decode_hello(body.data(),body.size()-n,old));
    body.resize(body.size()-4); CHECK(decode_hello(body.data(),body.size(),old)); CHECK_EQ(old.peripheral_capabilities,0u);
}
void mailbox() {
    ClientPeripherals owner; PeripheralDataMessage packet;
    owner.request({1,7,3}); const auto token=backend,nfc=nfcBackend;
    const uint8_t frame[]={0,0,0,1,0x65};
    owner.camera(token,frame,sizeof frame,false); CHECK(!owner.take(packet));
    owner.camera(token,frame,sizeof frame,true); CHECK(owner.take(packet)); CHECK_EQ(packet.generation,1u);
    owner.camera(token,frame,sizeof frame,false); owner.camera(token,frame,sizeof frame,false);
    owner.camera(token,frame,sizeof frame,false); CHECK(!owner.take(packet)); // overflow waits for an IDR
    owner.state(token,1,PeripheralState::Interrupted); CHECK(owner.take(packet));
    owner.camera(token,frame,sizeof frame,true); CHECK(!owner.take(packet));
    owner.state(token,1,PeripheralState::Active); CHECK(owner.take(packet));
    owner.camera(token,frame,sizeof frame,true); CHECK(owner.take(packet));
    int16_t pcm[640]={}; for(int i=0;i<20;++i) owner.microphone(token,pcm,640,32000);
    unsigned count=0; while(owner.take(packet)) { CHECK(packet.kind==PeripheralKind::Microphone); count+=packet.bytes.size()/2; } CHECK_EQ(count,6400u);
    auto before=fixture(),after=before; after[160]=9;
    owner.write({1,before,after}); const auto first=owner.pending_write();
    owner.request({2,5,3}); CHECK_EQ(nfcBackend,nfc); CHECK(!owner.write_cancelled(1,first.local_epoch));
    owner.tag(nfc,before); CHECK(owner.take(packet)); CHECK_EQ(packet.generation,3u);
    owner.camera(token,frame,sizeof frame,true); CHECK(!owner.take(packet));
    owner.stop(); CHECK(owner.write_cancelled(1,first.local_epoch));
    owner.request({1,7,3}); CHECK(backend!=token); CHECK(nfcBackend!=nfc);
    owner.camera(token,frame,sizeof frame,true); owner.tag(nfc,before); CHECK(!owner.take(packet));
    owner.write({1,before,after}); const auto second=owner.pending_write();
    CHECK(second.local_epoch!=first.local_epoch);
    owner.write_result(1,DSWN_WRITE_VERIFIED,first.local_epoch); CHECK(!owner.take(packet));
    owner.write_result(1,DSWN_WRITE_VERIFIED,second.local_epoch); CHECK(owner.take(packet));
    owner.stop(); CHECK(!owner.take(packet));
}
void nfc_consent() {
    nfcTap=true;
    ClientPeripherals owner; PeripheralDataMessage packet;
    owner.request({1,7,1});
    CHECK(owner.nfc_scan_available()); CHECK(!(asked&PeripheralNfc));
    CHECK(asked&PeripheralCamera); CHECK(asked&PeripheralMicrophone);
    owner.write({1,fixture(),fixture()}); CHECK_EQ(owner.pending_write().id,0u);
    owner.start_nfc_scan(); CHECK(asked&PeripheralNfc);
    const auto first=nfcBackend;
    owner.request({2,5,1}); // Camera/microphone requests preserve scan intent.
    CHECK_EQ(nfcBackend,first); CHECK(asked&PeripheralNfc);
    owner.start_nfc_scan(); CHECK(nfcBackend!=first); // Retry a cancelled sheet.
    owner.tag(first,fixture()); CHECK(!owner.take(packet));
    owner.tag(nfcBackend,fixture()); CHECK(owner.take(packet)); CHECK_EQ(packet.generation,1u);
    owner.request({3,1,2}); CHECK(!owner.nfc_scan_available()); CHECK(!(asked&PeripheralNfc));
    owner.request({4,5,3}); CHECK(owner.nfc_scan_available()); CHECK(!(asked&PeripheralNfc));
    owner.stop(); CHECK(!owner.nfc_scan_available());
    nfcTap=false;
    owner.request({5,4,4}); CHECK(asked&PeripheralNfc); CHECK(!owner.nfc_scan_available());
    owner.stop();
}
void nfc_button_touch() {
    nfcTap=true;
    for(const auto& size: {std::pair<float,float>{1280,720}, {720,1280}}) {
    const auto [width,height]=size;
    client().request({100,PeripheralNfc,100});
    ds::NfcScanButton button;
    const auto box=ds::NfcScanButton::bounds(width,height);
    SDL_Event finger{}; finger.type=SDL_FINGERDOWN; finger.tfinger.fingerId=42;
    finger.tfinger.x=(box.x+box.w/2)/width; finger.tfinger.y=(box.y+box.h/2)/height;
    CHECK(button.event(finger,nullptr,width,height,true)); CHECK(!(asked&PeripheralNfc));
    finger.type=SDL_FINGERUP;
    CHECK(button.event(finger,nullptr,width,height,true)); CHECK(asked&PeripheralNfc);
    const auto first=nfcBackend;
    finger.type=SDL_FINGERDOWN; CHECK(button.event(finger,nullptr,width,height,true));
    finger.type=SDL_FINGERUP; finger.tfinger.x=0;
    CHECK(button.event(finger,nullptr,width,height,true)); CHECK_EQ(nfcBackend,first);
    // A request ending while the finger is down consumes the release too.
    finger.type=SDL_FINGERDOWN; finger.tfinger.x=(box.x+box.w/2)/width;
    CHECK(button.event(finger,nullptr,width,height,true)); client().stop();
    finger.type=SDL_FINGERUP;
    CHECK(button.event(finger,nullptr,width,height,false)); CHECK(!(asked&PeripheralNfc));
    CHECK(!button.event(finger,nullptr,width,height,false));
    }
    nfcTap=false;
}
struct Tag {
    std::vector<uint8_t> memory=fixture(); int auth=0,writes=0; bool rejectAuth=false,badReadback=false;
    TagExchange exchange() { return [this](const uint8_t* cmd,std::size_t n,uint8_t* out,std::size_t capacity)->int {
        if(n==1 && cmd[0]==0x60 && capacity>=8) { std::memset(out,0,8); out[1]=4; out[6]=0x11; return 8; }
        if(n==2 && cmd[0]==0x30 && capacity>=16) { for(unsigned i=0;i<16;++i) out[i]=memory[(cmd[1]*4u+i)%DSWN_BYTES]; if(badReadback && writes) out[0]^=1; return 16; }
        if(n==5 && cmd[0]==0x1b) { ++auth; if(rejectAuth) return -1; out[0]=out[1]=0; return 2; }
        if(n==6 && cmd[0]==0xa2 && dswn_writable(cmd[1])) { ++writes; std::copy(cmd+2,cmd+6,memory.begin()+cmd[1]*4); out[0]=10; return 1; }
        return -1;
    }; }
};
void nfc_io() {
    Tag tag; const auto before=tag.memory; auto after=before; after[160]=9; after[20]=7;
    uint8_t identity[7]; dswn_uid(before.data(),identity); std::vector<uint8_t> uid(identity,identity+7),read;
    std::atomic<bool> blocked{false}; const auto never=[] {return false;};
    CHECK(read_amiibo(tag.exchange(),read)); CHECK(read==before);
    CHECK_EQ(write_amiibo(tag.exchange(),uid,before,after,blocked,never),DSWN_WRITE_VERIFIED);
    CHECK_EQ(tag.auth,1); CHECK_EQ(tag.writes,2); CHECK(tag.memory==after);
    CHECK_EQ(write_amiibo(tag.exchange(),uid,before,after,blocked,never),DSWN_WRITE_VERIFIED); CHECK_EQ(tag.auth,1);
    Tag wrong; auto wrongUid=uid; wrongUid[1]^=1;
    CHECK_EQ(write_amiibo(wrong.exchange(),wrongUid,before,after,blocked,never),DSWN_WRITE_WRONG_TAG); CHECK_EQ(wrong.auth,0);
    auto unsafe=after; unsafe[20*4]^=1;
    CHECK_EQ(write_amiibo(wrong.exchange(),uid,before,unsafe,blocked,never),DSWN_WRITE_CHANGED); CHECK_EQ(wrong.writes,0);
    Tag denied; denied.rejectAuth=true;
    CHECK_EQ(write_amiibo(denied.exchange(),uid,before,after,blocked,never),DSWN_WRITE_AUTH_FAILED);
    denied.rejectAuth=false;
    CHECK_EQ(write_amiibo(denied.exchange(),uid,before,after,blocked,never),DSWN_WRITE_AUTH_FAILED); CHECK_EQ(denied.auth,1);
    blocked=false; Tag partial;
    CHECK_EQ(write_amiibo(partial.exchange(),uid,before,after,blocked,[&]{return partial.writes==1;}),DSWN_WRITE_CANCELLED);
    CHECK_EQ(write_amiibo(partial.exchange(),uid,before,after,blocked,never),DSWN_WRITE_VERIFIED); CHECK_EQ(partial.writes,2);
    Tag corrupt; corrupt.badReadback=true;
    CHECK_EQ(write_amiibo(corrupt.exchange(),uid,before,after,blocked,never),DSWN_WRITE_FAILED);
}
void session_transport() {
    ds::net::HostSession host; ds::net::HostSession::Config config;
    config.device_name="Peripheral Test Host"; config.game_title="Peripheral Test";
    std::string error; CHECK_MSG(host.start(config,&error),error);
    ds::net::CompanionSession companion;
    CHECK_MSG(companion.begin_search("Peripheral Test Client",ds::ScreenId::Bottom,&error),error);
    const auto pump=[&](const auto& done) {
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        do {
            const auto now=ds::net::monotonic_millis(); host.poll(now); companion.poll(now);
            if(done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while(std::chrono::steady_clock::now()<deadline);
        return done();
    };
    if(!pump([&]{return !companion.hosts().empty();})) { CHECK_MSG(false,"discovery timed out"); return; }
    companion.connect_to(companion.hosts().front());
    CHECK(pump([&]{return host.has_companion() && companion.status()==ds::net::CompanionSession::Status::Connected;}));
    CHECK(host.gamepad_camera_supported()); CHECK(host.companion_microphone_supported()); CHECK(host.gamepad_nfc_write_supported());
    host.set_gamepad_camera(true,1); host.set_gamepad_nfc(true);
    CHECK(pump([&]{return client().wanted(PeripheralCamera,backend) && client().wanted(PeripheralNfc,nfcBackend);}));
    const uint8_t frame[]={0,0,0,1,0x65}; client().camera(backend,frame,sizeof frame,true);
    std::vector<ds::ExternalCameraFrame> frames;
    CHECK(pump([&]{host.take_gamepad_camera(frames); return !frames.empty();}));
    CHECK(!frames.empty() && frames[0].keyframe && frames[0].bytes.size()==5);
    const auto frontBackend=backend,previousNfc=nfcBackend;
    CHECK(host.gamepad_camera_supported(true));
    host.set_gamepad_camera(true,1,true);
    CHECK(pump([&]{return backend!=frontBackend && client().wanted(PeripheralRearCamera,backend);}));
    CHECK_EQ(nfcBackend,previousNfc);
    client().camera(frontBackend,frame,sizeof frame,true); // Late front frames are discarded.
    host.take_gamepad_camera(frames); CHECK(frames.empty());
    client().camera(backend,frame,sizeof frame,false); // The rear stream needs its own keyframe.
    PeripheralDataMessage pending; CHECK(!client().take(pending));
    client().camera(backend,frame,sizeof frame,true);
    CHECK(pump([&]{host.take_gamepad_camera(frames); return !frames.empty();}));
    const auto rearBackend=backend;
    host.set_gamepad_camera(true,1);
    CHECK(pump([&]{return backend!=rearBackend && client().wanted(PeripheralCamera,backend) && !client().wanted(PeripheralRearCamera,backend);}));
    auto before=fixture(),after=before; after[160]=9;
    client().tag(nfcBackend,before); std::vector<uint8_t> tag;
    CHECK(pump([&]{return host.take_gamepad_nfc(tag);})); CHECK(tag==before);
    CHECK_EQ(host.gamepad_nfc_status(),DSWN_TAG); // a figure read is not an error
    client().state(nfcBackend,PeripheralNfc,PeripheralState::Interrupted);
    CHECK(pump([&]{return host.gamepad_nfc_status()==0;})); // the sheet closing isn't either
    client().state(nfcBackend,PeripheralNfc,PeripheralState::Failed);
    CHECK(pump([&]{return host.gamepad_nfc_status()==DSWN_READ_ERROR;}));
    client().state(nfcBackend,PeripheralNfc,PeripheralState::Active);
    CHECK(pump([&]{return host.gamepad_nfc_status()==0;}));
    host.set_gamepad_nfc_write(12,before,after);
    CHECK(pump([&]{return client().pending_write().id==12;}));
    const auto write=client().pending_write();
    host.set_gamepad_camera(false,0);
    CHECK(pump([&]{return !client().wanted(PeripheralCamera,backend);}));
    CHECK(!client().write_cancelled(write.id,write.local_epoch));
    client().write_result(write.id,DSWN_WRITE_VERIFIED,write.local_epoch);
    CHECK(pump([&]{return host.gamepad_nfc_write_status()==DSWN_WRITE_VERIFIED;}));
    int16_t samples[64]={}; host.read_gamepad_microphone(samples,64,32000);
    CHECK(pump([&]{host.read_gamepad_microphone(samples,64,32000); return client().wanted(PeripheralMicrophone,backend);}));
    std::fill(std::begin(samples),std::end(samples),1234); client().microphone(backend,samples,64,32000);
    CHECK(pump([&]{return host.read_gamepad_microphone(samples,64,32000)>0;})); CHECK_EQ(samples[0],1234);
    companion.disconnect(); CHECK(!client().wanted(PeripheralMicrophone,backend)); host.stop();
}
// Settings > System > Camera: Off keeps the camera from being opened and
// tells the host there is none; turned back on, it opens again at once.
void camera_choice() {
    client().stop();
    client().set_camera_choice(kCameraOff);
    client().request({900,PeripheralCamera|PeripheralMicrophone,0});
    CHECK(!(asked&PeripheralCamera)); CHECK(asked&PeripheralMicrophone);
    PeripheralDataMessage data; bool told=false;
    while(client().take(data)) told=told || (data.kind==PeripheralKind::State && data.flags==PeripheralCamera && data.bytes.at(0)==static_cast<uint8_t>(PeripheralState::Unavailable));
    CHECK(told);
    const uint32_t before=backend;
    client().set_camera_choice("Desk Camera");
    CHECK(asked&PeripheralCamera); CHECK(backend!=before); CHECK(client().camera_choice()=="Desk Camera");
    client().set_camera_choice(kCameraAutomatic);
    client().stop();
}
void rear_camera_missing() {
    ClientPeripherals owner;
    availableCapabilities=15;
    owner.request({800,PeripheralCamera|PeripheralRearCamera|PeripheralMicrophone,0});
    CHECK(!(asked&PeripheralCamera)); CHECK(!(asked&PeripheralRearCamera)); CHECK(asked&PeripheralMicrophone);
    PeripheralDataMessage state;
    CHECK(owner.take(state));
    CHECK(state.kind==PeripheralKind::State && state.flags==PeripheralCamera && state.bytes==std::vector<uint8_t>{static_cast<uint8_t>(PeripheralState::Unavailable)});
    availableCapabilities=kPeripheralCapabilities;
    owner.request({801,PeripheralCamera|PeripheralRearCamera,0});
    CHECK(asked&PeripheralCamera); CHECK(asked&PeripheralRearCamera);
    owner.set_camera_choice(kCameraOff);
    CHECK(!(asked&(PeripheralCamera|PeripheralRearCamera)));
    owner.stop();
}
void front_policy() {
    std::vector<FrontCameraCandidate> devices={{"rear",false,true,false},{"inner",true,true,false},{"outer",true,true,false}};
    CHECK_EQ(select_front_camera(devices,"rear","inner"),1u);
    devices[1].suspended=true;
    CHECK_EQ(select_front_camera(devices,"inner","inner"),2u);
    devices[2].connected=false;
    CHECK_EQ(select_front_camera(devices,"rear","inner"),devices.size());
    devices[2].connected=true;
    CHECK_EQ(select_front_camera(devices,"outer","inner"),2u);
    // iPhone Duo: the physical camera above the display the app is on.
    CHECK(classify_display(1200,1100)==DisplayKind::Inner);
    CHECK(classify_display(393,852)==DisplayKind::Outer);
    CHECK(classify_display(0,852)==DisplayKind::Unknown);
    std::vector<ConstituentCamera> parts={{"AVCaptureDeviceTypeBuiltInOuterUltraWideCamera","Front Camera",true},{"AVCaptureDeviceTypeBuiltInInnerUltraWideCamera","Front Camera",true}};
    CHECK_EQ(select_constituent(parts,DisplayKind::Inner),1u);
    CHECK_EQ(select_constituent(parts,DisplayKind::Outer),0u);
    CHECK_EQ(select_constituent(parts,DisplayKind::Unknown),parts.size());
    parts[1].usable=false; // never the outer camera, facing away, in its place
    CHECK_EQ(select_constituent(parts,DisplayKind::Inner),parts.size());
    std::vector<ConstituentCamera> phone={{"AVCaptureDeviceTypeBuiltInWideAngleCamera","Front Camera",true}};
    CHECK_EQ(select_constituent(phone,DisplayKind::Outer),phone.size());
}
}
int main() { codecs(); rear_camera_missing(); mailbox(); nfc_consent(); nfc_button_touch(); nfc_io(); front_policy(); camera_choice(); session_transport(); return test::finish("companion peripherals"); }
