#include "net/peripheral_protocol.hpp"
#include "net/protocol.hpp"
#include "../../wup/nfc_write.h"
namespace ds::net {
namespace {
void put(std::vector<uint8_t>& b,uint32_t n) { for(unsigned i=0;i<4;++i) b.push_back(static_cast<uint8_t>(n>>(8*i))); }
uint32_t get(const uint8_t* b) { return uint32_t(b[0])|uint32_t(b[1])<<8|uint32_t(b[2])<<16|uint32_t(b[3])<<24; }
void wrap(MessageType t,const std::vector<uint8_t>& b,std::vector<uint8_t>& out) {
    // The payload alone, as finish_message() counts it.
    put(out,static_cast<uint32_t>(b.size())); out.push_back(static_cast<uint8_t>(t));
    out.push_back(static_cast<uint8_t>(static_cast<uint16_t>(t)>>8)); out.insert(out.end(),b.begin(),b.end());
}
}
void encode_peripheral_request(const PeripheralRequestMessage& m,std::vector<uint8_t>& out) {
    std::vector<uint8_t> b; put(b,m.generation); b.push_back(m.wanted); put(b,m.nfc_generation); wrap(MessageType::PeripheralRequest,b,out);
}
bool decode_peripheral_request(const uint8_t* b,std::size_t n,PeripheralRequestMessage& out) {
    if(n!=9 || !get(b) || (b[4]&~(PeripheralCamera|PeripheralMicrophone|PeripheralNfc|PeripheralRearCamera)) || ((b[4]&PeripheralRearCamera) && !(b[4]&PeripheralCamera)) || ((b[4]&PeripheralNfc) && !get(b+5))) return false;
    out={get(b),b[4],get(b+5)}; return true;
}
void encode_peripheral_data(const PeripheralDataMessage& m,std::vector<uint8_t>& out) {
    std::vector<uint8_t> b; put(b,m.generation); b.push_back(static_cast<uint8_t>(m.kind)); b.push_back(m.flags);
    put(b,m.sequence); b.insert(b.end(),m.bytes.begin(),m.bytes.end()); wrap(MessageType::PeripheralData,b,out);
}
bool decode_peripheral_data(const uint8_t* b,std::size_t n,PeripheralDataMessage& out) {
    if(n<10 || n>10+kCameraFrameBytes || !get(b)) return false;
    const auto kind=static_cast<PeripheralKind>(b[4]); const auto flags=b[5]; const std::size_t count=n-10;
    switch(kind) {
        case PeripheralKind::Camera: if(flags>1 || count<5 || count>kCameraFrameBytes) return false; break;
        case PeripheralKind::Microphone: if(flags || !count || count>6400 || count%2) return false; break;
        case PeripheralKind::NfcTag: if(flags || count!=DSWN_BYTES) return false; break;
        case PeripheralKind::State:
            if(count!=1 || (flags!=1 && flags!=2 && flags!=4 && flags!=8) || b[10]>4) return false; break;
        case PeripheralKind::NfcWriteResult: if(count || flags>DSWN_WRITE_CANCELLED) return false; break;
        default: return false;
    }
    out.generation=get(b); out.kind=kind; out.flags=flags; out.sequence=get(b+6);
    out.bytes.assign(b+10,b+n); return true;
}
void encode_peripheral_write(const PeripheralWriteMessage& m,std::vector<uint8_t>& out) {
    std::vector<uint8_t> b; put(b,m.id);
    if(m.id) { b.insert(b.end(),m.before.begin(),m.before.end()); b.insert(b.end(),m.after.begin(),m.after.end()); }
    wrap(MessageType::PeripheralWrite,b,out);
}
bool decode_peripheral_write(const uint8_t* b,std::size_t n,PeripheralWriteMessage& out) {
    if(n<4 || (get(b)?n!=4+2*DSWN_BYTES:n!=4)) return false;
    if(get(b) && !dswn_write_allowed(b+4,b+4+DSWN_BYTES)) return false;
    out.id=get(b); out.local_epoch=0; out.before.clear(); out.after.clear();
    if(out.id) { out.before.assign(b+4,b+4+DSWN_BYTES); out.after.assign(b+4+DSWN_BYTES,b+n); }
    return true;
}
}
