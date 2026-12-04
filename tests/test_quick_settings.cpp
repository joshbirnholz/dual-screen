#include "test_support.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "core/system.hpp"
#include "layout/layout_registry.hpp"
#include "render/button_glyphs.hpp"
#include "ui/choice_popup.hpp"
#include "ui/layout_picker.hpp"
#include "ui/list_touch.hpp"
#include "ui/menu_actions.hpp"
#include "ui/notice_popup.hpp"
#include "ui/settings_screen.hpp"

using namespace ds;

namespace {

constexpr float kWidth = 1280.0f;
constexpr float kHeight = 800.0f;

// A tap, the way the menu receives one: it acts on the release.
// A finger that came down and lifted in the same place, which is what a tap is.
PointerEvent tap(float x, float y) {
    PointerEvent pointer;
    pointer.x = x;
    pointer.y = y;
    pointer.press_x = x;
    pointer.press_y = y;
    pointer.released = true;
    pointer.normalized = false;
    return pointer;
}

// Two taps in the same place: the first highlights what is there and the
// second chooses it, which is what choosing something with a finger takes.
std::vector<PointerEvent> choose_at(float x, float y) { return {tap(x, y), tap(x, y)}; }

// An option with several values opens them in a popup rather than stepping:
// this chooses the one after the value in effect (or before, at the end of
// the list), which is a change, and gives what that asked for. Anything
// else is handed back as it was.
LayoutPickerResult through_popup(LayoutPicker& picker, const LayoutPickerResult& result) {
    if (picker.confirmation() != MenuConfirm::Choice) return result;
    const int before = picker.confirm_focus_wire();
    picker.update({UiAction::Down}, {}, kWidth, kHeight);
    if (picker.confirm_focus_wire() == before) picker.update({UiAction::Up}, {}, kWidth, kHeight);
    return picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
}

// One that came down somewhere else and lifted here.
PointerEvent slide_onto(float from_x, float from_y, float to_x, float to_y) {
    PointerEvent pointer = tap(to_x, to_y);
    pointer.press_x = from_x;
    pointer.press_y = from_y;
    return pointer;
}

// The menu, opened and with the cursor on one of the sections down its left,
// so what that section shows on the right is there to be tapped. A menu opens
// on Continue; the layouts are under Screen Layout and everything that is a
// setting under Options.
void open_on(LayoutPicker& picker, const LayoutPickerState& state, MenuSection section) {
    picker.open(state);
    picker.set_focus(LayoutPicker::focus_of(section));
}

// Every layout a tap can actually reach on this console's menu. The tiles are
// the picker's own business, so this finds them by touching the whole menu
// rather than by being told where they are -- which is also how it notices a
// tile that stopped being reachable.
std::vector<std::string> layouts_offered_for(const LayoutRegistry& registry,
                                             SystemId system,
                                             const SystemScreens& screens) {
    std::vector<std::string> found;
    // Twice, from two different starting layouts: a tap on the tile already in
    // use changes nothing, so one sweep can never see the layout it began on.
    // Neither has to actually be offered on this console -- opening on one
    // that is not just means focus lands on the first tile instead.
    for (const char* opened_on : {"upper_focus", "vertical"}) {
        LayoutPickerState state;
        state.layout_id = opened_on;
        for (float y = 4.0f; y < kHeight; y += 8.0f) {
            for (float x = 4.0f; x < kWidth; x += 8.0f) {
                LayoutPicker picker(registry);
                picker.set_screens(screens, system);
                open_on(picker, state, MenuSection::Layout);
                const LayoutPickerResult result = picker.update({}, choose_at(x, y), kWidth, kHeight);
                if (!result.selection_changed) continue;
                const std::string& id = picker.selected_layout_id();
                if (std::find(found.begin(), found.end(), id) == found.end()) {
                    found.push_back(id);
                }
            }
        }
    }
    return found;
}

// Taps every point on a coarse grid over the menu and reports how many of them
// asked for a different render scale. The footer's rectangles are the picker's
// own business, so this finds the button rather than being told where it is --
// which also means it notices a button that stopped being reachable.
int taps_that_cycle_the_scale(const LayoutRegistry& registry, const LayoutPickerState& state) {
    int hits = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            open_on(picker, state, MenuSection::Options);
            const LayoutPickerResult result =
                through_popup(picker, picker.update({}, choose_at(x, y), kWidth, kHeight));
            if (result.render_scale_changed) ++hits;
        }
    }
    return hits;
}

// The render scale is offered wherever the console being played has one to
// choose. That is both devices: this is one menu that happens to be reachable
// from either end, and a companion asks the host rather than acting locally.
void test_the_render_button_appears_where_there_is_a_scale_to_choose() {
    LayoutRegistry registry;

    LayoutPickerState playing;
    playing.layout_id = registry.at(0).id;
    playing.render_scale = 1;
    playing.max_render_scale = system_profile(SystemId::ThreeDs).max_render_scale;
    CHECK(playing.max_render_scale > 1);
    CHECK(taps_that_cycle_the_scale(registry, playing) > 0);

    // The companion end of the same 3DS session: the same button, the same
    // size, because it is the same menu.
    LayoutPickerState companion = playing;
    companion.session_active = true;
    CHECK(taps_that_cycle_the_scale(registry, companion) > 0);

    // A console with nothing to scale has nothing to press, on either device:
    // a DS, whose melonDS is pinned to its software renderer, and a Wii U,
    // whose emulator owns its own resolution.
    for (const SystemId system : {SystemId::Ds, SystemId::WiiU}) {
        LayoutPickerState none = playing;
        none.max_render_scale = system_profile(system).max_render_scale;
        CHECK_EQ(none.max_render_scale, 1);
        CHECK_EQ(taps_that_cycle_the_scale(registry, none), 0);
        LayoutPickerState none_companion = none;
        none_companion.session_active = true;
        CHECK_EQ(taps_that_cycle_the_scale(registry, none_companion), 0);
    }
}

// Taps every point on a coarse grid over the menu and reports how many of them
// cycled the right stick's mapping.
int taps_that_cycle_the_right_stick(const LayoutRegistry& registry, const LayoutPickerState& state) {
    int hits = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            open_on(picker, state, MenuSection::ControllerOrder);
            const LayoutPickerResult result =
                through_popup(picker, picker.update({}, choose_at(x, y), kWidth, kHeight));
            if (result.right_stick_mode_changed) ++hits;
        }
    }
    return hits;
}

// What the right stick does is a row of Change Controls now, not one of the
// quick menu's own: nothing in the menu cycles it, on either device, even
// for a console with a stick of its own.
void test_the_right_stick_button_appears_only_where_there_is_a_stick() {
    LayoutRegistry registry;

    LayoutPickerState three_ds;
    three_ds.layout_id = registry.at(0).id;
    three_ds.right_stick_choosable = system_profile(SystemId::ThreeDs).has_analog_stick;
    CHECK(three_ds.right_stick_choosable);
    CHECK_EQ(taps_that_cycle_the_right_stick(registry, three_ds), 0);

    LayoutPickerState companion = three_ds;
    companion.session_active = true;
    CHECK_EQ(taps_that_cycle_the_right_stick(registry, companion), 0);

    LayoutPickerState ds = three_ds;
    ds.right_stick_choosable = system_profile(SystemId::Ds).has_analog_stick;
    CHECK(!ds.right_stick_choosable);
    CHECK_EQ(taps_that_cycle_the_right_stick(registry, ds), 0);
}

// Taps every point on a coarse grid over the menu and reports how many of them
// opened the reset confirmation: Reset is one of the sections down the left,
// and choosing it asks first. Drawn once before being tapped, the same as
// test_tapping_a_control_prompt_presses_its_button, so that nothing along the
// bottom is missed either.
int taps_that_open_reset(const LayoutRegistry& registry, const LayoutPickerState& state) {
    QuadRenderer quads;
    TextRenderer text;
    ButtonGlyphSheet glyphs;
    int hits = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            picker.open(state);
            picker.render(quads, text, glyphs, kWidth, kHeight, "Game");
            picker.update({}, choose_at(x, y), kWidth, kHeight);
            // Not awaiting_confirmation(): Quit is a separate, still-offered
            // section, and removing Reset moves it up into Reset's place.
            if (picker.confirmation() == MenuConfirm::Reset) ++hits;
        }
    }
    return hits;
}

// Taps every point on a coarse grid over the menu's Options and reports how
// many of them toggled screen smoothing. See taps_that_open_reset for why each
// picker is rendered before being tapped.
int taps_that_toggle_smoothing(const LayoutRegistry& registry, const LayoutPickerState& state) {
    QuadRenderer quads;
    TextRenderer text;
    ButtonGlyphSheet glyphs;
    int hits = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            open_on(picker, state, MenuSection::Options);
            picker.render(quads, text, glyphs, kWidth, kHeight, "Game");
            const LayoutPickerResult result = picker.update({}, choose_at(x, y), kWidth, kHeight);
            if (result.filtering_toggled) ++hits;
        }
    }
    return hits;
}

// Screen Smoothing is Cemu's to own for a Wii U -- see
// SystemProfile::offers_smoothing -- so it is not offered there. Reset is,
// as a row of the Wii U's list, asked about first: it restarts Cemu. Every
// other console keeps both, unaffected.
void test_smoothing_is_hidden_where_the_console_owns_it() {
    LayoutRegistry registry;

    LayoutPickerState wii_u;
    wii_u.layout_id = registry.at(0).id;
    wii_u.reset_available = system_profile(SystemId::WiiU).offers_reset;
    wii_u.smoothing_available = system_profile(SystemId::WiiU).offers_smoothing;
    CHECK(wii_u.reset_available);
    CHECK(!wii_u.smoothing_available);
    CHECK_EQ(taps_that_toggle_smoothing(registry, wii_u), 0);

    // Reset on a Wii U's menu.
    LayoutPicker list(registry);
    list.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
    open_on(list, wii_u, MenuSection::Reset);
    const LayoutPickerResult asked = list.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK_MSG(!asked.reset_requested && list.awaiting_confirmation(),
              "Reset on a Wii U's list was not asked about first");
    CHECK(list.confirmation() == MenuConfirm::Reset);

    LayoutPickerState ds;
    ds.layout_id = registry.at(0).id;
    ds.reset_available = system_profile(SystemId::Ds).offers_reset;
    ds.smoothing_available = system_profile(SystemId::Ds).offers_smoothing;
    CHECK(ds.reset_available);
    CHECK(ds.smoothing_available);
    CHECK(taps_that_open_reset(registry, ds) > 0);
    CHECK(taps_that_toggle_smoothing(registry, ds) > 0);

    LayoutPickerState three_ds;
    three_ds.layout_id = registry.at(0).id;
    three_ds.reset_available = system_profile(SystemId::ThreeDs).offers_reset;
    three_ds.smoothing_available = system_profile(SystemId::ThreeDs).offers_smoothing;
    CHECK(three_ds.reset_available);
    CHECK(three_ds.smoothing_available);
    CHECK(taps_that_open_reset(registry, three_ds) > 0);
    CHECK(taps_that_toggle_smoothing(registry, three_ds) > 0);
}

// Taps every point on a coarse grid over the menu and reports how many of them
// toggled the screen gap.
int taps_that_toggle_the_gap(const LayoutRegistry& registry, const LayoutPickerState& state) {
    int hits = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            open_on(picker, state, MenuSection::Options);
            const LayoutPickerResult result = picker.update({}, choose_at(x, y), kWidth, kHeight);
            if (result.screen_gap_toggled) ++hits;
        }
    }
    return hits;
}

// Screen Gap is one choice for every layout that has a gap -- Vertical
// Screens and the two focus layouts -- so it is under Options whichever layout
// is in use, on either device: set it from Standard and it waits there for
// the layouts it applies to.
void test_the_gap_option_is_always_offered() {
    LayoutRegistry registry;
    for (const char* id : {"vertical", "upper_focus", "touch_focus", "side_by_side", "standard",
                           "upper_on_tv"}) {
        LayoutPickerState state;
        state.layout_id = id;
        CHECK_MSG(taps_that_toggle_the_gap(registry, state) > 0,
                  std::string(id) + " should offer Screen Gap");
        LayoutPickerState companion = state;
        companion.session_active = true;
        CHECK_MSG(taps_that_toggle_the_gap(registry, companion) > 0,
                  std::string(id) + " (companion) should offer Screen Gap");
    }
}

// Toggling Gap has to change what the tiles themselves draw, not just what a
// resumed game looks like -- the whole point of a preview is showing the
// player the arrangement they are about to get. render() draws every tile
// through resolved_layout_for_preview(), so this checks that one function
// rather than needing a GL context to read pixels back out of a render.
void test_toggling_the_gap_updates_what_the_previews_would_draw() {
    LayoutRegistry registry;
    const Layout& upper_focus = *registry.find("upper_focus");

    LayoutPickerState state;
    state.layout_id = "vertical";
    state.screen_gap = true;

    LayoutPicker picker(registry);
    picker.open(state);
    const Layout with_gap = picker.resolved_layout_for_preview(upper_focus);
    CHECK_NEAR(with_gap.composition.gap, upper_focus.composition.gap);

    // Same picker, same open menu -- just the toggle changing, the way
    // set_screen_gap() does when the app applies a request. The next preview
    // drawn has to reflect it immediately, without reopening the menu.
    picker.set_screen_gap(false);
    const Layout without_gap = picker.resolved_layout_for_preview(upper_focus);
    CHECK_NEAR(without_gap.composition.gap, 0.0f);

    // Side-by-Side's gap is not a choice, so it must come back unchanged
    // whichever way the toggle is set.
    const Layout& side_by_side = *registry.find("side_by_side");
    const Layout side_by_side_preview = picker.resolved_layout_for_preview(side_by_side);
    CHECK_NEAR(side_by_side_preview.composition.gap, side_by_side.composition.gap);
}

// A device with no pointer does not get the Pointer entry: it is the one thing
// on this menu that belongs to the device rather than the host, and a console
// has no arrow to show or hide. Everything else stays exactly where it was.
void test_the_pointer_button_appears_only_where_there_is_a_pointer() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.session_active = true;

    int with_pointer = 0;
    int without_pointer = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker offered(registry);
            open_on(offered, state, MenuSection::Options);
            if (offered.update({}, choose_at(x, y), kWidth, kHeight).cursor_mode_changed) {
                ++with_pointer;
            }

            LayoutPickerState console = state;
            console.cursor_choosable = false;
            LayoutPicker absent(registry);
            open_on(absent, console, MenuSection::Options);
            const LayoutPickerResult result = absent.update({}, choose_at(x, y), kWidth, kHeight);
            if (result.cursor_mode_changed) ++without_pointer;
        }
    }
    CHECK(with_pointer > 0);
    CHECK_EQ(without_pointer, 0);
}

// Every option reports its own intent and no one else's, and one tap is never
// two things at once.
void test_the_other_buttons_still_work() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "vertical";
    state.session_active = true;
    state.max_render_scale = 3;

    int sound = 0;
    int cursor = 0;
    int gap = 0;
    int render_scale = 0;
    int smoothing = 0;
    int doubled = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            open_on(picker, state, MenuSection::Options);
            const LayoutPickerResult result =
                through_popup(picker, picker.update({}, choose_at(x, y), kWidth, kHeight));
            const int intents = result.audio_target_changed + result.handedness_changed +
                                result.cursor_mode_changed + result.screen_gap_toggled +
                                result.right_stick_mode_changed + result.render_scale_changed +
                                result.filtering_toggled + result.disconnect_requested +
                                result.close_requested + result.quit_requested +
                                result.reset_requested + result.selection_changed;
            if (intents > 1) ++doubled;
            if (result.audio_target_changed) ++sound;
            if (result.cursor_mode_changed) ++cursor;
            if (result.screen_gap_toggled) ++gap;
            if (result.render_scale_changed) ++render_scale;
            if (result.filtering_toggled) ++smoothing;
        }
    }
    CHECK(sound > 0);
    CHECK(cursor > 0);
    CHECK(gap > 0);
    CHECK(render_scale > 0);
    CHECK(smoothing > 0);
    CHECK_MSG(doubled == 0, "a single tap on the menu did two things at once");
}

// The sections down the left, in the order they are listed: what the game
// looks like, saving and loading, the options, and last the three that end
// something. Each appears only where it means something.
void test_the_sections_come_in_order() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "standard";
    state.session_active = true;
    state.save_points_available = true;
    state.save_sync_available = true;

    LayoutPicker picker(registry);
    picker.open(state);
    // The list, at its top, the way NSO's menu opens.
    CHECK(picker.section() == MenuSection::Continue);
    CHECK(!picker.on_content());

    const MenuSection expected[] = {MenuSection::Continue,      MenuSection::Layout,
                                    MenuSection::CreateSavePoint, MenuSection::LoadSavePoint,
                                    MenuSection::SaveSync,
                                    MenuSection::Options,       MenuSection::Disconnect,
                                    MenuSection::Reset,         MenuSection::Quit};
    for (const MenuSection section : expected) {
        CHECK_MSG(picker.section() == section, "the sections are not in the order they should be");
        picker.update({UiAction::Down}, {}, kWidth, kHeight);
    }
    // A press past the bottom goes round to the top, and one past the top
    // back to the bottom -- the one list that does. With no repeat source,
    // every Up and Down is a press.
    CHECK(picker.section() == MenuSection::Continue);
    picker.update({UiAction::Up}, {}, kWidth, kHeight);
    CHECK(picker.section() == MenuSection::Quit);
    // Held, it stops at the end instead of spinning past.
    picker.set_repeat_source([](UiAction) { return true; });
    picker.update({UiAction::Down}, {}, kWidth, kHeight);
    CHECK(picker.section() == MenuSection::Quit);
    picker.set_repeat_source(nullptr);

    // Without save points, a second device or a reset of our own, those go.
    LayoutPickerState bare = state;
    bare.session_active = false;
    bare.save_points_available = false;
    bare.save_sync_available = false;
    bare.reset_available = false;
    LayoutPicker lean(registry);
    lean.open(bare);
    for (const MenuSection gone : {MenuSection::CreateSavePoint, MenuSection::LoadSavePoint,
                                   MenuSection::SaveSync,
                                   MenuSection::Disconnect, MenuSection::Reset}) {
        lean.set_focus(LayoutPicker::focus_of(gone));
        CHECK_MSG(lean.section() == MenuSection::Continue,
                  "a section that should not be there could still be reached");
    }
    lean.update({UiAction::Down}, {}, kWidth, kHeight);
    CHECK(lean.section() == MenuSection::Layout);
    lean.update({UiAction::Down}, {}, kWidth, kHeight);
    CHECK(lean.section() == MenuSection::Options);
    lean.update({UiAction::Down}, {}, kWidth, kHeight);
    CHECK(lean.section() == MenuSection::Quit);
}

// Save Sync asks for the game's page in Data Management, the way Options'
// Settings asks for its screen, and its focus -- a number of its own, past
// what the sections' stride fits in a byte -- survives the trip to the other
// device.
void test_save_sync_asks_for_the_game_page() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "standard";
    state.save_sync_available = true;

    LayoutPicker picker(registry);
    open_on(picker, state, MenuSection::SaveSync);
    CHECK(picker.section() == MenuSection::SaveSync);
    CHECK_EQ(picker.focus(), LayoutPicker::kSaveSyncFocus);
    CHECK(picker.focus() <= 255);
    const LayoutPickerResult result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.save_sync_requested);
    CHECK(!result.close_requested);
    CHECK(!picker.on_content());

    LayoutPicker other(registry);
    other.show(state, picker.focus(), MenuConfirm::None);
    CHECK(other.section() == MenuSection::SaveSync);
    CHECK(!other.on_content());
}

// Moving between the list and what it shows: right (or A) goes across, onto
// the first layout, top left, whichever is in use; left from the grid's edge, or B, comes back; B on the
// list closes the menu.
void test_moving_between_the_list_and_what_it_shows() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "vertical";

    LayoutPicker picker(registry);
    open_on(picker, state, MenuSection::Layout);
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    CHECK(picker.section() == MenuSection::Layout);

    // Onto the first layout, not the one in use, and back off the grid's
    // left-hand edge.
    const int landed = picker.focus();
    CHECK_EQ(landed, LayoutPicker::focus_of(MenuSection::Layout, 0));
    for (int step = 0; step < 4; ++step) picker.update({UiAction::Left}, {}, kWidth, kHeight);
    CHECK(!picker.on_content());

    // A goes across too, to the same place; A there picks a layout without
    // leaving the menu.
    picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    CHECK_EQ(picker.focus(), landed);
    for (const UiAction move : {UiAction::Right, UiAction::Down, UiAction::Left}) {
        picker.update({move}, {}, kWidth, kHeight);
        if (picker.focus() != landed) break;
    }
    CHECK(picker.focus() != landed);
    const LayoutPickerResult picked = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(picked.selection_changed);
    CHECK(picker.is_open());

    // B from inside a section goes back to the list on the left, as a
    // Switch's menus do; from the list it closes the menu.
    CHECK(picker.on_content());
    CHECK(!picker.update({UiAction::Cancel}, {}, kWidth, kHeight).close_requested);
    CHECK(!picker.on_content());
    CHECK(picker.is_open());
    CHECK(picker.update({UiAction::Cancel}, {}, kWidth, kHeight).close_requested);

    // The menu's own button closes it from inside a section in one press --
    // and so does the same button pressed on the other device, which reaches
    // this one over the wire as Close rather than as B.
    open_on(picker, state, MenuSection::Layout);
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    CHECK(picker.update({UiAction::ToggleMenu}, {}, kWidth, kHeight).close_requested);
    net::MenuAction wire = net::MenuAction::Confirm;
    CHECK(menu_action_for(UiAction::ToggleMenu, wire));
    CHECK(wire == net::MenuAction::Close);
    open_on(picker, state, MenuSection::Layout);
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    net::MenuAction back = net::MenuAction::Confirm;
    CHECK(menu_action_for(UiAction::Cancel, back));
    CHECK(!picker.update({ui_action_for(back)}, {}, kWidth, kHeight).close_requested);
    CHECK(!picker.on_content());
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    CHECK(picker.update({ui_action_for(wire)}, {}, kWidth, kHeight).close_requested);

    // Options: A on a row cycles it and stays there.
    LayoutPicker options(registry);
    open_on(options, state, MenuSection::Options);
    options.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(options.on_content());
    const LayoutPickerResult cycled = options.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(cycled.cursor_mode_changed);
    CHECK(options.on_content());

    // A render scale is chosen from its popup, beside the row, with no
    // question after: Auto, 1x, 2x and 3x, the one in effect first under the
    // cursor, and the one chosen two along from it.
    {
        LayoutPickerState scaled = state;
        scaled.max_render_scale = 3;
        scaled.render_scale = 1;
        LayoutPicker asked(registry);
        open_on(asked, scaled, MenuSection::Options);
        asked.update({UiAction::Right}, {}, kWidth, kHeight);
        const LayoutPickerResult opened = asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK(!opened.render_scale_changed);
        CHECK(asked.confirmation() == MenuConfirm::Choice);
        CHECK_EQ(asked.confirm_focus_wire(), 2);
        asked.update({UiAction::Down}, {}, kWidth, kHeight);
        asked.update({UiAction::Down}, {}, kWidth, kHeight);
        asked.update({UiAction::Down}, {}, kWidth, kHeight);  // the last, and no further
        const LayoutPickerResult pressed = asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK(pressed.render_scale_changed);
        CHECK_EQ(pressed.option_steps, 2);
        CHECK(!asked.awaiting_confirmation());

        // B puts it away, changing nothing; the one in effect chosen again
        // changes nothing either.
        asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK(!asked.update({UiAction::Cancel}, {}, kWidth, kHeight).render_scale_changed);
        CHECK(asked.confirmation() == MenuConfirm::None);
        CHECK(asked.is_open());
        asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK(!asked.update({UiAction::Confirm}, {}, kWidth, kHeight).render_scale_changed);

        // A tap on a choice chooses it at once; a tap off the popup puts it
        // away and changes nothing.
        {
            asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
            CHECK(asked.confirmation() == MenuConfirm::Choice);
            int first = -1;
            float first_x = 0.0f, first_y = 0.0f;
            for (float y = 4.0f; y < kHeight && first < 0; y += 4.0f) {
                for (float x = 4.0f; x < kWidth && first < 0; x += 4.0f) {
                    const int entry = asked.entry_at(x, y, kWidth, kHeight);
                    if (entry == LayoutPicker::kPopupFocusBase + 2) {
                        first = entry;
                        first_x = x;
                        first_y = y;
                    }
                }
            }
            CHECK_MSG(first >= 0, "no choice of the popup was there to tap");
            const LayoutPickerResult tapped_once =
                asked.update({}, {tap(first_x, first_y)}, kWidth, kHeight);
            CHECK_MSG(tapped_once.render_scale_changed && tapped_once.option_steps == 1,
                      "a single tap on a choice did not choose it");
            CHECK(asked.confirmation() == MenuConfirm::None);

            asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
            CHECK(asked.off_choice_popup(2.0f, 2.0f, kWidth, kHeight));
            const LayoutPickerResult outside = asked.update({}, {tap(2.0f, 2.0f)}, kWidth, kHeight);
            CHECK(!outside.render_scale_changed);
            CHECK(asked.confirmation() == MenuConfirm::None);
            CHECK(asked.is_open());
        }

        // Auto is first, before 1x: from 1x, one step back round, which is
        // as many as there are choices less one.
        asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        asked.update({UiAction::Up}, {}, kWidth, kHeight);
        const LayoutPickerResult automatic = asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK(automatic.render_scale_changed);
        CHECK_EQ(automatic.option_steps, 3);

        // The menu's own button puts the popup and the menu away together.
        asked.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK(asked.update({UiAction::ToggleMenu}, {}, kWidth, kHeight).close_requested);
        CHECK(!asked.is_open());
    }

    // A Rumble Pak, where the core can put one in, and nowhere else.
    for (const bool pak : {false, true}) {
        LayoutPickerState with_pak = state;
        with_pak.rumble_choosable = pak;
        LayoutPicker listed(registry);
        open_on(listed, with_pak, MenuSection::Options);
        listed.update({UiAction::Right}, {}, kWidth, kHeight);
        bool offered = false;
        for (int row = 0; row < 8; ++row) {
            if (listed.update({UiAction::Confirm}, {}, kWidth, kHeight).rumble_pak_toggled) {
                offered = true;
            }
            listed.update({UiAction::Down}, {}, kWidth, kHeight);
        }
        CHECK_EQ(offered, pak);
    }

    // Custom Textures, where a 3DS core can load them, and nowhere else.
    for (const bool textures : {false, true}) {
        LayoutPickerState with_textures = state;
        with_textures.custom_textures_choosable = textures;
        LayoutPicker listed(registry);
        open_on(listed, with_textures, MenuSection::Options);
        listed.update({UiAction::Right}, {}, kWidth, kHeight);
        bool offered = false;
        for (int row = 0; row < 8; ++row) {
            if (listed.update({UiAction::Confirm}, {}, kWidth, kHeight).custom_textures_toggled) {
                offered = true;
            }
            listed.update({UiAction::Down}, {}, kWidth, kHeight);
        }
        CHECK_EQ(offered, textures);
    }

    // A switch flips with A, and only with A: the d-pad's sideways presses
    // move between the two sides of the menu and nothing else.
    {
        LayoutPickerState switches = state;
        switches.lcd_filter_choosable = true;
        LayoutPicker listed(registry);
        open_on(listed, switches, MenuSection::Options);
        listed.update({UiAction::Right}, {}, kWidth, kHeight);
        for (int row = 0; row < 8; ++row) {
            for (const UiAction side : {UiAction::Right, UiAction::Left}) {
                const LayoutPickerResult pressed = listed.update({side}, {}, kWidth, kHeight);
                CHECK_MSG(!pressed.lcd_filter_toggled && !pressed.screen_gap_toggled &&
                              !pressed.filtering_toggled && !pressed.cursor_mode_changed &&
                              !pressed.resume_toggled && !pressed.rumble_pak_toggled,
                          "a sideways press flipped a switch");
                if (side == UiAction::Left) listed.update({UiAction::Right}, {}, kWidth, kHeight);
            }
            listed.update({UiAction::Down}, {}, kWidth, kHeight);
        }
    }

    // The LCD filter, for a DS game, and nowhere else.
    for (const bool lcd : {false, true}) {
        LayoutPickerState with_lcd = state;
        with_lcd.lcd_filter_choosable = lcd;
        LayoutPicker listed(registry);
        open_on(listed, with_lcd, MenuSection::Options);
        listed.update({UiAction::Right}, {}, kWidth, kHeight);
        bool offered = false;
        for (int row = 0; row < 8; ++row) {
            if (listed.update({UiAction::Confirm}, {}, kWidth, kHeight).lcd_filter_toggled) {
                offered = true;
            }
            listed.update({UiAction::Down}, {}, kWidth, kHeight);
        }
        CHECK_EQ(offered, lcd);
    }

    // Resume from Save State, where save states are, and nowhere else -- and
    // saying which way it is set.
    for (const bool offered_here : {false, true}) {
        LayoutPickerState with_resume = state;
        with_resume.resume_choosable = offered_here;
        with_resume.resume_from_save_state = true;
        LayoutPicker listed(registry);
        open_on(listed, with_resume, MenuSection::Options);
        listed.update({UiAction::Right}, {}, kWidth, kHeight);
        bool offered = false;
        for (int row = 0; row < 10; ++row) {
            if (listed.update({UiAction::Confirm}, {}, kWidth, kHeight).resume_toggled) {
                offered = true;
            }
            listed.update({UiAction::Down}, {}, kWidth, kHeight);
        }
        CHECK_EQ(offered, offered_here);
    }
}

// A DS or 3DS game's Controls: Change Controls, a page of its own, which has
// the right stick on it too. A tap on the first asks for the page; a menu
// with neither has no Controls at all.
void test_controls_hold_the_button_mapping_and_the_right_stick() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.button_mapping_available = true;
    state.right_stick_choosable = true;
    LayoutPicker picker(registry);
    open_on(picker, state, MenuSection::ControllerOrder);
    CHECK(picker.section() == MenuSection::ControllerOrder);
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 1);
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.update({UiAction::Confirm}, {}, kWidth, kHeight).button_mapping_requested);

    int pages = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker tapped(registry);
            open_on(tapped, state, MenuSection::ControllerOrder);
            if (tapped.update({}, choose_at(x, y), kWidth, kHeight).button_mapping_requested) ++pages;
        }
    }
    CHECK_MSG(pages > 0, "no tap anywhere on Controls opened Button Mapping");

    LayoutPickerState none = state;
    none.button_mapping_available = false;
    none.right_stick_choosable = false;
    LayoutPicker bare(registry);
    open_on(bare, none, MenuSection::ControllerOrder);
    CHECK(bare.section() != MenuSection::ControllerOrder);
}

// Each layout is its own way round: flipping one leaves every other preview
// as it was.
void test_hands_are_remembered_per_layout() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "upper_focus";
    state.left_handed_layouts = {"upper_focus"};
    LayoutPicker picker(registry);
    picker.open(state);

    const Layout& upper = *registry.find("upper_focus");
    const Layout& touch = *registry.find("touch_focus");
    // Both put their two screens side by side, so mirroring one is running
    // them the other way along the row.
    const Layout flipped = picker.resolved_layout_for_preview(upper);
    const Layout as_defined = picker.resolved_layout_for_preview(touch);
    CHECK(upper.composition.items.size() == 2 && touch.composition.items.size() == 2);
    CHECK_MSG(flipped.composition.items[0].screen == upper.composition.items[1].screen,
              "the left-handed layout's preview was not mirrored");
    CHECK_MSG(as_defined.composition.items[0].screen == touch.composition.items[0].screen,
              "a layout nobody flipped was mirrored along with the one that was");
}

// Slots 1 and 3 filled, 3 the newer.
std::vector<SavePointInfo> some_slots() {
    std::vector<SavePointInfo> slots(kSavePointSlots);
    slots[0].exists = true;
    slots[0].saved_at = 100;
    slots[2].exists = true;
    slots[2].saved_at = 200;
    return slots;
}

LayoutPickerState with_save_points() {
    LayoutPickerState state;
    state.layout_id = "standard";
    state.save_points_available = true;
    return state;
}

LayoutPickerResult press(LayoutPicker& picker, UiAction action) {
    return picker.update({action}, {}, kWidth, kHeight);
}

// Which hand holds the stylus is a round button under the layouts, not an
// option: down from the grid's bottom row, A swaps hands and the cursor stays
// there. It is passed over, and a tap on it does nothing, while the layout in
// use has no hand to choose.
void test_the_stylus_button() {
    LayoutRegistry registry;
    for (const char* id : {"upper_focus", "touch_focus", "side_by_side", "vertical", "standard"}) {
        const bool handed = std::string(id) != "vertical" && std::string(id) != "standard";
        LayoutPickerState state;
        state.layout_id = id;

        int swapped = 0;
        for (float y = 4.0f; y < kHeight; y += 8.0f) {
            for (float x = 4.0f; x < kWidth; x += 8.0f) {
                LayoutPicker picker(registry);
                open_on(picker, state, MenuSection::Layout);
                if (picker.update({}, choose_at(x, y), kWidth, kHeight).handedness_changed) ++swapped;
            }
        }
        CHECK_MSG((swapped > 0) == handed,
                  std::string(id) + (handed ? " offered no stylus button"
                                            : " offered a stylus button with no hand to choose"));

        // With the pad: across onto the layouts, then down as far as it goes.
        LayoutPicker picker(registry);
        open_on(picker, state, MenuSection::Layout);
        press(picker, UiAction::Right);
        for (int step = 0; step < 6; ++step) press(picker, UiAction::Down);
        const int bottom = picker.focus();
        const LayoutPickerResult pressed = press(picker, UiAction::Confirm);
        CHECK_EQ(pressed.handedness_changed, handed);
        CHECK(!pressed.selection_changed || !handed);
        if (handed) {
            CHECK_EQ(picker.focus(), bottom);
            // And up again lands back on a layout.
            press(picker, UiAction::Up);
            CHECK(!press(picker, UiAction::Confirm).handedness_changed);
        }
    }
}

// Separate Screens puts a swap button where the stylus button goes: tapped or
// pressed, it asks for the screens to be swapped, never for a hand. Nothing
// else offers it.
void test_the_swap_screens_button() {
    LayoutRegistry registry;
    for (const char* id : {"upper_on_tv", "vertical", "upper_focus", "horizontal"}) {
        const bool swaps = std::string(id) == "upper_on_tv";
        LayoutPickerState state;
        state.layout_id = id;
        int swapped = 0;
        int handed = 0;
        for (float y = 4.0f; y < kHeight; y += 8.0f) {
            for (float x = 4.0f; x < kWidth; x += 8.0f) {
                LayoutPicker picker(registry);
                open_on(picker, state, MenuSection::Layout);
                const LayoutPickerResult result = picker.update({}, choose_at(x, y), kWidth, kHeight);
                if (result.screens_swapped) ++swapped;
                if (result.handedness_changed) ++handed;
            }
        }
        CHECK_MSG((swapped > 0) == swaps, std::string(id) + (swaps ? " offered no swap button"
                                                                   : " offered a swap button"));
        if (swaps) CHECK_MSG(handed == 0, "Separate Screens offered a hand");

        LayoutPicker picker(registry);
        open_on(picker, state, MenuSection::Layout);
        press(picker, UiAction::Right);
        for (int step = 0; step < 6; ++step) press(picker, UiAction::Down);
        CHECK_EQ(press(picker, UiAction::Confirm).screens_swapped, swaps);
    }
}

// "Load this save state?" -- asked every time, answered no by Back, and not
// asked at all of an empty slot, which has nothing to load.
void test_loading_a_save_point_asks_first() {
    LayoutRegistry registry;
    LayoutPicker picker(registry);
    picker.set_save_slots(some_slots());
    open_on(picker, with_save_points(), MenuSection::LoadSavePoint);

    // Across onto the first slot, whichever is newest.
    press(picker, UiAction::Confirm);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::LoadSavePoint, 0));

    CHECK_EQ(press(picker, UiAction::Confirm).load_slot, -1);
    CHECK(picker.confirmation() == MenuConfirm::LoadSavePoint);
    CHECK_EQ(press(picker, UiAction::Cancel).load_slot, -1);
    CHECK(!picker.awaiting_confirmation());
    CHECK(picker.is_open());

    press(picker, UiAction::Confirm);
    CHECK_EQ(press(picker, UiAction::Confirm).load_slot, 0);

    // A square of slots, two by two: down is slot 3, right of it slot 4.
    press(picker, UiAction::Down);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::LoadSavePoint, 2));
    press(picker, UiAction::Confirm);
    CHECK_EQ(press(picker, UiAction::Confirm).load_slot, 2);
    press(picker, UiAction::Right);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::LoadSavePoint, 3));
    CHECK_EQ(press(picker, UiAction::Confirm).load_slot, -1);
    CHECK(!picker.awaiting_confirmation());
    // Stopping at the edges, and left off the left-hand column is the list.
    press(picker, UiAction::Down);
    press(picker, UiAction::Right);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::LoadSavePoint, 3));
    press(picker, UiAction::Up);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::LoadSavePoint, 1));
    press(picker, UiAction::Left);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::LoadSavePoint, 0));
    press(picker, UiAction::Left);
    CHECK(!picker.on_content());
}

// Saving into an empty slot loses nothing and is not asked about; saving over
// one asks "Overwrite this save point?" first.
void test_saving_asks_only_before_overwriting() {
    LayoutRegistry registry;
    LayoutPicker picker(registry);
    picker.set_save_slots(some_slots());
    open_on(picker, with_save_points(), MenuSection::CreateSavePoint);

    // Across onto the first slot, which is not empty here, and right to the
    // empty one beside it.
    press(picker, UiAction::Right);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::CreateSavePoint, 0));
    press(picker, UiAction::Right);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::CreateSavePoint, 1));
    CHECK_EQ(press(picker, UiAction::Confirm).save_slot, 1);
    CHECK(!picker.awaiting_confirmation());
    // Still there afterwards, to see it saved.
    CHECK(picker.is_open());
    CHECK(picker.on_content());

    press(picker, UiAction::Left);
    CHECK_EQ(press(picker, UiAction::Confirm).save_slot, -1);
    CHECK(picker.confirmation() == MenuConfirm::OverwriteSavePoint);
    CHECK_EQ(press(picker, UiAction::Confirm).save_slot, 0);
    CHECK(!picker.awaiting_confirmation());

    // Every slot full: still the first slot, not the oldest.
    std::vector<SavePointInfo> full = some_slots();
    full[1].exists = true;
    full[1].saved_at = 50;
    full[3].exists = true;
    full[3].saved_at = 300;
    LayoutPicker filled(registry);
    filled.set_save_slots(full);
    open_on(filled, with_save_points(), MenuSection::CreateSavePoint);
    press(filled, UiAction::Right);
    CHECK_EQ(filled.focus(), LayoutPicker::focus_of(MenuSection::CreateSavePoint, 0));

    // And a finger: a tap on a filled slot asks too.
    int saved_at_once = 0;
    int asked = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker tapped(registry);
            tapped.set_save_slots(full);
            open_on(tapped, with_save_points(), MenuSection::CreateSavePoint);
            if (tapped.update({}, choose_at(x, y), kWidth, kHeight).save_slot >= 0) ++saved_at_once;
            if (tapped.confirmation() == MenuConfirm::OverwriteSavePoint) ++asked;
        }
    }
    CHECK_EQ(saved_at_once, 0);
    CHECK(asked > 0);
}

// Saving says so in a popup with one answer, OK -- which A, B or a tap on it
// all give -- and the menu is back as it was once it is put away.
void test_a_failed_save_is_announced_in_a_popup() {
    LayoutRegistry registry;
    for (const UiAction answer : {UiAction::Confirm, UiAction::Cancel}) {
        LayoutPicker picker(registry);
        picker.set_save_slots(some_slots());
        open_on(picker, with_save_points(), MenuSection::CreateSavePoint);
        press(picker, UiAction::Right);
        press(picker, UiAction::Right);
        CHECK_EQ(press(picker, UiAction::Confirm).save_slot, 1);

        // What the device running the game does when the save fails -- one
        // that works is a chime, and nothing to put away.
        picker.set_save_status("The disk is full.", true);
        picker.show_notice();
        CHECK(picker.confirmation() == MenuConfirm::Notice);
        // Nothing behind it moves while it is up.
        press(picker, UiAction::Down);
        CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::CreateSavePoint, 1));

        const LayoutPickerResult put_away = press(picker, answer);
        CHECK(!picker.awaiting_confirmation());
        CHECK_EQ(put_away.save_slot, -1);
        CHECK(!put_away.close_requested);
        CHECK(picker.is_open());
        CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::CreateSavePoint, 1));
    }

    // Nothing to say, nothing put up.
    LayoutPicker quiet(registry);
    open_on(quiet, with_save_points(), MenuSection::CreateSavePoint);
    quiet.show_notice();
    CHECK(!quiet.awaiting_confirmation());
}

// No save points where the core cannot make them: neither section, on a tap
// or a press.
void test_save_points_only_where_the_core_can_make_them() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "standard";
    int asked = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            for (const MenuSection section :
                 {MenuSection::CreateSavePoint, MenuSection::LoadSavePoint}) {
                LayoutPicker picker(registry);
                picker.set_save_slots(some_slots());
                open_on(picker, state, section);
                const LayoutPickerResult result = picker.update({}, choose_at(x, y), kWidth, kHeight);
                if (result.save_slot >= 0 || result.load_slot >= 0 ||
                    picker.confirmation() == MenuConfirm::LoadSavePoint ||
                    picker.confirmation() == MenuConfirm::OverwriteSavePoint) {
                    ++asked;
                }
            }
        }
    }
    CHECK_EQ(asked, 0);
}

// Continue, Disconnect, Reset Game and Quit are sections of their own, and
// choosing one is the same as the button that used to be it.
void test_the_sections_that_end_something() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = "standard";
    state.session_active = true;

    // Continue is the way back into the game, the same as B on the list.
    LayoutPicker resume(registry);
    resume.open(state);
    CHECK(resume.section() == MenuSection::Continue);
    CHECK(press(resume, UiAction::Confirm).close_requested);

    LayoutPicker disconnect(registry);
    open_on(disconnect, state, MenuSection::Disconnect);
    CHECK(press(disconnect, UiAction::Confirm).disconnect_requested);

    LayoutPicker reset(registry);
    open_on(reset, state, MenuSection::Reset);
    CHECK(!press(reset, UiAction::Confirm).reset_requested);
    CHECK(reset.confirmation() == MenuConfirm::Reset);
    CHECK(press(reset, UiAction::Confirm).reset_requested);

    LayoutPicker quit(registry);
    open_on(quit, state, MenuSection::Quit);
    CHECK(!press(quit, UiAction::Confirm).quit_requested);
    CHECK(quit.confirmation() == MenuConfirm::Quit);
    CHECK(press(quit, UiAction::Confirm).quit_requested);

    // None of them has anything to go across to.
    LayoutPicker across(registry);
    open_on(across, state, MenuSection::Quit);
    press(across, UiAction::Right);
    CHECK(!across.on_content());
}

// Opens a Wii U's menu with what the device running Cemu would offer.
LayoutPicker& open_wii_u(LayoutPicker& picker, const LayoutPickerState& state) {
    picker.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
    picker.open(state);
    return picker;
}

// The sections down the left of a Wii U's menu, top to bottom, as the cursor
// finds them.
std::vector<MenuSection> wii_u_sections(const LayoutRegistry& registry, const LayoutPickerState& state) {
    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    std::vector<MenuSection> found{picker.section()};
    for (int step = 0; step < 12; ++step) {
        picker.set_repeat_source([](UiAction) { return true; });  // stop at the end
        picker.update({UiAction::Down}, {}, kWidth, kHeight);
        if (picker.section() == found.back()) break;
        found.push_back(picker.section());
    }
    return found;
}

// Each player's controller is Controls', under Controller Order, not Game
// Options': Cemu's options from where the host says they begin.
void test_wii_u_controls_list_the_players_controllers() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.cursor_choosable = false;
    state.producer_options = {{"Upscaling", "Bicubic"}, {"Player 1 Controller", "Pro Controller"},
                              {"Player 2 Controller", "None"}};
    state.producer_choices = {{"Bilinear", "Bicubic"}, {"None", "Pro Controller", "Wii Remote"},
                              {"None", "Pro Controller", "Wii Remote"}};
    state.producer_controls_from = 1;
    LayoutPicker picker(registry);
    open_on(open_wii_u(picker, state), state, MenuSection::Options);
    CHECK_EQ(picker.items_in(MenuSection::Options), 1);
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 3);
    // Player 2's, chosen from its dropdown, is Cemu's third option.
    open_on(picker, state, MenuSection::ControllerOrder);
    press(picker, UiAction::Confirm);
    press(picker, UiAction::Down);
    press(picker, UiAction::Down);
    press(picker, UiAction::Confirm);
    CHECK(picker.awaiting_confirmation());
    press(picker, UiAction::Down);
    const LayoutPickerResult result = press(picker, UiAction::Confirm);
    CHECK_EQ(result.producer_option, 2);
    CHECK_EQ(result.option_steps, 1);
    // A host that says nothing of them keeps them all in Game Options, as
    // before.
    state.producer_controls_from = -1;
    open_wii_u(picker, state);
    CHECK_EQ(picker.items_in(MenuSection::Options), 3);
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 1);
}

// A Wii U's quick menu is laid out as a DS or 3DS game's is: sections down
// the left -- Continue, Options, amiibo and Graphics Packs where Cemu
// offers them, Controls, Disconnect with a second device, Reset Game
// and Quit -- and whichever is highlighted showing its things on the right.
// No layouts and no save states: Cemu owns which screen is shown, and has
// none. Settings is plus, as on every console's menu.
void test_wii_u_menu_has_its_own_sections() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.reset_available = true;
    CHECK(wii_u_sections(registry, state) ==
          std::vector<MenuSection>({MenuSection::Continue, MenuSection::Options,
                                    MenuSection::ControllerOrder, MenuSection::Reset,
                                    MenuSection::Quit}));
    state.amiibo_available = true;
    state.graphic_packs_available = true;
    state.session_active = true;
    CHECK(wii_u_sections(registry, state) ==
          std::vector<MenuSection>({MenuSection::Continue, MenuSection::Options,
                                    MenuSection::ControllerOrder, MenuSection::Amiibo, MenuSection::Disconnect,
                                    MenuSection::Reset, MenuSection::Quit}));

    // Each does what it says from the left.
    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    CHECK(press(picker, UiAction::Confirm).close_requested);
    // Controls is a list, Controller Order at the top of it.
    open_on(open_wii_u(picker, state), state, MenuSection::ControllerOrder);
    CHECK(!press(picker, UiAction::Confirm).controllers_requested);
    CHECK(press(picker, UiAction::Confirm).controllers_requested);
    open_on(picker, state, MenuSection::Disconnect);
    CHECK(press(picker, UiAction::Confirm).disconnect_requested);
    open_on(picker, state, MenuSection::Quit);
    press(picker, UiAction::Confirm);
    CHECK(picker.confirmation() == MenuConfirm::Quit);

    // The face-button shortcuts a DS menu answers to are not a Wii U's -- a
    // real GamePad has none -- except plus, which is Settings everywhere.
    LayoutPicker shortcuts(registry);
    open_wii_u(shortcuts, state);
    for (const UiAction action : {UiAction::MenuQuit, UiAction::MenuReset, UiAction::MenuDisconnect}) {
        const LayoutPickerResult result = press(shortcuts, action);
        CHECK_MSG(!result.disconnect_requested && !shortcuts.awaiting_confirmation(),
                  "a face-button shortcut worked on a Wii U's menu");
    }
    CHECK(press(shortcuts, UiAction::MenuSettings).settings_requested);

    // Shown in place of the waiting screen rather than over a paused game,
    // there is no Continue, and Back has nothing to close.
    state.embedded = true;
    LayoutPicker embedded(registry);
    open_wii_u(embedded, state);
    CHECK(embedded.embedded());
    CHECK(embedded.section() == MenuSection::Options);
    for (const UiAction action : {UiAction::Cancel, UiAction::ToggleMenu}) {
        CHECK_MSG(!press(embedded, action).close_requested,
                  "Back closed a menu that is the screen itself");
    }
}

// The control guide is what actually tells a player what a press does, so the
// list has to shrink there too: A, B and plus for Settings, nothing named for
// a control that no longer does anything on this menu.
void test_wii_u_menu_guide_is_ok_back_and_settings() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.session_active = true;

    LayoutPicker picker(registry);
    picker.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
    picker.open(state);

    QuadRenderer quads;
    TextRenderer text;
    ButtonGlyphSheet glyphs;
    picker.render(quads, text, glyphs, kWidth, kHeight, "Game");

    bool found_a = false;
    bool found_b = false;
    bool found_plus = false;
    bool found_other = false;
    for (float y = 2.0f; y < kHeight; y += 4.0f) {
        for (float x = 2.0f; x < kWidth; x += 4.0f) {
            switch (picker.guide_button_at(x, y)) {
                case ButtonGlyph::A: found_a = true; break;
                case ButtonGlyph::B: found_b = true; break;
                case ButtonGlyph::Plus: found_plus = true; break;
                case ButtonGlyph::Count: break;
                default: found_other = true; break;
            }
        }
    }
    CHECK_MSG(found_a, "a Wii U's menu guide is missing A");
    CHECK_MSG(found_b, "a Wii U's menu guide is missing B");
    CHECK_MSG(found_plus, "a Wii U's menu guide is missing Settings on plus");
    CHECK_MSG(!found_other, "a Wii U's menu guide still names a control beyond A, B and plus");
}

// A Wii U's Controls: the GamePad, then each player -- one with no
// controller too -- then Add Controller, rather than Controller Order and
// Cemu's types. A opens a player's page or a new one's, X buzzes a
// controller, and Y is Change Order: the list let go of until the caller
// says it is over, B asking for the old order back and A, once a controller
// has been taken, for the new one.
void test_wii_u_controls_list_every_controller() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.producer_options = {{"Graphics", "High"}, {"Player 1 Controller", "Pro Controller"}};
    state.producer_choices = {{"High", "Low"}, {"Pro Controller", "Wii Remote"}};
    state.producer_controls_from = 1;
    ControllerRowView gamepad;
    gamepad.slot = PadSlot::gamepad();
    gamepad.type = "Wii U GamePad";
    ControllerRowView first;
    first.slot = PadSlot::player_number(0);
    first.pad = "this#4";
    first.name = "Xbox Wireless Controller";
    first.type = "Wii U Pro Controller";
    ControllerRowView second;
    second.slot = PadSlot::player_number(1);
    second.type = "Wii Remote";
    state.wii_u_controllers = {gamepad, first, second};

    LayoutPicker picker(registry);
    picker.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
    open_on(picker, state, MenuSection::ControllerOrder);
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 4);
    // Cemu's type is on the player's page, not in Game Options: there are
    // only its graphics and Hide Cursor.
    CHECK_EQ(picker.items_in(MenuSection::Options), 2);

    // The GamePad, with no controller: nothing to buzz, but its page.
    picker.set_focus(LayoutPicker::focus_of(MenuSection::ControllerOrder, 0));
    LayoutPickerResult result = picker.update({UiAction::MenuQuit}, {}, kWidth, kHeight);
    CHECK_EQ(result.controller_identified, -1);
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK_EQ(result.controller_opened, 0);
    picker.set_focus(LayoutPicker::focus_of(MenuSection::ControllerOrder, 1));
    result = picker.update({UiAction::MenuQuit}, {}, kWidth, kHeight);
    CHECK_EQ(result.controller_identified, 1);
    // A player with no controller has a page all the same.
    picker.set_focus(LayoutPicker::focus_of(MenuSection::ControllerOrder, 2));
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK_EQ(result.controller_opened, 2);
    // Add Controller: the page of the player after the last.
    picker.set_focus(LayoutPicker::focus_of(MenuSection::ControllerOrder, 3));
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.controller_adding == 2 && result.controller_opened == -1);

    // Swap: - picks up a row, A on another trades their controllers, and
    // nothing else moves. B, or A on the same row, puts it back.
    picker.set_focus(LayoutPicker::focus_of(MenuSection::ControllerOrder, 1));
    result = picker.update({UiAction::MenuMinus}, {}, kWidth, kHeight);
    CHECK(picker.swapping_controllers() && !picker.awaiting_confirmation());
    CHECK_EQ(picker.confirm_focus_wire(), 2);
    result = picker.update({UiAction::Left, UiAction::Up}, {}, kWidth, kHeight);
    CHECK(picker.swapping_controllers());
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.controller_swap_from == 1 && result.controller_swap_to == 0);
    CHECK(result.controller_opened == -1 && !picker.swapping_controllers());
    result = picker.update({UiAction::MenuMinus}, {}, kWidth, kHeight);
    CHECK(picker.swapping_controllers());
    result = picker.update({UiAction::Cancel}, {}, kWidth, kHeight);
    CHECK(!picker.swapping_controllers() && result.controller_swap_from == -1 && !result.close_requested);
    result = picker.update({UiAction::MenuMinus}, {}, kWidth, kHeight);
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(!picker.swapping_controllers() && result.controller_swap_from == -1 && result.controller_opened == -1);
    // The other device, told of it, shows the same row picked up.
    {
        LayoutPicker other(registry);
        other.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
        other.show(state, LayoutPicker::focus_of(MenuSection::ControllerOrder, 2), MenuConfirm::Swapping, 3);
        CHECK(other.swapping_controllers());
        CHECK_EQ(other.confirm_focus_wire(), 3);
    }
    picker.set_focus(LayoutPicker::focus_of(MenuSection::ControllerOrder, 3));

    // Change Order, from anywhere in the list: Add Controller goes, and the
    // list does nothing.
    result = picker.update({UiAction::MenuReset}, {}, kWidth, kHeight);
    CHECK(result.change_order_started);
    CHECK(picker.ordering_controllers() && !picker.awaiting_confirmation());
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 3);
    result = picker.update({UiAction::Up}, {}, kWidth, kHeight);
    result = picker.update({UiAction::MenuQuit}, {}, kWidth, kHeight);
    CHECK_EQ(result.controller_identified, -1);
    // A is nothing until a controller has been taken.
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(!result.change_order_done && result.controller_opened == -1);
    picker.set_ordering(0, false);
    CHECK_EQ(picker.confirm_focus_wire(), 1);
    // X skips the GamePad while it is the one waiting -- and only then.
    CHECK(picker.ordering_gamepad());
    result = picker.update({UiAction::MenuQuit}, {}, kWidth, kHeight);
    CHECK(result.change_order_skipped && result.controller_identified == -1);
    // A tap on the row waiting, and only there, is what a hidden touch
    // controller presses with.
    {
        int hits = 0;
        float hit_y = -1.0f;
        for (float y = 4.0f; y < kHeight; y += 8.0f) {
            for (float x = 4.0f; x < kWidth; x += 8.0f) {
                if (picker.ordering_row_tapped({tap(x, y)}, kWidth, kHeight)) {
                    ++hits;
                    hit_y = y;
                }
            }
        }
        CHECK(hits > 0);
        CHECK(!picker.ordering_row_tapped({tap(2.0f, 2.0f)}, kWidth, kHeight));
        picker.set_ordering(1, false);
        bool same_row = false;
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            same_row = same_row || picker.ordering_row_tapped({tap(x, hit_y)}, kWidth, kHeight);
        }
        CHECK(!same_row);
        picker.set_ordering(0, false);
    }
    picker.set_ordering(2, true);
    CHECK(!picker.ordering_gamepad());
    result = picker.update({UiAction::MenuQuit}, {}, kWidth, kHeight);
    CHECK(!result.change_order_skipped);
    CHECK_EQ(picker.confirm_focus_wire(), 3 | LayoutPicker::kOrderingAssigned);
    result = picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.change_order_done && picker.ordering_controllers());
    result = picker.update({UiAction::Cancel}, {}, kWidth, kHeight);
    CHECK(result.change_order_cancelled && picker.ordering_controllers() && picker.is_open());

    // The other device, told so: the row waiting, and that A is Done.
    LayoutPicker other(registry);
    other.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
    other.open(state);
    other.show(state, picker.focus(), picker.confirmation(), picker.confirm_focus_wire());
    CHECK(other.ordering_controllers());
    CHECK(other.ordering_waiting() == 2 && other.ordering_assigned());
    CHECK_EQ(other.items_in(MenuSection::ControllerOrder), 3);

    // Over: the list as it was, the cursor where it was.
    picker.end_ordering();
    CHECK(!picker.ordering_controllers());
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 4);
    CHECK(picker.focus() == LayoutPicker::focus_of(MenuSection::ControllerOrder, 3));
    other.show(state, picker.focus(), picker.confirmation(), picker.confirm_focus_wire());
    CHECK(!other.ordering_controllers());
    CHECK_EQ(other.items_in(MenuSection::ControllerOrder), 4);
    // The menu's own button closes it, keeping what was taken.
    picker.update({UiAction::MenuReset}, {}, kWidth, kHeight);
    result = picker.update({UiAction::ToggleMenu}, {}, kWidth, kHeight);
    CHECK(result.change_order_done && result.close_requested && !picker.ordering_controllers());

    // Eight players, as many as there can be: no Add Controller.
    std::vector<ControllerRowView> full = state.wii_u_controllers;
    for (int player = 2; player < ds::kPadPlayers; ++player) {
        ControllerRowView more = second;
        more.slot = PadSlot::player_number(player);
        full.push_back(more);
    }
    picker.open(state);
    picker.set_wii_u_controllers(full);
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 9);
    picker.set_wii_u_controllers(state.wii_u_controllers);
    CHECK_EQ(picker.items_in(MenuSection::ControllerOrder), 4);

    // From a host that lists no controllers: Controller Order and Cemu's rows.
    LayoutPickerState older = state;
    older.wii_u_controllers.clear();
    LayoutPicker before(registry);
    before.set_screens(system_profile(SystemId::WiiU).screens, SystemId::WiiU);
    before.open(older);
    CHECK_EQ(before.items_in(MenuSection::ControllerOrder), 2);
}

// Reset and Quit throw away something the player cannot get back, so neither
// happens on the press that asked for it.
void test_reset_and_quit_are_asked_about_first() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;

    for (const UiAction asked : {UiAction::MenuReset, UiAction::MenuQuit}) {
        LayoutPicker picker(registry);
        picker.open(state);

        const LayoutPickerResult raised = picker.update({asked}, {}, kWidth, kHeight);
        CHECK_MSG(!raised.reset_requested && !raised.quit_requested,
                  "a single press did the thing it was only supposed to ask about");
        CHECK_MSG(picker.awaiting_confirmation(), "nothing was asked before acting");
        CHECK_MSG(picker.is_open(), "the menu closed while it was still asking a question");

        const LayoutPickerResult answered =
            picker.update({UiAction::Confirm}, {}, kWidth, kHeight);
        const bool acted = asked == UiAction::MenuReset ? answered.reset_requested
                                                        : answered.quit_requested;
        CHECK_MSG(acted, "confirming did not carry out what was confirmed");
        CHECK_MSG(!picker.awaiting_confirmation(), "the question stayed up after being answered");
    }
}

void test_a_confirmation_can_be_backed_out_of() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;

    LayoutPicker picker(registry);
    picker.open(state);
    picker.update({UiAction::MenuQuit}, {}, kWidth, kHeight);
    CHECK(picker.awaiting_confirmation());

    const LayoutPickerResult backed = picker.update({UiAction::Cancel}, {}, kWidth, kHeight);
    CHECK_MSG(!backed.quit_requested, "backing out of the question quit anyway");
    CHECK_MSG(!backed.close_requested, "backing out of the question also closed the menu");
    CHECK_MSG(!picker.awaiting_confirmation(), "the question stayed up after being dismissed");
    CHECK_MSG(picker.is_open(), "the menu did not survive a dismissed question");
}

// While a question is up it is the only thing on screen, so nothing behind it
// moves, cycles or opens -- including a finger landing on a button.
void test_nothing_else_answers_while_a_confirmation_is_up() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.session_active = true;
    state.max_render_scale = 3;

    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker picker(registry);
            picker.open(state);
            picker.update({UiAction::MenuReset}, {}, kWidth, kHeight);
            const LayoutPickerResult result =
                picker.update({UiAction::Right, UiAction::Down, UiAction::MenuDisconnect},
                              {tap(x, y)}, kWidth, kHeight);
            CHECK_MSG(!result.selection_changed && !result.audio_target_changed &&
                          !result.handedness_changed && !result.cursor_mode_changed &&
                          !result.screen_gap_toggled && !result.disconnect_requested &&
                          !result.render_scale_changed,
                      "the menu under a confirmation still answered a press");
        }
    }
}

void test_disconnect_is_the_plus_button_and_only_in_a_session() {
    LayoutRegistry registry;
    LayoutPickerState alone;
    alone.layout_id = registry.at(0).id;

    LayoutPicker solo(registry);
    solo.open(alone);
    CHECK_MSG(!solo.update({UiAction::MenuDisconnect}, {}, kWidth, kHeight).disconnect_requested,
              "a device with nothing connected to it offered to disconnect");

    LayoutPickerState paired = alone;
    paired.session_active = true;
    LayoutPicker picker(registry);
    picker.open(paired);
    CHECK_MSG(picker.update({UiAction::MenuDisconnect}, {}, kWidth, kHeight).disconnect_requested,
              "plus did not end the session");

    // And the menu is still standing afterwards. Whether it goes away is the
    // app's call -- it stays up when the other device was the one that left --
    // so a menu that put itself away here would leave that decision with
    // nothing behind it: a blurred game, no menu on top of it, and no press
    // left that anything would answer.
    CHECK_MSG(picker.is_open(),
              "the menu closed itself on the way out of a session, leaving nothing to draw and "
              "nothing to press");
    CHECK_MSG(picker.update({UiAction::Cancel}, {}, kWidth, kHeight).close_requested,
              "the menu had stopped answering presses after the session ended");
}

// The menu belongs to whichever device runs the game. The other one holds no
// copy of it: it is handed the whole thing every frame and shows that, which is
// the only arrangement where the two cannot end up disagreeing.
void test_a_shown_menu_takes_everything_it_is_given() {
    LayoutRegistry registry;
    LayoutPicker picker(registry);

    LayoutPickerState opened;
    opened.layout_id = registry.at(0).id;
    opened.session_active = true;
    picker.open(opened);

    LayoutPickerState from_host = opened;
    from_host.layout_id = "vertical";
    from_host.audio_target = AudioTarget::BottomScreen;
    from_host.left_handed_layouts = {"upper_focus"};
    from_host.bilinear_filtering = true;
    const int focus = LayoutPicker::focus_of(MenuSection::Options, 1);
    picker.show(from_host, focus, MenuConfirm::None);

    CHECK_STR_EQ(picker.selected_layout_id(), "vertical");
    CHECK(picker.audio_target() == AudioTarget::BottomScreen);
    CHECK(picker.handedness_of("upper_focus") == Handedness::Left);
    CHECK(picker.handedness_of("touch_focus") == Handedness::Right);
    CHECK_EQ(picker.filtering(), true);
    CHECK_EQ(picker.focus(), focus);

    // Including a question the other device put up, and taking it away again.
    picker.show(from_host, focus, MenuConfirm::Quit);
    CHECK(picker.awaiting_confirmation());
    picker.show(from_host, focus, MenuConfirm::None);
    CHECK(!picker.awaiting_confirmation());
}

// The options have to be rebuilt before the cursor is placed: a focus names
// a row, so a cursor sent for the longer list would be refused if the list it
// landed against were still the old one.
void test_entries_are_rebuilt_before_the_cursor_lands() {
    LayoutRegistry registry;
    LayoutPicker picker(registry);

    LayoutPickerState few;
    few.layout_id = registry.at(0).id;
    few.session_active = true;
    picker.open(few);

    // The first row this menu's Options has no entry for, found by asking for
    // each in turn: one it does not have is ignored, so the cursor stops.
    int beyond = 0;
    while (beyond < LayoutPicker::kSectionStride - 1) {
        const int focus = LayoutPicker::focus_of(MenuSection::Options, beyond);
        picker.show(few, focus, MenuConfirm::None);
        if (picker.focus() != focus) break;
        ++beyond;
    }
    CHECK_MSG(beyond > 0 && beyond < LayoutPicker::kSectionStride - 1,
              "could not find the end of the menu's options");

    LayoutPickerState more = few;
    more.max_render_scale = 3;          // adds the render scale option
    more.right_stick_choosable = true;  // and the right stick one
    const int focus = LayoutPicker::focus_of(MenuSection::Options, beyond);
    picker.show(more, focus, MenuConfirm::None);
    CHECK_MSG(picker.focus() == focus,
              "a cursor sent for a menu with more options landed against the old list");
}

// A tap is a press and a release in the same place. A finger that landed
// somewhere else and slid onto a button was not aiming at it, and one that
// landed on a button and slid off was taking it back.
void test_a_button_only_answers_a_tap_aimed_at_it() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.session_active = true;

    int aimed = 0;
    int slid_on = 0;
    int slid_off = 0;
    for (float y = 4.0f; y < kHeight; y += 8.0f) {
        for (float x = 4.0f; x < kWidth; x += 8.0f) {
            LayoutPicker direct(registry);
            open_on(direct, state, MenuSection::Layout);
            if (direct.update({}, choose_at(x, y), kWidth, kHeight).selection_changed) ++aimed;

            // Down in the far corner, up here.
            LayoutPicker onto(registry);
            open_on(onto, state, MenuSection::Layout);
            if (onto.update({}, {slide_onto(kWidth - 2.0f, kHeight - 2.0f, x, y)}, kWidth, kHeight)
                    .selection_changed) {
                ++slid_on;
            }

            // Down here, up in the far corner.
            LayoutPicker away(registry);
            open_on(away, state, MenuSection::Layout);
            if (away.update({}, {slide_onto(x, y, kWidth - 2.0f, kHeight - 2.0f)}, kWidth, kHeight)
                    .selection_changed) {
                ++slid_off;
            }
        }
    }
    CHECK_MSG(aimed > 0, "no tap anywhere in the menu picked a layout");
    CHECK_MSG(slid_on == 0,
              std::to_string(slid_on) + " taps that began somewhere else still picked a layout");
    CHECK_MSG(slid_off == 0,
              std::to_string(slid_off) + " taps that were slid away from still picked a layout");
}

// The control prompts along the bottom are buttons too: a finger on one means
// the same as pressing what it shows.
//
// Where they are is decided while the row is drawn, from the glyph artwork's
// own proportions, so the menu is drawn once first. Nothing here has a GL
// context and nothing needs one: every draw is a no-op without a program, and
// the row writes down where its prompts went either way.
void test_tapping_a_control_prompt_presses_its_button() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.session_active = true;

    LayoutPicker picker(registry);
    picker.open(state);
    CHECK_MSG(picker.guide_button_at(kWidth * 0.5f, kHeight * 0.5f) == ButtonGlyph::Count,
              "a menu that has never been drawn claimed a prompt was under the finger");

    QuadRenderer quads;
    TextRenderer text;
    ButtonGlyphSheet glyphs;
    picker.render(quads, text, glyphs, kWidth, kHeight, "Game");

    // Find each prompt the way a finger does, and check it does what it says.
    // Disconnect, Reset and Quit are in the list now, so the row is only
    // Settings, Back and OK.
    bool pressed_resume = false;
    bool asked_for_settings = false;
    bool found_other = false;
    for (float y = 2.0f; y < kHeight; y += 4.0f) {
        for (float x = 2.0f; x < kWidth; x += 4.0f) {
            const ButtonGlyph under = picker.guide_button_at(x, y);
            if (under == ButtonGlyph::Count) continue;
            if (under != ButtonGlyph::A && under != ButtonGlyph::B &&
                under != ButtonGlyph::Plus) {
                found_other = true;
            }

            LayoutPicker fresh(registry);
            fresh.open(state);
            fresh.render(quads, text, glyphs, kWidth, kHeight, "Game");
            const LayoutPickerResult result = fresh.update({}, {tap(x, y)}, kWidth, kHeight);
            if (under == ButtonGlyph::B && result.close_requested) pressed_resume = true;
            if (under == ButtonGlyph::Plus && result.settings_requested) {
                asked_for_settings = true;
            }
        }
    }
    CHECK_MSG(pressed_resume, "tapping Back on the list did not close the menu");
    CHECK_MSG(asked_for_settings, "tapping Settings did not ask for them");
    CHECK_MSG(!found_other, "the guide still names a button whose entry moved into the list");
}

// A companion arriving changes what the menu offers, so the row is rebuilt
// rather than left as it was when the menu opened -- two menus with different
// entries put the same cursor on different things.
void test_the_menu_follows_a_device_arriving_and_leaving() {
    LayoutRegistry registry;
    LayoutPickerState alone;
    alone.layout_id = registry.at(0).id;
    alone.session_active = false;

    LayoutPicker picker(registry);
    picker.open(alone);

    // What a companion brings: Disconnect, and Sound under Options.
    const auto options = [&] {
        int count = 0;
        while (count < LayoutPicker::kSectionStride - 1) {
            const int focus = LayoutPicker::focus_of(MenuSection::Options, count);
            picker.set_focus(focus);
            if (picker.focus() != focus) break;
            ++count;
        }
        return count;
    };
    const auto can_disconnect = [&] {
        picker.set_focus(LayoutPicker::focus_of(MenuSection::Disconnect));
        return picker.section() == MenuSection::Disconnect;
    };
    const int alone_options = options();
    CHECK(!can_disconnect());

    picker.set_session_active(true);
    CHECK_MSG(options() > alone_options && can_disconnect(),
              "a companion arriving did not add the entries that come with it");
    CHECK_MSG(picker.update({UiAction::MenuDisconnect}, {}, kWidth, kHeight).disconnect_requested,
              "the menu would not disconnect from a device that had just arrived");

    picker.set_session_active(false);
    CHECK_MSG(options() == alone_options && !can_disconnect(),
              "a companion leaving did not take its entries away again");
}

// The Standard layout is the console's own arrangement, drawn from the shape of
// the console itself. A Wii U is a box under a television and a pad in your
// hands, which is not a shape two screens sit inside -- so there is no Standard
// to offer, and offering it anyway meant a tile that drew nothing and a game
// that started onto a black window.
void test_a_console_with_no_shape_of_its_own_is_not_offered_its_own_shape() {
    LayoutRegistry registry;
    const std::vector<std::string> handheld =
        layouts_offered_for(registry, SystemId::Ds, system_profile(SystemId::Ds).screens);

    const auto offers = [](const std::vector<std::string>& ids, const std::string& id) {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
    // Standard is hidden for now -- kept, but not offered. See Layout::hidden.
    CHECK_MSG(!offers(handheld, "standard"), "the hidden Standard layout is still offered");
    for (const char* offered : {"upper_on_tv", "horizontal"}) {
        CHECK_MSG(offers(handheld, offered), std::string(offered) + " is not offered for a DS");
    }

    // Vertical Screens and Side-by-Side stand in for a DS's hinge, so both are
    // offered there.
    for (const char* hinge : {"vertical", "side_by_side"}) {
        CHECK_MSG(offers(handheld, hinge),
                  "a console with a hinge stopped being offered the layout standing in for it");
    }
    // Standing in for a Wii U's screen that is ever the whole of the game
    // rather than half of one, so a console with a hinge has no use for
    // either.
    for (const char* solo : {"tv_only", "gamepad_only"}) {
        CHECK_MSG(!offers(handheld, solo),
                  "a console with no screen that stands alone was offered one anyway");
    }

    // A Wii U itself offers no layout at all any more: which single screen it
    // shows was decided once, at connect, and its menu is the plain list
    // test_wii_u_menu_has_its_own_sections covers instead -- see rebuild_tiles().
    const std::vector<std::string> wii_u =
        layouts_offered_for(registry, SystemId::WiiU, system_profile(SystemId::WiiU).screens);
    CHECK_MSG(wii_u.empty(), "a Wii U's menu still offered a layout to pick");
}

// The settings belong to the machine running the game, and the menu is the one
// place both players can reach from. So the prompt is always there, it is
// leftmost -- it is the only one on that row about the machine rather than
// about the game -- and pressing it asks rather than doing anything itself.
void test_the_settings_prompt_is_there_and_is_leftmost() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = LayoutRegistry::fallback_id();
    // With a second device connected, so the row is as long as it ever gets and
    // "leftmost" is a claim about something rather than about a row of one.
    state.session_active = true;

    // Where each prompt ended up, found by touching the row rather than by
    // being told: the row is laid out from the glyph artwork's own proportions,
    // which only the drawing side knows.
    QuadRenderer quads;
    TextRenderer text;
    ButtonGlyphSheet glyphs;
    LayoutPicker picker(registry);
    picker.open(state);
    picker.render(quads, text, glyphs, kWidth, kHeight, "Game");

    float leftmost_settings = kWidth;
    float leftmost_other = kWidth;
    bool found_settings = false;
    for (float y = 4.0f; y < kHeight; y += 4.0f) {
        for (float x = 4.0f; x < kWidth; x += 4.0f) {
            const ButtonGlyph glyph = picker.guide_button_at(x, y);
            if (glyph == ButtonGlyph::Count) continue;
            if (glyph == ButtonGlyph::Plus) {
                found_settings = true;
                leftmost_settings = std::min(leftmost_settings, x);
            } else {
                leftmost_other = std::min(leftmost_other, x);
            }
        }
    }
    CHECK_MSG(found_settings, "the menu offers no way to reach the settings");
    CHECK_MSG(leftmost_settings < leftmost_other,
              "the settings prompt is not the leftmost one on the row");

    // And it asks rather than answering: the caller puts the screen up, because
    // on a host it is the caller that knows whose settings these are.
    LayoutPicker pressing(registry);
    pressing.open(state);
    const LayoutPickerResult result =
        pressing.update({UiAction::MenuSettings}, {}, kWidth, kHeight);
    CHECK_MSG(result.settings_requested, "pressing - in the menu asked for nothing");
    CHECK_MSG(!result.close_requested,
              "asking for the settings also closed the menu, so there would be nothing to come "
              "back to");
}

}  // namespace

// The menu opens where it was put away: the same section, and inside it when
// the cursor was in there. The
// first time in a run it opens at the top, the way NSO's does, and a section
// the menu no longer has -- save states on a game without them -- starts
// from the top again.
// A Wii U's menu shown in place of the game has no Continue. Closed on
// Continue, shown there in between, and opened over the game again: still on
// Continue, not on what the menu in between started on.
void test_a_wii_u_menu_closed_on_continue_opens_on_it_again() {
    LayoutRegistry registry;
    LayoutPickerState over_game;
    over_game.layout_id = registry.at(0).id;
    LayoutPickerState in_place = over_game;
    in_place.embedded = true;

    LayoutPicker picker(registry);
    open_wii_u(picker, over_game);
    picker.update({UiAction::Down}, {}, kWidth, kHeight);
    picker.update({UiAction::Up}, {}, kWidth, kHeight);
    CHECK(picker.section() == MenuSection::Continue);
    picker.close();
    picker.open(in_place);
    CHECK(picker.section() == MenuSection::Options);
    picker.close();
    picker.open(over_game);
    CHECK_MSG(picker.section() == MenuSection::Continue,
              "the menu forgot it was closed on Continue");

    // Moved in between, the move is what counts.
    picker.close();
    picker.open(in_place);
    picker.update({UiAction::Down}, {}, kWidth, kHeight);
    const MenuSection moved_to = picker.section();
    picker.close();
    picker.open(over_game);
    CHECK(picker.section() == moved_to);
}

void test_the_menu_reopens_where_it_was_closed() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.save_points_available = true;

    LayoutPicker picker(registry);
    picker.open(state);
    CHECK(picker.section() == MenuSection::Continue);

    // Down to Options, across into it, back out to the list with B, and
    // closed with the menu button from in there -- that one closes it
    // wherever the cursor is.
    while (picker.section() != MenuSection::Options) {
        picker.update({UiAction::Down}, {}, kWidth, kHeight);
    }
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    CHECK(!picker.update({UiAction::Cancel}, {}, kWidth, kHeight).close_requested);
    CHECK(picker.section() == MenuSection::Options);
    picker.update({UiAction::Right}, {}, kWidth, kHeight);
    CHECK(picker.on_content());
    CHECK(picker.update({UiAction::ToggleMenu}, {}, kWidth, kHeight).close_requested);
    picker.close();

    picker.open(state);
    CHECK_MSG(picker.section() == MenuSection::Options,
              "the menu did not open on the section it was closed on");
    CHECK_MSG(picker.on_content(), "the menu did not open where in the section it was closed");
    picker.update({UiAction::Cancel}, {}, kWidth, kHeight);
    CHECK(!picker.on_content());

    // Closed on Load Save State, then opened for a game that has none.
    while (picker.section() != MenuSection::LoadSavePoint) {
        picker.update({UiAction::Up}, {}, kWidth, kHeight);
    }
    picker.close();
    LayoutPickerState without = state;
    without.save_points_available = false;
    picker.open(without);
    CHECK(picker.section() == MenuSection::Continue);
}

// L3 flips between the two focus layouts, and the stylus stays on the side it
// was on: the player's hand has not changed because the layout did.
void test_the_layout_swap_keeps_the_stylus_hand() {
    LayoutRegistry registry;
    bool found_a_pair = false;
    for (const Layout& layout : registry.layouts()) {
        const LayoutSwap swap = layout_swap_from(registry, layout);
        if (swap.layout_id.empty()) continue;
        const Layout* other = registry.find(swap.layout_id);
        CHECK(other != nullptr);
        if (other == nullptr) continue;
        // Paired both ways, so L3 twice comes back.
        CHECK_STR_EQ(layout_swap_from(registry, *other).layout_id, layout.id);
        if (layout_has_handedness(layout) && layout_has_handedness(*other)) {
            CHECK_MSG(swap.keeps_hand, layout.id + " to " + other->id + " dropped the hand");
            found_a_pair = true;
        }
    }
    CHECK_MSG(found_a_pair, "no pair of layouts with a hand to swap between, so this says nothing");
    // A layout that pairs with nothing goes nowhere.
    Layout alone = registry.at(0);
    alone.swap_layout_id.clear();
    CHECK(layout_swap_from(registry, alone).layout_id.empty());
}

// The popup a resumed game waits under: A or B puts it away, and so does a
// tap on its OK -- but a tap anywhere else, or a press of anything else, does
// not, so a player reaching for the game cannot wave it away by accident.
void test_the_resume_popup_is_put_away_with_ok() {
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 800.0f;
    const std::string said = kResumedNotice;
    CHECK(notice_popup_answered({UiAction::Confirm}, {}, kWidth, kHeight, said));
    CHECK(notice_popup_answered({UiAction::Cancel}, {}, kWidth, kHeight, said));
    CHECK(!notice_popup_answered({}, {}, kWidth, kHeight, said));
    CHECK(!notice_popup_answered({UiAction::Up, UiAction::ToggleMenu, UiAction::SwapLayout}, {},
                                 kWidth, kHeight, said));
    const NoticePopupGeometry geometry = notice_popup_geometry(kWidth, kHeight, said);
    // Inside the window, centred, with its OK along the bottom of the box.
    CHECK(geometry.dialog.x > 0.0f && geometry.dialog.x + geometry.dialog.w < kWidth);
    CHECK(geometry.accept.y > geometry.dialog.y);
    CHECK(geometry.accept.y + geometry.accept.h <= geometry.dialog.y + geometry.dialog.h);
    const float ok_x = geometry.accept.x + geometry.accept.w * 0.5f;
    const float ok_y = geometry.accept.y + geometry.accept.h * 0.5f;
    CHECK(notice_popup_answered({}, {tap(ok_x, ok_y)}, kWidth, kHeight, said));
    CHECK(!notice_popup_answered({}, {tap(ok_x, geometry.dialog.y - 20.0f)}, kWidth, kHeight, said));
    CHECK(!notice_popup_answered({}, {slide_onto(10.0f, 10.0f, ok_x, ok_y)}, kWidth, kHeight, said));
}

// Where there is a mouse to point with, a Wii U's list has a Pointer row too,
// under Continue and Controller Order: the DS menu's Options entry, for Cemu's window. A
// flips it in place, as do Left and Right; nothing else on the list does.
void test_wii_u_options_are_this_games() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.screens_swappable = true;
    state.screens_swap_value_shown = true;
    state.cursor_choosable = true;
    state.producer_options = {{"Upscaling", "Bicubic"}, {"CPU mode", "Auto"}};

    // Swap Screens, the pointer, then Cemu's own, each stepped by A as a DS
    // menu's options are; Left goes back to the sections.
    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    open_on(picker, state, MenuSection::Options);
    press(picker, UiAction::Right);
    CHECK(picker.on_content());
    CHECK(press(picker, UiAction::Confirm).screens_swap_toggled);
    press(picker, UiAction::Down);
    CHECK(press(picker, UiAction::Confirm).cursor_mode_changed);
    press(picker, UiAction::Down);
    CHECK_EQ(press(picker, UiAction::Confirm).producer_option, 0);
    press(picker, UiAction::Down);
    CHECK_EQ(press(picker, UiAction::Confirm).producer_option, 1);
    press(picker, UiAction::Down);
    CHECK_EQ(press(picker, UiAction::Confirm).producer_option, 1);  // the last, and no further
    press(picker, UiAction::Left);
    CHECK(!picker.on_content() && picker.section() == MenuSection::Options);

    // Cemu's arriving while the menu is up adds its rows in place.
    picker.set_producer_options({{"Upscaling", "Bicubic"}, {"Aspect ratio", "Original"},
                                 {"CPU mode", "Auto"}});
    press(picker, UiAction::Right);
    for (int step = 0; step < 4; ++step) press(picker, UiAction::Down);
    CHECK_EQ(press(picker, UiAction::Confirm).producer_option, 2);

    // Graphics packs first, a page of their own, where Cemu has them.
    state.graphic_packs_available = true;
    LayoutPicker packs(registry);
    open_wii_u(packs, state);
    open_on(packs, state, MenuSection::Options);
    press(packs, UiAction::Right);
    const LayoutPickerResult opened = press(packs, UiAction::Confirm);
    CHECK_MSG(opened.graphic_packs_requested && opened.producer_option < 0,
              "the first of the Options did not open Graphics Packs");
    state.graphic_packs_available = false;

    // One of Cemu's, with its choices: a popup, beside the row, on both
    // devices -- the second drawing it from what the first says.
    {
        LayoutPickerState with_choices = state;
        with_choices.producer_options = {{"Upscaling", "Bicubic"}, {"CPU mode", "Auto"}};
        with_choices.producer_choices = {{"Bilinear", "Bicubic", "Hermite"}, {"Auto", "Multi-core"}};
        LayoutPicker host(registry);
        open_wii_u(host, with_choices);
        open_on(host, with_choices, MenuSection::Options);
        host.update({UiAction::Right}, {}, kWidth, kHeight);
        host.update({UiAction::Down}, {}, kWidth, kHeight);
        host.update({UiAction::Down}, {}, kWidth, kHeight);  // Upscaling
        CHECK_EQ(host.update({UiAction::Confirm}, {}, kWidth, kHeight).producer_option, -1);
        CHECK(host.confirmation() == MenuConfirm::Choice);
        CHECK_EQ(host.confirm_focus_wire(), 2);  // Bicubic, in effect
        host.update({UiAction::Down}, {}, kWidth, kHeight);

        LayoutPicker other(registry);
        open_wii_u(other, with_choices);
        other.show(with_choices, host.focus(), host.confirmation(), host.confirm_focus_wire());
        CHECK_MSG(other.confirmation() == MenuConfirm::Choice,
                  "the other device did not draw the popup for one of Cemu's options");
        CHECK_EQ(other.confirm_focus_wire(), 3);

        const LayoutPickerResult chosen = host.update({UiAction::Confirm}, {}, kWidth, kHeight);
        CHECK_EQ(chosen.producer_option, 0);
        CHECK_EQ(chosen.option_steps, 1);
    }

    // With a second device, the screens trade there and then: no value.
    state.screens_swap_value_shown = false;
    state.cursor_choosable = false;
    state.producer_options.clear();
    LayoutPicker paired(registry);
    open_wii_u(paired, state);
    open_on(paired, state, MenuSection::Options);
    press(paired, UiAction::Right);
    CHECK(press(paired, UiAction::Confirm).screens_swap_toggled);
}

// FSR's sharpness: a slider, moved by Left and Right and set by a tap along
// it -- and greyed out, passed over and untappable, unless FSR is chosen.
// Held, a slider goes a step at a time for its first second, then two, then
// five, landing on round values; a turn the other way starts it slow again.
void test_held_slider_speeds_up() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.cursor_choosable = false;
    state.producer_options = {{"Upscaling", "AMD FSR"}, {"FSR Sharpness", "30%"}};
    std::vector<std::string> steps;
    for (int percent = 0; percent <= 100; ++percent) steps.push_back(std::to_string(percent) + "%");
    state.producer_choices = {{"Bilinear", "Bicubic", "AMD FSR"}, steps};
    state.producer_flags = {0, kProducerOptionSlider};

    LayoutPicker picker(registry);
    picker.set_repeat_source([](UiAction direction) { return direction == UiAction::Right; });
    open_wii_u(picker, state);
    open_on(picker, state, MenuSection::Options);
    press(picker, UiAction::Right);
    press(picker, UiAction::Down);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::Options, 1));
    const auto set_to = [&](int percent) {
        state.producer_options[1].second = std::to_string(percent) + "%";
        picker.set_producer_options(state.producer_options, state.producer_choices, -1, state.producer_flags);
    };
    const auto right = [&]() { return press(picker, UiAction::Right).option_steps; };
    CHECK_EQ(right(), 1);  // 30% to 31%
    set_to(31);
    CHECK_EQ(right(), 1);  // still the first second
    set_to(32);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    CHECK_EQ(right(), 2);  // 32% to 34%
    set_to(34);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    CHECK_EQ(right(), 1);  // 34% to 35%, onto a fifth
    set_to(35);
    CHECK_EQ(right(), 5);  // 35% to 40%
    set_to(40);
    // Left, not held: a single step down, whatever came before.
    CHECK_EQ(press(picker, UiAction::Left).option_steps, 100);  // 40% to 39%, round from 100%
    // Near the top, held, it stops at 100%.
    set_to(99);
    picker.set_repeat_source([](UiAction) { return true; });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    right();
    std::this_thread::sleep_for(std::chrono::milliseconds(1800));
    CHECK_EQ(right(), 1);  // 99% to 100%, not past it
}

void test_wii_u_options_slider_and_greyed_out() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.cursor_choosable = false;
    state.producer_options = {{"Upscaling", "AMD FSR 1"}, {"FSR Sharpness", "80%"}, {"Aspect Ratio", "Original"}};
    std::vector<std::string> steps;
    for (int tenths = 0; tenths <= 10; ++tenths) steps.push_back(std::to_string(tenths * 10) + "%");
    state.producer_choices = {{"Bilinear", "Bicubic", "AMD FSR 1"}, steps, {"Original", "Stretched"}};
    state.producer_flags = {0, kProducerOptionSlider, 0};

    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    open_on(picker, state, MenuSection::Options);
    press(picker, UiAction::Right);
    press(picker, UiAction::Down);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::Options, 1));
    // A does nothing on a slider: no popup, no change.
    const LayoutPickerResult confirmed = press(picker, UiAction::Confirm);
    CHECK_EQ(confirmed.producer_option, -1);
    CHECK(picker.confirmation() == MenuConfirm::None);
    // Right a step up, Left a step down, each as so many steps on.
    LayoutPickerResult up = press(picker, UiAction::Right);
    CHECK_EQ(up.producer_option, 1);
    CHECK_EQ(up.option_steps, 1);
    LayoutPickerResult down = press(picker, UiAction::Left);
    CHECK_EQ(down.producer_option, 1);
    CHECK_EQ(down.option_steps, 10);  // 80% to 70%: ten on, round from 100%
    CHECK(picker.on_content());       // Left on a slider stays on it

    // At either end, no further.
    picker.set_producer_options(state.producer_options, state.producer_choices, -1, state.producer_flags);
    {
        LayoutPickerState top = state;
        top.producer_options[1].second = "100%";
        picker.set_producer_options(top.producer_options, top.producer_choices, -1, top.producer_flags);
        CHECK_EQ(press(picker, UiAction::Right).producer_option, -1);
        top.producer_options[1].second = "0%";
        picker.set_producer_options(top.producer_options, top.producer_choices, -1, top.producer_flags);
        CHECK_EQ(press(picker, UiAction::Left).producer_option, -1);
        CHECK(picker.on_content());
        picker.set_producer_options(state.producer_options, state.producer_choices, -1, state.producer_flags);
    }

    // A tap along it sets it there: find its track on the row.
    float row_y = -1.0f;
    for (float y = 0.0f; y < kHeight && row_y < 0.0f; y += 2.0f) {
        for (float x = kWidth * 0.3f; x < kWidth; x += 8.0f) {
            if (picker.entry_at(x, y, kWidth, kHeight) >= LayoutPicker::kSliderEntryBase) {
                row_y = y;
                break;
            }
        }
    }
    CHECK_MSG(row_y >= 0.0f, "no slider to tap on the FSR Sharpness row");
    float least_x = -1.0f;
    float most_x = -1.0f;
    for (float x = 0.0f; x < kWidth; x += 1.0f) {
        const int entry = picker.entry_at(x, row_y, kWidth, kHeight);
        if (entry < LayoutPicker::kSliderEntryBase) continue;
        if (least_x < 0.0f) least_x = x;
        most_x = x;
    }
    const LayoutPickerResult at_least = picker.update({}, {tap(least_x, row_y)}, kWidth, kHeight);
    CHECK_EQ(at_least.producer_option, 1);
    CHECK_EQ(at_least.option_steps, 3);  // 80% to 0%, round from 100%
    const LayoutPickerResult at_most = picker.update({}, {tap(most_x, row_y)}, kWidth, kHeight);
    CHECK_EQ(at_most.producer_option, 1);
    CHECK_EQ(at_most.option_steps, 2);  // 80% to 100%
    // Slid along it and lifted, it is set where the finger lifted.
    const LayoutPickerResult slid =
        picker.update({}, {slide_onto(least_x, row_y, most_x, row_y)}, kWidth, kHeight);
    CHECK_EQ(slid.producer_option, 1);
    CHECK_EQ(slid.option_steps, 2);

    // Another upscaler: greyed out. The cursor on it goes to the row above,
    // Down passes over it, and a tap on it does nothing.
    LayoutPickerState other = state;
    other.producer_options[0].second = "Bicubic";
    other.producer_flags = {0, kProducerOptionSlider | kProducerOptionUnavailable, 0};
    picker.set_producer_options(other.producer_options, other.producer_choices, -1, other.producer_flags);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::Options, 0));
    press(picker, UiAction::Down);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::Options, 2));
    press(picker, UiAction::Up);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::Options, 0));
    CHECK_EQ(picker.entry_at(most_x, row_y, kWidth, kHeight), -1);
    const LayoutPickerResult tapped_grey = picker.update({}, choose_at(most_x, row_y), kWidth, kHeight);
    CHECK_EQ(tapped_grey.producer_option, -1);
    CHECK_EQ(picker.focus(), LayoutPicker::focus_of(MenuSection::Options, 0));
}

// A finger held on the slider moves the knob with it -- a percent at a
// time, and never the list under it -- and sets it where it lifts.
void test_wii_u_slider_follows_a_held_finger() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.cursor_choosable = false;
    state.producer_options = {{"Upscaling", "AMD FSR"}, {"FSR Sharpness", "30%"}};
    std::vector<std::string> percents;
    for (int percent = 0; percent <= 100; ++percent) percents.push_back(std::to_string(percent) + "%");
    state.producer_choices = {{"Bicubic", "AMD FSR"}, percents};
    state.producer_flags = {0, kProducerOptionSlider};
    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    open_on(picker, state, MenuSection::Options);
    press(picker, UiAction::Right);
    press(picker, UiAction::Down);
    // A percent a step.
    const LayoutPickerResult up = press(picker, UiAction::Right);
    CHECK_EQ(up.producer_option, 1);
    CHECK_EQ(up.option_steps, 1);

    float row_y = -1.0f;
    float least_x = -1.0f;
    float most_x = -1.0f;
    for (float y = 0.0f; y < kHeight && row_y < 0.0f; y += 2.0f) {
        for (float x = 0.0f; x < kWidth; x += 1.0f) {
            if (picker.entry_at(x, y, kWidth, kHeight) < LayoutPicker::kSliderEntryBase) continue;
            row_y = y;
            if (least_x < 0.0f) least_x = x;
            most_x = x;
        }
    }
    CHECK_MSG(row_y >= 0.0f, "no slider on the FSR Sharpness row");
    const float middle = (least_x + most_x) * 0.5f;
    // Held, then moved to the middle: nothing set yet.
    set_live_pointer(true, least_x, row_y);
    set_live_pointer(true, middle, row_y);
    PointerEvent down = tap(least_x, row_y);
    down.released = false;
    down.pressed = true;
    CHECK_EQ(picker.update({}, {down}, kWidth, kHeight).producer_option, -1);
    CHECK_EQ(picker.update({}, {}, kWidth, kHeight).producer_option, -1);
    // Lifted there: set to the middle, or within a percent of it.
    set_live_pointer(false, middle, row_y);
    const LayoutPickerResult lifted = picker.update({}, {slide_onto(least_x, row_y, middle, row_y)}, kWidth, kHeight);
    CHECK_EQ(lifted.producer_option, 1);
    const int landed = (30 + lifted.option_steps) % 101;
    CHECK_MSG(landed >= 49 && landed <= 51, "the slider was not set where the finger lifted");
}

void test_wii_u_amiibo_are_listed_to_choose_from() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    state.amiibo_available = true;
    for (int index = 0; index < 40; ++index) state.amiibo.push_back("Amiibo " + std::to_string(index));
    state.amiibo_folder = "/home/deck/amiibo";

    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    open_on(picker, state, MenuSection::Amiibo);
    CHECK(press(picker, UiAction::Confirm).amiibo_chosen == -1);  // into the list first
    CHECK(picker.on_content());
    CHECK_EQ(press(picker, UiAction::Confirm).amiibo_chosen, 0);
    // Down a long way, past what fits: the list follows, and its last row
    // looks in another folder.
    for (int step = 0; step < 39; ++step) press(picker, UiAction::Down);
    CHECK_EQ(press(picker, UiAction::Confirm).amiibo_chosen, 39);
    press(picker, UiAction::Down);
    const LayoutPickerResult folder = press(picker, UiAction::Confirm);
    CHECK(folder.amiibo_folder_requested && folder.amiibo_chosen == -1);
    // The focus says where, past what a byte holds, and comes back the same.
    const int focus = picker.focus();
    CHECK(focus >= LayoutPicker::kWideFocusBase);
    LayoutPicker other(registry);
    open_wii_u(other, state);
    other.set_focus(focus);
    CHECK(other.section() == MenuSection::Amiibo && other.on_content());
    CHECK_EQ(press(other, UiAction::Confirm).amiibo_folder_requested, true);

    // None found: only the row that looks elsewhere.
    state.amiibo.clear();
    LayoutPicker empty(registry);
    open_wii_u(empty, state);
    open_on(empty, state, MenuSection::Amiibo);
    press(empty, UiAction::Confirm);
    CHECK(press(empty, UiAction::Confirm).amiibo_folder_requested);
}

// Scan amiibo is offered only while the game looks for one -- the app leaves
// it out otherwise -- and a menu brought up while it does opens on it, at its
// first amiibo, or where it was in the list when it was closed there.
void test_wii_u_menu_opens_on_amiibo_when_the_game_wants_one() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    for (int index = 0; index < 5; ++index) state.amiibo.push_back("Amiibo " + std::to_string(index));

    LayoutPicker picker(registry);
    open_wii_u(picker, state);
    CHECK(picker.section() != MenuSection::Amiibo);
    picker.set_focus(LayoutPicker::focus_of(MenuSection::Options));
    picker.close();

    // Wanted: straight to the list, from wherever it was.
    state.amiibo_available = true;
    state.amiibo_wanted = true;
    picker.open(state);
    CHECK(picker.section() == MenuSection::Amiibo && picker.on_content());
    CHECK_EQ(press(picker, UiAction::Confirm).amiibo_chosen, 0);
    press(picker, UiAction::Down);
    press(picker, UiAction::Down);
    picker.close();

    // Already there: where it was in the list.
    picker.open(state);
    CHECK(picker.section() == MenuSection::Amiibo && picker.on_content());
    CHECK_EQ(press(picker, UiAction::Confirm).amiibo_chosen, 2);
    picker.close();

    // Not wanted, and not offered: the menu starts elsewhere, and goes back
    // to the same amiibo once it is wanted again.
    state.amiibo_available = false;
    state.amiibo_wanted = false;
    picker.open(state);
    CHECK(picker.section() != MenuSection::Amiibo);
    picker.close();
    state.amiibo_available = true;
    state.amiibo_wanted = true;
    picker.open(state);
    CHECK(picker.section() == MenuSection::Amiibo && picker.on_content());
    CHECK_EQ(press(picker, UiAction::Confirm).amiibo_chosen, 2);
}

// A 3DS game in Azahar for Dualscreen offers its amiibo the same way: a
// section of the menu while the game looks for one, opened on when it does.
void test_3ds_amiibo_are_listed_to_choose_from() {
    LayoutRegistry registry;
    LayoutPickerState state;
    state.layout_id = registry.at(0).id;
    for (int index = 0; index < 3; ++index) state.amiibo.push_back("Amiibo " + std::to_string(index));

    LayoutPicker picker(registry);
    picker.set_screens(system_profile(SystemId::ThreeDs).screens, SystemId::ThreeDs);
    picker.open(state);
    picker.set_focus(LayoutPicker::focus_of(MenuSection::Amiibo));
    CHECK(picker.section() != MenuSection::Amiibo);
    picker.close();

    state.amiibo_available = true;
    state.amiibo_wanted = true;
    picker.open(state);
    CHECK(picker.section() == MenuSection::Amiibo && picker.on_content());
    CHECK_EQ(press(picker, UiAction::Confirm).amiibo_chosen, 0);
    for (int step = 0; step < 3; ++step) press(picker, UiAction::Down);
    CHECK(press(picker, UiAction::Confirm).amiibo_folder_requested);
}

// A dropdown stays where it opened: moving through a list longer than it
// shows scrolls the list inside it, not the box. A finger drags the list, and
// the mouse wheel turns it, without choosing anything.
void test_a_dropdown_stays_where_it_opened() {
    std::vector<std::string> choices;
    for (int index = 0; index < 20; ++index) choices.push_back("Choice " + std::to_string(index));
    ChoicePopup popup;
    const PixelRect row{200.0f, 300.0f, 800.0f, 60.0f};
    popup.open(choices, 3, row);
    const auto top_edge = [&]() {
        for (float y = 0.0f; y < kHeight; y += 1.0f) {
            if (popup.contains(900.0f, y, kWidth, kHeight)) return y;
        }
        return -1.0f;
    };
    popup.update({}, {}, kWidth, kHeight);
    const float opened_at = top_edge();
    CHECK(opened_at >= 0.0f);
    for (int step = 0; step < 15; ++step) {
        popup.update({UiAction::Down}, {}, kWidth, kHeight);
        CHECK_EQ(top_edge(), opened_at);
    }
    CHECK_EQ(popup.focus(), 18);
    // L and R jump nowhere.
    popup.update({UiAction::PageUp, UiAction::PageDown}, {}, kWidth, kHeight);
    CHECK_EQ(popup.focus(), 18);
    for (int step = 0; step < 18; ++step) popup.update({UiAction::Up}, {}, kWidth, kHeight);
    CHECK_EQ(top_edge(), opened_at);
    CHECK_EQ(popup.focus(), 0);

    // The wheel, over it: what is under a point in it moves on, and nothing
    // is chosen.
    float x = 900.0f;
    float y = opened_at + 60.0f;
    while (popup.choice_at(x, y, kWidth, kHeight) < 0 && y < kHeight) y += 4.0f;
    const int under = popup.choice_at(x, y, kWidth, kHeight);
    set_live_wheel(-1.0f, x, y);
    const ChoicePopupResult turned = popup.update({}, {}, kWidth, kHeight);
    set_live_wheel(0.0f, 0.0f, 0.0f);
    CHECK(turned.chosen < 0 && !turned.closed);
    CHECK(popup.is_open());
    CHECK(popup.choice_at(x, y, kWidth, kHeight) > under);
    CHECK_EQ(top_edge(), opened_at);
}

// A long dropdown takes a good part of the screen, not all of it, and more
// than the six rows it once stopped at.
void test_a_long_dropdown_is_not_the_whole_screen_tall() {
    std::vector<std::string> choices;
    for (int index = 0; index < 40; ++index) choices.push_back("Choice " + std::to_string(index));
    ChoicePopup popup;
    popup.open(choices, 0, PixelRect{200.0f, 300.0f, 800.0f, 60.0f});
    popup.update({}, {}, kWidth, kHeight);
    float top = -1.0f;
    float bottom = -1.0f;
    for (float y = 0.0f; y < kHeight; y += 1.0f) {
        if (!popup.contains(900.0f, y, kWidth, kHeight)) continue;
        if (top < 0.0f) top = y;
        bottom = y;
    }
    CHECK(top >= 0.0f);
    const float tall = bottom - top + 1.0f;
    CHECK(tall < kHeight * 0.7f);
    CHECK(tall > kHeight * 0.4f);
}

// The other device's cursor, told again every pass, does not pull a list
// scrolled by a finger there back round to it: only a cursor that moved
// brings the list with it.
void test_a_dropdown_scrolled_from_the_other_device_stays_scrolled() {
    std::vector<std::string> choices;
    for (int index = 0; index < 40; ++index) choices.push_back("Choice " + std::to_string(index));
    ChoicePopup popup;
    popup.open(choices, 2, PixelRect{200.0f, 300.0f, 800.0f, 60.0f});
    popup.update({}, {}, kWidth, kHeight);
    CHECK_EQ(popup.scroll_rows(), 0.0f);
    // To the bottom, a pass at a time, the host's cursor staying put.
    for (float rows = 1.0f; rows <= 40.0f; rows += 1.0f) {
        popup.set_scroll_rows(rows);
        popup.set_focus(2);
        popup.update({}, {}, kWidth, kHeight);
    }
    CHECK(popup.scroll_rows() > 20.0f);
    // The cursor moved: the list comes round to it.
    popup.set_focus(3);
    CHECK(popup.scroll_rows() <= 3.0f);
}

static void test_connected_gamepad_brightness() {
    AppPaths paths; SettingsScreen screen(paths); screen.open(Settings(),{});
    // The brightness row is absent unless a compatible physical pad reports it.
    auto find_brightness=[&]() {
        screen.open_group(SettingsGroup::General);
        for(int i=0;i<30;++i) {
            auto r=screen.update({UiAction::Right},{},1280,720);
            if(r.gamepad_brightness) return r;
            screen.update({UiAction::Down},{},1280,720);
        }
        return SettingsScreenResult{};
    };
    CHECK(!find_brightness().gamepad_brightness);
    screen.set_gamepad_brightness(70);
    auto changed=find_brightness(); CHECK(changed.gamepad_brightness.has_value());
    // Five levels, 20% to 100%: 70% shows as the fourth (80%), one up is 100%.
    CHECK_EQ(changed.gamepad_brightness.value_or(-1),100); CHECK(!changed.settings_changed);
    for(int i=0;i<150;++i) screen.update({UiAction::Left},{},1280,720);
    auto above_min=screen.update({UiAction::Right},{},1280,720);
    CHECK_EQ(above_min.gamepad_brightness.value_or(-1),40);
    for(int i=0;i<150;++i) screen.update({UiAction::Right},{},1280,720);
    auto below_max=screen.update({UiAction::Left},{},1280,720);
    CHECK_EQ(below_max.gamepad_brightness.value_or(-1),80);
    // Touch-down and movement update the backlight before any release.
    screen.set_gamepad_brightness(70);
    float slider_y=-1,left=-1,right=-1;
    for(float y=0;y<720 && slider_y<0;y+=2) for(float x=0;x<1280;x+=1) {
        if(screen.entry_at(x,y,1280,720)<0x8000) continue;
        slider_y=y; if(left<0) left=x; right=x;
    }
    CHECK(slider_y>=0);
    const float middle=(left+right)*0.5f;
    set_live_pointer(false,left,slider_y);
    set_live_pointer(true,left,slider_y);
    PointerEvent down=tap(left,slider_y); down.released=false; down.pressed=true;
    auto touched=screen.update({},{down},1280,720);
    CHECK_EQ(touched.gamepad_brightness.value_or(-1),20);
    set_live_pointer(true,middle,slider_y);
    auto moved=screen.update({},{},1280,720);
    CHECK_EQ(moved.gamepad_brightness.value_or(-1),60);
    set_live_pointer(false,middle,slider_y);
    auto lifted=screen.update({},{slide_onto(left,slider_y,middle,slider_y)},1280,720);
    CHECK(!lifted.gamepad_brightness);
    screen.set_gamepad_brightness(std::nullopt); CHECK(!find_brightness().gamepad_brightness);
}
int main() {
    test_connected_gamepad_brightness();
    // A remote physical direction after touch restores visible focus before
    // moving it; the next press then navigates normally.
    set_menu_cursor_shown(false);
    CHECK(menu_cursor_input({UiAction::Right}, {}, true).empty());
    CHECK(menu_cursor_shown());
    CHECK_EQ(menu_cursor_input({UiAction::Right}, {}, true).size(),1u);
    set_menu_cursor_shown(false);
    CHECK_EQ(menu_cursor_input({UiAction::OpenMenu}, {}, true).size(),1u);
    CHECK(menu_cursor_shown());
    test_a_dropdown_stays_where_it_opened();
    test_a_long_dropdown_is_not_the_whole_screen_tall();
    test_a_dropdown_scrolled_from_the_other_device_stays_scrolled();
    test_wii_u_options_are_this_games();
    test_wii_u_options_slider_and_greyed_out();
    test_held_slider_speeds_up();
    test_wii_u_slider_follows_a_held_finger();
    test_wii_u_amiibo_are_listed_to_choose_from();
    test_wii_u_menu_opens_on_amiibo_when_the_game_wants_one();
    test_3ds_amiibo_are_listed_to_choose_from();
    test_the_resume_popup_is_put_away_with_ok();
    test_the_menu_reopens_where_it_was_closed();
    test_a_wii_u_menu_closed_on_continue_opens_on_it_again();
    test_the_layout_swap_keeps_the_stylus_hand();
    test_the_sections_come_in_order();
    test_save_sync_asks_for_the_game_page();
    test_moving_between_the_list_and_what_it_shows();
    test_loading_a_save_point_asks_first();
    test_saving_asks_only_before_overwriting();
    test_a_failed_save_is_announced_in_a_popup();
    test_save_points_only_where_the_core_can_make_them();
    test_the_sections_that_end_something();
    test_the_stylus_button();
    test_the_swap_screens_button();
    test_hands_are_remembered_per_layout();
    test_a_console_with_no_shape_of_its_own_is_not_offered_its_own_shape();
    test_the_settings_prompt_is_there_and_is_leftmost();
    test_the_render_button_appears_where_there_is_a_scale_to_choose();
    test_the_right_stick_button_appears_only_where_there_is_a_stick();
    test_controls_hold_the_button_mapping_and_the_right_stick();
    test_smoothing_is_hidden_where_the_console_owns_it();
    test_the_pointer_button_appears_only_where_there_is_a_pointer();
    test_the_gap_option_is_always_offered();
    test_toggling_the_gap_updates_what_the_previews_would_draw();
    test_the_other_buttons_still_work();
    test_wii_u_menu_has_its_own_sections();
    test_wii_u_controls_list_the_players_controllers();
    test_wii_u_menu_guide_is_ok_back_and_settings();
    test_wii_u_controls_list_every_controller();
    test_reset_and_quit_are_asked_about_first();
    test_a_confirmation_can_be_backed_out_of();
    test_nothing_else_answers_while_a_confirmation_is_up();
    test_disconnect_is_the_plus_button_and_only_in_a_session();
    test_a_shown_menu_takes_everything_it_is_given();
    test_entries_are_rebuilt_before_the_cursor_lands();
    test_a_button_only_answers_a_tap_aimed_at_it();
    test_tapping_a_control_prompt_presses_its_button();
    test_the_menu_follows_a_device_arriving_and_leaving();
    return test::finish("quick-settings");
}
