#pragma once
#include <atomic>
#include <chrono>
#include <string>
#include <vector>
#include "config/paths.hpp"
#include "core/amiibo_dump.hpp"
namespace ds::net {
// Cemu's existing scan path reads a file and may write emulated game data back
// to it. Keep a distinct PC copy of each physical presentation; never replace
// an earlier scan's game data or write anything back to the physical figure.
inline bool save_gamepad_amiibo(const std::string& data_root,const std::vector<uint8_t>& tag,
                               std::string& path,std::string* error) {
    path.clear();
    if(tag.size()!=532 || !is_amiibo_dump(tag)) {
        if(error) *error="That figure isn't an amiibo.";
        return false;
    }
    const std::string directory=path_join(path_join(data_root,"amiibo"),"gamepad");
    if(!ensure_directory(directory)) { if(error) *error="The scanned amiibo couldn't be saved on this computer."; return false; }
    static std::atomic<unsigned> serial{0};
    const auto time=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    static const char hex[]="0123456789abcdef"; std::string uid;
    for(unsigned offset:{0u,1u,2u,4u,5u,6u,7u}) { uid+=hex[tag[offset]>>4]; uid+=hex[tag[offset]&15]; }
    const std::string file=path_join(directory,uid+"-"+std::to_string(time)+"-"+std::to_string(serial++)+".bin");
    if(!write_file_atomically(file,tag.data(),tag.size(),error)) return false;
    path=file; return true;
}
} // namespace ds::net
