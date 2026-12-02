#pragma once

#include "util/battery.hpp"

namespace ds {

// When a device's battery is low enough to say so, once per step down, as a
// Switch warns of its own: at 15% left, and again at 5%. Charging, or charged
// back past 20%, starts it over, so the next time it runs down it is said
// again; a battery that goes away -- a device that left -- does too.
class LowBatteryWatch {
public:
    static constexpr int kLow = 15;
    static constexpr int kVeryLow = 5;
    static constexpr int kRecovered = 20;

    // True when this reading is the one to say it on.
    bool update(const BatteryReading& battery) {
        if (!battery.present || battery.charging || battery.percent > kRecovered) {
            warned_at_ = kNone;
            return false;
        }
        if (battery.percent <= kVeryLow && warned_at_ > kVeryLow) {
            warned_at_ = kVeryLow;
            return true;
        }
        if (battery.percent <= kLow && warned_at_ > kLow) {
            warned_at_ = kLow;
            return true;
        }
        return false;
    }

    void reset() { warned_at_ = kNone; }

private:
    static constexpr int kNone = 101;
    int warned_at_ = kNone;
};

}  // namespace ds
