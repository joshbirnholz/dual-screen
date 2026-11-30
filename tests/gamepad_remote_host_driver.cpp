#include "net/launch_service.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>
#include <unistd.h>
using namespace ds; using namespace ds::net;
int main() {
    const auto dir=std::filesystem::temp_directory_path() /
        ("dualscreen-gamepad-remote-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if(!std::filesystem::create_directory(dir)) return 1;
    const std::string record_path=(dir/"pairing.json").string();
    RemoteStartRecord record(record_path);
    const std::string token=record.grant("GamePad test");
    std::atomic<bool> launched{false};
    LaunchService::Config config;
    config.name="Remote Test PC"; config.kind="pc"; config.record_path=record_path;
    config.games=[] {
        LaunchableGame game; game.id="file:/"+std::string(300,'a'); game.last_played=1000; game.title="Test \"Game\""; game.system="ds";
        std::vector<LaunchableGame> games;
        for(int i=0;i<500;++i) { LaunchableGame other; other.id="steam:"+std::to_string(i); other.title="Older game "+std::to_string(i); other.system="ds"; games.push_back(other); }
        games.push_back(game); return games;
    };
    config.launch=[&](const LaunchableGame& game,std::string*) { launched=game.id=="file:/"+std::string(300,'a'); return launched.load(); };
    config.icon=[](const LaunchableGame&,int& width,int& height,std::vector<uint8_t>& pixels) {
        width=height=2; pixels={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255}; return true;
    };
    LaunchService service(config); std::string error;
    if(!service.start(&error)) { std::cerr<<error<<'\n'; return 1; }
    std::cout<<"PAIRED "<<record.host_id()<<' '<<token<<std::endl;
    const auto begin=std::chrono::steady_clock::now();
    while(!launched && std::chrono::steady_clock::now()-begin<std::chrono::seconds(8)) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    if(launched) std::this_thread::sleep_for(std::chrono::milliseconds(500));
    service.stop(); std::filesystem::remove_all(dir);
    return launched?0:1;
}
