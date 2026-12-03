// Starting a game on a PC from a connected device, over a real socket on
// loopback: the device finds the PC, is turned away until it has been given
// a token -- as joining a game there gives one -- and then sees the PC's
// games and starts one -- only ever one the PC listed.

#include "test_support.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <thread>
#include <string>
#include <vector>

#include <stdlib.h>

#include "launch/game_catalog.hpp"
#include "net/launch_service.hpp"
#include "net/protocol.hpp"

using namespace ds;
using namespace ds::net;

namespace {

// Below 32768, as the save exchange test's are, and apart from them.
constexpr uint16_t kQueryPort = 29961;
constexpr uint16_t kPort = 29962;
constexpr uint16_t kWakeQueryPort = 29947;
constexpr uint16_t kWakePort = 29948;

std::string make_sandbox() {
    char pattern[] = "/tmp/dualscreen-launch-XXXXXX";
    const char* directory = mkdtemp(pattern);
    return directory != nullptr ? std::string(directory) : std::string();
}


void test_a_device_pairs_then_starts_a_game() {
    const std::string sandbox = make_sandbox();
    CHECK(!sandbox.empty());
    const std::string record_path = sandbox + "/remote_start.json";

    std::vector<std::string> started;
    LaunchService::Config config;
    config.query_port = kQueryPort;
    config.port = kPort;
    config.name = "Living Room PC";
    config.kind = "pc";
    config.record_path = record_path;
    config.macs = {"aa:bb:cc:dd:ee:ff"};
    config.games = [] {
        LaunchableGame kirby;
        kirby.id = "steam:123";
        kirby.title = "Kirby Mass Attack";
        kirby.system = "ds";
        kirby.steam_run_id = 123;
        return std::vector<LaunchableGame>{kirby};
    };
    config.launch = [&started](const LaunchableGame& game, std::string*) {
        started.push_back(game.title);
        return true;
    };
    // What is running there, as the test says.
    std::string running_title;
    bool running_same = false;
    int closed = 0;
    config.running = [&](const LaunchableGame&, std::string& title, bool& same) {
        if (running_title.empty()) return false;
        title = running_title;
        same = running_same;
        return true;
    };
    config.close_running = [&] {
        ++closed;
        running_title.clear();
        return true;
    };
    config.icon = [](const LaunchableGame&, int& width, int& height, std::vector<uint8_t>& rgba) {
        width = 2;
        height = 3;
        rgba.assign(2 * 3 * 4, 0);
        for (std::size_t at = 0; at < rgba.size(); ++at) rgba[at] = static_cast<uint8_t>(at * 7);
        return true;
    };
    LaunchService service(config);
    std::string error;
    CHECK_MSG(service.start(&error), error);

    LaunchSearch search;
    search.query_port = kQueryPort;
    search.addresses = {"127.0.0.1"};
    search.timeout_ms = 800;
    const std::vector<LaunchHost> hosts = search_launch_hosts(search);
    CHECK_EQ(hosts.size(), 1u);
    if (hosts.empty()) {
        service.stop();
        return;
    }
    LaunchHost host = hosts.front();
    CHECK_STR_EQ(host.name, "Living Room PC");
    CHECK_EQ(host.port, kPort);
    CHECK(host.macs.size() == 1u && host.macs[0] == "aa:bb:cc:dd:ee:ff");
    // The same PC answers as the same PC every time.
    CHECK_STR_EQ(host.id, RemoteStartRecord(record_path).host_id());

    // Not paired: turned away, and told so.
    std::vector<LaunchableGame> games;
    bool unpaired = false;
    CHECK(!list_host_games(host, "", games, unpaired, &error));
    CHECK(unpaired);

    // A token made up: no.
    CHECK(!list_host_games(host, "0123456789abcdef", games, unpaired, &error));
    CHECK(unpaired);
    // The one given as it joined a game there: yes.
    RemoteStartRecord record(record_path);
    const std::string token = record.grant("Switch");
    CHECK(!token.empty());
    CHECK(record.paired_devices() == std::vector<std::string>{"Switch"});

    CHECK_MSG(list_host_games(host, token, games, unpaired, &error), error);
    CHECK(!unpaired);
    CHECK_EQ(games.size(), 1u);
    CHECK(!games.empty() && games[0].title == "Kirby Mass Attack" && games[0].system == "ds");

    // Its icon, as the grid draws it.
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
    CHECK_MSG(host_game_icon(host, token, "steam:123", width, height, rgba, &error), error);
    CHECK(width == 2 && height == 3 && rgba.size() == 24u && rgba[23] == static_cast<uint8_t>(23 * 7));
    CHECK(!host_game_icon(host, token, "steam:999", width, height, rgba, &error));

    StartAnswer answer;
    CHECK_MSG(start_host_game(host, token, "steam:123", false, answer, &error), error);
    CHECK(!answer.already && answer.running.empty());
    CHECK(started == std::vector<std::string>{"Kirby Mass Attack"});
    // Nothing it did not list.
    CHECK(!start_host_game(host, token, "file:/usr/bin/xterm", false, answer, &error));
    CHECK_EQ(started.size(), 1u);
    CHECK_EQ(service.launches(), 1u);

    // Running already: joined as it is, nothing started again.
    running_title = "Kirby Mass Attack";
    running_same = true;
    CHECK_MSG(start_host_game(host, token, "steam:123", false, answer, &error), error);
    CHECK(answer.already);
    CHECK_EQ(started.size(), 1u);
    // Another game running: said, and nothing started until asked to
    // close it.
    running_title = "Mario Kart DS";
    running_same = false;
    CHECK(!start_host_game(host, token, "steam:123", false, answer, &error));
    CHECK_STR_EQ(answer.running, "Mario Kart DS");
    CHECK_EQ(started.size(), 1u);
    CHECK_EQ(closed, 0);
    CHECK_MSG(start_host_game(host, token, "steam:123", true, answer, &error), error);
    CHECK_EQ(closed, 1);
    CHECK_EQ(started.size(), 2u);

    // Forgotten: turned away again.
    record.forget_devices();
    CHECK(!start_host_game(host, token, "steam:123", false, answer, &error));
    CHECK(answer.unpaired);

    service.stop();
}

// The same device joining again keeps its token; another gets its own.
void test_a_joining_device_is_given_a_token() {
    const std::string sandbox = make_sandbox();
    RemoteStartRecord record(sandbox + "/remote_start.json");
    const std::string token = record.grant("Switch");
    CHECK(!token.empty());
    CHECK_STR_EQ(record.grant("Switch"), token);
    const std::string phone = record.grant("Phone");
    CHECK(!phone.empty() && phone != token);
    CHECK(record.paired(token) && record.paired(phone));
    CHECK(!record.paired(""));
    CHECK_EQ(record.paired_devices().size(), 2u);
    record.forget_devices();
    CHECK(!record.paired(token));
}

// The token handed over in the session, kept on the device: the token, and
// how to wake that computer.
void test_the_grant_is_kept() {
    RemoteStartGrantMessage read;
    read.host_id = "pc1";
    read.name = "Den PC";
    read.token = "abc";
    read.macs = {"aa:bb:cc:dd:ee:ff", "11:22:33:44:55:66"};
    const std::string path = make_sandbox() + "/remote_start_tokens.json";
    LaunchHost host;
    host.id = read.host_id;
    host.name = read.name;
    host.address = "192.168.1.20";
    host.macs = read.macs;
    CHECK(keep_remote_start_grant(path, host, read.token));
    CHECK_STR_EQ(remote_start_token(path, "pc1"), "abc");
    const std::vector<LaunchHost> remembered = remembered_computers(path);
    CHECK(remembered.size() == 1u && remembered[0].macs == read.macs);
}

// The device's end: a token kept by the computer's id, found again, and
// forgotten with an empty one.
void test_a_device_keeps_its_tokens() {
    const std::string path = make_sandbox() + "/remote_start_tokens.json";
    CHECK(remote_start_token(path, "pc1").empty());
    CHECK(keep_remote_start_token(path, "pc1", "abc"));
    CHECK(keep_remote_start_token(path, "pc2", "def"));
    CHECK_STR_EQ(remote_start_token(path, "pc1"), "abc");
    CHECK_STR_EQ(remote_start_token(path, "pc2"), "def");
    CHECK(keep_remote_start_token(path, "pc1", ""));
    CHECK(remote_start_token(path, "pc1").empty());
    CHECK_STR_EQ(remote_start_token(path, "pc2"), "def");
}

// The finder searches on its own thread: what it has found is there to read
// without waiting, and gone once it stops.
void test_the_finder_finds_a_computer() {
    LaunchService::Config config;
    config.query_port = kQueryPort;
    config.port = kPort;
    config.name = "Den PC";
    config.record_path = make_sandbox() + "/remote_start.json";
    LaunchService service(config);
    std::string error;
    CHECK_MSG(service.start(&error), error);
    LaunchSearch search;
    search.query_port = kQueryPort;
    search.addresses = {"127.0.0.1"};
    search.timeout_ms = 300;
    LaunchHostFinder finder;
    finder.start(search, 100);
    std::vector<LaunchHost> found;
    for (int tries = 0; tries < 40 && found.empty(); ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        found = finder.hosts();
    }
    CHECK_EQ(found.size(), 1u);
    CHECK(!found.empty() && found[0].name == "Den PC");
    finder.stop();
    CHECK(finder.hosts().empty());
    service.stop();
}

void test_base64() {
    for (std::size_t size = 0; size < 7; ++size) {
        std::vector<uint8_t> bytes;
        for (std::size_t at = 0; at < size; ++at) bytes.push_back(static_cast<uint8_t>(250 - at * 31));
        CHECK(base64_decode(base64_encode(bytes)) == bytes);
    }
    CHECK_STR_EQ(base64_encode({'M', 'a'}), "TWE=");
}

void test_the_wake_packet() {
    const std::vector<uint8_t> packet = wake_on_lan_packet("01:23:45:67:89:AB");
    CHECK_EQ(packet.size(), 102u);
    if (packet.size() == 102u) {
        CHECK_EQ(packet[0], 0xFFu);
        CHECK_EQ(packet[5], 0xFFu);
        CHECK_EQ(packet[6], 0x01u);
        CHECK_EQ(packet[11], 0xABu);
        CHECK_EQ(packet[101], 0xABu);
    }
    CHECK(wake_on_lan_packet("not a mac").empty());
}

// When each game was last played is kept by its path, newest kept; a game
// played that the list does not have is added to it, while it is still there.
void test_games_played_are_remembered() {
    const std::string sandbox = make_sandbox();
    const std::string record = sandbox + "/played_games.json";
    const std::string kirby = sandbox + "/kirby.nds";
    const std::string mario = sandbox + "/mario.nds";
    for (const std::string& path : {kirby, mario}) {
        FILE* file = fopen(path.c_str(), "wb");
        CHECK(file != nullptr);
        if (file != nullptr) fclose(file);
    }
    CHECK(played_games(record).empty());
    remember_played(record, kirby, 100);
    remember_played(record, mario, 200);
    remember_played(record, kirby, 300);
    CHECK_EQ(played_games(record).size(), 2u);

    LaunchableGame listed;
    listed.id = "file:" + kirby;
    listed.title = "Kirby";
    listed.system = "ds";
    listed.path = kirby;
    std::vector<LaunchableGame> games{listed};
    add_played(games, record);
    CHECK_EQ(games.size(), 2u);
    for (const LaunchableGame& game : games) {
        if (game.path == kirby) CHECK_EQ(game.last_played, 300);
        else CHECK_EQ(game.last_played, 200);
    }
    // One gone since is not offered.
    remove(mario.c_str());
    games = {listed};
    add_played(games, record);
    CHECK_EQ(games.size(), 1u);
}

// A computer that answered is remembered, by id, with how to wake it, and
// waking one that is awake finds it straight away.
void test_a_computer_is_remembered_and_woken() {
    const std::string tokens = make_sandbox() + "/remote_start_tokens.json";
    CHECK(remembered_computers(tokens).empty());
    LaunchService::Config config;
    config.query_port = kWakeQueryPort;
    config.port = kWakePort;
    config.name = "Study PC";
    config.macs = {"aa:bb:cc:dd:ee:01"};
    config.record_path = make_sandbox() + "/remote_start.json";
    LaunchService service(config);
    std::string error;
    CHECK_MSG(service.start(&error), error);
    LaunchSearch search;
    search.query_port = kWakeQueryPort;
    search.addresses = {"127.0.0.1"};
    search.timeout_ms = 500;
    const std::vector<LaunchHost> hosts = search_launch_hosts(search);
    CHECK_EQ(hosts.size(), 1u);
    if (hosts.empty()) {
        service.stop();
        return;
    }
    remember_computer(tokens, hosts[0]);
    CHECK(keep_remote_start_token(tokens, hosts[0].id, "abc"));
    remember_computer(tokens, hosts[0]);
    const std::vector<LaunchHost> remembered = remembered_computers(tokens);
    CHECK_EQ(remembered.size(), 1u);
    CHECK(!remembered.empty() && remembered[0].name == "Study PC" && remembered[0].macs == config.macs);
    CHECK_STR_EQ(remote_start_token(tokens, hosts[0].id), "abc");
    // A search told of the tokens file asks that computer directly, at the
    // address it last answered from -- how an iPhone, which may not
    // broadcast, finds it again.
    // Broadcast and direct replies race; keep the address that actually answered.
    CHECK(!remembered.empty() && remembered[0].address == hosts[0].address);
    LaunchSearch remembering;
    remembering.query_port = kWakeQueryPort;
    remembering.remembered_in = tokens;
    remembering.timeout_ms = 500;
    const std::vector<LaunchHost> found_again = search_launch_hosts(remembering);
    CHECK(found_again.size() == 1u && found_again[0].id == hosts[0].id);

    LaunchHost asleep = remembered.empty() ? hosts[0] : remembered[0];
    asleep.address = "127.0.0.1";
    asleep.asleep = true;
    std::atomic<bool> cancelled{false};
    LaunchHost awake;
    CHECK_MSG(wake_and_wait(asleep, 5000, cancelled, awake, &error, kWakeQueryPort), error);
    CHECK_STR_EQ(awake.id, hosts[0].id);

    // Another computer asleep, woken through this one: an iPhone cannot
    // broadcast the packet itself. Only for a device it paired with.
    LaunchHost other;
    other.id = "other-pc";
    other.name = "Bedroom PC";
    other.macs = {"aa:bb:cc:dd:ee:02"};
    WakeRelay relay;
    relay.host = hosts[0];
    relay.token = "not-paired";
    CHECK(!relay_wake(relay, other, &error));
    relay.token = RemoteStartRecord(config.record_path).grant("Phone");
    CHECK_MSG(relay_wake(relay, other, &error), error);
    // Handed out only for computers this device holds a token for, awake.
    CHECK(keep_remote_start_token(tokens, hosts[0].id, relay.token));
    CHECK_EQ(wake_relays(hosts, tokens).size(), 1u);
    CHECK(wake_relays({other}, tokens).empty());
    // Put away while waiting: stops, saying nothing.
    service.stop();
    cancelled = true;
    error.clear();
    CHECK(!wake_and_wait(asleep, 5000, cancelled, awake, &error, kWakeQueryPort));
    CHECK(error.empty());
    // Never woken in time: says so.
    cancelled = false;
    CHECK(!wake_and_wait(asleep, 1500, cancelled, awake, &error, kWakeQueryPort));
    CHECK(!error.empty());
}

// The first screen's recent games: only ones played, newest first, at most
// as many as asked for, from each computer paired with.
void test_the_recent_games_feed() {
    const std::string sandbox = make_sandbox();
    LaunchService::Config config;
    config.query_port = kWakeQueryPort;
    config.port = kWakePort;
    config.name = "Den PC";
    config.macs = {"aa:bb:cc:dd:ee:03"};
    config.record_path = sandbox + "/remote_start.json";
    config.games = [] {
        std::vector<LaunchableGame> games;
        const char* titles[] = {"Never", "Older", "Newest", "Middle"};
        const int64_t played[] = {0, 100, 300, 200};
        for (int at = 0; at < 4; ++at) {
            LaunchableGame game;
            game.id = "steam:" + std::to_string(at + 1);
            game.title = titles[at];
            game.system = "ds";
            game.steam_run_id = static_cast<uint64_t>(at + 1);
            game.last_played = played[at];
            games.push_back(game);
        }
        return games;
    };
    LaunchService service(config);
    std::string error;
    CHECK_MSG(service.start(&error), error);
    LaunchSearch search;
    search.query_port = kWakeQueryPort;
    search.addresses = {"127.0.0.1"};
    search.timeout_ms = 500;
    const std::vector<LaunchHost> hosts = search_launch_hosts(search);
    CHECK_EQ(hosts.size(), 1u);
    if (hosts.empty()) {
        service.stop();
        return;
    }
    const std::string token = RemoteStartRecord(config.record_path).grant("Switch");
    const std::string tokens = sandbox + "/remote_start_tokens.json";
    CHECK(keep_remote_start_token(tokens, hosts[0].id, token));

    RecentGamesFeed feed;
    feed.start(tokens, 2);
    feed.set_hosts(hosts);
    std::vector<RecentGamesFeed::Game> games;
    for (int tries = 0; tries < 50 && games.size() < 2; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        games = feed.games();
    }
    CHECK_EQ(games.size(), 2u);
    if (games.size() == 2u) {
        CHECK_STR_EQ(games[0].game.title, "Newest");
        CHECK_STR_EQ(games[1].game.title, "Middle");
        CHECK_STR_EQ(games[0].host.id, hosts[0].id);
    }
    feed.stop();
    CHECK(!feed.running());
    service.stop();

    // Kept, so they are still there with the computer asleep.
    const std::vector<RecentGamesFeed::Game> kept = kept_recent_games(recent_games_path(tokens));
    CHECK_EQ(kept.size(), 2u);
    if (kept.size() == 2u) {
        CHECK_STR_EQ(kept[0].game.title, "Newest");
        CHECK_STR_EQ(kept[0].host.id, hosts[0].id);
    }
    RecentGamesFeed asleep;
    asleep.start(tokens, 16);
    asleep.set_hosts({});
    games.clear();
    for (int tries = 0; tries < 50 && games.empty(); ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        games = asleep.games();
    }
    CHECK_EQ(games.size(), 2u);
    if (!games.empty()) CHECK_STR_EQ(games[0].game.title, "Newest");
    asleep.stop();

    // Asleep while another paired computer is awake: the search never finds
    // it, and its games still stay, to be woken for -- not only when nothing
    // answers at all.
    remember_computer(tokens, hosts[0]);
    LaunchService::Config deck_config;
    deck_config.query_port = kWakeQueryPort + 10;
    deck_config.port = kWakePort + 10;
    deck_config.name = "Deck";
    deck_config.record_path = sandbox + "/deck_remote_start.json";
    deck_config.games = [] {
        LaunchableGame game;
        game.id = "steam:9";
        game.title = "Deck Game";
        game.system = "ds";
        game.steam_run_id = 9;
        game.last_played = 50;
        return std::vector<LaunchableGame>{game};
    };
    LaunchService deck(deck_config);
    CHECK_MSG(deck.start(&error), error);
    LaunchSearch deck_search;
    deck_search.query_port = deck_config.query_port;
    deck_search.addresses = {"127.0.0.1"};
    deck_search.timeout_ms = 500;
    const std::vector<LaunchHost> deck_hosts = search_launch_hosts(deck_search);
    CHECK_EQ(deck_hosts.size(), 1u);
    if (!deck_hosts.empty()) {
        CHECK(keep_remote_start_token(tokens, deck_hosts[0].id, RemoteStartRecord(deck_config.record_path).grant("Phone")));
        RecentGamesFeed both;
        both.start(tokens, 16);
        both.set_hosts(deck_hosts);
        bool deck_listed = false;
        bool den_asleep = false;
        for (int tries = 0; tries < 60 && !(deck_listed && den_asleep); ++tries) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            deck_listed = den_asleep = false;
            for (const RecentGamesFeed::Game& game : both.games()) {
                if (game.host.id == deck_hosts[0].id) deck_listed = true;
                if (game.host.id == hosts[0].id && game.host.asleep) den_asleep = true;
            }
        }
        CHECK(deck_listed);
        CHECK(den_asleep);
        both.stop();
    }
    deck.stop();
}

// What the first screen keeps of its recent games comes back as it went,
// icons and all.
void test_recent_games_are_kept() {
    const std::string path = make_sandbox() + "/remote_start_recent.json";
    CHECK(kept_recent_games(path).empty());
    RecentGamesFeed::Game game;
    game.host.id = "pc1";
    game.host.name = "Den PC";
    game.host.address = "192.168.1.20";
    game.host.macs = {"aa:bb:cc:dd:ee:ff"};
    game.game.id = "steam:7";
    game.game.title = "Kirby";
    game.game.system = "ds";
    game.game.last_played = 1234;
    game.icon_width = 2;
    game.icon_height = 2;
    game.icon_rgba = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    CHECK(keep_recent_games(path, {game}));
    const std::vector<RecentGamesFeed::Game> kept = kept_recent_games(path);
    CHECK_EQ(kept.size(), 1u);
    if (!kept.empty()) {
        CHECK_STR_EQ(kept[0].host.address, "192.168.1.20");
        CHECK(kept[0].host.macs == game.host.macs);
        CHECK_STR_EQ(kept[0].game.title, "Kirby");
        CHECK_EQ(kept[0].game.last_played, 1234);
        CHECK(kept[0].icon_rgba == game.icon_rgba);
    }
    CHECK_STR_EQ(recent_games_path("/a/b/remote_start_tokens.json"), "/a/b/remote_start_recent.json");
}

// The same game on two computers is one tile, from where it was played last,
// with the other computer -- played there or not -- to be asked between.
void test_the_same_game_on_two_computers_is_one_recent_game() {
    const auto entry = [](const std::string& host, const std::string& id, const std::string& title, int64_t played) {
        RecentGamesFeed::Game game;
        game.host.id = host;
        game.host.name = host + " PC";
        game.game.id = id;
        game.game.title = title;
        game.game.system = "ds";
        game.game.last_played = played;
        return game;
    };
    std::vector<RecentGamesFeed::Game> listed{
        entry("den", "steam:1", "Kirby", 100),         entry("den", "steam:2", "Mario Kart DS", 300),
        entry("office", "rom:a", "  mario kart ds ", 0), entry("office", "rom:b", "Kirby", 500),
        entry("deck", "rom:c", "Tetris DS", 0),        entry("deck", "rom:d", "Mario Kart DS", 50)};
    RecentGamesFeed::Game other_system = entry("office", "rom:e", "Kirby", 0);
    other_system.game.system = "3ds";
    listed.push_back(other_system);

    const std::vector<RecentGamesFeed::Game> games = group_recent_games(listed, 16);
    CHECK_EQ(games.size(), 2u);
    if (games.size() == 2u) {
        CHECK_STR_EQ(games[0].game.title, "Kirby");
        CHECK_STR_EQ(games[0].host.id, "office");
        CHECK_EQ(games[0].elsewhere.size(), 1u);
        if (!games[0].elsewhere.empty()) CHECK_STR_EQ(games[0].elsewhere[0].host.id, "den");
        CHECK_STR_EQ(games[1].game.title, "Mario Kart DS");
        CHECK_STR_EQ(games[1].host.id, "den");
        // Played there most recently first, then never played there.
        CHECK_EQ(games[1].elsewhere.size(), 2u);
        if (games[1].elsewhere.size() == 2u) {
            CHECK_STR_EQ(games[1].elsewhere[0].host.id, "deck");
            CHECK_STR_EQ(games[1].elsewhere[1].host.id, "office");
        }

        RecentGamesFeed::Game found;
        CHECK(find_recent_game(games, "office/rom:a", found));
        CHECK_STR_EQ(found.host.id, "office");
        CHECK_STR_EQ(found.game.id, "rom:a");
        CHECK(found.elsewhere.empty());
        CHECK(find_recent_game(games, "den/steam:2", found));
        CHECK_STR_EQ(found.game.id, "steam:2");
        CHECK(!find_recent_game(games, "deck/rom:c", found));
    }
    CHECK_EQ(group_recent_games(listed, 1).size(), 1u);

    // And the other computers are kept with it, for while they sleep.
    const std::string path = make_sandbox() + "/remote_start_recent.json";
    CHECK(keep_recent_games(path, games));
    const std::vector<RecentGamesFeed::Game> kept = kept_recent_games(path);
    CHECK_EQ(kept.size(), 2u);
    if (kept.size() == 2u) {
        CHECK_EQ(kept[1].elsewhere.size(), 2u);
        if (kept[1].elsewhere.size() == 2u) {
            CHECK_STR_EQ(kept[1].elsewhere[1].host.name, "office PC");
            CHECK_STR_EQ(kept[1].elsewhere[1].game.id, "rom:a");
        }
    }
}

}  // namespace

int main() {
    test_a_device_pairs_then_starts_a_game();
    test_a_joining_device_is_given_a_token();
    test_the_grant_is_kept();
    test_a_device_keeps_its_tokens();
    test_the_finder_finds_a_computer();
    test_base64();
    test_the_wake_packet();
    test_games_played_are_remembered();
    test_a_computer_is_remembered_and_woken();
    test_the_recent_games_feed();
    test_recent_games_are_kept();
    test_the_same_game_on_two_computers_is_one_recent_game();
    return test::finish("launch-service");
}
