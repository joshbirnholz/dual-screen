#pragma once

#include <algorithm>
#include <cmath>

#include "render/quad_renderer.hpp"
#include "ui/ui_theme.hpp"
#include "util/battery.hpp"

namespace ds {

// The battery as a Switch's HOME menu draws it, with as much of it filled as
// is left: green while charging, red once it is low. `line` is the text's
// line height beside it; `right` is where its nub ends, and it is centred on
// `centre_y`.
//
// Rounded all over and drawn as fills, not lines: the body a faint white, the
// charge a solid one inside it. An outline would need its middle cut out of
// whatever is behind it, which is often the blurred game.
inline float battery_icon_width(float line) {
    return std::round(line * 1.5f) + std::max(2.0f, std::round(line * 0.1f)) +
           std::max(1.0f, std::round(line * 0.04f));
}

inline void draw_battery_icon(QuadRenderer& quads, const BatteryReading& battery, float right, float centre_y,
                              float line) {
    const UiTheme& theme = ui_theme();
    const float body_w = std::round(line * 1.5f);
    const float body_h = std::round(line * 0.74f);
    const float nub_w = std::max(2.0f, std::round(line * 0.1f));
    const float nub_gap = std::max(1.0f, std::round(line * 0.04f));
    const PixelRect body{std::round(right - nub_w - nub_gap - body_w),
                         std::round(centre_y - body_h * 0.5f), body_w, body_h};
    Color shell = theme.text;
    shell.a = 0.35f;
    quads.draw_rounded_rect(body, body_h * 0.3f, shell);
    const float nub_h = std::round(body_h * 0.4f);
    quads.draw_rounded_rect(PixelRect{body.x + body.w + nub_gap, std::round(centre_y - nub_h * 0.5f),
                                      nub_w, nub_h},
                            nub_w * 0.5f, shell);
    const float inset = std::max(1.5f, std::round(body_h * 0.14f));
    const float room = body.w - inset * 2.0f;
    const float filled = std::max(body_h * 0.2f, room * battery.percent / 100.0f);
    const Color& fill = battery.charging          ? theme.success
                        : battery.percent <= 15   ? theme.danger
                                                  : theme.text;
    const float fill_h = body.h - inset * 2.0f;
    quads.draw_rounded_rect(PixelRect{body.x + inset, body.y + inset, std::round(filled), fill_h},
                            fill_h * 0.3f, fill);
}

}  // namespace ds
