#include "peripheral/amiibo_io.hpp"
#include <algorithm>
namespace ds::peripheral {
bool read_amiibo(const TagExchange& exchange,std::vector<uint8_t>& dump) {
    dump.clear(); uint8_t command[2]={0x60,0},reply[32];
    if(exchange(command,1,reply,sizeof reply)!=8 || reply[1]!=4 || reply[6]!=0x11) return false;
    std::vector<uint8_t> data(DSWN_BYTES);
    for(unsigned page=0;page<133;page+=4) {
        command[0]=0x30; command[1]=static_cast<uint8_t>(page);
        if(exchange(command,2,reply,sizeof reply)!=16) return false;
        const unsigned n=std::min(16u,DSWN_BYTES-page*4u);
        std::copy(reply,reply+n,data.begin()+page*4u);
    }
    if(!dswn_standard(data.data())) return false;
    dump=std::move(data); return true;
}
int write_amiibo(const TagExchange& exchange,const std::vector<uint8_t>& uid,
                 const std::vector<uint8_t>& before,const std::vector<uint8_t>& after,
                 std::atomic<bool>& blocked,const std::function<bool()>& cancelled) {
    if(before.size()!=DSWN_BYTES || after.size()!=DSWN_BYTES || !dswn_write_allowed(before.data(),after.data())) return DSWN_WRITE_CHANGED;
    uint8_t expected[7]; dswn_uid(before.data(),expected);
    if(uid.size()!=7 || !std::equal(uid.begin(),uid.end(),expected)) return DSWN_WRITE_WRONG_TAG;
    if(cancelled()) return DSWN_WRITE_CANCELLED;
    std::vector<uint8_t> current;
    if(!read_amiibo(exchange,current)) return DSWN_WRITE_FAILED;
    if(!dswn_write_resumable(before.data(),after.data(),current.data())) return DSWN_WRITE_CHANGED;
    if(current==after) return DSWN_WRITE_VERIFIED;
    if(blocked.load()) return DSWN_WRITE_AUTH_FAILED;
    if(cancelled()) return DSWN_WRITE_CANCELLED;
    uint8_t auth[5],reply[32]; dswn_password(expected,auth);
    if(exchange(auth,sizeof auth,reply,sizeof reply)!=2) { blocked=true; return DSWN_WRITE_AUTH_FAILED; }
    for(unsigned i=0;i<107;++i) {
        if(cancelled()) return DSWN_WRITE_CANCELLED;
        const unsigned page=dswn_write_page(i);
        if(!dswn_writable(page)) return DSWN_WRITE_CHANGED;
        if(std::equal(current.begin()+page*4,current.begin()+page*4+4,after.begin()+page*4)) continue;
        uint8_t command[6]={0xa2,static_cast<uint8_t>(page),0,0,0,0};
        std::copy(after.begin()+page*4,after.begin()+page*4+4,command+2);
        if(exchange(command,sizeof command,reply,sizeof reply)!=1 || (reply[0]&15)!=10) return DSWN_WRITE_FAILED;
        command[0]=0x30;
        if(exchange(command,2,reply,sizeof reply)!=16 || !std::equal(reply,reply+4,after.begin()+page*4)) return DSWN_WRITE_FAILED;
    }
    if(cancelled()) return DSWN_WRITE_CANCELLED;
    return read_amiibo(exchange,current) && current==after?DSWN_WRITE_VERIFIED:DSWN_WRITE_FAILED;
}
}
