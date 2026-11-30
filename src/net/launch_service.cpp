#include "net/launch_service.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <set>

#include <nlohmann/json.hpp>
#include <zlib.h>

#include "config/paths.hpp"
#include "net/transport.hpp"
#include "util/log.hpp"

#if defined(_WIN32)
#include "net/socket_api.hpp"
#include <iphlpapi.h>
#undef interface  // see socket_api.hpp
#include <cstdio>
#endif

namespace ds::net {
namespace {

using json = nlohmann::json;

// "DSLQ", "DSLR" and "DSLV", as save exchange's are DSS-.
constexpr char kQueryMagic[4] = {'D', 'S', 'L', 'Q'};
constexpr char kReplyMagic[4] = {'D', 'S', 'L', 'R'};
constexpr char kFrameMagic[4] = {'D', 'S', 'L', 'V'};
constexpr int kLaunchVersion = 1;
constexpr uint32_t kMaxFrameJson = 1024u * 1024u;
constexpr std::size_t kFrameHeaderBytes = 8;
constexpr uint64_t kServerRequestTimeoutMs = 10000;
constexpr uint64_t kRequestTimeoutMs = 6000;

template <typename T>
T get_or(const json& object, const char* key, const T& fallback) {
    try {
        const auto found = object.find(key);
        if (found == object.end() || found->is_null()) return fallback;
        return found->get<T>();
    } catch (const json::exception&) {
        return fallback;
    }
}

uint32_t u32_at(const uint8_t* data) {
    return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

std::vector<uint8_t> make_frame(const json& message) {
    const std::string text = message.dump();
    std::vector<uint8_t> out(kFrameMagic, kFrameMagic + 4);
    for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<uint8_t>(text.size() >> shift));
    out.insert(out.end(), text.begin(), text.end());
    return out;
}

enum class FrameState { Incomplete, Complete, Bad };

FrameState take_frame(std::vector<uint8_t>& inbox, json& message) {
    if (inbox.size() < kFrameHeaderBytes) return FrameState::Incomplete;
    if (std::memcmp(inbox.data(), kFrameMagic, 4) != 0) return FrameState::Bad;
    const uint32_t size = u32_at(inbox.data() + 4);
    if (size > kMaxFrameJson) return FrameState::Bad;
    if (inbox.size() < kFrameHeaderBytes + size) return FrameState::Incomplete;
    try {
        message = json::parse(inbox.begin() + kFrameHeaderBytes,
                              inbox.begin() + static_cast<std::ptrdiff_t>(kFrameHeaderBytes + size));
    } catch (const json::exception&) {
        return FrameState::Bad;
    }
    if (!message.is_object()) return FrameState::Bad;
    inbox.erase(inbox.begin(), inbox.begin() + static_cast<std::ptrdiff_t>(kFrameHeaderBytes + size));
    return FrameState::Complete;
}

std::string random_hex(int bytes) {
    std::random_device device;
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (int index = 0; index < bytes; ++index) {
        const unsigned value = device() & 0xFFu;
        out.push_back(digits[value >> 4]);
        out.push_back(digits[value & 0x0Fu]);
    }
    return out;
}

json load_record(const std::string& path) {
    std::ifstream in(path);
    if (!in) return json::object();
    try {
        json record = json::parse(in);
        return record.is_object() ? record : json::object();
    } catch (const json::exception&) {
        return json::object();
    }
}

bool store_record(const std::string& path, const json& record) {
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    // Written aside and moved over, so the service never reads half of it.
    const std::string temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        if (!out) return false;
        out << record.dump(2);
        if (!out) return false;
    }
    std::filesystem::rename(temporary, path, error);
    if (error) return false;
    // Tokens that start games here: this user's to read, and nobody else's.
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, error);
    return true;
}

constexpr int kMaxIconSide = 256;

json describe_game(const LaunchableGame& game) {
    return {{"id", game.id}, {"title", game.title}, {"system", game.system}, {"played", game.last_played}};
}

// One request, one answer.
bool exchange(const LaunchHost& host, const json& request, json& reply, std::string* error,
              uint64_t timeout_ms = kRequestTimeoutMs) {
    TcpStream stream;
    if (!stream.start_connect(host.address, host.port, error)) return false;
    stream.send(make_frame(request));
    std::vector<uint8_t> inbox;
    const uint64_t deadline = monotonic_millis() + timeout_ms;
    while (true) {
        std::string pump_error;
        const bool open = stream.pump(inbox, &pump_error);
        switch (take_frame(inbox, reply)) {
            case FrameState::Complete: return true;
            case FrameState::Bad:
                if (error != nullptr) *error = host.name + " answered with something unreadable";
                return false;
            case FrameState::Incomplete: break;
        }
        if (!open) {
            if (error != nullptr) *error = host.name + " closed the connection: " + pump_error;
            return false;
        }
        if (monotonic_millis() >= deadline) {
            if (error != nullptr) *error = host.name + " did not answer in time";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// Whether a reply said yes; its reason when it did not.
bool answered_yes(const LaunchHost& host, const json& reply, bool& unpaired, std::string* error) {
    unpaired = get_or<bool>(reply, "unpaired", false);
    if (get_or<bool>(reply, "ok", false)) return true;
    if (error != nullptr) *error = get_or<std::string>(reply, "error", host.name + " said no");
    return false;
}

}  // namespace

// --- the record ---------------------------------------------------------------

std::string RemoteStartRecord::host_id() {
    json record = load_record(path_);
    std::string id = get_or<std::string>(record, "host_id", "");
    if (id.empty()) {
        id = random_hex(8);
        record["host_id"] = id;
        store_record(path_, record);
    }
    return id;
}

std::string RemoteStartRecord::grant(const std::string& device) {
    json record = load_record(path_);
    if (!record.contains("devices") || !record["devices"].is_array()) record["devices"] = json::array();
    // The same device joining again keeps the token it has.
    for (const json& entry : record["devices"]) {
        if (entry.is_object() && get_or<std::string>(entry, "name", "") == device) {
            const std::string token = get_or<std::string>(entry, "token", "");
            if (!token.empty()) return token;
        }
    }
    const std::string token = random_hex(16);
    record["devices"].push_back({{"name", device}, {"token", token}});
    return store_record(path_, record) ? token : std::string();
}

bool RemoteStartRecord::paired(const std::string& token) {
    if (token.empty()) return false;
    const json record = load_record(path_);
    const auto devices = record.find("devices");
    if (devices == record.end() || !devices->is_array()) return false;
    return std::any_of(devices->begin(), devices->end(), [&](const json& entry) {
        return entry.is_object() && get_or<std::string>(entry, "token", "") == token;
    });
}

std::vector<std::string> RemoteStartRecord::paired_devices() {
    std::vector<std::string> names;
    const json record = load_record(path_);
    const auto devices = record.find("devices");
    if (devices == record.end() || !devices->is_array()) return names;
    for (const json& entry : *devices) {
        if (entry.is_object()) names.push_back(get_or<std::string>(entry, "name", ""));
    }
    return names;
}

void RemoteStartRecord::forget_devices() {
    json record = load_record(path_);
    record.erase("devices");
    store_record(path_, record);
}

// --- the PC end ---------------------------------------------------------------

LaunchService::LaunchService(Config config) : config_(std::move(config)) {
    if (config_.macs.empty()) config_.macs = this_machine_macs();
}

LaunchService::~LaunchService() { stop(); }

bool LaunchService::start(std::string* error) {
    stop();
    stopping_ = false;
    auto query = std::make_shared<UdpSocket>();
    auto listener = std::make_shared<TcpListener>();
    if (!query->start(config_.query_port, false, error)) return false;
    if (!listener->start(config_.port, error)) return false;
    RemoteStartRecord record(config_.record_path);
    const std::string host_id = record.host_id();
    thread_ = std::thread([this, query, listener, host_id] {
        struct Connection {
            TcpStream stream;
            std::vector<uint8_t> inbox;
            uint64_t deadline = 0;
            bool answered = false;
        };
        std::vector<Connection> connections;
        RemoteStartRecord record(config_.record_path);
        while (!stopping_) {
            query->wait_readable(connections.empty() ? 50 : 2);
            std::vector<uint8_t> datagram;
            std::string from;
            uint16_t from_port = 0;
            while (query->receive(datagram, from, from_port)) {
                if (datagram.size() < 4 || std::memcmp(datagram.data(), kQueryMagic, 4) != 0) continue;
                const json reply = {{"v", kLaunchVersion}, {"id", host_id},      {"name", config_.name},
                                    {"kind", config_.kind}, {"port", config_.port}, {"macs", config_.macs}};
                std::vector<uint8_t> out(kReplyMagic, kReplyMagic + 4);
                const std::string text = reply.dump();
                out.insert(out.end(), text.begin(), text.end());
                query->send_to(from, from_port, out.data(), out.size());
            }

            Connection incoming;
            while (listener->accept(incoming.stream)) {
                incoming.deadline = monotonic_millis() + kServerRequestTimeoutMs;
                connections.push_back(std::move(incoming));
                incoming = Connection();
            }
            for (Connection& connection : connections) {
                if (!connection.stream.pump(connection.inbox, nullptr)) {
                    connection.stream.close();
                    continue;
                }
                if (connection.answered) {
                    if (connection.stream.pending_bytes() == 0) connection.stream.close();
                    continue;
                }
                json request;
                const FrameState state = take_frame(connection.inbox, request);
                if (state == FrameState::Bad) {
                    connection.stream.close();
                    continue;
                }
                if (state == FrameState::Incomplete) {
                    if (monotonic_millis() >= connection.deadline) connection.stream.close();
                    continue;
                }
                json reply = {{"ok", false}};
                const std::string op = get_or<std::string>(request, "op", "");
                const std::string token = get_or<std::string>(request, "token", "");
                if (!record.paired(token)) {
                    reply["unpaired"] = true;
                    reply["error"] = config_.name + " does not let this device start games there.";
                } else if (op == "list") {
                    json games = json::array();
                    if (config_.games) {
                        auto listed=config_.games();
                        const int limit=get_or<int>(request,"limit",0);
                        if(limit>0 && limit<=128) {
                            std::stable_sort(listed.begin(),listed.end(),[](const LaunchableGame& a,const LaunchableGame& b) {
                                return a.last_played>b.last_played;
                            });
                            if(listed.size()>static_cast<std::size_t>(limit)) listed.resize(static_cast<std::size_t>(limit));
                        }
                        for (const LaunchableGame& game : listed) games.push_back(describe_game(game));
                    }
                    reply = {{"ok", true}, {"games", games}};
                } else if (op == "launch") {
                    // Only a game it would list: an id names one of those and
                    // nothing else, so nothing outside them can be started.
                    const std::string id = get_or<std::string>(request, "game", "");
                    std::vector<LaunchableGame> games;
                    if (config_.games) games = config_.games();
                    const auto found = std::find_if(games.begin(), games.end(),
                                                    [&](const LaunchableGame& game) { return game.id == id; });
                    std::string error;
                    std::string running_title;
                    bool same = false;
                    const bool running =
                        found != games.end() && config_.running && config_.running(*found, running_title, same);
                    if (found == games.end()) {
                        reply["error"] = "That game is not on " + config_.name + " any more.";
                    } else if (running && same) {
                        reply = {{"ok", true}, {"already", true}};
                        log_info(found->title + " is running already; the device will join it");
                    } else if (running && !get_or<bool>(request, "replace", false)) {
                        reply["running"] = running_title;
                        reply["error"] = running_title + " is running on " + config_.name + ".";
                    } else if (running && !(config_.close_running && config_.close_running())) {
                        reply["error"] = running_title + " could not be closed on " + config_.name + ".";
                    } else if (config_.launch && config_.launch(*found, &error)) {
                        reply = {{"ok", true}};
                        ++launches_;
                        log_info("starting " + found->title + " for a connected device");
                    } else {
                        reply["error"] = error.empty() ? found->title + " could not be started." : error;
                    }
                } else if (op == "icon") {
                    const std::string id = get_or<std::string>(request, "game", "");
                    std::vector<LaunchableGame> games;
                    if (config_.games) games = config_.games();
                    const auto found = std::find_if(games.begin(), games.end(),
                                                    [&](const LaunchableGame& game) { return game.id == id; });
                    int width = 0;
                    int height = 0;
                    std::vector<uint8_t> rgba;
                    if (found != games.end() && config_.icon && config_.icon(*found, width, height, rgba) &&
                        width > 0 && height > 0 && width <= kMaxIconSide && height <= kMaxIconSide &&
                        rgba.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) {
                        // Deflated: an icon is mostly flat colour and
                        // transparency.
                        uLongf bound = compressBound(static_cast<uLong>(rgba.size()));
                        std::vector<uint8_t> deflated(bound);
                        if (compress2(deflated.data(), &bound, rgba.data(), static_cast<uLong>(rgba.size()), 6) == Z_OK) {
                            deflated.resize(bound);
                            reply = {{"ok", true}, {"w", width}, {"h", height}, {"rgba", base64_encode(deflated)}};
                        }
                    } else {
                        reply["error"] = "no icon";
                    }
                } else if (op == "wake") {
                    // Another computer of this device's, asleep: woken from
                    // here, for a device that cannot broadcast itself.
                    LaunchHost asleep;
                    asleep.name = "a computer";
                    asleep.address = get_or<std::string>(request, "address", "");
                    asleep.macs = get_or<std::vector<std::string>>(request, "macs", {});
                    std::string error;
                    if (wake_computer(asleep, &error)) {
                        reply = {{"ok", true}};
                        log_info("woke another computer for a connected device");
                    } else {
                        reply["error"] = error;
                    }
                } else {
                    reply["error"] = "unknown request \"" + op + "\"";
                }
                connection.stream.send(make_frame(reply));
                connection.answered = true;
                connection.deadline = monotonic_millis() + kServerRequestTimeoutMs;
                connection.stream.pump(connection.inbox, nullptr);
            }
            connections.erase(std::remove_if(connections.begin(), connections.end(),
                                             [](const Connection& connection) {
                                                 return !connection.stream.open() ||
                                                        (connection.answered &&
                                                         monotonic_millis() >= connection.deadline);
                                             }),
                              connections.end());
        }
    });
    log_info("other devices can start games here, on ports " + std::to_string(config_.query_port) + " and " +
             std::to_string(config_.port));
    return true;
}

void LaunchService::stop() {
    if (!thread_.joinable()) return;
    stopping_ = true;
    thread_.join();
}

// --- the device end -------------------------------------------------------------

std::vector<LaunchHost> search_launch_hosts(const LaunchSearch& search) {
    std::vector<LaunchHost> found;
    UdpSocket socket;
    std::string error;
    if (!socket.start(0, true, &error)) {
        log_warn("could not look for computers to start games on: " + error);
        return found;
    }
    const json asked = {{"v", kLaunchVersion}};
    std::vector<uint8_t> query(kQueryMagic, kQueryMagic + 4);
    const std::string text = asked.dump();
    query.insert(query.end(), text.begin(), text.end());

    std::vector<std::string> addresses = search.addresses;
    if (!search.remembered_in.empty()) {
        for (const LaunchHost& known : remembered_computers(search.remembered_in)) {
            if (known.address.empty()) continue;
            if (std::find(addresses.begin(), addresses.end(), known.address) != addresses.end()) continue;
            addresses.push_back(known.address);
        }
    }

    const uint64_t started = monotonic_millis();
    const uint64_t deadline = started + static_cast<uint64_t>(std::max(search.timeout_ms, 1));
    int asked_times = 0;
    while (true) {
        const uint64_t now = monotonic_millis();
        if (asked_times < 3 && now >= started + static_cast<uint64_t>(asked_times) * 300) {
            socket.broadcast(search.query_port, query.data(), query.size());
            for (const std::string& address : addresses) {
                socket.send_to(address, search.query_port, query.data(), query.size());
            }
            ++asked_times;
        }
        if (now >= deadline) break;
        socket.wait_readable(static_cast<int>(std::min<uint64_t>(deadline - now, 50)));
        std::vector<uint8_t> datagram;
        std::string from;
        while (socket.receive(datagram, from)) {
            if (datagram.size() < 4 || std::memcmp(datagram.data(), kReplyMagic, 4) != 0) continue;
            json reply;
            try {
                reply = json::parse(datagram.begin() + 4, datagram.end());
            } catch (const json::exception&) {
                continue;
            }
            LaunchHost host;
            host.id = get_or<std::string>(reply, "id", "");
            if (host.id.empty()) continue;
            if (std::any_of(found.begin(), found.end(), [&](const LaunchHost& other) { return other.id == host.id; })) {
                continue;
            }
            host.name = get_or<std::string>(reply, "name", from);
            host.kind = get_or<std::string>(reply, "kind", "pc");
            host.port = get_or<uint16_t>(reply, "port", kLaunchPort);
            host.macs = get_or<std::vector<std::string>>(reply, "macs", {});
            host.address = from;
            found.push_back(host);
        }
    }
    std::sort(found.begin(), found.end(), [](const LaunchHost& a, const LaunchHost& b) { return a.name < b.name; });
    return found;
}

std::string remote_start_token(const std::string& path, const std::string& host_id) {
    const json tokens = load_record(path);
    return get_or<std::string>(tokens, host_id.c_str(), "");
}

bool keep_remote_start_token(const std::string& path, const std::string& host_id, const std::string& token) {
    json tokens = load_record(path);
    if (token.empty()) {
        tokens.erase(host_id);
    } else {
        tokens[host_id] = token;
    }
    return store_record(path, tokens);
}

namespace {
constexpr const char* kComputersKey = "computers";
}  // namespace

void remember_computer(const std::string& path, const LaunchHost& host) {
    if (host.id.empty()) return;
    json record = load_record(path);
    if (!record.contains(kComputersKey) || !record[kComputersKey].is_object()) record[kComputersKey] = json::object();
    json entry = {{"name", host.name}, {"kind", host.kind}, {"address", host.address}, {"port", host.port},
                  {"macs", host.macs}};
    // Hardware addresses from before stay when this answer had none.
    if (host.macs.empty() && record[kComputersKey].contains(host.id)) {
        entry["macs"] = get_or<std::vector<std::string>>(record[kComputersKey][host.id], "macs", {});
    }
    if (record[kComputersKey].contains(host.id) && record[kComputersKey][host.id] == entry) return;
    record[kComputersKey][host.id] = entry;
    store_record(path, record);
}

bool keep_remote_start_grant(const std::string& path, const LaunchHost& host, const std::string& token) {
    if (host.id.empty() || token.empty()) return false;
    if (remote_start_token(path, host.id) != token && !keep_remote_start_token(path, host.id, token)) return false;
    remember_computer(path, host);
    return true;
}

std::vector<LaunchHost> remembered_computers(const std::string& path) {
    std::vector<LaunchHost> computers;
    const json record = load_record(path);
    const auto found = record.find(kComputersKey);
    if (found == record.end() || !found->is_object()) return computers;
    for (auto entry = found->begin(); entry != found->end(); ++entry) {
        if (!entry->is_object()) continue;
        LaunchHost host;
        host.id = entry.key();
        host.name = get_or<std::string>(*entry, "name", host.id);
        host.kind = get_or<std::string>(*entry, "kind", "pc");
        host.address = get_or<std::string>(*entry, "address", "");
        host.port = get_or<uint16_t>(*entry, "port", kLaunchPort);
        host.macs = get_or<std::vector<std::string>>(*entry, "macs", {});
        computers.push_back(host);
    }
    return computers;
}

std::string base64_encode(const std::vector<uint8_t>& bytes) {
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const uint32_t chunk = (static_cast<uint32_t>(bytes[at]) << 16) |
                               (at + 1 < bytes.size() ? static_cast<uint32_t>(bytes[at + 1]) << 8 : 0u) |
                               (at + 2 < bytes.size() ? static_cast<uint32_t>(bytes[at + 2]) : 0u);
        out.push_back(table[(chunk >> 18) & 63u]);
        out.push_back(table[(chunk >> 12) & 63u]);
        out.push_back(at + 1 < bytes.size() ? table[(chunk >> 6) & 63u] : '=');
        out.push_back(at + 2 < bytes.size() ? table[chunk & 63u] : '=');
    }
    return out;
}

std::vector<uint8_t> base64_decode(const std::string& text) {
    std::vector<uint8_t> out;
    uint32_t chunk = 0;
    int bits = 0;
    for (const char c : text) {
        int value = -1;
        if (c >= 'A' && c <= 'Z') value = c - 'A';
        else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
        else if (c >= '0' && c <= '9') value = c - '0' + 52;
        else if (c == '+') value = 62;
        else if (c == '/') value = 63;
        else if (c == '=') break;
        else return {};
        chunk = (chunk << 6) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((chunk >> bits) & 0xFFu));
        }
    }
    return out;
}

void LaunchHostFinder::start(LaunchSearch search, int every_ms) {
    stop();
    auto shared = std::make_shared<Shared>();
    shared_ = shared;
    std::thread([shared, search, every_ms] {
        while (!shared->stopping) {
            std::vector<LaunchHost> found = search_launch_hosts(search);
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                if (!shared->stopping) shared->hosts = std::move(found);
            }
            shared->searched = true;
            for (int waited = 0; waited < every_ms && !shared->stopping; waited += 50) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
    }).detach();
}

void LaunchHostFinder::stop() {
    if (!shared_) return;
    shared_->stopping = true;
    shared_.reset();
}

bool LaunchHostFinder::searched() const { return shared_ && shared_->searched.load(); }

std::vector<LaunchHost> LaunchHostFinder::hosts() const {
    if (!shared_) return {};
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->hosts;
}

std::string recent_games_path(const std::string& tokens_path) {
    return path_join(path_dirname(tokens_path), "remote_start_recent.json");
}

namespace {

std::string game_title_key(const std::string& title) {
    std::size_t first = 0;
    std::size_t last = title.size();
    while (first < last && std::isspace(static_cast<unsigned char>(title[first]))) ++first;
    while (last > first && std::isspace(static_cast<unsigned char>(title[last - 1]))) --last;
    std::string key;
    for (std::size_t at = first; at < last; ++at) {
        key += static_cast<char>(std::tolower(static_cast<unsigned char>(title[at])));
    }
    return key;
}

json recent_host_json(const LaunchHost& host) {
    return {{"id", host.id},           {"name", host.name}, {"kind", host.kind},
            {"address", host.address}, {"port", host.port}, {"macs", host.macs}};
}

LaunchHost recent_host_from(const json& host) {
    LaunchHost out;
    out.id = get_or<std::string>(host, "id", "");
    out.name = get_or<std::string>(host, "name", out.id);
    out.kind = get_or<std::string>(host, "kind", "pc");
    out.address = get_or<std::string>(host, "address", "");
    out.port = get_or<uint16_t>(host, "port", kLaunchPort);
    out.macs = get_or<std::vector<std::string>>(host, "macs", {});
    return out;
}

}  // namespace

bool same_launchable_game(const LaunchableGame& a, const LaunchableGame& b) {
    const std::string title = game_title_key(a.title);
    return !title.empty() && a.system == b.system && title == game_title_key(b.title);
}

std::vector<RecentGamesFeed::Game> group_recent_games(const std::vector<RecentGamesFeed::Game>& listed,
                                                      std::size_t most) {
    std::vector<RecentGamesFeed::Game> sorted = listed;
    std::stable_sort(sorted.begin(), sorted.end(), [](const RecentGamesFeed::Game& a, const RecentGamesFeed::Game& b) {
        return a.game.last_played > b.game.last_played;
    });
    std::vector<RecentGamesFeed::Game> grouped;
    for (const RecentGamesFeed::Game& entry : sorted) {
        if (grouped.size() >= most) break;
        // Played nowhere, or already there from where it was played later.
        if (entry.game.last_played <= 0) break;
        const bool shown = std::any_of(grouped.begin(), grouped.end(), [&](const RecentGamesFeed::Game& had) {
            return (had.host.id == entry.host.id && had.game.id == entry.game.id) ||
                   same_launchable_game(had.game, entry.game);
        });
        if (shown) continue;
        RecentGamesFeed::Game game = entry;
        game.elsewhere.clear();
        for (const RecentGamesFeed::Game& other : sorted) {
            if (other.host.id == entry.host.id || !same_launchable_game(other.game, entry.game)) continue;
            const bool counted = std::any_of(game.elsewhere.begin(), game.elsewhere.end(),
                                             [&](const RecentGamesFeed::Game::Elsewhere& place) {
                                                 return place.host.id == other.host.id;
                                             });
            if (!counted) game.elsewhere.push_back({other.host, other.game});
        }
        grouped.push_back(std::move(game));
    }
    return grouped;
}

bool find_recent_game(const std::vector<RecentGamesFeed::Game>& games, const std::string& key,
                      RecentGamesFeed::Game& out) {
    for (const RecentGamesFeed::Game& game : games) {
        if (game.host.id + "/" + game.game.id == key) {
            out = game;
            return true;
        }
        for (const RecentGamesFeed::Game::Elsewhere& place : game.elsewhere) {
            if (place.host.id + "/" + place.game.id != key) continue;
            out = game;
            out.host = place.host;
            out.game = place.game;
            out.elsewhere.clear();
            return true;
        }
    }
    return false;
}

bool keep_recent_games(const std::string& path, const std::vector<RecentGamesFeed::Game>& games) {
    json list = json::array();
    for (const RecentGamesFeed::Game& entry : games) {
        json game = {{"host", recent_host_json(entry.host)},
                     {"id", entry.game.id},
                     {"title", entry.game.title},
                     {"system", entry.game.system},
                     {"played", entry.game.last_played}};
        if (!entry.elsewhere.empty()) {
            json elsewhere = json::array();
            for (const RecentGamesFeed::Game::Elsewhere& place : entry.elsewhere) {
                elsewhere.push_back({{"host", recent_host_json(place.host)},
                                     {"id", place.game.id},
                                     {"title", place.game.title},
                                     {"system", place.game.system},
                                     {"played", place.game.last_played}});
            }
            game["elsewhere"] = elsewhere;
        }
        if (entry.icon_width > 0 && entry.icon_height > 0 && !entry.icon_rgba.empty()) {
            uLongf bound = compressBound(static_cast<uLong>(entry.icon_rgba.size()));
            std::vector<uint8_t> deflated(bound);
            if (compress2(deflated.data(), &bound, entry.icon_rgba.data(), static_cast<uLong>(entry.icon_rgba.size()),
                          6) == Z_OK) {
                deflated.resize(bound);
                game["icon"] = {{"w", entry.icon_width}, {"h", entry.icon_height}, {"rgba", base64_encode(deflated)}};
            }
        }
        list.push_back(game);
    }
    return store_record(path, json{{"games", list}});
}

std::vector<RecentGamesFeed::Game> kept_recent_games(const std::string& path) {
    std::vector<RecentGamesFeed::Game> games;
    const json record = load_record(path);
    const auto list = record.find("games");
    if (list == record.end() || !list->is_array()) return games;
    for (const json& game : *list) {
        if (!game.is_object() || !game.contains("host") || !game["host"].is_object()) continue;
        const json& host = game["host"];
        RecentGamesFeed::Game entry;
        entry.host = recent_host_from(host);
        entry.game.id = get_or<std::string>(game, "id", "");
        entry.game.title = get_or<std::string>(game, "title", "");
        entry.game.system = get_or<std::string>(game, "system", "");
        entry.game.last_played = get_or<int64_t>(game, "played", 0);
        if (entry.host.id.empty() || entry.game.id.empty()) continue;
        const auto elsewhere = game.find("elsewhere");
        if (elsewhere != game.end() && elsewhere->is_array()) {
            for (const json& place : *elsewhere) {
                if (!place.is_object() || !place.contains("host") || !place["host"].is_object()) continue;
                RecentGamesFeed::Game::Elsewhere other;
                other.host = recent_host_from(place["host"]);
                other.game.id = get_or<std::string>(place, "id", "");
                other.game.title = get_or<std::string>(place, "title", "");
                other.game.system = get_or<std::string>(place, "system", "");
                other.game.last_played = get_or<int64_t>(place, "played", 0);
                if (other.host.id.empty() || other.game.id.empty()) continue;
                entry.elsewhere.push_back(std::move(other));
            }
        }
        if (game.contains("icon") && game["icon"].is_object()) {
            const json& icon = game["icon"];
            const int width = get_or<int>(icon, "w", 0);
            const int height = get_or<int>(icon, "h", 0);
            const std::vector<uint8_t> deflated = base64_decode(get_or<std::string>(icon, "rgba", ""));
            if (width > 0 && height > 0 && width <= kMaxIconSide && height <= kMaxIconSide && !deflated.empty()) {
                uLongf size = static_cast<uLongf>(width) * static_cast<uLongf>(height) * 4u;
                std::vector<uint8_t> rgba(size, 0);
                if (uncompress(rgba.data(), &size, deflated.data(), static_cast<uLong>(deflated.size())) == Z_OK &&
                    size == rgba.size()) {
                    entry.icon_width = width;
                    entry.icon_height = height;
                    entry.icon_rgba = std::move(rgba);
                }
            }
        }
        games.push_back(std::move(entry));
    }
    return games;
}

namespace {

// Whether two of the first screen's games could be started on the same other
// computers, each as awake as it was.
bool same_places(const RecentGamesFeed::Game& a, const RecentGamesFeed::Game& b) {
    if (a.elsewhere.size() != b.elsewhere.size()) return false;
    for (std::size_t at = 0; at < a.elsewhere.size(); ++at) {
        const RecentGamesFeed::Game::Elsewhere& one = a.elsewhere[at];
        const RecentGamesFeed::Game::Elsewhere& two = b.elsewhere[at];
        if (one.host.id != two.host.id || one.game.id != two.game.id || one.host.asleep != two.host.asleep ||
            one.host.address != two.host.address || one.host.name != two.host.name) {
            return false;
        }
    }
    return true;
}

}  // namespace

void RecentGamesFeed::start(std::string tokens_path, std::size_t most) {
    stop();
    auto shared = std::make_shared<Shared>();
    shared_ = shared;
    std::thread([shared, tokens_path, most] {
        // Icons already fetched, by computer and game, so each is asked for
        // once.
        std::map<std::string, Game> icons;
        const std::string kept_path = recent_games_path(tokens_path);
        std::vector<Game> kept = kept_recent_games(kept_path);
        for (Game& entry : kept) {
            entry.host.asleep = !entry.host.macs.empty();
            for (Game::Elsewhere& place : entry.elsewhere) place.host.asleep = !place.host.macs.empty();
            icons[entry.host.id + "/" + entry.game.id] = entry;
        }
        if (kept.size() > most) kept.resize(most);
        if (!kept.empty()) {
            std::lock_guard<std::mutex> lock(shared->mutex);
            shared->games = kept;
            ++shared->version;
        }
        while (!shared->stopping) {
            std::vector<LaunchHost> hosts;
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                hosts = shared->hosts;
            }
            // Every game each computer has, played or not: one never played
            // on this computer is still one it could start, when it was
            // played on another.
            std::vector<Game> listed_everywhere;
            std::vector<LaunchHost> silent;
            bool answered = false;
            for (const LaunchHost& host : hosts) {
                if (shared->stopping) break;
                const std::string token = remote_start_token(tokens_path, host.id);
                if (token.empty()) continue;
                std::vector<LaunchableGame> listed;
                bool unpaired = false;
                if (!list_host_games(host, token, listed, unpaired, nullptr)) {
                    silent.push_back(host);
                    continue;
                }
                answered = true;
                for (const LaunchableGame& game : listed) {
                    Game entry;
                    entry.host = host;
                    entry.game = game;
                    listed_everywhere.push_back(entry);
                }
            }
            // A paired computer the search did not find at all is as
            // silent as one that found and then did not answer: asleep, most
            // likely. Without this its games went from the first screen
            // whenever any other paired computer was awake, and a game on
            // both was only ever offered on the awake one.
            for (const LaunchHost& known : remembered_computers(tokens_path)) {
                if (remote_start_token(tokens_path, known.id).empty()) continue;
                const bool found = std::any_of(hosts.begin(), hosts.end(),
                                               [&](const LaunchHost& host) { return host.id == known.id; });
                if (!found) silent.push_back(known);
            }
            // A paired computer not answering -- asleep, as far as this can
            // tell -- still has the games last seen on it, to be woken for.
            for (const LaunchHost& host : silent) {
                const auto add = [&](const LaunchHost& was, const LaunchableGame& game) {
                    if (was.id != host.id) return;
                    const bool listed = std::any_of(listed_everywhere.begin(), listed_everywhere.end(),
                                                    [&](const Game& had) {
                                                        return had.host.id == was.id && had.game.id == game.id;
                                                    });
                    if (listed) return;
                    Game entry;
                    entry.host = was;
                    entry.host.asleep = !entry.host.macs.empty();
                    entry.game = game;
                    listed_everywhere.push_back(entry);
                };
                for (const Game& was : kept) {
                    add(was.host, was.game);
                    for (const Game::Elsewhere& place : was.elsewhere) add(place.host, place.game);
                }
            }
            std::vector<Game> gathered = group_recent_games(listed_everywhere, most);
            for (Game& entry : gathered) {
                if (shared->stopping) break;
                const std::string key = entry.host.id + "/" + entry.game.id;
                auto known = icons.find(key);
                // One kept from before but drawn without: asked again.
                if (known != icons.end() && known->second.icon_rgba.empty() && !known->second.host.id.empty()) {
                    icons.erase(known);
                    known = icons.end();
                }
                if (known == icons.end()) {
                    Game fetched;
                    if (!host_game_icon(entry.host, remote_start_token(tokens_path, entry.host.id), entry.game.id,
                                        fetched.icon_width, fetched.icon_height, fetched.icon_rgba, nullptr)) {
                        fetched.icon_rgba.clear();
                    }
                    known = icons.emplace(key, std::move(fetched)).first;
                }
                entry.icon_width = known->second.icon_width;
                entry.icon_height = known->second.icon_height;
                entry.icon_rgba = known->second.icon_rgba;
            }
            if (shared->stopping) break;
            if (answered) {
                // Kept for when that computer is asleep, as it is now.
                bool same = gathered.size() == kept.size();
                for (std::size_t at = 0; same && at < kept.size(); ++at) {
                    same = kept[at].host.id == gathered[at].host.id && kept[at].game.id == gathered[at].game.id &&
                           kept[at].host.address == gathered[at].host.address &&
                           kept[at].icon_rgba.size() == gathered[at].icon_rgba.size() &&
                           same_places(kept[at], gathered[at]);
                }
                if (!same) {
                    kept = gathered;
                    if (!keep_recent_games(kept_path, kept)) log_warn("could not save remote_start_recent.json");
                }
            } else {
                // Nobody paired with answering: the ones last seen, their
                // computer asleep as far as this can tell.
                gathered = kept;
                for (Game& entry : gathered) {
                    entry.host.asleep = !entry.host.macs.empty();
                    for (Game::Elsewhere& place : entry.elsewhere) place.host.asleep = !place.host.macs.empty();
                }
            }
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                const std::vector<Game>& had = shared->games;
                bool same = had.size() == gathered.size();
                for (std::size_t at = 0; same && at < had.size(); ++at) {
                    same = had[at].host.id == gathered[at].host.id && had[at].game.id == gathered[at].game.id &&
                           had[at].host.asleep == gathered[at].host.asleep &&
                           had[at].icon_rgba.size() == gathered[at].icon_rgba.size() &&
                           same_places(had[at], gathered[at]);
                }
                if (!same) {
                    shared->games = std::move(gathered);
                    ++shared->version;
                }
            }
            for (int waited = 0; waited < 4000 && !shared->stopping; waited += 50) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
    }).detach();
}

void RecentGamesFeed::stop() {
    if (!shared_) return;
    shared_->stopping = true;
    shared_.reset();
}

void RecentGamesFeed::set_hosts(const std::vector<LaunchHost>& hosts) {
    if (!shared_) return;
    std::lock_guard<std::mutex> lock(shared_->mutex);
    shared_->hosts = hosts;
}

std::vector<RecentGamesFeed::Game> RecentGamesFeed::games() const {
    if (!shared_) return {};
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return shared_->games;
}

uint64_t RecentGamesFeed::version() const { return shared_ ? shared_->version.load() : 0; }

bool list_host_games(const LaunchHost& host, const std::string& token, std::vector<LaunchableGame>& out,
                     bool& unpaired, std::string* error) {
    out.clear();
    unpaired = false;
    json reply;
    if (!exchange(host, {{"op", "list"}, {"token", token}}, reply, error)) return false;
    if (!answered_yes(host, reply, unpaired, error)) return false;
    const auto games = reply.find("games");
    if (games == reply.end() || !games->is_array()) return true;
    for (const json& entry : *games) {
        if (!entry.is_object()) continue;
        LaunchableGame game;
        game.id = get_or<std::string>(entry, "id", "");
        game.title = get_or<std::string>(entry, "title", "");
        game.system = get_or<std::string>(entry, "system", "");
        game.last_played = get_or<int64_t>(entry, "played", 0);
        if (!game.id.empty()) out.push_back(game);
    }
    return true;
}

bool start_host_game(const LaunchHost& host, const std::string& token, const std::string& game_id, bool replace,
                     StartAnswer& answer, std::string* error) {
    answer = StartAnswer();
    json reply;
    // Closing a game first can take a while: its save is written on the
    // way out.
    if (!exchange(host, {{"op", "launch"}, {"token", token}, {"game", game_id}, {"replace", replace}}, reply, error,
                  replace ? 30000 : kRequestTimeoutMs)) {
        return false;
    }
    answer.running = get_or<std::string>(reply, "running", "");
    answer.already = get_or<bool>(reply, "already", false);
    return answered_yes(host, reply, answer.unpaired, error);
}

bool host_game_icon(const LaunchHost& host, const std::string& token, const std::string& game_id, int& width,
                    int& height, std::vector<uint8_t>& rgba, std::string* error) {
    json reply;
    if (!exchange(host, {{"op", "icon"}, {"token", token}, {"game", game_id}}, reply, error)) return false;
    bool unpaired = false;
    if (!answered_yes(host, reply, unpaired, error)) return false;
    width = get_or<int>(reply, "w", 0);
    height = get_or<int>(reply, "h", 0);
    if (width <= 0 || height <= 0 || width > kMaxIconSide || height > kMaxIconSide) return false;
    const std::vector<uint8_t> deflated = base64_decode(get_or<std::string>(reply, "rgba", ""));
    uLongf size = static_cast<uLongf>(width) * static_cast<uLongf>(height) * 4u;
    rgba.assign(size, 0);
    if (deflated.empty() ||
        uncompress(rgba.data(), &size, deflated.data(), static_cast<uLong>(deflated.size())) != Z_OK ||
        size != rgba.size()) {
        if (error != nullptr) *error = "an unreadable icon";
        return false;
    }
    return true;
}

// --- waking -------------------------------------------------------------------

std::vector<std::string> this_machine_macs() {
    std::vector<std::string> macs;
#if defined(__linux__) && !defined(__ANDROID__)
    std::set<std::string> seen;
    for (const LocalNetwork& network : local_networks()) {
        std::ifstream in("/sys/class/net/" + network.interface + "/address");
        std::string mac;
        if (in && std::getline(in, mac) && mac.size() == 17 && mac != "00:00:00:00:00:00" &&
            seen.insert(mac).second) {
            macs.push_back(mac);
        }
    }
#elif defined(_WIN32)
    // Every adapter that is up and has an address on a network, as
    // local_networks() lists them: its hardware address, for waking it.
    ULONG bytes = 16 * 1024;
    std::vector<uint8_t> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt) {
        buffer.resize(bytes);
        result = ::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr,
                                        reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &bytes);
    }
    std::set<std::string> seen;
    if (result == NO_ERROR) {
        for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter != nullptr;
             adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            if (adapter->FirstUnicastAddress == nullptr || adapter->PhysicalAddressLength != 6) continue;
            char mac[18] = {0};
            const BYTE* at = adapter->PhysicalAddress;
            std::snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x", at[0], at[1], at[2], at[3], at[4], at[5]);
            if (std::string(mac) != "00:00:00:00:00:00" && seen.insert(mac).second) macs.push_back(mac);
        }
    }
#endif
    return macs;
}

std::vector<uint8_t> wake_on_lan_packet(const std::string& mac) {
    std::vector<uint8_t> address;
    std::string digits;
    for (const char c : mac) {
        if (std::isxdigit(static_cast<unsigned char>(c)) != 0) digits.push_back(c);
    }
    if (digits.size() != 12) return {};
    for (std::size_t at = 0; at < 12; at += 2) {
        address.push_back(static_cast<uint8_t>(std::stoi(digits.substr(at, 2), nullptr, 16)));
    }
    std::vector<uint8_t> packet(6, 0xFF);
    for (int copy = 0; copy < 16; ++copy) packet.insert(packet.end(), address.begin(), address.end());
    return packet;
}

std::vector<WakeRelay> wake_relays(const std::vector<LaunchHost>& found, const std::string& tokens_path) {
    std::vector<WakeRelay> relays;
    for (const LaunchHost& host : found) {
        if (host.asleep) continue;
        WakeRelay relay;
        relay.host = host;
        relay.token = remote_start_token(tokens_path, host.id);
        if (!relay.token.empty()) relays.push_back(std::move(relay));
    }
    return relays;
}

bool relay_wake(const WakeRelay& relay, const LaunchHost& asleep, std::string* error) {
    json reply;
    if (!exchange(relay.host, {{"op", "wake"}, {"token", relay.token}, {"macs", asleep.macs}, {"address", asleep.address}},
                  reply, error)) {
        return false;
    }
    bool unpaired = false;
    return answered_yes(relay.host, reply, unpaired, error);
}

bool wake_computer(const LaunchHost& host, std::string* error, const std::vector<WakeRelay>& relays) {
    if (host.macs.empty()) {
        if (error != nullptr) *error = host.name + " never said how to wake it";
        return false;
    }
    bool relayed = false;
    for (const WakeRelay& relay : relays) {
        if (relay.host.id == host.id) continue;
        std::string why;
        if (relay_wake(relay, host, &why)) {
            log_info("asked " + relay.host.name + " to wake " + host.name);
            relayed = true;
        } else {
            log_warn(relay.host.name + " could not wake " + host.name + ": " + why);
        }
    }
    UdpSocket socket;
    if (!socket.start(0, true, error)) return relayed;
    bool sent = relayed;
    for (const std::string& mac : host.macs) {
        const std::vector<uint8_t> packet = wake_on_lan_packet(mac);
        if (packet.empty()) continue;
        for (const uint16_t port : {uint16_t{9}, uint16_t{7}}) {
            for (int round = 0; round < 2; ++round) {
                sent = socket.broadcast(port, packet.data(), packet.size()) || sent;
                sent = socket.send_to("255.255.255.255", port, packet.data(), packet.size()) || sent;
                if (!host.address.empty()) {
                    sent = socket.send_to(host.address, port, packet.data(), packet.size()) || sent;
                }
            }
        }
    }
    if (!sent && error != nullptr) *error = "nothing could be sent on this network";
    return sent;
}

bool wake_and_wait(const LaunchHost& host, int timeout_ms, const std::atomic<bool>& cancelled, LaunchHost& awake,
                   std::string* error, uint16_t query_port, const std::vector<WakeRelay>& relays) {
    if (!wake_computer(host, error, relays)) return false;
    log_info("waking " + host.name);
    const uint64_t started = monotonic_millis();
    uint64_t woken_at = started;
    LaunchSearch search;
    search.query_port = query_port;
    search.timeout_ms = 1000;
    if (!host.address.empty()) search.addresses = {host.address};
    while (!cancelled && monotonic_millis() - started < static_cast<uint64_t>(timeout_ms)) {
        for (const LaunchHost& found : search_launch_hosts(search)) {
            if (found.id == host.id) {
                awake = found;
                return true;
            }
        }
        // Again every five seconds, as a packet sent while the network was
        // still coming up -- a router asleep too -- is simply lost.
        if (monotonic_millis() - woken_at >= 5000) {
            wake_computer(host, nullptr, relays);
            woken_at = monotonic_millis();
        }
    }
    if (error != nullptr && !cancelled) {
        *error = host.name + " did not wake up. Wake-on-LAN has to be turned on in its firmware settings and for "
                             "its network card, and it usually has to be connected by cable rather than Wi-Fi.";
    }
    return false;
}

bool wake_on_lan(const std::string& mac, std::string* error) {
    const std::vector<uint8_t> packet = wake_on_lan_packet(mac);
    if (packet.empty()) {
        if (error != nullptr) *error = "\"" + mac + "\" is not a hardware address";
        return false;
    }
    UdpSocket socket;
    if (!socket.start(0, true, error)) return false;
    // Both ports a network card listens on, a few times over: a lost
    // datagram is simply lost.
    bool sent = false;
    for (int round = 0; round < 3; ++round) {
        sent = socket.broadcast(9, packet.data(), packet.size()) || sent;
        sent = socket.broadcast(7, packet.data(), packet.size()) || sent;
    }
    if (!sent && error != nullptr) *error = "nothing could be sent on this network";
    return sent;
}

}  // namespace ds::net
