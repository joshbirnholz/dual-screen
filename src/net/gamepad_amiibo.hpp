#pragma once
#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>
#include "config/paths.hpp"
#include "core/amiibo_dump.hpp"
#include "../../wup/nfc_write.h"
#include <zlib.h>
namespace ds::net {
// Cemu's existing scan path reads a file and may write emulated game data back
// to it. Keep a distinct PC copy of each physical presentation; never replace
// an earlier scan's game data. Physical saves use the separate verified path.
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

inline std::string gamepad_amiibo_uid(const std::vector<uint8_t>& bytes) {
    static const char hex[]="0123456789abcdef"; std::string uid;
    if(bytes.size()!=532) return uid;
    for(unsigned offset:{0u,1u,2u,4u,5u,6u,7u}) { uid+=hex[bytes[offset]>>4]; uid+=hex[bytes[offset]&15]; }
    return uid;
}
inline std::string gamepad_write_journal_path(const std::string& root,const std::vector<uint8_t>& bytes) {
    return path_join(path_join(path_join(path_join(root,"amiibo"),"gamepad"),"pending"),gamepad_amiibo_uid(bytes)+".write");
}
// 0 missing, 1 valid, -1 damaged/incompatible. No untrusted path comes from a tag.
inline int load_gamepad_write_journal(const std::string& root,const std::vector<uint8_t>& tag,
                                     std::vector<uint8_t>& before,std::vector<uint8_t>& after,std::string& path,std::string* error) {
    path=gamepad_write_journal_path(root,tag);
    if(!file_exists(path)) return 0;
    std::vector<uint8_t> bytes;
    if(!read_file(path,bytes,error) || bytes.size()!=1076 || std::memcmp(bytes.data(),"DSAW\1\0\0\0",8)) {
        if(error) *error="The pending amiibo save couldn't be read. Its PC backup is still kept."; return -1;
    }
    uint32_t got=0; for(int i=0;i<4;++i) got|=static_cast<uint32_t>(bytes[1072+i])<<(8*i);
    const uint32_t crc=static_cast<uint32_t>(crc32(0,bytes.data(),1072));
    before.assign(bytes.begin()+8,bytes.begin()+540); after.assign(bytes.begin()+540,bytes.begin()+1072);
    if(got!=crc || !dswn_write_allowed(before.data(),after.data()) || gamepad_amiibo_uid(before)!=gamepad_amiibo_uid(tag)) {
        if(error) *error="The pending amiibo save couldn't be verified. Its PC backup is still kept."; return -1;
    }
    return 1;
}
inline bool save_gamepad_write_journal(const std::string& root,const std::vector<uint8_t>& before,
                                      const std::vector<uint8_t>& after,std::string& path,std::string* error) {
    if(before.size()!=532 || after.size()!=532 || !dswn_write_allowed(before.data(),after.data())) {
        if(error) *error="The amiibo identity or protected data changed; nothing will be written."; return false;
    }
    std::vector<uint8_t> old_before,old_after; std::string old_path;
    int existing=load_gamepad_write_journal(root,before,old_before,old_after,old_path,error);
    if(existing<0) return false;
    if(existing && !(old_after==before || (old_before==before && old_after==after))) {
        if(error) *error="A previous amiibo save is still pending. Hold the same figure to finish it first."; return false;
    }
    const auto directory=path_join(path_join(path_join(root,"amiibo"),"gamepad"),"pending");
    if(!ensure_directory(directory)) { if(error) *error="The amiibo save backup couldn't be kept on the PC."; return false; }
    std::vector<uint8_t> bytes{'D','S','A','W',1,0,0,0};
    bytes.insert(bytes.end(),before.begin(),before.end()); bytes.insert(bytes.end(),after.begin(),after.end());
    uint32_t crc=static_cast<uint32_t>(crc32(0,bytes.data(),static_cast<uInt>(bytes.size())));
    for(int i=0;i<4;++i) bytes.push_back(static_cast<uint8_t>(crc>>(8*i)));
    path=gamepad_write_journal_path(root,before); return write_file_atomically(path,bytes.data(),bytes.size(),error);
}
} // namespace ds::net
