#pragma once
#include "core/external_frame_link.hpp"
#include "input/ds_input.hpp"
namespace ds {
inline ExternalInput to_external_input(const DsInputState& state) {
    // A pair per row: this app's name for a control, and the GamePad's. Written
    // as data so that adding a button is adding a line, and so that nothing is
    // silently left out -- the static_assert below is what says so.
    static const struct {
        DsButton from;
        ExternalButton to;
    } kButtons[] = {
        {DsButton::A, ExternalButton::A},
        {DsButton::B, ExternalButton::B},
        {DsButton::X, ExternalButton::X},
        {DsButton::Y, ExternalButton::Y},
        {DsButton::L, ExternalButton::L},
        {DsButton::R, ExternalButton::R},
        {DsButton::Zl, ExternalButton::Zl},
        {DsButton::Zr, ExternalButton::Zr},
        {DsButton::Start, ExternalButton::Plus},
        {DsButton::Select, ExternalButton::Minus},
        {DsButton::Up, ExternalButton::Up},
        {DsButton::Down, ExternalButton::Down},
        {DsButton::Left, ExternalButton::Left},
        {DsButton::Right, ExternalButton::Right},
        {DsButton::LeftStick, ExternalButton::LeftStick},
        {DsButton::RightStick, ExternalButton::RightStick},
    };
    static_assert(sizeof(kButtons) / sizeof(kButtons[0]) ==
                      static_cast<std::size_t>(DsButton::Count),
                  "a button was added without saying what it is on a GamePad");

    ExternalInput input;
    for (const auto& pair : kButtons) {
        input.set(pair.to, state.pressed(pair.from));
    }
    input.left_x = state.circle_x;
    input.left_y = state.circle_y;
    input.right_x = state.c_stick_x;
    input.right_y = state.c_stick_y;
    input.touching = state.touching;
    // Straight across, unconverted: DsMotionState and ExternalMotion are the
    // same readings in the same units and axes on purpose, so that the one
    // place they are interpreted is the producer's own sensor fusion.
    input.motion.present = state.motion.present;
    input.motion.gyro_x = state.motion.gyro_x;
    input.motion.gyro_y = state.motion.gyro_y;
    input.motion.gyro_z = state.motion.gyro_z;
    input.motion.accel_x = state.motion.accel_x;
    input.motion.accel_y = state.motion.accel_y;
    input.motion.accel_z = state.motion.accel_z;
    input.motion.sampled_us = state.motion.sampled_us;
    // Already in the touch screen's own pixels -- see DsInputState -- which for
    // this console is the GamePad's.
    input.touch_x = static_cast<uint16_t>(state.touch_x < 0 ? 0 : state.touch_x);
    input.touch_y = static_cast<uint16_t>(state.touch_y < 0 ? 0 : state.touch_y);
    return input;
}

}
