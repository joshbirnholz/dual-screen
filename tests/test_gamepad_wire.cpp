#include "test_support.hpp"
#include "net/gamepad_amiibo.hpp"
#include <filesystem>
#include "net/protocol.hpp"
#include "net/gamepad_stream.hpp"
#include "net/gamepad_motion.hpp"
#include "../wup/companion/wire.h"
using namespace ds::net;
int main() {
    const auto cache=std::filesystem::temp_directory_path()/("dualscreen-nfc-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::vector<uint8_t> tag(532,0); tag[0]=4; tag[1]=1; tag[2]=2; tag[3]=4^1^2^0x88;
    tag[4]=3; tag[5]=4; tag[6]=5; tag[7]=6; tag[8]=3^4^5^6;
    tag[10]=0x0f; tag[11]=0xe0; tag[12]=0xf1; tag[13]=0x10; tag[14]=0xff; tag[15]=0xee;
    tag[0x20f]=4; tag[0x210]=0x5f;
    std::string first,second,error; std::vector<uint8_t> copy;
    CHECK(save_gamepad_amiibo(cache.string(),tag,first,&error));
    CHECK(ds::read_file(first,copy,&error)); CHECK(copy==tag);
    // Cemu can update this PC copy; a later scan must keep it intact.
    const uint8_t written=77; CHECK(ds::write_file_atomically(first,&written,1,&error));
    CHECK(save_gamepad_amiibo(cache.string(),tag,second,&error)); CHECK(first!=second);
    CHECK(ds::read_file(first,copy,&error) && copy==std::vector<uint8_t>{77});
    CHECK(ds::read_file(second,copy,&error) && copy==tag);
    auto write_before=tag; write_before[16]=0xa5;
    const uint8_t config[]={1,0,15,0xbd,0,0,0,4,0x5f,0,0,0}; std::memcpy(write_before.data()+520,config,sizeof config);
    auto write_after=write_before; write_after[160]=99; write_after[17]=1;
    std::string journal; CHECK(save_gamepad_write_journal(cache.string(),write_before,write_after,journal,&error));
    std::vector<uint8_t> loaded_before,loaded_after; std::string loaded_path;
    CHECK_EQ(load_gamepad_write_journal(cache.string(),write_before,loaded_before,loaded_after,loaded_path,&error),1);
    CHECK(loaded_before==write_before && loaded_after==write_after && loaded_path==journal);
    auto partial=write_before; partial[160]=99; CHECK(dswn_write_resumable(write_before.data(),write_after.data(),partial.data()));
    auto bad=write_after; bad[84]^=1; CHECK(!save_gamepad_write_journal(cache.string(),write_before,bad,loaded_path,&error));
    auto conflicting=write_after; conflicting[200]=77; CHECK(!save_gamepad_write_journal(cache.string(),write_before,conflicting,loaded_path,&error));
    CHECK(ds::read_file(journal,copy,&error)); copy[100]^=1; CHECK(ds::write_file_atomically(journal,copy.data(),copy.size(),&error));
    CHECK_EQ(load_gamepad_write_journal(cache.string(),write_before,loaded_before,loaded_after,loaded_path,&error),-1);
    std::filesystem::remove(journal);
    CHECK(save_gamepad_write_journal(cache.string(),write_before,write_after,journal,&error));
    auto next_write=write_after; next_write[17]=2; CHECK(save_gamepad_write_journal(cache.string(),write_after,next_write,journal,&error));
    tag[3]^=1; std::string rejected; CHECK(!save_gamepad_amiibo(cache.string(),tag,rejected,&error)); CHECK(rejected.empty());
    tag.resize(531); CHECK(!save_gamepad_amiibo(cache.string(),tag,rejected,&error));
    std::filesystem::remove_all(cache);

    static_assert(kProtocolVersion == DSWC_PROTOCOL, "Update the GamePad control protocol version");
    uint8_t hello[64]; unsigned size=dswc_hello(hello);
    CHECK_EQ(dswc_u32(hello)+6,size);
    HelloMessage decoded;
    CHECK(decode_hello(hello+6,size-6,decoded));
    CHECK(decoded.device_name=="Wii U GamePad");
    CHECK(decoded.gamepad_stream); CHECK(!decoded.accepts_video); CHECK(!decoded.has_pointer);
    CHECK(decoded.wanted_screen==ds::ScreenId::Bottom);
    std::vector<uint8_t> roundtrip; encode_hello(decoded,roundtrip);
    CHECK(roundtrip==std::vector<uint8_t>(hello,hello+size));
    BeaconMessage beacon; beacon.device_name="Steam Deck"; beacon.game_title="A game";
    std::vector<uint8_t> packet; encode_beacon(beacon,packet);
    dswc_beacon pad{};
    CHECK(dswc_parse_beacon(packet.data(),static_cast<unsigned>(packet.size()),&pad));
    CHECK(std::string(pad.device)==beacon.device_name); CHECK(std::string(pad.game)==beacon.game_title);
    CHECK_EQ(pad.version,kProtocolVersion); CHECK_EQ(pad.port,kSessionPort); CHECK(pad.available);
    for (unsigned n=0;n<packet.size();++n) CHECK(!dswc_parse_beacon(packet.data(),n,&pad));
    packet[0]=0; CHECK(!dswc_parse_beacon(packet.data(),static_cast<unsigned>(packet.size()),&pad));
    int x=-1,y=-1;
    CHECK(!GamePadStream::touch(0,240,256,192,x,y));
    CHECK(GamePadStream::touch(427,240,256,192,x,y));
    CHECK_EQ(x,128); CHECK_EQ(y,96);
    CHECK(GamePadStream::touch(853,479,854,480,x,y)); CHECK_EQ(x,853); CHECK_EQ(y,479);
    CHECK(!GamePadStream::touch(854,479,854,480,x,y));
    CHECK(!GamePadStream::touch(0,0,0,0,x,y));
    std::vector<uint8_t> checker(8*8*4,0);
    for (int y=0;y<8;++y) for (int x=0;x<8;++x)
        for (int c=0;c<3;++c) checker[(y*8+x)*4+c]=((x+y)&1)?255:0;
    const auto filtered=GamePadStream::scale(checker.data(),8,8,32,false,false,1,1);
    CHECK_EQ(filtered.size(),4u); CHECK(filtered[0]>=125 && filtered[0]<=130); CHECK_EQ(filtered[3],255);
    uint8_t corners[]={10,20,30,0,40,50,60,0};
    const auto flipped=GamePadStream::scale(corners,1,2,4,true,true,1,2);
    CHECK_EQ(flipped[0],60); CHECK_EQ(flipped[2],40); CHECK_EQ(flipped[4],30);
    uint8_t base[]={20,40,60,255,10,20,30,255};
    const uint8_t overlay[]={220,140,60,128,255,0,0,0};
    GamePadStream::blend_overlay(base,overlay,2);
    CHECK_EQ(base[0],120); CHECK_EQ(base[1],90); CHECK_EQ(base[2],60);
    CHECK_EQ(base[4],10); CHECK_EQ(base[5],20); CHECK_EQ(base[6],30);
    wupstream_input_t motion{};
    motion.motion_calibration_valid=3; motion.motion_sampled_us=123456;
    for(int i=0;i<3;++i) { motion.motion_calibration[i+3]=8192; motion.motion_calibration[i+9]=4096; }
    motion.motion_calibration[12]=90; motion.accel[2]=-8192; motion.gyro[1]=4096;
    const auto converted=gamepad_motion(motion);
    CHECK(converted.present); CHECK_EQ(converted.sampled_us,123456u);
    CHECK(std::abs(converted.accel_y-9.80665f)<0.001f);
    CHECK(std::abs(converted.gyro_x-10.053096f)<0.001f);
    // Independent known poses/directed rotations from the guided hardware log.
    const int poses[6][3]={{0,0,-8192},{0,0,8192},{-8192,0,0},{8192,0,0},{0,8192,0},{0,-8192,0}};
    const float gravity[6][3]={{0,1,0},{0,-1,0},{0,0,-1},{0,0,1},{-1,0,0},{1,0,0}};
    for(int pose=0;pose<6;++pose) {
        for(int axis=0;axis<3;++axis) motion.accel[axis]=poses[pose][axis];
        const auto held=gamepad_motion(motion);
        CHECK(std::abs(held.accel_x-gravity[pose][0]*9.80665f)<0.001f);
        CHECK(std::abs(held.accel_y-gravity[pose][1]*9.80665f)<0.001f);
        CHECK(std::abs(held.accel_z-gravity[pose][2]*9.80665f)<0.001f);
    }
    const int turns[3][3]={{0,-4096,0},{4096,0,0},{0,0,-4096}};
    const float angular[3][3]={{-1,0,0},{0,0,1},{0,-1,0}};
    for(int turn=0;turn<3;++turn) {
        for(int axis=0;axis<3;++axis) motion.gyro[axis]=turns[turn][axis];
        const auto turned=gamepad_motion(motion);
        CHECK(std::abs(turned.gyro_x-angular[turn][0]*10.053096f)<0.001f);
        CHECK(std::abs(turned.gyro_y-angular[turn][1]*10.053096f)<0.001f);
        CHECK(std::abs(turned.gyro_z-angular[turn][2]*10.053096f)<0.001f);
    }
    // Independent recorded turns: integrate the measured raw gyro over each
    // full gesture and compare with its accelerometer-derived physical angle.
    const float raw_integral[] = {-6581.3185f,-12524.926f};
    const float physical_degrees[] = {55.45f,100.86f};
    const int gyro_span[] = {153791,155414};
    for(int i=0;i<2;++i) {
        wupstream_input_t recorded{};
        recorded.motion_calibration_valid=3; recorded.motion_sampled_us=1;
        for(int axis=0;axis<3;++axis) {
            recorded.motion_calibration[axis+3]=8192;
            recorded.motion_calibration[axis+9]=gyro_span[i];
        }
        recorded.motion_calibration[12]=200;
        recorded.gyro[1]=static_cast<int>(raw_integral[i]);
        const float degrees = std::abs(gamepad_motion(recorded).gyro_x)*180/3.14159265f;
        CHECK(std::abs(degrees-physical_degrees[i])<5);
    }
    GamePadMotion tracker;
    motion.motion_calibration[12]=200;
    for(int i=0;i<3;++i) {
        motion.motion_calibration[i+9]=155000;
        motion.accel[i]=0; motion.gyro[i]=i==1 ? -1100 : 300;
    }
    motion.accel[2]=-8192;
    for(int n=0;n<170;++n) { motion.motion_sampled_us=1000000+n*5000; tracker.sample(motion,false); }
    auto still=tracker.sample(motion,false);
    CHECK(std::abs(still.gyro_x)<0.001f && std::abs(still.gyro_y)<0.001f && std::abs(still.gyro_z)<0.001f);
    // A one-second turn arrives immediately, including the first and last
    // sample. No smoothing tail; a held gameplay turn does not become bias.
    motion.gyro[1]+=10898;
    motion.motion_sampled_us+=5000;
    CHECK(std::abs(tracker.sample(motion,false).gyro_x-1.5707f)<0.002f);
    for(int n=0;n<220;++n) { motion.motion_sampled_us+=5000; tracker.sample(motion,false); }
    CHECK(std::abs(tracker.sample(motion,false).gyro_x-1.5707f)<0.002f);
    motion.gyro[1]-=10898; motion.motion_sampled_us+=5000;
    CHECK(std::abs(tracker.sample(motion,false).gyro_x)<0.001f);
    motion.motion_calibration[0]=INT32_MIN; CHECK(!gamepad_motion(motion).present);
    motion.motion_calibration_valid=0; CHECK(!gamepad_motion(motion).present);
    return test::finish("gamepad wire");
}
