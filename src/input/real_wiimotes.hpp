#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/external_frame_link.hpp"
#include "input/raw_pad_state.hpp"

namespace ds {

// Real Wii Remotes, paired with the computer over Bluetooth.
//
// In a Wii U game they are Cemu's: it reads them itself -- pointer, MotionPlus,
// Nunchuk and all -- and tells this app which are connected and what they
// press (see kExternalFeatureRealWiimotes). Everywhere else this app reads
// them itself, for their buttons alone, so they move its menus. Either way
// each one is a pad of this device's, read by place like any pad without
// Steam Input, and lined up with every other controller in a Wii U game's
// Controls; the players that real ones are in are told back to Cemu.
//
// SDL and Steam are kept off them -- see apply_controller_hints() -- because
// whatever opens one sets what it reports, and two readers setting it at once
// leave neither reading it.

// The ids they are given as pads, clear of SDL's, the touch controller's and
// a browser's.
inline constexpr uint32_t kRealWiimotePadIdBase = 0x7D000000u;
inline uint32_t real_wiimote_pad_id(uint32_t wiimote) { return kRealWiimotePadIdBase + (wiimote & 0xFFFFFFu); }
inline bool is_real_wiimote_pad_id(uint32_t id) {
    return id >= kRealWiimotePadIdBase && id < kRealWiimotePadIdBase + 0x1000000u;
}
inline uint32_t real_wiimote_of_pad(uint32_t id) { return id - kRealWiimotePadIdBase; }

// A remote's buttons as a pad's, by place, held upright: A the east button,
// which says yes; B, underneath, the south one, which says no; 1 west and 2
// north; + Start, - Back, HOME the guide button; a Nunchuk's C the left
// shoulder, Z the left trigger and its stick the left stick.
RawPadState real_wiimote_raw(const ExternalRealWiimote& wiimote);

// What it is called in Controls: "Wii Remote", "Wii Remote + Nunchuk".
std::string real_wiimote_name(const ExternalRealWiimote& wiimote);

// The buttons in a remote's report -- the two bytes after the report's id in
// every report that carries them -- as ExternalButton bits. False for a
// report that does not carry them.
bool real_wiimote_report_buttons(const uint8_t* report, std::size_t size, uint32_t& buttons);

// This app's own reading of them, for while Cemu is not: their buttons only.
// Opened and closed as it is wanted, so Cemu can have them in a game.
class RealWiimoteReader {
public:
    RealWiimoteReader();
    ~RealWiimoteReader();
    RealWiimoteReader(const RealWiimoteReader&) = delete;
    RealWiimoteReader& operator=(const RealWiimoteReader&) = delete;

    // Once a frame. `wanted` false lets go of every remote, at once.
    void update(bool wanted);
    // Every remote connected and read, as of the last update().
    const std::vector<ExternalRealWiimote>& wiimotes() const { return wiimotes_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::vector<ExternalRealWiimote> wiimotes_;
};

}  // namespace ds
