#pragma once

#include <algorithm>
#include <cmath>
#include <string>

#include "render/quad_renderer.hpp"
#include "render/text_renderer.hpp"
#include "ui/list_touch.hpp"

namespace ds {

// One place for the colours and metrics the menus share, so screens stay
// visually consistent as more of them get added.
struct UiTheme {
    Color background{0.05f, 0.06f, 0.09f, 1.0f};
    Color scrim{0.0f, 0.0f, 0.0f, 0.72f};
    Color panel{0.10f, 0.12f, 0.17f, 1.0f};
    Color panel_focused{0.16f, 0.21f, 0.30f, 1.0f};
    Color accent{0.36f, 0.72f, 1.0f, 1.0f};
    Color text{0.92f, 0.94f, 0.97f, 1.0f};
    Color text_dim{0.60f, 0.65f, 0.74f, 1.0f};
    Color danger{1.0f, 0.45f, 0.40f, 1.0f};
    Color warning{1.0f, 0.78f, 0.35f, 1.0f};
    Color success{0.45f, 0.85f, 0.55f, 1.0f};

    // Screen swatches used in layout previews.
    Color top_screen{0.24f, 0.47f, 0.85f, 1.0f};
    Color bottom_screen{0.90f, 0.60f, 0.22f, 1.0f};

    // Text scales are derived from the output height so the UI is readable on a
    // 7" Deck panel and on a 4K TV without separate layouts.
    //
    // From the height, that is, of a screen at least 4:3 wide. A window taller
    // than that -- a phone held upright, the iPhone Duo's inner display, which
    // hands an app a portrait window whatever it asks for -- is sized as if it
    // were the 4:3 screen its width allows. Going by the height alone, an
    // upright phone got letters sized for a screen twice as wide as the one it
    // has, and the quick menu's words ran off the left-hand edge.
    static float base_scale(float output_width, float output_height) {
        const float height = output_width > 0.0f
                                 ? std::min(output_height, output_width * 0.75f)
                                 : output_height;
        const float scale = height / 320.0f;
        return scale < 1.0f ? 1.0f : scale;
    }
};

// How solid the layout in use is drawn when the cursor is somewhere else. Light
// enough for the black text it carries to stay readable over a blurred game,
// which is what rules out going much below this.
constexpr float kSelectedTileOpacity = 0.75f;

// The theme, its accent the player's own where they have chosen one -- see
// set_ui_accent().
inline UiTheme& mutable_ui_theme() {
    static UiTheme theme;
    return theme;
}
inline const UiTheme& ui_theme() { return mutable_ui_theme(); }

// The cursor ring's two ends, which follow the accent: see set_ui_accent().
// A slight gradient across the ring, as the GamePad's keyboard draws its
// key's: the accent lightened a little on the left, running into the accent
// itself on the right.
struct AccentRing {
    Color left;
    Color right;
};
inline AccentRing accent_ring_for(const Color& accent) {
    constexpr float kLighten = 0.28f;
    const Color solid{accent.r, accent.g, accent.b, 1.0f};
    const Color bright{solid.r + (1.0f - solid.r) * kLighten, solid.g + (1.0f - solid.g) * kLighten,
                       solid.b + (1.0f - solid.b) * kLighten, 1.0f};
    return AccentRing{bright, solid};
}
inline AccentRing& accent_ring() {
    static AccentRing ring = accent_ring_for(UiTheme().accent);
    return ring;
}

// The accent everything is drawn in -- the cursor's ring, a chosen tab's
// words, a switch turned on -- made the player's favorite color, exactly as
// the DS shows it; the cursor's ring runs into it from a lighter shade.
inline void set_ui_accent(const Color& color) {
    const Color solid{color.r, color.g, color.b, 1.0f};
    mutable_ui_theme().accent = solid;
    accent_ring() = accent_ring_for(solid);
}
// Back to the app's own blue.
inline void reset_ui_accent() {
    mutable_ui_theme().accent = UiTheme().accent;
    accent_ring() = accent_ring_for(UiTheme().accent);
}

// How thick a menu's outlines are: two pixels at the size the design was drawn
// at, scaled with everything else so a 4K panel does not get a hairline.
inline float menu_border(float scale) { return std::max(2.0f, std::round(scale * 0.6f)); }

// How tall a line in a list is, given the height of a line of its text: room
// round the words, the way the menus were drawn in the design, rather than a
// box just big enough for them. Two-line rows -- a title with a line under it
// -- are taller. As tall as a Switch 2's System Settings rows, a ninth of
// the screen at 1080p, and so easy to tap.
inline float menu_row_height(float line) { return std::round(line * 4.2f); }
inline float menu_two_line_row_height(float line) { return std::round(line * 5.6f); }
// The space between two rows -- roomy as they are, they need little.
inline float menu_row_gap(float line) { return std::round(line * 0.15f); }
// The quick menu's sections, square-cornered down its left as a Switch's
// own game menus set them: shorter than a list's rows, with more between
// them. They must all fit down the screen without scrolling, so where there
// are many they give up some of that -- see
// LayoutPicker::compute_menu_geometry().
inline float quick_menu_section_height(float line) { return std::round(line * 2.7f); }
inline float quick_menu_section_gap(float line) { return std::round(line * 0.7f); }
// Inside a row before its words start: as far in as a Switch's are from the
// ring round the row under the cursor.
inline float menu_row_pad(float line) { return std::round(line * 1.4f); }

// The cursor's ring: a lighter shade of the accent running across the row
// into the accent itself -- see accent_ring_for().
inline Color menu_ring_left() { return accent_ring().left; }
inline Color menu_ring_right() { return accent_ring().right; }

// Where the cursor's ring round `rect` is drawn this frame: there, but
// while it is bumping -- see start_menu_bump(). Whatever draws a rounded
// ring for the cursor draws it here, and so says one is up.
inline PixelRect bumped_cursor_ring(const PixelRect& rect, float scale) {
    note_cursor_ring_drawn();
    float dx = 0.0f;
    float dy = 0.0f;
    menu_bump_offset(TextRenderer::line_height(scale), dx, dy);
    return PixelRect{rect.x + dx, rect.y + dy, rect.w, rect.h};
}

// The cursor's ring and the faint fill inside it, round `rect`. Not
// `bumps` where a direction moves something other than the cursor -- a
// Touch Point being placed -- so that one moving nothing is not a bump.
inline void draw_menu_cursor(QuadRenderer& quads, const PixelRect& at, float radius, float scale,
                             bool bumps = true) {
    const PixelRect rect = bumps ? bumped_cursor_ring(at, scale) : at;
    const float ring = std::max(2.0f, std::round(scale * 1.5f));
    quads.draw_rounded_ring(rect, radius, rect.w + rect.h, Color{1.0f, 1.0f, 1.0f, 0.07f},
                            Color{1.0f, 1.0f, 1.0f, 0.07f});
    quads.draw_rounded_ring(rect, radius, ring, menu_ring_left(), menu_ring_right());
}

// What a Switch fills a row, a popup's button or a dropdown's choice with
// while a finger is held on it, and only then -- the cursor is a ring: a
// wash of the accent, dark enough that the words on it still read.
inline Color menu_highlight_fill() {
    const Color& accent = ui_theme().accent;
    return Color{accent.r, accent.g, accent.b, 0.32f};
}

// The thin rule a Switch's own lists set between their rows: white, faint,
// so it sits as well on a game behind the menu as on the plain ground.
inline Color menu_row_rule_color() { return Color{1.0f, 1.0f, 1.0f, 0.16f}; }

// A line in a list -- the launcher, the settings, the file browser, Data
// Management. Each has a thin rule above it, as a Switch's lists do, halfway
// into the gap to the one before and a little in from the ends -- and the
// `last` one below too. Each row draws only the rule above it, so the one
// between two rows is never drawn twice, which would show twice as bright.
//
// The one under the cursor is ringed, the way a Switch's own menus ring it,
// with whatever is behind it still showing through -- the ring where its
// rules would be, in place of them: its own, and the one above the row after
// it, which says so with `after_focused`. Only while the cursor is drawn
// at all -- see menu_cursor_shown(). A row a finger is held on is filled
// instead, out to the same edges -- see pointer_holding().
inline float menu_row_reach(float scale) {
    const float half_gap = std::floor(menu_row_gap(TextRenderer::line_height(scale)) * 0.5f);
    return half_gap + std::ceil(std::max(1.0f, std::round(scale * 0.4f)) * 0.5f);
}
// `clip`, let out on the side the cursor's ring is bumping towards by as far
// as it has gone, so a ring pushed past the first or last row -- or a
// choice's past the side of its popup -- is not cut off part way: only ever
// at the end the list cannot go past, so nothing more of it shows there.
inline PixelRect with_bump_room(PixelRect clip, float scale) {
    float dx = 0.0f;
    float dy = 0.0f;
    menu_bump_offset(TextRenderer::line_height(scale), dx, dy);
    // The ring's own width too: it stands a little proud of what it rings.
    const float proud = std::max(3.0f, std::round(scale * 1.6f)) * 1.2f;
    if (dx < 0.0f) {
        clip.x += dx - proud;
        clip.w -= dx - proud;
    } else if (dx > 0.0f) {
        clip.w += dx + proud;
    }
    if (dy < 0.0f) {
        clip.y += dy - proud;
        clip.h -= dy - proud;
    } else if (dy > 0.0f) {
        clip.h += dy + proud;
    }
    return clip;
}

// A list's rows drawn clipped to `area` -- but for the cursor's ring and the
// rules, which lie a little past the first and last rows' edges, so would be
// cut thinner there than everywhere else, and a ring bumping past them.
inline PixelRect menu_list_clip(const PixelRect& area, float scale) {
    const float reach = menu_row_reach(scale);
    return with_bump_room(PixelRect{area.x, area.y - reach, area.w, area.h + reach * 2.0f}, scale);
}
// A row's ring, or its fill while held: out to the rules above and below,
// its edges lying over them, on whole pixels so its top is drawn as thick as
// its bottom.
inline PixelRect menu_row_outline(const PixelRect& rect, float scale) {
    const float reach = menu_row_reach(scale);
    const float top = std::round(rect.y - reach);
    const float bottom = std::round(rect.y + rect.h + reach);
    return PixelRect{rect.x, top, rect.w, bottom - top};
}
inline void draw_menu_held(QuadRenderer& quads, const PixelRect& rect, float scale) {
    const PixelRect fill_rect = menu_row_outline(rect, scale);
    const Color fill = menu_highlight_fill();
    quads.draw_rounded_ring(fill_rect, std::round(scale * 1.5f), fill_rect.w + fill_rect.h, fill, fill);
}
// The row a dropdown was opened from, while it is up: ringed as the cursor
// is, but in the shade a row takes under a finger -- the fill's colour as it
// shows on the plain ground, solid.
inline void draw_menu_opener(QuadRenderer& quads, const PixelRect& rect, float scale) {
    const PixelRect ring = menu_row_outline(rect, scale);
    const Color& ground = ui_theme().background;
    const Color fill = menu_highlight_fill();
    const Color shade{ground.r + (fill.r - ground.r) * fill.a, ground.g + (fill.g - ground.g) * fill.a,
                      ground.b + (fill.b - ground.b) * fill.a, 1.0f};
    quads.draw_rounded_ring(ring, std::round(std::min(ring.h * 0.22f, scale * 3.5f)),
                            std::max(2.0f, std::round(scale * 1.5f)), shade, shade);
}
inline void draw_menu_row(QuadRenderer& quads, const PixelRect& rect, bool focused, float scale,
                          bool last = false, bool after_focused = false) {
    const float line = TextRenderer::line_height(scale);
    const float half_gap = std::floor(menu_row_gap(line) * 0.5f);
    const float thick = std::max(1.0f, std::round(scale * 0.4f));
    focused = cursor_drawn(focused);
    after_focused = cursor_drawn(after_focused);
    if (focused) {
        const PixelRect ring = menu_row_outline(rect, scale);
        draw_menu_cursor(quads, ring, std::round(std::min(ring.h * 0.22f, scale * 3.5f)), scale);
        return;
    }
    if (pointer_holding(rect, true)) draw_menu_held(quads, rect, scale);
    const float inset = std::round(line * 0.5f);
    const PixelRect top{rect.x + inset, std::round(rect.y - half_gap - thick * 0.5f), rect.w - inset * 2.0f, thick};
    const PixelRect bottom{rect.x + inset, std::round(rect.y + rect.h + half_gap - thick * 0.5f),
                           rect.w - inset * 2.0f, thick};
    if (!after_focused) quads.draw_solid(top, menu_row_rule_color());
    if (last) quads.draw_solid(bottom, menu_row_rule_color());
}

// An on/off value: a switch, on at the right in the accent colour, off at the
// left in grey -- ending at `right`, centred on `centre_y`. Returns its width.
inline float draw_toggle(QuadRenderer& quads, float right, float centre_y, bool on, float line) {
    const float height = std::round(line * 1.48f);
    const float width = std::round(height * 1.85f);
    const PixelRect track{std::round(right - width), std::round(centre_y - height * 0.5f), width, height};
    quads.draw_capsule(track, on ? ui_theme().accent : Color{0.36f, 0.38f, 0.43f, 1.0f});
    const float inset = std::max(2.0f, std::round(height * 0.12f));
    const float knob = height - inset * 2.0f;
    const float knob_x = on ? track.x + track.w - inset - knob : track.x + inset;
    quads.draw_capsule(PixelRect{knob_x, track.y + inset, knob, knob}, Color{0.97f, 0.97f, 0.98f, 1.0f});
    return width;
}

// A value along a scale, as a Switch 2 draws one: a thin rounded track, the
// accent up to a round white knob and grey past it -- in `track`, a row's
// width of it, centred on its middle. `at` is how far along, 0 to 1.
// Unavailable, all of it is grey and faint.
inline float menu_slider_knob(float line) { return std::round(line * 1.2f); }
inline PixelRect menu_slider_track(float right, float centre_y, float width, float line) {
    const float height = std::max(3.0f, std::round(line * 0.24f));
    const float knob = menu_slider_knob(line);
    // The knob's half past each end, so it sits inside the width at 0 and 1.
    return PixelRect{std::round(right - width + knob * 0.5f), std::round(centre_y - height * 0.5f),
                     std::round(width - knob), height};
}
inline void draw_menu_slider(QuadRenderer& quads, const PixelRect& track, float at, bool available, float line) {
    at = std::clamp(at, 0.0f, 1.0f);
    const Color grey{0.36f, 0.38f, 0.43f, available ? 1.0f : 0.5f};
    const float knob = menu_slider_knob(line);
    const float knob_centre = std::round(track.x + track.w * at);
    quads.draw_capsule(track, grey);
    if (available && knob_centre > track.x) {
        quads.draw_capsule(PixelRect{track.x, track.y, std::max(track.h, knob_centre - track.x), track.h},
                           ui_theme().accent);
    }
    const PixelRect knob_rect{knob_centre - knob * 0.5f, std::round(track.y + track.h * 0.5f - knob * 0.5f), knob,
                              knob};
    // A faint edge under it, so the white knob stands off a light row.
    const float edge = std::max(1.0f, std::round(line * 0.06f));
    quads.draw_capsule(PixelRect{knob_rect.x - edge, knob_rect.y - edge, knob + edge * 2.0f, knob + edge * 2.0f},
                       Color{0.0f, 0.0f, 0.0f, available ? 0.25f : 0.12f});
    quads.draw_capsule(knob_rect, available ? Color{0.97f, 0.97f, 0.98f, 1.0f} : Color{0.55f, 0.57f, 0.62f, 1.0f});
}

// The cursor on a slider, as a Switch 2 draws it: a ring round the knob,
// hugging it, rather than round the whole row. Hidden as the row's would
// be while a finger is down.
inline void draw_menu_slider_cursor(QuadRenderer& quads, const PixelRect& track, float at, float line, float scale) {
    if (!cursor_drawn(true)) return;
    at = std::clamp(at, 0.0f, 1.0f);
    const float knob = menu_slider_knob(line);
    // Right round the knob, as a Switch 2 rings one: its own width outside
    // the knob's edge, and no gap.
    const float ring = std::round(knob + 2.0f * std::max(2.0f, std::round(scale * 1.5f)));
    const float centre_x = std::round(track.x + track.w * at);
    const float centre_y = track.y + track.h * 0.5f;
    const PixelRect rect{std::round(centre_x - ring * 0.5f), std::round(centre_y - ring * 0.5f), ring, ring};
    draw_menu_cursor(quads, rect, ring * 0.5f, scale);
}

// Whether a value is a switch's: what an on/off row says.
inline bool is_toggle_value(const std::string& value) { return value == "On" || value == "Off"; }

// A page's left-hand list, where a page has two panes and the right shows
// the one chosen on the left -- the Graphics Packs page: the chosen one's
// words in the accent colour, a bar beside it, and the cursor's ring round it
// while the cursor is there.
inline void draw_side_tab(QuadRenderer& quads, const PixelRect& rect, bool chosen, bool focused,
                          float scale) {
    if (focused) draw_menu_row(quads, rect, true, scale);
    else if (pointer_holding(rect, true)) draw_menu_held(quads, rect, scale);
    if (!chosen) return;
    const float bar = std::max(3.0f, std::round(scale * 1.3f));
    const float inset = std::round(rect.h * 0.2f);
    const PixelRect line{rect.x + bar * 1.5f, rect.y + inset, bar, rect.h - inset * 2.0f};
    quads.draw_rounded_ring(line, bar * 0.5f, line.w + line.h, ui_theme().accent, ui_theme().accent);
}



// How wide a scroll bar is, and the one every list that runs past its bottom
// draws at its right-hand edge. Like a Switch 2's menus it is only a rounded
// pill for the part of the list in view, with no track behind it, in
// translucent white so it sits as well on a blurred game as on the plain
// background. `first` and `shown` are fractions of the whole list.
inline float scroll_bar_width(float scale) { return std::max(3.0f, std::round(scale * 2.0f)); }
inline void draw_scroll_bar(QuadRenderer& quads, const PixelRect& list, float first, float shown,
                            float line, float scale) {
    if (shown >= 1.0f) return;
    const float width = scroll_bar_width(scale);
    const float thumb = std::max(line, list.h * shown);
    const float travel = list.h - thumb;
    const float offset = std::clamp(first / (1.0f - shown), 0.0f, 1.0f);
    quads.draw_rounded_rect(PixelRect{list.x + list.w - width, list.y + travel * offset, width, thumb},
                            width * 0.5f, Color{1.0f, 1.0f, 1.0f, 0.3f});
}

// A tile in the quick menu's grid, which is a different job: the tiles are the
// choice itself rather than lines of a list, so each one is outlined and the
// cursor fills its own. The layout actually in use is filled too, but faintly,
// so the menu still says which one the game is drawn in without competing with
// the cursor.
inline void draw_menu_tile(QuadRenderer& quads,
                           const PixelRect& rect,
                           bool focused,
                           bool selected,
                           float scale) {
    const UiTheme& theme = ui_theme();
    if (cursor_drawn(focused)) {
        quads.draw_solid(rect, theme.text);
        return;
    }
    if (selected) {
        Color faint = theme.text;
        faint.a = kSelectedTileOpacity;
        quads.draw_solid(rect, faint);
        return;
    }
    quads.draw_outline(rect, theme.text, menu_border(scale));
}

// What text on a list's row is: the same with the cursor on it or not, the
// ring leaving what is under it showing.
inline const Color& menu_row_text(bool focused) {
    (void)focused;
    return ui_theme().text;
}

// What text on the quick menu's rows is, which flips with the solid fill
// under the cursor.
inline const Color& quick_menu_row_text(bool focused) {
    const UiTheme& theme = ui_theme();
    return focused ? theme.background : theme.text;
}

}  // namespace ds
