// Which pad is the GamePad and which is which player, on a Wii U. See
// input/pad_routing.hpp.

#include "test_support.hpp"

#include <string>
#include <vector>

#include "core/external_frame_link.hpp"
#include "input/pad_routing.hpp"
#include "input/real_wiimotes.hpp"
#include "input/wii_u_mapping.hpp"
#include "ui/controllers_screen.hpp"
#include "ui/wii_u_player_screen.hpp"

namespace {

using ds::KnownPad;
using ds::LineupRow;
using ds::PadLineup;
using ds::PadOrder;
using ds::PadSlot;

KnownPad pad(bool here, int position, uint32_t id = 0) {
    KnownPad result;
    result.on_this_device = here;
    result.position = position;
    result.id = id != 0 ? id : static_cast<uint32_t>(100 * (here ? 1 : 2) + position);
    return result;
}

std::vector<PadSlot> slots(const std::vector<KnownPad>& pads, const PadOrder& order,
                           bool gamepad_here) {
    return ds::slots_of(pads, ds::line_up_pads(pads, order, gamepad_here));
}

void test_slots_and_pads_are_named_as_people_read_them() {
    CHECK(ds::pad_slot_name(PadSlot::player_number(2)) == "Player 3");
    CHECK(ds::pad_slot_name(PadSlot::gamepad()) == "GamePad");
    CHECK(ds::pad_slot_name(PadSlot::not_used()) == "Not used");
    CHECK(ds::pad_label(pad(true, 3)) == "Controller 4");
    CHECK(ds::pad_identity(pad(true, 0, 12)) == "this#12");
    CHECK(ds::pad_identity(pad(false, 0, 3)) == "companion#3");
}

// Steam Deck docked to a television, a Switch holding the GamePad, and three
// pads in Steam's order on the Deck. Straight from the order: the Switch's
// first controller is the GamePad, and the Deck's are Players 1 to 3 --
// Steam's order is the one a player rearranges, so it is the one followed.
void test_defaults_come_straight_from_the_order() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2), pad(false, 0)};
    const std::vector<PadSlot> got = slots(pads, PadOrder(), /*gamepad_here=*/false);
    CHECK_MSG(got[0] == PadSlot::player_number(0), ds::pad_slot_name(got[0]));
    CHECK_MSG(got[1] == PadSlot::player_number(1), ds::pad_slot_name(got[1]));
    CHECK_MSG(got[2] == PadSlot::player_number(2), ds::pad_slot_name(got[2]));
    CHECK_MSG(got[3] == PadSlot::gamepad(), "the companion holding the GamePad is not it");
}

// The same Deck in the hand with nothing connected: its first controller is
// the GamePad and the next is Player 1, whatever order they are handed in.
void test_the_device_holding_the_gamepad_gives_it_its_first_controller() {
    const std::vector<KnownPad> pads{pad(true, 1), pad(true, 0)};
    const std::vector<PadSlot> got = slots(pads, PadOrder(), true);
    CHECK_MSG(got[1] == PadSlot::gamepad(), "the first in order was not the GamePad");
    CHECK(got[0] == PadSlot::player_number(0));
}

// A companion holding the GamePad with no controller of its own -- a phone --
// leaves the GamePad to its touch screen, and every controller here is a
// player.
void test_a_gamepad_with_no_controller_is_left_empty() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1)};
    const PadLineup lineup = ds::line_up_pads(pads, PadOrder(), false);
    CHECK_EQ(lineup.gamepad, -1);
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(2));
    const std::vector<LineupRow> rows = ds::lineup_rows(lineup);
    CHECK_EQ(rows.size(), static_cast<std::size_t>(3));
    CHECK(rows[0].slot == PadSlot::gamepad() && rows[0].pad == -1);
}

// A companion with more than one controller: its first is the GamePad, the
// rest are players after this device's.
void test_a_companions_extra_controllers_are_players_after_this_devices() {
    const std::vector<KnownPad> pads{pad(false, 0), pad(false, 1), pad(true, 0)};
    const std::vector<PadSlot> got = slots(pads, PadOrder(), false);
    CHECK(got[0] == PadSlot::gamepad());
    CHECK_MSG(got[2] == PadSlot::player_number(0), "this device's controller did not come first");
    CHECK_MSG(got[1] == PadSlot::player_number(1), ds::pad_slot_name(got[1]));
}

// More controllers than players: the ninth past the GamePad is not used,
// rather than doubling up.
void test_past_eight_players_a_controller_is_not_used() {
    std::vector<KnownPad> pads;
    for (int position = 0; position < 10; ++position) pads.push_back(pad(true, position));
    const std::vector<PadSlot> got = slots(pads, PadOrder(), true);
    CHECK(got[0] == PadSlot::gamepad());
    for (int index = 1; index < 9; ++index) CHECK(got[index] == PadSlot::player_number(index - 1));
    CHECK(got[9] == PadSlot::not_used());
}

// Moving a pad is trading places with its neighbour, the way SteamOS's own
// Controller Order screen does it -- and no two pads ever share a slot.
void test_moving_a_pad_trades_places() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    CHECK_EQ(lineup.gamepad, 0);

    // Player 1 up is the GamePad; the GamePad comes down to Player 1.
    CHECK(ds::move_in_lineup(lineup, 1, -1));
    CHECK_EQ(lineup.gamepad, 1);
    CHECK_EQ(lineup.players[0], 0);
    // Nothing is above the GamePad.
    CHECK(!ds::move_in_lineup(lineup, 1, -1));

    // The last player down is Not used; back up is the last player again.
    CHECK(ds::move_in_lineup(lineup, 2, 1));
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(1));
    CHECK_EQ(lineup.unused.size(), static_cast<std::size_t>(1));
    CHECK(ds::slots_of(pads, lineup)[2] == PadSlot::not_used());
    CHECK(!ds::move_in_lineup(lineup, 2, 1));
    CHECK(ds::move_in_lineup(lineup, 2, -1));
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(2));

    // However it is shuffled, every slot holds one pad at most.
    for (int step = 0; step < 40; ++step) {
        ds::move_in_lineup(lineup, step % 3, (step % 5) < 2 ? -1 : 1);
        const std::vector<PadSlot> got = ds::slots_of(pads, lineup);
        for (std::size_t a = 0; a < got.size(); ++a) {
            for (std::size_t b = a + 1; b < got.size(); ++b) {
                CHECK_MSG(got[a].kind == PadSlot::Kind::NotUsed || got[a] != got[b],
                          "two controllers were given " + ds::pad_slot_name(got[a]));
            }
        }
    }
}

// Moving the GamePad's only controller out of the way leaves it empty, and a
// controller moved up from Player 1 takes it without trading.
void test_an_empty_gamepad_is_taken_rather_than_traded() {
    const std::vector<KnownPad> pads{pad(true, 0)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    CHECK(ds::move_in_lineup(lineup, 0, 1));
    CHECK_EQ(lineup.gamepad, -1);
    CHECK(ds::slots_of(pads, lineup)[0] == PadSlot::not_used());
    CHECK(ds::move_in_lineup(lineup, 0, -1));
    CHECK_EQ(lineup.gamepad, 0);

    const std::vector<KnownPad> two{pad(true, 0), pad(true, 1)};
    PadLineup empty = ds::line_up_pads(two, PadOrder(), false);
    CHECK_EQ(empty.gamepad, -1);
    CHECK(ds::move_in_lineup(empty, 0, -1));
    CHECK_EQ(empty.gamepad, 0);
    CHECK_EQ(empty.players.size(), static_cast<std::size_t>(1));
}

// A Wii U's Controls changes the GamePad's and the players' order: Player 1
// trades places with the GamePad, the last player goes no lower, and Not
// used's controllers do not move at all.
void test_a_wii_u_moves_only_among_its_players() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2), pad(true, 3)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    ds::take_out_of_play(lineup, 3);
    CHECK_EQ(lineup.gamepad, 0);
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(2));

    CHECK(!ds::move_among_players(lineup, 2, 1));
    CHECK(!ds::move_among_players(lineup, 0, -1));
    CHECK(!ds::move_among_players(lineup, 3, -1));
    CHECK(ds::move_among_players(lineup, 1, 1));
    CHECK_EQ(lineup.players[0], 2);
    CHECK_EQ(lineup.players[1], 1);
    CHECK_EQ(lineup.gamepad, 0);
    CHECK_EQ(lineup.unused.size(), static_cast<std::size_t>(1));

    // Up from Player 1 is the GamePad, and down from the GamePad Player 1.
    CHECK(ds::move_among_players(lineup, 2, -1));
    CHECK_EQ(lineup.gamepad, 2);
    CHECK_EQ(lineup.players[0], 0);
    CHECK(ds::move_among_players(lineup, 2, 1));
    CHECK_EQ(lineup.gamepad, 0);
    CHECK_EQ(lineup.players[0], 2);

    // An empty GamePad is taken outright, Player 1's place left empty.
    lineup.gamepad = -1;
    CHECK(ds::move_among_players(lineup, 2, -1));
    CHECK_EQ(lineup.gamepad, 2);
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(2));
    CHECK_EQ(lineup.players[0], -1);
    CHECK_EQ(lineup.players[1], 1);
}

// A rearranged line holds by identity: pads keep their places while others
// leave and arrive -- one leaving leaves its place empty, nobody moving up --
// a newcomer takes the first empty place, and the GamePad gone over to the
// other device leaves its pad to join the players.
void test_a_chosen_order_holds_while_pads_come_and_go() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    ds::move_in_lineup(lineup, 2, -1);  // Controller 3 up to Player 1
    const PadOrder order = ds::order_of(pads, lineup, true);
    CHECK(order.chosen);

    // Controller 2 unplugged: the others keep their places.
    const std::vector<KnownPad> fewer{pads[0], pads[2]};
    std::vector<PadSlot> got = slots(fewer, order, true);
    CHECK(got[0] == PadSlot::gamepad());
    CHECK(got[1] == PadSlot::player_number(0));
    // Player 1 unplugged instead: Player 2 stays Player 2, and a controller
    // arriving is Player 1.
    const std::vector<KnownPad> gap{pads[0], pads[1]};
    PadLineup held = ds::line_up_pads(gap, order, true);
    CHECK(held.players == std::vector<int>({-1, 1}));
    got = ds::slots_of(gap, held);
    CHECK(got[1] == PadSlot::player_number(1));
    const PadOrder kept = ds::order_of(gap, held, true);
    const std::vector<KnownPad> back{pads[0], pads[1], pad(true, 5, 77)};
    got = slots(back, kept, true);
    CHECK(got[1] == PadSlot::player_number(1));
    CHECK(got[2] == PadSlot::player_number(0));
    // The GamePad's controller gone: nobody moves up into it.
    const std::vector<KnownPad> no_gamepad{pads[1], pads[2]};
    got = slots(no_gamepad, order, true);
    CHECK(got[0] == PadSlot::player_number(1));
    CHECK(got[1] == PadSlot::player_number(0));

    // A new controller joins at the end, and Steam's numbering moving around
    // under the old ones changes nothing: they are held by id, not position.
    std::vector<KnownPad> more = pads;
    more[2].position = 0;
    more[0].position = 2;
    more.push_back(pad(true, 3, 999));
    got = slots(more, order, true);
    CHECK(got[0] == PadSlot::gamepad());
    CHECK(got[2] == PadSlot::player_number(0));
    CHECK(got[1] == PadSlot::player_number(1));
    CHECK(got[3] == PadSlot::player_number(2));

    // A controller on the other device made the GamePad stays it while the
    // GamePad's screen stays where it is.
    const std::vector<KnownPad> both{pad(true, 0), pad(false, 1)};
    PadLineup mixed = ds::line_up_pads(both, PadOrder(), true);
    CHECK(ds::move_among_players(mixed, 1, -1));
    CHECK_EQ(mixed.gamepad, 1);
    const PadOrder mixed_order = ds::order_of(both, mixed, true);
    got = slots(both, mixed_order, true);
    CHECK(got[1] == PadSlot::gamepad());
    CHECK(got[0] == PadSlot::player_number(0));

    // The GamePad moved to the other device: its pad is a player now, in
    // the first empty place; the players stay.
    got = slots(pads, order, false);
    CHECK(got[2] == PadSlot::player_number(0));
    CHECK(got[1] == PadSlot::player_number(1));
    CHECK(got[0] == PadSlot::player_number(2));
}

// A controller of this device's playing the GamePad shown on the companion
// goes to sleep and is switched back on: it is the GamePad again, not Player
// 1 -- whether it comes back as itself or, as SDL has it after a reconnect,
// as a new controller -- and the GamePad waits for it meanwhile.
void test_the_gamepads_controller_back_from_sleep_is_the_gamepad_again() {
    const std::vector<KnownPad> both{pad(true, 0, 5), pad(false, 0, 3)};
    PadLineup lineup = ds::line_up_pads(both, PadOrder(), /*gamepad_here=*/false);
    CHECK(ds::put_in_slot(lineup, 0, PadSlot::gamepad()));
    PadOrder order = ds::order_of(both, lineup, false);

    // Asleep: the GamePad empty, kept for it, and nobody moves up into it.
    const std::vector<KnownPad> asleep{pad(false, 0, 3)};
    PadLineup gone = ds::line_up_pads(asleep, order, false);
    CHECK_EQ(gone.gamepad, -1);
    CHECK(gone.gamepad_gone == "this#5");
    order = ds::order_of(asleep, gone, false);
    CHECK(order.gamepad_gone == "this#5");
    // Kept frame after frame.
    order = ds::order_of(asleep, ds::line_up_pads(asleep, order, false), false);
    CHECK(order.gamepad_gone == "this#5");

    // Back as itself.
    std::vector<PadSlot> got = slots(both, order, false);
    CHECK_MSG(got[0] == PadSlot::gamepad(), ds::pad_slot_name(got[0]));
    // Back as a new controller of this device's.
    const std::vector<KnownPad> renamed{pad(true, 0, 9), pad(false, 0, 3)};
    got = slots(renamed, order, false);
    CHECK_MSG(got[0] == PadSlot::gamepad(), ds::pad_slot_name(got[0]));
    // Itself first, beside another arriving.
    const std::vector<KnownPad> two{pad(true, 0, 9), pad(true, 1, 5), pad(false, 0, 3)};
    got = slots(two, order, false);
    CHECK(got[1] == PadSlot::gamepad());
    CHECK(got[0] != PadSlot::gamepad());
    // Once it is back, nothing is kept for anyone.
    const PadLineup returned = ds::line_up_pads(both, order, false);
    CHECK(returned.gamepad_gone.empty());

    // A GamePad emptied by hand is not waited for.
    PadLineup by_hand = ds::line_up_pads(both, ds::order_of(both, lineup, false), false);
    CHECK(ds::take_out_of_play(by_hand, 0));
    CHECK(by_hand.gamepad_gone.empty());
    const PadOrder skipped = ds::order_of(both, by_hand, false);
    got = slots(renamed, skipped, false);
    CHECK(got[0] != PadSlot::gamepad());
    // Nor is one whose screen went over to this device and back.
    const PadOrder moved = ds::order_of(asleep, ds::line_up_pads(asleep, ds::order_of(both, lineup, false), true), true);
    CHECK(moved.gamepad_gone.empty());
}

// A controller arriving becomes a player only where it may -- on a Wii U,
// a player the game has a type for -- and otherwise waits, not used.
void test_a_controller_joins_only_a_player_it_may_be() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2)};
    PadOrder order;
    order.joinable = {true, false};
    PadLineup lineup = ds::line_up_pads(pads, order, true);
    CHECK_EQ(lineup.gamepad, 0);
    CHECK(lineup.players == std::vector<int>({1}));
    CHECK(lineup.unused == std::vector<int>({2}));
    // Anyone, with nothing said.
    order.joinable.clear();
    lineup = ds::line_up_pads(pads, order, true);
    CHECK(lineup.players == std::vector<int>({1, 2}));
}

// Each slot gets exactly its own pads' presses.
void test_each_slot_gets_its_own_pads_presses() {
    std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(false, 0)};
    pads[0].held.set(ds::DsButton::A, true);
    pads[1].held.set(ds::DsButton::B, true);
    pads[1].held.circle_x = -20000;
    pads[2].held.set(ds::DsButton::X, true);
    pads[2].held.motion.present = true;
    pads[2].held.motion.gyro_x = 1.5f;
    const std::vector<PadSlot> assigned{PadSlot::player_number(0), PadSlot::player_number(1),
                                        PadSlot::gamepad()};
    const ds::RoutedPads routed = ds::route_pads(pads, assigned);
    CHECK(routed.player_fed[0] && routed.player_fed[1]);
    CHECK(routed.players[0].pressed(ds::DsButton::A) && !routed.players[0].pressed(ds::DsButton::B));
    CHECK(routed.players[1].pressed(ds::DsButton::B) && routed.players[1].circle_x == -20000);
    CHECK(routed.gamepad_fed && routed.gamepad.pressed(ds::DsButton::X));
    CHECK(routed.gamepad.motion.present && routed.gamepad.motion.gyro_x == 1.5f);
    for (int player = 2; player < ds::kPadPlayers; ++player) CHECK(!routed.player_fed[player]);
    CHECK(ds::pads_in_slot(assigned, PadSlot::player_number(1)).size() == 1);
}

// The Controllers screen, worked with a pad: confirm picks a controller up,
// up and down carry it, confirm puts it down; north asks which one it is.
void test_the_controllers_screen_moves_a_pad_like_steam_does() {
    const std::vector<KnownPad> pads = {pad(true, 0, 10), pad(true, 1, 11), pad(true, 2, 12)};
    PadOrder order;
    ds::ControllersScreen screen;
    screen.open();
    const auto press = [&](ds::UiAction action) {
        return screen.update({action}, {}, 1280.0f, 800.0f, pads, true, order);
    };

    // Either upper face button on the GamePad's row buzzes Controller 1:
    // which one a pad calls X depends on the pad.
    ds::ControllersScreenResult result = press(ds::UiAction::MenuQuit);
    CHECK_EQ(result.identify, 0);
    result = press(ds::UiAction::MenuReset);
    CHECK_EQ(result.identify, 0);

    // Down to Player 2 (Controller 3), pick it up, carry it to the top.
    press(ds::UiAction::Down);
    press(ds::UiAction::Down);
    CHECK_EQ(screen.focus(), 2);
    press(ds::UiAction::Confirm);
    CHECK(screen.holding());
    result = press(ds::UiAction::Up);
    CHECK(result.order_changed);
    CHECK_EQ(screen.focus(), 1);
    press(ds::UiAction::Up);
    CHECK_EQ(screen.focus(), 0);
    press(ds::UiAction::Confirm);
    CHECK(!screen.holding());

    std::vector<PadSlot> got = slots(pads, order, true);
    CHECK_MSG(got[2] == PadSlot::gamepad(), ds::pad_slot_name(got[2]));
    CHECK(got[0] == PadSlot::player_number(0));
    CHECK(got[1] == PadSlot::player_number(1));

    // Back puts a pad down before it leaves anything.
    press(ds::UiAction::Confirm);
    CHECK(screen.holding());
    result = press(ds::UiAction::Cancel);
    CHECK(!screen.holding() && !result.close_requested && screen.is_open());

    // The row after the line is Done, and nothing is to be found on it.
    press(ds::UiAction::Down);
    press(ds::UiAction::Down);
    press(ds::UiAction::Down);
    CHECK_EQ(screen.focus(), 3);
    CHECK_EQ(press(ds::UiAction::MenuQuit).identify, -1);
    result = press(ds::UiAction::Confirm);
    CHECK(result.close_requested);
    CHECK(order.chosen);
    CHECK(!screen.is_open());

    // And Back leaves too.
    screen.open();
    result = press(ds::UiAction::Cancel);
    CHECK(result.close_requested);
    CHECK(!screen.is_open());
}

}  // namespace

// A player's page choosing a controller puts it in that place, trading with
// the one there; a GamePad with none takes it, leaving its place empty; and
// one taken out of play goes to the top of Not used, its place left empty.
void test_a_controller_chosen_for_a_place_trades_with_the_one_there() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    CHECK(ds::put_in_slot(lineup, 2, PadSlot::player_number(0)));
    CHECK(lineup.players == std::vector<int>({2, 1}));
    CHECK(ds::put_in_slot(lineup, 1, PadSlot::gamepad()));
    CHECK_EQ(lineup.gamepad, 1);
    CHECK(lineup.players == std::vector<int>({2, 0}));
    CHECK(!ds::put_in_slot(lineup, 1, PadSlot::gamepad()));
    // No Player 3 to be.
    CHECK(!ds::put_in_slot(lineup, 1, PadSlot::player_number(2)));

    PadLineup empty = ds::line_up_pads(pads, PadOrder(), false);
    CHECK_EQ(empty.gamepad, -1);
    CHECK(ds::put_in_slot(empty, 1, PadSlot::gamepad()));
    CHECK_EQ(empty.gamepad, 1);
    CHECK(empty.players == std::vector<int>({0, -1, 2}));
    CHECK_EQ(ds::first_free_player(empty), 1);

    CHECK(ds::take_out_of_play(lineup, 2));
    CHECK(lineup.players == std::vector<int>({-1, 0}));
    CHECK(lineup.unused == std::vector<int>({2}));
    // And one not used back in, to the empty Player 1.
    CHECK(ds::put_in_slot(lineup, 2, PadSlot::player_number(0)));
    CHECK(lineup.players == std::vector<int>({2, 0}));
    CHECK(lineup.unused.empty());
    // The last player out: no empty place after the rest.
    CHECK(ds::take_out_of_play(lineup, 0));
    CHECK(lineup.players == std::vector<int>({2}));
    CHECK(!ds::take_out_of_play(lineup, 0));
}

std::vector<ds::ControllerRowView> controller_rows() {
    ds::ControllerRowView gamepad;
    gamepad.slot = PadSlot::gamepad();
    gamepad.pad = "this#1";
    gamepad.name = "Steam Deck Controls";
    gamepad.type = "Wii U GamePad";
    gamepad.device = "Steam Deck";
    gamepad.place = "Steam Deck  P1";
    gamepad.listed = 2;
    ds::ControllerRowView first;
    first.slot = PadSlot::player_number(0);
    first.pad = "companion#2";
    first.name = "Xbox Wireless Controller";
    first.type = "Wii U Pro Controller";
    first.device = "Living Room PC";
    first.place = "Living Room PC  P1";
    ds::ControllerRowView spare;
    spare.pad = "companion#3";
    spare.name = "8BitDo Pro 2";
    spare.device = "Living Room PC";
    spare.place = "Living Room PC  P2";
    spare.listed = 1;
    return {gamepad, first, spare};
}

// A player's page: Controller Type, Cemu's but for None; Edit Button Mapping;
// and Remove Controller, the player gone. Which controller it has is Change
// Order's. The GamePad's has no type to choose, and is never removed.
void test_a_players_page_chooses_a_type_and_removes_it() {
    using ds::UiAction;
    using ds::WiiUPlayerScreen;
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 800.0f;
    const std::vector<std::string> types{"Pro Controller", "Classic Controller", "Wii Remote",
                                         "Wii Remote + Nunchuk", "Wii Remote + Classic Controller", "None"};
    WiiUPlayerScreen page;
    page.open(PadSlot::player_number(0));
    page.set_controllers(controller_rows(), types, 0);
    CHECK(page.title() == "Player 1");
    const std::vector<WiiUPlayerScreen::Row> rows{WiiUPlayerScreen::Row::Type, WiiUPlayerScreen::Row::Mapping,
                                                   WiiUPlayerScreen::Row::Switching, WiiUPlayerScreen::Row::Remove};
    CHECK(page.rows() == rows);
    CHECK(page.own_row() != nullptr && page.own_row()->pad == "companion#2");

    // Controller Type: four of Cemu's six -- not None, nor a Classic
    // Controller alone -- on the one it is.
    page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(page.choosing());
    CHECK_EQ(page.choice_focus(), 0);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    ds::WiiUPlayerScreenResult result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK_EQ(result.type_chosen, 4);
    CHECK(!page.choosing());

    // Edit Button Mapping: its page, asked for.
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.edit_mapping && page.is_open() && !page.choosing());

    // Remove Controller: the player gone, and the page with it -- with a
    // controller or without.
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.removed && result.close_requested && !page.is_open());
    std::vector<ds::ControllerRowView> empty = controller_rows();
    empty[1].pad.clear();
    page.open(PadSlot::player_number(0));
    page.set_controllers(empty, types, 0);
    CHECK(page.rows() == rows);

    WiiUPlayerScreen gamepad;
    gamepad.open(PadSlot::gamepad());
    gamepad.set_controllers(controller_rows(), types, 0);
    CHECK(gamepad.title() == "GamePad");
    CHECK(gamepad.rows() ==
          (std::vector<WiiUPlayerScreen::Row>{WiiUPlayerScreen::Row::Mapping, WiiUPlayerScreen::Row::Switching}));
}

// Profile Switching, on a player's page: Off, Hold - or Hold +, from a
// dropdown; while on, a switch for each profile, turned on and off with A,
// kept in the order they were saved -- and the other device's page the same.
void test_a_players_page_sets_up_profile_switching() {
    using ds::PadControl;
    using ds::ProfileSwitching;
    using ds::UiAction;
    using ds::WiiUPlayerScreen;
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 800.0f;
    WiiUPlayerScreen page;
    page.open(PadSlot::player_number(1));
    page.set_controllers(controller_rows(), {}, -1);
    const std::vector<std::string> profiles{"Kart", "Motion", "Menus"};
    page.set_profile_switching(ProfileSwitching(), profiles, "Kart");
    CHECK(page.rows().size() == 3);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(page.choosing() && page.choice_focus() == 0);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    ds::WiiUPlayerScreenResult result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.switching_changed && result.switching_changed->button == PadControl::Minus);
    // A switch for each profile, between Profile Switching and Remove.
    CHECK(page.rows().size() == 6);
    CHECK(page.rows()[2] == WiiUPlayerScreen::Row::Profile && page.rows()[5] == WiiUPlayerScreen::Row::Remove);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.switching_changed && result.switching_changed->profiles == std::vector<std::string>{"Motion"});
    page.update({UiAction::Up}, {}, kWidth, kHeight);
    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.switching_changed &&
          result.switching_changed->profiles == (std::vector<std::string>{"Kart", "Motion"}));
    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.switching_changed && result.switching_changed->profiles == std::vector<std::string>{"Motion"});

    const ds::net::WiiUPlayerViewMessage view = ds::wii_u_player_view_of(page);
    CHECK(view.switch_button == 1 && view.switch_profiles == std::vector<std::string>{"Motion"});
    WiiUPlayerScreen mirrored;
    mirrored.set_controllers(controller_rows(), {}, -1);
    mirrored.show_mirrored(view, kWidth, kHeight);
    CHECK(mirrored.rows() == page.rows() && mirrored.focus() == page.focus());
    CHECK(mirrored.switching() == page.switching() && mirrored.mapping_profile() == "Kart");
}

// The GamePad's page ends with Disconnect GamePad where it can be; once it
// is, Connect GamePad is all there is.
void test_the_gamepads_page_disconnects_it() {
    using ds::UiAction;
    using ds::WiiUPlayerScreen;
    using State = WiiUPlayerScreen::GamePadState;
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 800.0f;
    WiiUPlayerScreen page;
    page.open(PadSlot::gamepad());
    page.set_controllers(controller_rows(), {}, -1);
    page.set_profile_switching(ds::ProfileSwitching(), {}, "");
    CHECK(page.rows().size() == 2);
    page.set_gamepad_state(State::Connected);
    CHECK(page.rows().size() == 3 && page.rows()[2] == WiiUPlayerScreen::Row::Connection);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    ds::WiiUPlayerScreenResult result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.gamepad_connected && !*result.gamepad_connected && !result.close_requested);
    CHECK(page.rows() == std::vector<WiiUPlayerScreen::Row>{WiiUPlayerScreen::Row::Connection});

    WiiUPlayerScreen mirrored;
    mirrored.set_controllers(controller_rows(), {}, -1);
    mirrored.show_mirrored(ds::wii_u_player_view_of(page), kWidth, kHeight);
    CHECK(mirrored.gamepad_state() == State::Disconnected && mirrored.rows() == page.rows());

    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.gamepad_connected && *result.gamepad_connected);
    CHECK(page.rows().size() == 3 && page.focus() == 2);
    // A player's page has none of it.
    WiiUPlayerScreen player;
    player.open(PadSlot::player_number(0));
    player.set_controllers(controller_rows(), {}, -1);
    player.set_gamepad_state(State::Connected);
    CHECK(player.rows().back() == WiiUPlayerScreen::Row::Remove);
}

// Held, Profile Switching moves on to the next profile it includes after the
// one the mapping is, in the order they were saved, round from the last to
// the first -- or from the first, the mapping no profile.
void test_profile_switching_goes_round_the_profiles_it_includes() {
    ds::ProfileSwitching switching;
    switching.button = ds::PadControl::Plus;
    switching.profiles = {"Menus", "Kart"};
    const std::vector<std::string> saved{"Kart", "Motion", "Menus"};
    CHECK(ds::next_switching_profile(switching, saved, "Kart") == "Menus");
    CHECK(ds::next_switching_profile(switching, saved, "Menus") == "Kart");
    CHECK(ds::next_switching_profile(switching, saved, "Motion") == "Menus");
    CHECK(ds::next_switching_profile(switching, saved, "") == "Kart");
    CHECK(switching.hold_controls() == 1u << static_cast<unsigned>(ds::PadControl::Plus));
    // Only the one it is: nowhere to go.
    switching.profiles = {"Kart"};
    CHECK(ds::next_switching_profile(switching, saved, "Kart").empty());
    // Off, or with nothing chosen, it holds nothing back.
    switching.button = ds::PadControl::Count;
    CHECK(switching.hold_controls() == 0u);
    switching.button = ds::PadControl::Minus;
    switching.profiles.clear();
    CHECK(switching.hold_controls() == 0u);
}

// Add Controller's page: the new player's type, what it starts as but never
// None -- and Add, which makes it one with no controller yet.
void test_a_new_players_page_says_what_it_will_be_first() {
    using ds::UiAction;
    using ds::WiiUPlayerScreen;
    constexpr float kWidth = 1280.0f;
    constexpr float kHeight = 800.0f;
    const std::vector<std::string> types{"Pro Controller", "Classic Controller", "Wii Remote",
                                         "Wii Remote + Nunchuk", "Wii Remote + Classic Controller", "None"};
    WiiUPlayerScreen page;
    page.open_adding(PadSlot::player_number(1));
    page.set_controllers(controller_rows(), types, 5);
    CHECK(page.adding());
    CHECK(page.title() == "Player 2");
    const std::vector<WiiUPlayerScreen::Row> rows{WiiUPlayerScreen::Row::Type, WiiUPlayerScreen::Row::Add};
    CHECK(page.rows() == rows);
    CHECK_EQ(page.pending_type(), 0);
    CHECK(page.own_row() == nullptr);

    // Chosen, but nothing done until Add.
    page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    page.update({UiAction::Down}, {}, kWidth, kHeight);
    ds::WiiUPlayerScreenResult result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.type_chosen == -1 && page.pending_type() == 2);
    page.set_controllers(controller_rows(), types, 0);
    CHECK_EQ(page.pending_type(), 2);

    page.update({UiAction::Down}, {}, kWidth, kHeight);
    result = page.update({UiAction::Confirm}, {}, kWidth, kHeight);
    CHECK(result.added && result.close_requested && result.type_chosen == 2);

    // Starting as the one it is handed: a Wii Remote, as the player before.
    page.open_adding(PadSlot::player_number(1));
    page.set_controllers(controller_rows(), types, 2);
    CHECK_EQ(page.pending_type(), 2);

    // A Classic Controller alone is one plugged into a Wii Remote; None is
    // the first there is.
    CHECK(!ds::offered_type("Classic Controller") && !ds::offered_type("None") && ds::offered_type("Wii Remote"));
    CHECK_EQ(ds::offered_instead("Classic Controller", types), 4);
    CHECK_EQ(ds::offered_instead("None", types), 0);
    CHECK_EQ(ds::offered_instead("Wii Remote", types), -1);
    page.open_adding(PadSlot::player_number(1));
    page.set_controllers(controller_rows(), types, 1);
    CHECK_EQ(page.pending_type(), 0);

    // A pad made a player after the last, from wherever it was.
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    ds::take_out_of_play(lineup, 2);
    CHECK(ds::add_player(lineup, 2));
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(2));
    CHECK_EQ(lineup.players[1], 2);
    CHECK(lineup.unused.empty());
    CHECK(ds::add_player(lineup, 0));
    CHECK_EQ(lineup.gamepad, -1);
    CHECK_EQ(lineup.players[2], 0);
}

// Change Order: every pad let go of -- but a GamePad another device holds --
// then taken in the order pressed, a player at a time, holes left where
// nobody was taken.
void test_change_order_lets_go_and_takes_each_in_turn() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(false, 0), pad(false, 1)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    CHECK_EQ(lineup.gamepad, 0);
    CHECK_EQ(lineup.players.size(), static_cast<std::size_t>(3));
    ds::unassign_all(lineup, false);
    CHECK_EQ(lineup.gamepad, -1);
    CHECK(lineup.players.empty());
    CHECK(lineup.unused == (std::vector<int>{0, 1, 2, 3}));
    // The GamePad first, then the players.
    CHECK(ds::put_in_slot(lineup, 3, PadSlot::gamepad()));
    CHECK_EQ(lineup.gamepad, 3);
    CHECK(ds::assign_player(lineup, 1, 0));
    CHECK(!ds::assign_player(lineup, 2, 0));
    CHECK(!ds::assign_player(lineup, 1, 1));
    CHECK(ds::assign_player(lineup, 0, 2));
    CHECK(lineup.players == (std::vector<int>{1, -1, 0}));
    CHECK(lineup.unused == (std::vector<int>{2}));
    CHECK(!ds::assign_player(lineup, 2, ds::kPadPlayers));
    // Kept, it stands as taken.
    const PadOrder order = ds::order_of(pads, lineup, true);
    const PadLineup again = ds::line_up_pads(pads, order, true);
    CHECK_EQ(again.gamepad, 3);
    CHECK(again.players == lineup.players);
    CHECK(again.unused == lineup.unused);

    // A GamePad another device holds stays.
    PadLineup held = ds::line_up_pads(pads, PadOrder(), false);
    const int gamepad = held.gamepad;
    CHECK(gamepad >= 0);
    ds::unassign_all(held, true);
    CHECK_EQ(held.gamepad, gamepad);
    CHECK_EQ(held.unused.size(), static_cast<std::size_t>(3));
}

// A phone showing the GamePad's screen, its buttons a controller on the host:
// Change Order lets go of every pad, the GamePad's too, and a host pad taken
// for it stays it -- as the phone's screen stays the GamePad's -- with the
// phone's own pad a player. Skipped, the GamePad has no controller, and a
// host pad arriving does not take it.
void test_a_host_controller_can_be_a_gamepad_shown_on_the_companion() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(false, 0)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), false);
    CHECK_EQ(lineup.gamepad, 1);
    ds::unassign_all(lineup, false);
    CHECK_EQ(lineup.gamepad, -1);
    CHECK(ds::put_in_slot(lineup, 0, PadSlot::gamepad()));
    CHECK(ds::assign_player(lineup, 1, 0));
    const PadOrder order = ds::order_of(pads, lineup, false);
    PadLineup again = ds::line_up_pads(pads, order, false);
    CHECK_EQ(again.gamepad, 0);
    CHECK(again.players == (std::vector<int>{1}));
    // Its presses are the GamePad's.
    const std::vector<PadSlot> slots = ds::slots_of(pads, again);
    CHECK(slots[0] == PadSlot::gamepad());
    CHECK(ds::route_pads(pads, slots).gamepad_fed);

    // Skipped: the screen alone, the host's pad Player 1.
    const std::vector<KnownPad> host_only{pad(true, 0)};
    PadLineup skipped = ds::line_up_pads(host_only, PadOrder(), false);
    ds::unassign_all(skipped, false);
    CHECK(ds::assign_player(skipped, 0, 0));
    const PadOrder kept = ds::order_of(host_only, skipped, false);
    const std::vector<KnownPad> more{pad(true, 0), pad(true, 1)};
    const PadLineup later = ds::line_up_pads(more, kept, false);
    CHECK_EQ(later.gamepad, -1);
    CHECK(later.players == (std::vector<int>{0, 1}));
}

// The GamePad disconnected: the controller that was it is Player 1 -- or the
// first empty player -- whether the line was chosen or not, and the GamePad's
// again once it is connected.
void test_a_disconnected_gamepad_has_no_controller() {
    const std::vector<KnownPad> one{pad(true, 0)};
    PadOrder order;
    order.no_gamepad = true;
    PadLineup lineup = ds::line_up_pads(one, order, true);
    CHECK_EQ(lineup.gamepad, -1);
    CHECK(lineup.players == (std::vector<int>{0}));

    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(false, 0)};
    PadOrder chosen = ds::order_of(pads, ds::line_up_pads(pads, PadOrder(), true), true);
    CHECK(!chosen.gamepad.empty());
    chosen.no_gamepad = true;
    lineup = ds::line_up_pads(pads, chosen, true);
    CHECK_EQ(lineup.gamepad, -1);
    CHECK(lineup.players == (std::vector<int>{1, 2, 0}));
    chosen.no_gamepad = false;
    lineup = ds::line_up_pads(pads, chosen, true);
    CHECK_EQ(lineup.gamepad, 0);
    CHECK(lineup.players == (std::vector<int>{1, 2}));
}

// Remove Controller: the player gone, its controller with nothing to be, and
// every player after it a place up -- its mapping and type with it.
void test_removing_a_player_moves_the_rest_up() {
    const std::vector<KnownPad> pads{pad(true, 0), pad(true, 1), pad(true, 2), pad(true, 3)};
    PadLineup lineup = ds::line_up_pads(pads, PadOrder(), true);
    CHECK(lineup.players == (std::vector<int>{1, 2, 3}));
    ds::remove_player(lineup, 0);
    CHECK(lineup.players == (std::vector<int>{2, 3}));
    CHECK(lineup.unused == (std::vector<int>{1}));
    ds::remove_player(lineup, 5);
    CHECK(lineup.players == (std::vector<int>{2, 3}));
    lineup.players = {2, -1, 3};
    ds::remove_player(lineup, 2);
    CHECK(lineup.players == (std::vector<int>{2}));

    CHECK(ds::player_key_after_removing("player1.pro", 0).empty());
    CHECK(ds::player_key_after_removing("player2.remote", 0) == "player1.remote");
    CHECK(ds::player_key_after_removing("player3_type", 1) == "player2_type");
    CHECK(ds::player_key_after_removing("player1_type", 1) == "player1_type");
    CHECK(ds::player_key_after_removing("gamepad", 0) == "gamepad");
    CHECK(ds::player_key_after_removing("players", 0) == "players");
}

uint32_t bit(ds::PadControl control) { return 1u << static_cast<unsigned>(control); }

// A button that switches profile when held is Steam Input's long press: held
// back until let go, a tap then reaching the game as a short press; held
// half a second, a switch, and the game never sees it -- not even as it is
// let go. Every other button goes straight through.
void test_a_held_button_switches_and_a_tap_still_presses() {
    using ds::PadControl;
    using ds::ProfileHold;
    const uint32_t minus = bit(PadControl::Minus);
    const uint32_t a = bit(PadControl::A);
    ProfileHold hold;
    int switched = -1;
    uint32_t ms = 1000;
    CHECK_EQ(hold.update(a | minus, minus, ms, switched), a);
    CHECK_EQ(switched, -1);
    ms += 100;
    CHECK_EQ(hold.update(minus, minus, ms, switched), 0u);
    // Let go: a tap, for a moment.
    ms += 16;
    CHECK_EQ(hold.update(0, minus, ms, switched), minus);
    ms += 50;
    CHECK_EQ(hold.update(0, minus, ms, switched), minus);
    ms += 60;
    CHECK_EQ(hold.update(0, minus, ms, switched), 0u);
    CHECK_EQ(switched, -1);

    // Held: switched once, at half a second, and nothing on letting go.
    for (int frame = 0; frame < 40; ++frame) {
        ms += 16;
        CHECK_EQ(hold.update(minus, minus, ms, switched), 0u);
        if (frame == 32) CHECK_EQ(switched, static_cast<int>(PadControl::Minus));
        if (frame != 32) CHECK_EQ(switched, -1);
    }
    // The profile switched to has nothing on it: still held back until
    // let go.
    ms += 16;
    CHECK_EQ(hold.update(minus, 0, ms, switched), 0u);
    ms += 16;
    CHECK_EQ(hold.update(0, 0, ms, switched), 0u);
    ms += 16;
    CHECK_EQ(hold.update(minus, 0, ms, switched), minus);

    // Away a while, under a menu: nothing is still down.
    ProfileHold paused;
    paused.update(minus, minus, 5000, switched);
    CHECK_EQ(paused.update(0, minus, 9000, switched), 0u);
}
uint32_t bit(ds::ExternalButton button) { return 1u << static_cast<unsigned>(button); }

// Each controller a Wii U game has is mapped as itself: the GamePad's and a Pro
// Controller's buttons straight across, a Wii Remote's held upright with 1 on X
// and 2 on Y, a Nunchuk's C and Z on L and ZL, and a Classic Controller's
// apart from the remote it is plugged into.
// A stick moves the controller's own -- or its D-Pad, past half way, a Wii
// Remote held sideways turned -- or nothing.
void test_a_wii_u_controllers_sticks_move_what_they_are_mapped_to() {
    using ds::ExternalButton;
    using ds::WiiUController;
    using ds::WiiUStick;
    ds::WiiUMapping mapping;
    int16_t left[2] = {0, -30000};
    int16_t right[2] = {12000, 0};
    CHECK_EQ(ds::wii_u_sticks(left, right, mapping, WiiUController::Pro), 0u);
    CHECK(left[1] == -30000 && right[0] == 12000);
    // A Wii Remote alone: the left stick is its D-Pad, the right nothing.
    left[0] = 0;
    left[1] = -30000;
    right[0] = 12000;
    CHECK_EQ(ds::wii_u_sticks(left, right, mapping, WiiUController::Remote), bit(ExternalButton::RemoteUp));
    CHECK(left[1] == 0 && right[0] == 0);
    mapping.sideways = true;
    left[1] = -30000;
    CHECK_EQ(ds::wii_u_sticks(left, right, mapping, WiiUController::Remote), bit(ExternalButton::RemoteRight));
    // Both on one stick: the one pushed further.
    mapping = ds::WiiUMapping();
    mapping.sticks[1] = WiiUStick::LeftStick;
    left[0] = 5000;
    left[1] = 0;
    right[0] = -20000;
    right[1] = 0;
    CHECK_EQ(ds::wii_u_sticks(left, right, mapping, WiiUController::GamePad), 0u);
    CHECK(left[0] == -20000 && right[0] == 0);
    // A stick the controller has none of moves nothing.
    mapping.sticks[0] = WiiUStick::RightStick;
    CHECK(mapping.resolved_stick(0, WiiUController::RemoteNunchuk) == WiiUStick::Nothing);
    mapping.sticks[0] = WiiUStick::DPad;
    left[0] = 0;
    left[1] = 30000;
    CHECK_EQ(ds::wii_u_sticks(left, right, mapping, WiiUController::Pro), bit(ExternalButton::Down));
}

void test_a_wii_u_controller_is_mapped_as_itself() {
    using ds::PadControl;
    using ds::ExternalButton;
    using ds::WiiUAction;
    using ds::WiiUController;
    const ds::WiiUMapping standard;
    const uint32_t pressed = bit(PadControl::A) | bit(PadControl::X) | bit(PadControl::L) | bit(PadControl::Zl);
    CHECK_EQ(ds::wii_u_buttons(pressed, standard, WiiUController::Pro, 0),
             bit(ExternalButton::A) | bit(ExternalButton::X) | bit(ExternalButton::L) | bit(ExternalButton::Zl));
    CHECK_EQ(ds::wii_u_buttons(pressed, standard, WiiUController::Remote, 0),
             bit(ExternalButton::RemoteA) | bit(ExternalButton::One));
    CHECK_EQ(ds::wii_u_buttons(pressed, standard, WiiUController::RemoteNunchuk, 0),
             bit(ExternalButton::RemoteA) | bit(ExternalButton::One) | bit(ExternalButton::NunchukC) |
                 bit(ExternalButton::NunchukZ));
    CHECK_EQ(ds::wii_u_buttons(pressed, standard, WiiUController::RemoteClassic, 0),
             bit(ExternalButton::A) | bit(ExternalButton::X) | bit(ExternalButton::L) | bit(ExternalButton::Zl));

    // Changed: B is the remote's HOME Button beside a Classic Controller, Y is
    // turbo on its A, and R presses nothing.
    ds::WiiUMapping changed;
    changed[PadControl::B] = WiiUAction::RemoteHome;
    changed[PadControl::Y] = WiiUAction::Turbo;
    changed.turbo(PadControl::Y) = WiiUAction::A;
    changed[PadControl::R] = WiiUAction::Nothing;
    CHECK(!changed.is_standard(WiiUController::RemoteClassic));
    const uint32_t held = bit(PadControl::B) | bit(PadControl::Y) | bit(PadControl::R);
    uint32_t on = 0;
    uint32_t off = 0;
    for (uint32_t ms = 0; ms < 200; ms += 5) {
        const uint32_t buttons = ds::wii_u_buttons(held, changed, WiiUController::RemoteClassic, ms);
        CHECK(buttons & bit(ExternalButton::RemoteHome));
        CHECK(!ds::wii_u_function_held(held, changed, WiiUController::RemoteClassic, WiiUAction::Peek));
        CHECK(!(buttons & bit(ExternalButton::R)));
        (buttons & bit(ExternalButton::A) ? on : off) += 1;
    }
    CHECK_MSG(on > 0 && off > 0, "turbo's button never went up and down");

    // This app's own: Peek held on R, nothing sent to the game for it.
    ds::WiiUMapping peek;
    peek[PadControl::R] = WiiUAction::Peek;
    CHECK(ds::wii_u_function_held(bit(PadControl::R), peek, WiiUController::Pro, WiiUAction::Peek));
    CHECK(!ds::wii_u_function_held(bit(PadControl::L), peek, WiiUController::Pro, WiiUAction::Peek));
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::R), peek, WiiUController::Pro, 0), 0u);
    CHECK(ds::wii_u_action_from_key(ds::wii_u_action_key(WiiUAction::Peek)) == WiiUAction::Peek);

    // A Wii Remote held sideways: its D-Pad turned a quarter, Up pressing the
    // remote's Right, and the rest as they were -- a Nunchuk's never turned.
    ds::WiiUMapping sideways;
    sideways.sideways = true;
    CHECK(sideways.is_standard(WiiUController::Remote));
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::Up) | bit(PadControl::A), sideways, WiiUController::Remote, 0),
             bit(ExternalButton::RemoteRight) | bit(ExternalButton::RemoteA));
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::Right), sideways, WiiUController::Remote, 0),
             bit(ExternalButton::RemoteDown));
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::Down), sideways, WiiUController::Remote, 0),
             bit(ExternalButton::RemoteLeft));
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::Left), sideways, WiiUController::Remote, 0),
             bit(ExternalButton::RemoteUp));
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::Up), sideways, WiiUController::RemoteNunchuk, 0),
             bit(ExternalButton::RemoteUp));
    // What a button is chosen as turns too: A on Up presses the remote's Right.
    sideways[PadControl::A] = WiiUAction::RemoteUp;
    CHECK_EQ(ds::wii_u_buttons(bit(PadControl::A), sideways, WiiUController::Remote, 0),
             bit(ExternalButton::RemoteRight));

    // The picker names the remote's own as the remote's only beside a
    // Classic Controller's.
    CHECK(ds::wii_u_action_name(WiiUAction::RemoteA, WiiUController::Remote) == "A Button");
    CHECK(ds::wii_u_action_name(WiiUAction::RemoteA, WiiUController::RemoteClassic) == "Wii Remote A Button");
    for (std::size_t index = 0; index < static_cast<std::size_t>(WiiUAction::Count); ++index) {
        const WiiUAction action = static_cast<WiiUAction>(index);
        CHECK(ds::wii_u_action_from_key(ds::wii_u_action_key(action)) == action);
    }
    CHECK(ds::wii_u_mapping_key(-1, WiiUController::GamePad) == "gamepad");
    CHECK(ds::wii_u_mapping_key(1, WiiUController::RemoteNunchuk) == "player2.nunchuk");
    CHECK(ds::wii_u_controller_for("Wii Remote + Classic Controller") == WiiUController::RemoteClassic);
}

// A real Wii Remote is a pad read by place, held upright, with its own id.
void test_a_real_wii_remote_is_a_pad_read_by_place() {
    using ds::ExternalButton;
    ds::ExternalRealWiimote remote;
    remote.id = 3;
    const auto press = [&](ExternalButton button) { remote.buttons |= 1u << static_cast<unsigned>(button); };
    press(ExternalButton::RemoteA);
    press(ExternalButton::RemoteHome);
    press(ExternalButton::RemoteUp);
    ds::RawPadState raw = ds::real_wiimote_raw(remote);
    CHECK(raw.buttons[SDL_CONTROLLER_BUTTON_B]);  // east: A says yes
    CHECK(!raw.buttons[SDL_CONTROLLER_BUTTON_A]);
    CHECK(raw.buttons[SDL_CONTROLLER_BUTTON_GUIDE]);
    CHECK(raw.buttons[SDL_CONTROLLER_BUTTON_DPAD_UP]);
    CHECK(raw.axes[SDL_CONTROLLER_AXIS_LEFTX] == 0);
    CHECK(ds::real_wiimote_name(remote) == "Wii Remote");

    remote.buttons = 0;
    press(ExternalButton::RemoteB);
    press(ExternalButton::NunchukZ);
    remote.attachment = ds::ExternalRealWiimote::Attachment::Nunchuk;
    remote.stick_x = 20000;
    raw = ds::real_wiimote_raw(remote);
    CHECK(raw.buttons[SDL_CONTROLLER_BUTTON_A]);  // south: B says no
    CHECK(raw.axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT] == 32767);
    CHECK(raw.axes[SDL_CONTROLLER_AXIS_LEFTX] == 20000);
    CHECK(ds::real_wiimote_name(remote) == "Wii Remote + Nunchuk");

    const uint32_t id = ds::real_wiimote_pad_id(3);
    CHECK(ds::is_real_wiimote_pad_id(id));
    CHECK(ds::real_wiimote_of_pad(id) == 3u);
    CHECK(!ds::is_real_wiimote_pad_id(12));

    // A report: the core buttons come after its id.
    const uint8_t core[] = {0x30, 0x08, 0x88};  // up; A and HOME
    uint32_t buttons = 0;
    CHECK(ds::real_wiimote_report_buttons(core, sizeof(core), buttons));
    CHECK(buttons == ((1u << static_cast<unsigned>(ExternalButton::RemoteUp)) |
                      (1u << static_cast<unsigned>(ExternalButton::RemoteA)) |
                      (1u << static_cast<unsigned>(ExternalButton::RemoteHome))));
    const uint8_t extension_only[] = {0x3d, 0xff, 0xff};
    CHECK(!ds::real_wiimote_report_buttons(extension_only, sizeof(extension_only), buttons));
}

int main() {
    CHECK(ds::controller_notice_visible(PadSlot::gamepad(),ds::ScreenId::Bottom));
    CHECK(!ds::controller_notice_visible(PadSlot::gamepad(),ds::ScreenId::Top));
    CHECK(!ds::controller_notice_visible(PadSlot::player_number(0),ds::ScreenId::Bottom));
    CHECK(ds::controller_notice_visible(PadSlot::player_number(0),ds::ScreenId::Top));
    CHECK(ds::controller_notice_visible(PadSlot::gamepad(),{}));
    test_slots_and_pads_are_named_as_people_read_them();
    test_defaults_come_straight_from_the_order();
    test_the_device_holding_the_gamepad_gives_it_its_first_controller();
    test_a_gamepad_with_no_controller_is_left_empty();
    test_a_companions_extra_controllers_are_players_after_this_devices();
    test_past_eight_players_a_controller_is_not_used();
    test_moving_a_pad_trades_places();
    test_an_empty_gamepad_is_taken_rather_than_traded();
    test_a_wii_u_moves_only_among_its_players();
    test_a_chosen_order_holds_while_pads_come_and_go();
    test_the_gamepads_controller_back_from_sleep_is_the_gamepad_again();
    test_a_controller_joins_only_a_player_it_may_be();
    test_each_slot_gets_its_own_pads_presses();
    test_the_controllers_screen_moves_a_pad_like_steam_does();
    test_a_controller_chosen_for_a_place_trades_with_the_one_there();
    test_a_players_page_chooses_a_type_and_removes_it();
    test_a_new_players_page_says_what_it_will_be_first();
    test_change_order_lets_go_and_takes_each_in_turn();
    test_a_host_controller_can_be_a_gamepad_shown_on_the_companion();
    test_a_real_wii_remote_is_a_pad_read_by_place();
    test_a_disconnected_gamepad_has_no_controller();
    test_removing_a_player_moves_the_rest_up();
    test_a_held_button_switches_and_a_tap_still_presses();
    test_a_players_page_sets_up_profile_switching();
    test_profile_switching_goes_round_the_profiles_it_includes();
    test_the_gamepads_page_disconnects_it();
    test_a_wii_u_controller_is_mapped_as_itself();
    test_a_wii_u_controllers_sticks_move_what_they_are_mapped_to();
    return test::finish("pad-routing");
}
