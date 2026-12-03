#pragma once
#include <atomic>
#include <functional>
#include <vector>
#include "../../wup/nfc_write.h"

namespace ds::peripheral {
// Raw ISO14443-A exchanges. Platform APIs own RF discovery and their system UI.
using TagExchange=std::function<int(const uint8_t*,std::size_t,uint8_t*,std::size_t)>;
bool read_amiibo(const TagExchange& exchange,std::vector<uint8_t>& dump);
int write_amiibo(const TagExchange& exchange,const std::vector<uint8_t>& uid,
                 const std::vector<uint8_t>& before,const std::vector<uint8_t>& after,
                 std::atomic<bool>& authentication_blocked,const std::function<bool()>& cancelled);
}
