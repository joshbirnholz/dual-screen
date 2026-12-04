#pragma once
#include <algorithm>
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

// The iPhone Duo's front camera is a virtual device made of two physical
// ones, one above each display. Opened as it is, it powers both (the outer
// display's camera light came on while the inner one was in use) and, opened
// before the app is on a display, can stream from the one facing away. So the
// physical camera above the display the app is on is opened instead.
enum class DisplayKind { Unknown, Inner, Outer };
// The inner display is nearly square; the outer one is phone-shaped.
inline DisplayKind classify_display(double width,double height) {
    if(width<=0 || height<=0) return DisplayKind::Unknown;
    const double ratio=std::max(width,height)/std::min(width,height);
    return ratio<1.5?DisplayKind::Inner:DisplayKind::Outer;
}
struct ConstituentCamera { std::string type,name; bool usable=false; };
// The constituent to open in the virtual device's place, or cameras.size()
// to keep the virtual device: on a device without inner/outer cameras, while
// it is not known which display the app is on, or when the camera above that
// display can't be used (the other faces away from the player).
inline std::size_t select_constituent(const std::vector<ConstituentCamera>& cameras,DisplayKind display) {
    const auto is=[](const ConstituentCamera& camera,const char* word){
        return camera.type.find(word)!=std::string::npos || camera.name.find(word)!=std::string::npos;
    };
    if(display==DisplayKind::Unknown) return cameras.size();
    const char* wanted=display==DisplayKind::Inner?"Inner":"Outer";
    for(std::size_t i=0;i<cameras.size();++i) if(cameras[i].usable && is(cameras[i],wanted)) return i;
    return cameras.size();
}
}
