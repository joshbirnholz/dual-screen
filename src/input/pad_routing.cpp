#include "input/pad_routing.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace ds {

std::string pad_slot_name(PadSlot slot) {
    switch (slot.kind) {
        case PadSlot::Kind::GamePad: return "GamePad";
        case PadSlot::Kind::Player: return "Player " + std::to_string(slot.player + 1);
        case PadSlot::Kind::NotUsed: break;
    }
    return "Not used";
}

std::string pad_identity(const KnownPad& pad) {
    return std::string(pad.on_this_device ? "this#" : "companion#") + std::to_string(pad.id);
}

std::string pad_label(const KnownPad& pad) {
    return "Controller " + std::to_string(pad.position + 1);
}

namespace {

// Two pads' worth of presses as one: see RoutedPads.
void merge_into(DsInputState& into, const DsInputState& from) {
    into.buttons |= from.buttons;
    const auto further = [](int16_t mine, int16_t theirs) {
        return std::abs(static_cast<int>(theirs)) > std::abs(static_cast<int>(mine)) ? theirs
                                                                                    : mine;
    };
    into.circle_x = further(into.circle_x, from.circle_x);
    into.circle_y = further(into.circle_y, from.circle_y);
    into.c_stick_x = further(into.c_stick_x, from.c_stick_x);
    into.c_stick_y = further(into.c_stick_y, from.c_stick_y);
    if (from.touching && !into.touching) {
        into.touching = true;
        into.touch_x = from.touch_x;
        into.touch_y = from.touch_y;
    }
    if (from.motion.present && !into.motion.present) {
        into.motion = from.motion;
    }
}

// Every pad in the default order: this device's by position, then the
// companion's.
std::vector<int> default_order(const std::vector<KnownPad>& pads) {
    std::vector<int> order;
    for (std::size_t index = 0; index < pads.size(); ++index) {
        order.push_back(static_cast<int>(index));
    }
    std::stable_sort(order.begin(), order.end(), [&](int left, int right) {
        const KnownPad& a = pads[static_cast<std::size_t>(left)];
        const KnownPad& b = pads[static_cast<std::size_t>(right)];
        if (a.on_this_device != b.on_this_device) return a.on_this_device;
        return a.position < b.position;
    });
    return order;
}

// Past Player 8 is Not used, at the top of it: the pads pushed off the end are
// the ones nearest to it.
void cap_players(PadLineup& lineup) {
    if (static_cast<int>(lineup.players.size()) > kPadPlayers) {
        std::vector<int> over;
        for (auto it = lineup.players.begin() + kPadPlayers; it != lineup.players.end(); ++it) {
            if (*it >= 0) over.push_back(*it);
        }
        lineup.unused.insert(lineup.unused.begin(), over.begin(), over.end());
        lineup.players.resize(kPadPlayers);
    }
    // No empty places after the last player: only between players.
    while (!lineup.players.empty() && lineup.players.back() < 0) lineup.players.pop_back();
}

}  // namespace

int first_free_player(const PadLineup& lineup);

namespace {

// A pad joining the players: the first empty place, or after the last.
void join_players(PadLineup& lineup, int pad) {
    for (int& place : lineup.players) {
        if (place < 0) {
            place = pad;
            return;
        }
    }
    lineup.players.push_back(pad);
}

}  // namespace

PadLineup line_up_pads(const std::vector<KnownPad>& pads, const PadOrder& order,
                       bool gamepad_here) {
    PadLineup lineup;
    const std::vector<int> natural = default_order(pads);
    std::vector<bool> placed(pads.size(), false);

    if (order.chosen) {
        const auto find = [&](const std::string& identity) {
            if (identity.empty()) return -1;
            for (const int index : natural) {
                if (!placed[static_cast<std::size_t>(index)] &&
                    pad_identity(pads[static_cast<std::size_t>(index)]) == identity) {
                    placed[static_cast<std::size_t>(index)] = true;
                    return index;
                }
            }
            return -1;
        };
        // The GamePad's, on either device. Only the GamePad's screen going
        // over to the other device moves it: then a controller on the device
        // it left gives way to the first of the one it went to.
        const bool screen_moved = order.gamepad_here != gamepad_here;
        for (const int index : natural) {
            const KnownPad& pad = pads[static_cast<std::size_t>(index)];
            if (!order.no_gamepad && !order.gamepad.empty() && pad_identity(pad) == order.gamepad &&
                (!screen_moved || pad.on_this_device == gamepad_here)) {
                lineup.gamepad = find(order.gamepad);
            }
        }
        // The GamePad's controller gone, and its screen where it was: the
        // GamePad is kept for it -- see PadLineup::gamepad_gone.
        if (lineup.gamepad < 0 && !order.no_gamepad && !screen_moved) {
            lineup.gamepad_gone = !order.gamepad.empty() ? order.gamepad : order.gamepad_gone;
        }
        // A player whose controller has gone leaves its place empty: nobody
        // moves up into it.
        for (const std::string& identity : order.players) lineup.players.push_back(find(identity));
        for (const std::string& identity : order.unused) {
            const int index = find(identity);
            if (index >= 0) lineup.unused.push_back(index);
        }
    }

    // Whatever is not placed yet -- everything, with nothing chosen -- takes
    // its default place: an empty GamePad, from the device holding it or the
    // device of the controller that was it, or the first empty player. The
    // controller that was the GamePad, back, is it again before any other.
    cap_players(lineup);
    const std::string& gone = lineup.gamepad_gone;
    if (lineup.gamepad < 0 && !gone.empty()) {
        for (const int index : natural) {
            if (placed[static_cast<std::size_t>(index)] ||
                pad_identity(pads[static_cast<std::size_t>(index)]) != gone) {
                continue;
            }
            placed[static_cast<std::size_t>(index)] = true;
            lineup.gamepad = index;
        }
    }
    const bool gone_here = gone.rfind("this#", 0) == 0;
    const bool gone_there = gone.rfind("companion#", 0) == 0;
    for (const int index : natural) {
        if (placed[static_cast<std::size_t>(index)]) continue;
        placed[static_cast<std::size_t>(index)] = true;
        const bool here = pads[static_cast<std::size_t>(index)].on_this_device;
        if (lineup.gamepad < 0 && !order.no_gamepad &&
            (here == gamepad_here || (here && gone_here) || (!here && gone_there))) {
            lineup.gamepad = index;
            continue;
        }
        const int player = first_free_player(lineup);
        const bool may = order.joinable.empty() ||
                         (player < static_cast<int>(order.joinable.size()) &&
                          order.joinable[static_cast<std::size_t>(player)]);
        if (may) {
            join_players(lineup, index);
        } else {
            lineup.unused.push_back(index);
        }
    }
    cap_players(lineup);
    if (lineup.gamepad >= 0) lineup.gamepad_gone.clear();
    return lineup;
}

PadOrder order_of(const std::vector<KnownPad>& pads, const PadLineup& lineup, bool gamepad_here) {
    PadOrder order;
    order.chosen = true;
    order.gamepad_here = gamepad_here;
    const auto identity = [&](int index) { return pad_identity(pads[static_cast<std::size_t>(index)]); };
    if (lineup.gamepad >= 0) order.gamepad = identity(lineup.gamepad);
    else order.gamepad_gone = lineup.gamepad_gone;
    for (const int index : lineup.players) order.players.push_back(index >= 0 ? identity(index) : std::string());
    for (const int index : lineup.unused) order.unused.push_back(identity(index));
    return order;
}

bool move_among_players(PadLineup& lineup, int pad, int direction) {
    if (direction == 0) return false;
    lineup.gamepad_gone.clear();
    std::vector<int>& players = lineup.players;
    // The GamePad and Player 1 trade places, or one takes the other's empty
    // place.
    if (lineup.gamepad == pad) {
        if (direction < 0 || players.empty()) return false;
        std::swap(lineup.gamepad, players.front());
        cap_players(lineup);
        return true;
    }
    if (!players.empty() && players.front() == pad && direction < 0) {
        std::swap(lineup.gamepad, players.front());
        cap_players(lineup);
        return true;
    }
    const auto in_players = std::find(players.begin(), players.end(), pad);
    if (in_players == players.end()) return false;
    const std::ptrdiff_t at = in_players - players.begin();
    const std::ptrdiff_t to = at + (direction < 0 ? -1 : 1);
    if (to < 0 || to >= static_cast<std::ptrdiff_t>(players.size())) return false;
    std::swap(players[static_cast<std::size_t>(at)], players[static_cast<std::size_t>(to)]);
    cap_players(lineup);
    return true;
}

bool add_player(PadLineup& lineup, int pad) {
    if (pad < 0) return false;
    lineup.gamepad_gone.clear();
    std::vector<int>& players = lineup.players;
    const auto in_players = std::find(players.begin(), players.end(), pad);
    if (in_players != players.end()) return false;
    if (first_free_player(lineup) >= kPadPlayers) return false;
    if (lineup.gamepad == pad) lineup.gamepad = -1;
    lineup.unused.erase(std::remove(lineup.unused.begin(), lineup.unused.end(), pad), lineup.unused.end());
    join_players(lineup, pad);
    return true;
}

bool move_in_lineup(PadLineup& lineup, int pad, int direction) {
    if (direction == 0) return false;
    lineup.gamepad_gone.clear();
    std::vector<int>& players = lineup.players;
    std::vector<int>& unused = lineup.unused;

    if (lineup.gamepad == pad) {
        if (direction < 0) return false;
        if (!players.empty()) {
            std::swap(lineup.gamepad, players.front());
        } else {
            unused.insert(unused.begin(), pad);
            lineup.gamepad = -1;
        }
        return true;
    }

    const auto in_players = std::find(players.begin(), players.end(), pad);
    if (in_players != players.end()) {
        const std::size_t at = static_cast<std::size_t>(in_players - players.begin());
        if (direction < 0) {
            if (at > 0) {
                std::swap(players[at], players[at - 1]);
            } else if (lineup.gamepad < 0) {
                lineup.gamepad = pad;
                players.erase(players.begin());
            } else {
                std::swap(lineup.gamepad, players.front());
            }
        } else if (at + 1 < players.size()) {
            std::swap(players[at], players[at + 1]);
        } else {
            players.erase(players.begin() + static_cast<std::ptrdiff_t>(at));
            unused.insert(unused.begin(), pad);
        }
        return true;
    }

    const auto in_unused = std::find(unused.begin(), unused.end(), pad);
    if (in_unused == unused.end()) return false;
    const std::size_t at = static_cast<std::size_t>(in_unused - unused.begin());
    if (direction > 0) {
        if (at + 1 >= unused.size()) return false;
        std::swap(unused[at], unused[at + 1]);
        return true;
    }
    if (at > 0) {
        std::swap(unused[at], unused[at - 1]);
        return true;
    }
    // Back into play: the next player along, or, with no players at all and
    // nobody holding the GamePad, straight to it -- the same place the line
    // would have put it.
    unused.erase(unused.begin());
    if (static_cast<int>(players.size()) < kPadPlayers) {
        if (players.empty() && lineup.gamepad < 0) {
            lineup.gamepad = pad;
        } else {
            players.push_back(pad);
        }
    } else {
        unused.insert(unused.begin(), players.back());
        players.back() = pad;
    }
    return true;
}

namespace {

// Where a pad stands in the line: the GamePad's place, a player's or one of
// Not used's -- or nowhere.
int* place_of(PadLineup& lineup, int pad) {
    if (pad < 0) return nullptr;
    if (lineup.gamepad == pad) return &lineup.gamepad;
    for (int& player : lineup.players) {
        if (player == pad) return &player;
    }
    for (int& unused : lineup.unused) {
        if (unused == pad) return &unused;
    }
    return nullptr;
}

}  // namespace

bool put_in_slot(PadLineup& lineup, int pad, PadSlot slot) {
    lineup.gamepad_gone.clear();
    int* from = place_of(lineup, pad);
    if (from == nullptr) return false;
    int* to = nullptr;
    if (slot.kind == PadSlot::Kind::GamePad) {
        to = &lineup.gamepad;
    } else if (slot.kind == PadSlot::Kind::Player && slot.player >= 0 &&
               slot.player < static_cast<int>(lineup.players.size())) {
        to = &lineup.players[static_cast<std::size_t>(slot.player)];
    } else {
        return false;
    }
    if (from == to) return false;
    if (*to >= 0) {
        std::swap(*from, *to);
        return true;
    }
    // An empty place: the pad leaves its own empty -- a player's is not
    // closed up -- or, from Not used, leaves it.
    *to = pad;
    if (from >= lineup.unused.data() && from < lineup.unused.data() + lineup.unused.size()) {
        lineup.unused.erase(lineup.unused.begin() + (from - lineup.unused.data()));
    } else {
        *from = -1;
    }
    cap_players(lineup);
    return true;
}

bool take_out_of_play(PadLineup& lineup, int pad) {
    if (pad < 0) return false;
    lineup.gamepad_gone.clear();
    if (lineup.gamepad == pad) {
        lineup.gamepad = -1;
    } else {
        const auto at = std::find(lineup.players.begin(), lineup.players.end(), pad);
        if (at == lineup.players.end()) return false;
        *at = -1;
        cap_players(lineup);
    }
    lineup.unused.insert(lineup.unused.begin(), pad);
    return true;
}

void unassign_all(PadLineup& lineup, bool keep_gamepad) {
    // Moved by hand: the GamePad is nobody's to come back to.
    lineup.gamepad_gone.clear();
    std::vector<int> out;
    if (!keep_gamepad && lineup.gamepad >= 0) out.push_back(lineup.gamepad);
    if (!keep_gamepad) lineup.gamepad = -1;
    for (const int pad : lineup.players) {
        if (pad >= 0) out.push_back(pad);
    }
    lineup.players.clear();
    lineup.unused.insert(lineup.unused.begin(), out.begin(), out.end());
}

bool assign_player(PadLineup& lineup, int pad, int player) {
    if (pad < 0 || player < 0 || player >= kPadPlayers) return false;
    const auto from = std::find(lineup.unused.begin(), lineup.unused.end(), pad);
    if (from == lineup.unused.end()) return false;
    if (player < static_cast<int>(lineup.players.size()) && lineup.players[static_cast<std::size_t>(player)] >= 0) {
        return false;
    }
    lineup.unused.erase(from);
    if (player >= static_cast<int>(lineup.players.size())) lineup.players.resize(static_cast<std::size_t>(player) + 1, -1);
    lineup.players[static_cast<std::size_t>(player)] = pad;
    return true;
}

void remove_player(PadLineup& lineup, int player) {
    if (player < 0 || player >= static_cast<int>(lineup.players.size())) return;
    lineup.gamepad_gone.clear();
    const int pad = lineup.players[static_cast<std::size_t>(player)];
    lineup.players.erase(lineup.players.begin() + player);
    if (pad >= 0) lineup.unused.insert(lineup.unused.begin(), pad);
    cap_players(lineup);
}

int first_free_player(const PadLineup& lineup) {
    for (std::size_t index = 0; index < lineup.players.size(); ++index) {
        if (lineup.players[index] < 0) return static_cast<int>(index);
    }
    return static_cast<int>(lineup.players.size());
}

std::vector<LineupRow> lineup_rows(const PadLineup& lineup) {
    std::vector<LineupRow> rows;
    rows.push_back(LineupRow{PadSlot::gamepad(), lineup.gamepad});
    for (std::size_t index = 0; index < lineup.players.size(); ++index) {
        if (lineup.players[index] < 0) continue;
        rows.push_back(LineupRow{PadSlot::player_number(static_cast<int>(index)),
                                 lineup.players[index]});
    }
    for (const int pad : lineup.unused) rows.push_back(LineupRow{PadSlot::not_used(), pad});
    return rows;
}

std::vector<PadSlot> slots_of(const std::vector<KnownPad>& pads, const PadLineup& lineup) {
    std::vector<PadSlot> slots(pads.size());
    for (const LineupRow& row : lineup_rows(lineup)) {
        if (row.pad >= 0 && static_cast<std::size_t>(row.pad) < slots.size()) {
            slots[static_cast<std::size_t>(row.pad)] = row.slot;
        }
    }
    return slots;
}

RoutedPads route_pads(const std::vector<KnownPad>& pads, const std::vector<PadSlot>& slots) {
    RoutedPads routed;
    for (std::size_t index = 0; index < pads.size() && index < slots.size(); ++index) {
        const PadSlot slot = slots[index];
        switch (slot.kind) {
            case PadSlot::Kind::GamePad:
                merge_into(routed.gamepad, pads[index].held);
                routed.gamepad_controls |= pads[index].controls;
                routed.gamepad_fed = true;
                break;
            case PadSlot::Kind::Player:
                if (slot.player >= 0 && slot.player < kPadPlayers) {
                    merge_into(routed.players[slot.player], pads[index].held);
                    routed.player_controls[slot.player] |= pads[index].controls;
                    routed.player_fed[slot.player] = true;
                }
                break;
            case PadSlot::Kind::NotUsed: break;
        }
    }
    return routed;
}

std::vector<std::size_t> pads_in_slot(const std::vector<PadSlot>& slots, PadSlot slot) {
    std::vector<std::size_t> found;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        if (slots[index] == slot) found.push_back(index);
    }
    return found;
}

}  // namespace ds
