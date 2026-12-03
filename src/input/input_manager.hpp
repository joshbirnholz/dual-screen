#pragma once

#include <SDL.h>

#include <chrono>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "config/settings.hpp"
#include "input/button_mapping.hpp"
#include "input/controller_mapping.hpp"
#include "input/ds_input.hpp"
#include "input/motion.hpp"
#include "input/held_input_gate.hpp"
#include "input/raw_pad_state.hpp"
#include "input/real_wiimotes.hpp"
#include "input/touch_controller.hpp"
#include "layout/layout.hpp"

namespace ds {

// Discrete UI intents, produced from the same devices that drive the game so
// the menus are navigable by controller and by touch without either being a
// special case.
enum class UiAction {
    Up,
    Down,
    Left,
    Right,
    PageUp,
    PageDown,
    Confirm,
    Cancel,
    ToggleMenu,
    // Smooth or sharp screen scaling. Works wherever you are -- in a game or
    // in a menu -- so the difference can be judged against what is on screen.
    ToggleFilter,
    // Move to the layout the current one pairs with, if it has one -- see
    // Layout::swap_layout_id. Only means anything with a game on screen; in a
    // menu every layout is already a tile away.
    SwapLayout,
    // Move to the next of the layouts the quick menu offers, round to the
    // first: Button Mapping's Next Screen Layout. Only with a game on screen.
    NextLayout,
    // Quit the app outright, from a key that means nothing else. Distinct from
    // MenuQuit below, which a face button raises and only a menu acts on.
    Quit,
    // What a menu's north and west face buttons ask for. Kept apart from Quit
    // because a face button is pressed constantly while playing, and an action
    // that ends the app has no business arriving from one: these mean something
    // only to a screen that is listening for them, and both go through a
    // confirmation before anything happens.
    MenuQuit,
    MenuReset,
    // Ends the two-device session, from the button a Nintendo pad prints + on.
    // Menu-only for the same reason as the two above: + is pressed constantly
    // while playing.
    MenuDisconnect,
    // Opens the settings screen, from the button a Nintendo pad prints - on.
    // Menu-only for the same reason again -- and it is the settings of the
    // device running the game, wherever the press came from.
    MenuSettings,
    // The button a Nintendo pad prints - on, in a menu: Button Mapping's
    // profiles. Menu-only, as the three above.
    MenuMinus,
    // Escape, while a game is being played: opens the quick menu, the same as
    // F1 or Tab. SteamOS has a system shortcut that sends Escape, which makes
    // it the key easiest to reach from a pad with no keyboard in sight.
    //
    // Its own action rather than a second ToggleMenu, because everywhere else
    // Escape already means back -- it raises Cancel alongside this -- and a
    // menu that took it as "toggle" would close itself when asked to go back
    // one step. Only the screens that play a game listen for this one.
    OpenMenu,
};

// A touch/click that landed somewhere in the window, in output pixels. The UI
// hit-tests these itself; the emulated DS never sees them while a menu is open.
struct PointerEvent {
    float x = 0.0f;
    float y = 0.0f;
    bool pressed = false;   // went down this frame
    bool released = false;  // came up this frame
    // Where the same finger or button went down, carried on the release so a
    // widget can tell a tap aimed at it from one that landed elsewhere and slid
    // across. Equal to x/y on a press.
    float press_x = 0.0f;
    float press_y = 0.0f;
    // SDL reports touch normalized to the window and the mouse in pixels; both
    // are converted to pixels in end_frame(), where the output size is known.
    bool normalized = true;
};

// True when a tap both began and ended inside `rect`. A finger that came down
// somewhere else and lifted here was not aiming at this, and a finger that came
// down here and slid away was taking it back -- neither is a press.
inline bool tapped(const PointerEvent& pointer, const PixelRect& rect) {
    return pointer.released && rect.contains(pointer.x, pointer.y) &&
           rect.contains(pointer.press_x, pointer.press_y);
}

// Collects SDL input and turns it into DS input plus UI intents.
// Whether SDL's name for a controller says it is a television remote rather
// than a pad.
//
// Measured on an Apple TV rather than reasoned about, because reasoning about
// it was wrong once already. The first version of this asked
// SDL_GameControllerHasButton for an X button, on the argument that every real
// gamepad has one and the Siri Remote has three buttons and a touch surface.
// The hardware disagreed:
//
//     controller connected: Remote (SDL type: unknown, a pad)
//
// SDL answers yes for X, so the capability was no capability at all and every
// Apple TV got pad glyphs. The name is what actually distinguishes it: Apple
// reports the Siri Remote's vendor name as "Remote", and SDL passes that
// through.
//
// Matched loosely, and only ever consulted on a television. A pad called
// something with "remote" in it would be taken for a remote, which on an Apple
// TV costs two prompts; a remote not called "Remote" would be taken for a pad,
// which is the state this was in before and is no worse. The joystick's own
// button and axis counts are in the connection log, for the day one of those
// is a better answer than this.
bool controller_is_a_remote(const char* sdl_name);

// One controller's own state, apart from every other's -- for a console whose
// controllers each belong to one player. See input/pad_routing.hpp.
//
// Known by its id, never by its name -- see KnownPad for why. No keyboard:
// on a Wii U the keys are Cemu's to map directly, and none of this app's
// controllers carry them.
// See input/raw_pad_state.hpp for RawPadState.
struct PadReading {
    SDL_JoystickID id = 0;
    // What SDL calls it -- under Steam Input, the name the player gave it in
    // Steam. For showing only; see KnownPad::name.
    std::string name;
    // Its player slot on this device, from 0, or -1 for none -- see
    // KnownPad::slot.
    int slot = -1;
    // Its presses through the same mapping the merged state uses, and how it
    // is being moved when its own sensors can say (see MotionReader, which
    // switches them on).
    DsInputState held;
    // Its buttons as they are, heard by the game or not: what Detect
    // Controller watches, while a menu has the game hearing nothing.
    uint32_t pressing = 0;
    // Which of its own buttons are held, PadControl bits, before any
    // mapping: what a Wii U game's own mapping for the controller it is
    // starts from -- see WiiUMapping. Heard by the game only, like `held`.
    uint32_t controls = 0;
};

// A pad whose presses arrive already named -- DsButton bits by where a
// Nintendo pad prints them, sticks in SDL's axes -- as SDL would read it by
// place: its A the east button, ZL and ZR fully pulled triggers.
RawPadState raw_pad_from_ds_buttons(const DsInputState& pad);

class InputManager {
public:
    ~InputManager();

    void initialize(const Settings& settings);
    void shutdown();

    // Call once per frame before pumping events.
    void begin_frame();
    // Feed every SDL event through here.
    void handle_event(const SDL_Event& event);
    // Call after the event pump. `layout` is the layout actually being drawn,
    // which is what decides where a touch on the bottom screen lands in DS
    // coordinates.
    // `display_width`/`display_height` are the size of the display the picture
    // actually lands on, when that is not the size being drawn at -- see
    // Compositor::set_display_size(). Touches are mapped back through the same
    // layout the compositor drew, so this has to be the same answer.
    void end_frame(const Layout& layout,
                   float output_width,
                   float output_height,
                   const SystemScreens& screens,
                   float display_width = 0.0f,
                   float display_height = 0.0f);

    const DsInputState& ds_state() const { return ds_state_; }
    const std::vector<UiAction>& ui_actions() const { return ui_actions_; }
    // A text field is up: the keyboard types into it -- see typed_text() --
    // rather than pressing things, but for Enter and Escape, which still
    // answer it. Turns SDL's text input on and off with it.
    void set_text_entry(bool on);
    bool text_entry() const { return text_entry_; }
    // What was typed this frame, UTF-8, and how many times Backspace was.
    const std::string& typed_text() const { return typed_text_; }
    int backspaces() const { return backspaces_; }
    // How far the mouse wheel turned this frame, in notches, positive away
    // from the player -- up a list -- and where the mouse was.
    float wheel() const { return wheel_; }
    float mouse_x() const { return mouse_x_; }
    float mouse_y() const { return mouse_y_; }
    const std::vector<PointerEvent>& pointer_events() const { return pointer_events_; }
    bool quit_requested() const { return quit_requested_; }
    bool window_size_changed() const { return window_size_changed_; }

    // While a menu is open the DS gets no input at all, so a stray press in the
    // menu cannot leak into the game.
    void set_game_input_enabled(bool enabled);

    // Whether the left stick should also press the d-pad. True for a console
    // with no stick of its own, where reaching for the stick has to work;
    // false for one that has a stick, where doing both would hold a direction
    // down on the d-pad for as long as the stick is moved at all.
    // Hands every control the console has back to the game: the stick clicks
    // singly and together, and the second finger that would otherwise open the
    // menu. What is left is the keyboard, which no console has and which a
    // player can point Steam Input at. See SystemProfile::game_uses_every_control.
    void set_game_owns_controls(bool owns) { game_owns_controls_ = owns; }
    bool game_owns_controls() const { return game_owns_controls_; }

    // Which face button means yes. See ConfirmButton; changing it swaps the
    // pair, never leaves both meaning the same thing.
    void set_confirm_button(ConfirmButton choice) { confirm_button_ = choice; }
    // Whether a controller's input is read at all: not when Steam Input
    // presents the same controller as one of its own -- see pad_connected().
    bool reads_pad(SDL_JoystickID id) const;
    // Whether the pad pressed last is one Steam Input presents, and so is read
    // by the letters Steam assigns (see face_button_as_read()): the prompts
    // follow it.
    bool last_pad_reads_by_letter() const;
    ConfirmButton confirm_button() const { return confirm_button_; }

    void set_stick_is_dpad(bool is_dpad) { stick_is_dpad_ = is_dpad; }
    // Whether the console has a microphone to blow into: L3's as standard.
    // See SystemProfile::has_microphone, and left_stick_is_mic_ for why this
    // button and not another.
    void set_microphone_button(bool has_microphone) { left_stick_is_mic_ = has_microphone; }

    // What each of the pad's buttons does in this game -- see ButtonMapping.
    // Standard throughout until a game says otherwise.
    void set_button_mapping(const ButtonMapping& mapping) { button_mapping_ = mapping; }
    const ButtonMapping& button_mapping() const { return button_mapping_; }
    // The console as the mapping sees it: what Standard means, and what is on
    // offer.
    PadConsole pad_console() const;

    // What the right stick is read as. Only a console with a stick of its own
    // has more than one answer worth offering -- see RightStickMode.
    void set_right_stick_mode(RightStickMode mode) { right_stick_mode_ = mode; }
    RightStickMode right_stick_mode() const { return right_stick_mode_; }

    // Whether a finger or the mouse button is currently down, and where. UI
    // screens use this for drag scrolling; the discrete press/release events in
    // pointer_events() only describe taps.
    bool pointer_active() const { return pointer_active_; }
    float pointer_x() const { return pointer_x_; }
    float pointer_y() const { return pointer_y_; }

    int connected_controllers() const;

    // How many of those are a pad rather than a television remote. SDL reports
    // an Apple TV's Siri Remote as a controller, so connected_controllers()
    // counts it and cannot tell the difference. See prompt_style_for().
    int connected_gamepads() const;

    // Whether the controller being played with is one Joy-Con held sideways
    // -- the last one pressed, or before any press, every one there is. The
    // Switch's own menus show its face buttons by position rather than by
    // letter then, since the letters are printed for holding it upright.
    // False anywhere but a Switch.
    bool single_joycon_in_use() const;


    // Rumbles every connected controller, or stops them -- for a companion
    // standing in for a Wii U GamePad, whose one motor this collapses onto
    // whatever this device actually has. On/off rather than a duration: the
    // far end says when it starts and when it stops, same as it would if
    // this were the GamePad's motor itself, so this only ever needs to be
    // told which of those just happened. Harmless to call with nothing
    // connected, or on a platform where SDL cannot rumble at all -- both
    // just do nothing.
    void set_rumble(bool active);

    // Each connected pad on its own, in order of the pads' player numbers --
    // which under Steam Input is Steam's slot order. Nothing held while game
    // input is switched off, the same as ds_state(): a menu is up.
    std::vector<PadReading> pad_readings() const;

    // Rumbles one pad, or stops it: a player's motor, routed to whichever pad
    // is that player. Kept going until told to stop -- see set_rumble() for
    // why SDL has to be reminded -- and forgotten if the pad goes away.
    // `strength` from 0 to 1: a Wii Remote's is turned down -- see
    // Settings::wii_remote_rumble. Not on Android, whose motors have one.
    void set_pad_rumble(SDL_JoystickID id, bool active, float strength = 1.0f);

    // One short buzz of `ms` on one pad -- or on every pad, for an id of -1
    // -- that ends by itself: the Controllers screen asking which pad is
    // which. Never renewed, and left alone on a pad whose motor a game
    // already has on.
    void ping_pad(SDL_JoystickID id, uint32_t ms);

    // Turns reading this device's own motion on or off -- see MotionReader,
    // and SessionStateMessage::motion_wanted for who decides. Off until
    // something asks, because a gyroscope left running costs battery on
    // exactly the handhelds this is for.
    void set_motion_enabled(bool enabled) { motion_.set_enabled(enabled); }
    // How this device is being held right now, as of the last poll. Absent
    // when motion is switched off, when nothing here has sensors, or before
    // the first reading has arrived.
    const DsMotionState& motion() const { return motion_.state(); }

    // Letters printed on the menu confirm/cancel buttons for the connected pad,
    // for on-screen prompts. Display only -- it never changes what a button does.
    // Whether `direction` (Up, Down, Left or Right) is being held long
    // enough to repeat: the press itself is false, the steps after it true.
    bool direction_repeating(UiAction direction) const;
    // An arrow held in another program's window -- Cemu's, with this app's
    // menu drawn over it -- for the repeat, as if held here. Up, down, left,
    // right. The step for the press itself is the caller's, as it is for
    // every other way of pressing one. See ExternalControl::MenuKeyboard.
    void set_forwarded_direction_held(int direction, bool held) {
        if (direction >= 0 && direction < 4) forwarded_held_[direction] = held;
    }

    // How far the pad pushes in a menu, for what moves smoothly rather than
    // a step at a time -- a Touch Point being placed: the stick pushed
    // furthest, past the deadzone, 0 to 1 each way, or else a d-pad or arrow
    // held, as most of a push.
    void menu_push(float& x, float& y) const;

    MenuButtonLabels menu_labels() const;

    // The controller drawn over the game for a device with no pad -- see
    // TouchController and Settings::touch_controls. Asked every frame, before
    // the events: shown with `set`'s controls, or hidden, which lets go of
    // whatever it held. Its fingers reach nothing else, and while it is
    // shown it is one more pad in pad_readings().
    //
    // `listed` keeps it one of the pads while it is hidden only because a
    // menu is up -- a companion's, under the host's quick menu -- so a Wii U
    // host's Controls still has it, and its Change Order can take it: there,
    // hidden, it presses nothing but press_touch_controller()'s tap.
    void set_touch_controls(bool shown, const TouchController::Set& set, bool listed = false);
    // A tap standing in for a press on the hidden touch controller, for a
    // moment: Change Order's row waiting, tapped on the device it is on.
    void press_touch_controller();
    const TouchController& touch_controller() const { return touch_; }
    // The id it is reported under in pad_readings(): no SDL pad's.
    static constexpr SDL_JoystickID kTouchControllerId = 0x7FFFFFF0;

    // Pads that are on no device of this app's but arrive here over the
    // network -- a web browser's, through Web Play -- each one more pad in
    // pad_readings(), read through the same mapping as a pad plugged in here.
    // Their ids are their own, clear of SDL's and the touch controller's.
    struct ForeignPad {
        uint32_t id = 0;
        std::string name;
        RawPadState raw;
    };
    void set_foreign_pads(std::vector<ForeignPad> pads) { foreign_pads_ = std::move(pads); }

    // Real Wii Remotes -- see real_wiimotes.hpp -- as they are now, once a
    // frame: each one more pad in pad_readings(), under
    // real_wiimote_pad_id(), and a pad that moves the menus as one plugged
    // in here does, its HOME opening the quick menu.
    void set_real_wiimotes(const std::vector<ExternalRealWiimote>& wiimotes);

    // The Wii U GamePad, streamed to as the other device (see
    // HostSession::poll_gamepad): a pad on no device's SDL whose presses
    // arrive already named, DsButton bits by where a Nintendo pad prints
    // them and sticks in SDL's axes. Read here through this game's Button
    // Mapping, the left stick's d-pad and the right stick's mode, Turbo and
    // Touch Points, the same as a pad plugged in here -- with its own touches
    // and motion kept. What it holds is set once a frame for end_frame() to
    // raise its shortcuts from, as it does this device's pads'.
    void set_streamed_pad(const DsInputState& as_pressed);
    DsInputState streamed_pad_state(const DsInputState& as_pressed, const ScreenSize& touch) const;

private:
    void open_controller(int device_index);
    void close_controller(SDL_JoystickID instance_id);
    // Physically-held input, before the held-input gate is applied: the
    // buttons and the stick together, because they come off the same pads and
    // splitting them is how the circle pad came to be computed and dropped.
    DsInputState poll_held_state() const;
    // One pad's share of that, through the same mapping.
    DsInputState held_state_of(SDL_GameController* controller) const;
    // The same mapping, from controls already read.
    DsInputState held_state_from(const RawPadState& raw) const;
    static RawPadState raw_state_of(SDL_GameController* controller);
    // One pad's reading with whatever the held-input gate is holding back
    // taken out -- see HeldInputGate.
    DsInputState gated(DsInputState held) const;
    // The keyboard's share.
    DsInputState keyboard_held_state() const;
    // Whether a pad SDL lists is actually there. Always, except on a Switch,
    // whose SDL lists all eight of the console's controller slots from the
    // start, filled or not -- see pad_connected() in the .cpp.
    bool pad_connected(SDL_JoystickID id) const;
#ifndef __SWITCH__
    // Whether Steam has a controller behind one of its pads, as it says this
    // instant, and that said once a frame -- see pad_connected().
    bool steam_slot_filled(SDL_GameController* controller) const;
    void update_steam_pads();
#endif
    // Every pad actually plugged in, with the SDL pad that answers for it --
    // on a Switch, the handheld controls too, which SDL has none of its own
    // for. See kSwitchHandheldId in the .cpp.
    std::vector<std::pair<SDL_JoystickID, SDL_GameController*>> connected_pads() const;
    SDL_GameController* pad_controller(SDL_JoystickID id) const;
    // Runs one pad's motor for `ms`, or stops it. SDL_GameControllerRumble
    // everywhere but a Switch, where SDL cannot be trusted with it -- see
    // the .cpp -- and the console's own vibration calls stand in, with the
    // length kept here.
    void drive_motor(SDL_JoystickID id, SDL_GameController* controller, bool on, uint32_t ms,
                     float strength = 1.0f);
    // Renews the rumble on every pad set_pad_rumble() left on, and on a
    // Switch stops any motor whose time is up.
    void refresh_pad_rumble();
    // How hard each, from 0 to 1.
    std::map<SDL_JoystickID, float> pad_rumble_on_;
    uint32_t pad_rumble_refreshed_ms_ = 0;
    // When each motor driven on a Switch is due to stop; 0 for stopped.
    std::map<SDL_JoystickID, uint32_t> motor_until_;
    // Pads already said to be unable to rumble, so it is said once each.
    std::map<SDL_JoystickID, bool> said_no_rumble_;
    // Updates the live pointer position; returns whether one is down.
    bool update_pointer(float output_width, float output_height);
    void emit_navigation_from_axes();
    void push_action(UiAction action);

    // Drops everything a touchscreen was in the middle of. See the focus-lost
    // case in handle_event().
    void forget_touches();

    struct FingerState {
        float x = 0.0f;
        float y = 0.0f;
        // Where this finger came down, so a release can say what its own press
        // was aimed at. Per finger rather than one slot for the whole app:
        // Android reports a tap twice, once as a finger and once as a mouse
        // synthesized from it, and a shared slot let the second overwrite the
        // first -- in the other one's units.
        float press_x = 0.0f;
        float press_y = 0.0f;
    };

    Settings settings_;
    bool stick_is_dpad_ = true;
    bool game_owns_controls_ = false;
    ConfirmButton confirm_button_ = ConfirmButton::East;
    // The console has a microphone, which L3 reaches the game as instead of
    // swapping screens here -- as standard; see standard_pad_action().
    //
    // A DS has almost no spare buttons, and by the time this app has taken the
    // stick presses for itself there are none at all -- so a microphone that
    // needs holding has to take one back. L3 is the one to take: swapping
    // layouts is also in the quick menu, a press away, while blowing has no
    // other way in at all. A shortcut with an alternative loses to a
    // capability without one.
    bool left_stick_is_mic_ = false;
    RightStickMode right_stick_mode_ = RightStickMode::CStick;
    std::map<SDL_JoystickID, SDL_GameController*> controllers_;
    // Pads not yet seen at rest -- sticks centred, d-pad up -- since they
    // arrived, which do not move a menu until they have been: one that
    // connects reporting a stick pushed or a direction held, and keeps
    // reporting it, would otherwise send the cursor that way for as long as
    // it is connected. See emit_navigation_from_axes().
    std::set<SDL_JoystickID> unrested_pads_;
    std::set<SDL_JoystickID> said_unrested_pads_;
    // When a pad that has just arrived may be read directly, if Steam has
    // presented none of its own by then -- see pad_connected().
    std::chrono::steady_clock::time_point steam_settled_at_{};
    // Each of Steam's pads as this app takes it, held steady while Steam
    // rearranges them -- see update_steam_pads().
    struct SteamPad {
        bool shown = false;
        bool filled = false;
        std::chrono::steady_clock::time_point filled_since{};
    };
    std::map<SDL_JoystickID, SteamPad> steam_pads_;
    // Steam's pads that arrived while it already had others here.
    std::set<SDL_JoystickID> arrived_among_others_;
    // See single_joycon_in_use(). -1 until anything is pressed.
    SDL_JoystickID last_pad_pressed_ = -1;
    MotionReader motion_;

    DsInputState ds_state_;
    std::vector<UiAction> ui_actions_;
    bool text_entry_ = false;
    std::string typed_text_;
    int backspaces_ = 0;
    float wheel_ = 0.0f;
    std::vector<PointerEvent> pointer_events_;
    // Which buttons have already been named in the log, one bit each, and
    // whether menu navigation by stick has been. Once is a mapping; every
    // press is noise. See SDL_CONTROLLERBUTTONDOWN.
    uint32_t said_buttons_ = 0;
    // How each pad's face buttons were last said to be read -- by Steam's
    // letters or by place -- so the log says it once, and again on a change.
    std::map<SDL_JoystickID, bool> said_face_reading_;
    bool said_axis_navigation_ = false;
    bool quit_requested_ = false;
    bool window_size_changed_ = false;
    bool game_input_enabled_ = true;

    // Keeps the press that dismissed a menu from also registering in the game.
    HeldInputGate held_input_gate_;
    // Whether the Start+Select menu chord has already been acted on. It is
    // held for as long as it takes to press two buttons, which is several
    // frames, and the menu should open once rather than flicker.
    // The stick buttons, tracked across frames because together they are the
    // menu chord and apart they are two separate shortcuts. Whether either
    // sends its own action is only known once it is released, since until then
    // the other one may still join it.
    bool stick_chord_used_ = false;
    // Which of the mappable controls any pad held last frame, one bit per
    // PadControl, for the presses of those that are shortcuts.
    uint32_t controls_held_ = 0;
    // And of those, the ones pressed while the game was listening: what a
    // Touch Point touches with.
    uint32_t touching_controls_ = 0;
    uint32_t controls_held_in(const RawPadState& raw) const;
    // The streamed GamePad's, kept apart from this device's own: what it last
    // held, and its own stick chord -- see set_streamed_pad().
    RawPadState streamed_pad_;
    uint32_t streamed_controls_held_ = 0;
    bool streamed_chord_used_ = false;
    // Raises the shortcuts in `controls` (PadControl bits) pressed since
    // `held_before`, and the stick chord, as end_frame() does for each pad.
    void raise_shortcuts(uint32_t controls, uint32_t held_before, bool& chord_used);
    ButtonMapping button_mapping_;

    // Touch tracking. The first finger down drives the DS touchscreen; a second
    // simultaneous finger opens the menu, which is the only way in on a device
    // with no buttons at all.
    std::map<SDL_FingerID, FingerState> fingers_;
    // The touch controller, and the size it was last laid out for -- what a
    // finger's normalized position is turned into pixels by when it lands.
    TouchController touch_;
    TouchController::Set touch_set_;
    bool touch_listed_ = false;
    std::vector<ForeignPad> foreign_pads_;
    // The real Wii Remotes', as foreign pads are, and what each held last
    // frame, by id, for the menus' presses.
    std::vector<ForeignPad> wiimote_pads_;
    std::map<uint32_t, RawPadState> wiimote_was_;
    uint64_t touch_tap_until_ = 0;
    float touch_width_ = 0.0f;
    float touch_height_ = 0.0f;
    // The mouse's button, as the touch controller's fingers know it: no
    // finger SDL would number.
    static constexpr SDL_FingerID kMouseFinger = -0x4D4F555345;
    SDL_FingerID primary_finger_ = 0;
    bool has_primary_finger_ = false;
    bool mouse_down_ = false;
    float mouse_x_ = 0.0f;
    float mouse_y_ = 0.0f;
    float mouse_press_x_ = 0.0f;
    float mouse_press_y_ = 0.0f;
    // A two-finger tap in progress: two fingers down, neither having moved
    // far, neither having been down long. The way into the menu on a device
    // with no buttons. See the SDL_FINGER cases in input_manager.cpp.
    bool two_finger_tap_live_ = false;
    uint32_t two_finger_tap_began_ms_ = 0;

    // Where the active finger or mouse press currently is, in output pixels.
    bool pointer_active_ = false;
    float pointer_x_ = 0.0f;
    float pointer_y_ = 0.0f;

    // Stick-as-dpad edge detection for menu navigation.
    bool axis_up_ = false;
    bool axis_down_ = false;
    bool axis_left_ = false;
    bool axis_right_ = false;
    // Holding a direction keeps moving: after kRepeatDelayMs, once every
    // kRepeatEveryMs, from the stick, the d-pad or the arrow keys alike. The
    // first step is the press itself, raised where the press arrives; these
    // are the ones after it. Up, down, left, right.
    uint32_t direction_next_repeat_[4] = {};
    bool direction_held_[4] = {};
    // Whether a held direction has started repeating: the steps after the
    // first, which a list that goes round stops at its end rather than
    // going round on -- see direction_repeating().
    bool direction_repeated_[4] = {};
    bool forwarded_held_[4] = {};
    // menu_push()'s: the stick and every direction held, as last read.
    float menu_stick_x_ = 0.0f;
    float menu_stick_y_ = 0.0f;
    bool menu_held_[4] = {};
    void repeat_held_directions(const bool held[4]);
};

}  // namespace ds
