#pragma once
#include <string>
#include <vector>
namespace ds::peripheral {
struct FrontCameraCandidate { std::string id; bool front=false,connected=false,suspended=false; };
inline std::size_t select_front_camera(const std::vector<FrontCameraCandidate>& cameras,const std::string& preferred,const std::string& default_front) {
    const auto eligible=[&](std::size_t i){return cameras[i].front && cameras[i].connected && !cameras[i].suspended;};
    for(const auto& wanted:{preferred,default_front}) if(!wanted.empty()) for(std::size_t i=0;i<cameras.size();++i) if(cameras[i].id==wanted && eligible(i)) return i;
    for(std::size_t i=0;i<cameras.size();++i) if(eligible(i)) return i;
    return cameras.size();
}
}
