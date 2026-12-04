#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ds::net {
enum PeripheralCapability : uint32_t {
    PeripheralCamera=1u, PeripheralMicrophone=2u, PeripheralNfc=4u, PeripheralNfcWrite=8u,
    // With PeripheralCamera: select the rear lens instead of the front.
    PeripheralRearCamera=16u
};
constexpr uint32_t kPeripheralCapabilities=31u;
constexpr std::size_t kCameraFrameBytes=100000; // Cemu's existing shared slot bound.
constexpr uint32_t kPeripheralMicrophoneRate=32000;
enum class PeripheralKind : uint8_t { Camera=1, Microphone=2, NfcTag=3, State=4, NfcWriteResult=5 };
enum class PeripheralState : uint8_t { Unavailable=0, Active=1, Denied=2, Interrupted=3, Failed=4 };
struct PeripheralRequestMessage { uint32_t generation=0; uint8_t wanted=0; uint32_t nfc_generation=0; };
struct PeripheralDataMessage {
    uint32_t generation=0,sequence=0;
    PeripheralKind kind=PeripheralKind::State;
    uint8_t flags=0; // Camera: keyframe. State: capability. Write result: DSWN_WRITE_*.
    std::vector<uint8_t> bytes;
};
struct PeripheralWriteMessage { uint32_t id=0; std::vector<uint8_t> before,after; uint64_t local_epoch=0; };
void encode_peripheral_request(const PeripheralRequestMessage&,std::vector<uint8_t>&);
void encode_peripheral_data(const PeripheralDataMessage&,std::vector<uint8_t>&);
void encode_peripheral_write(const PeripheralWriteMessage&,std::vector<uint8_t>&);
bool decode_peripheral_request(const uint8_t*,std::size_t,PeripheralRequestMessage&);
bool decode_peripheral_data(const uint8_t*,std::size_t,PeripheralDataMessage&);
bool decode_peripheral_write(const uint8_t*,std::size_t,PeripheralWriteMessage&);
}
