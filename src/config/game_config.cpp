#include "config/game_config.hpp"

#include <nlohmann/json.hpp>

#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>

#include "config/mapping_json.hpp"
#include "config/sha1.hpp"
#include "util/log.hpp"

namespace ds {
namespace {

using json = nlohmann::json;

bool get_bool(const json& object, const char* key, bool fallback) {
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

int get_int(const json& object, const char* key, int fallback) {
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer()) return fallback;
    return it->get<int>();
}

std::string get_string(const json& object, const char* key, const std::string& fallback) {
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

// A file's size and when it was last written, in whatever its file system
// counts in. False when either cannot be told.
struct FileStamp {
    int64_t size = 0;
    int64_t modified = 0;
    int64_t modified_ns = 0;
    bool operator==(const FileStamp& other) const {
        return size == other.size && modified == other.modified && modified_ns == other.modified_ns;
    }
};

bool file_stamp(const std::string& path, FileStamp& out) {
#if defined(_WIN32)
    // The ordinary one's size is 32 bits, and a 3DS game can be 4 GB.
    struct _stat64 status {};
    if (::_stat64(path.c_str(), &status) != 0) return false;
#else
    struct stat status {};
    if (::stat(path.c_str(), &status) != 0) return false;
#endif
    out.size = static_cast<int64_t>(status.st_size);
    out.modified = static_cast<int64_t>(status.st_mtime);
#if defined(__APPLE__)
    out.modified_ns = static_cast<int64_t>(status.st_mtimespec.tv_nsec);
#elif defined(__linux__)
    out.modified_ns = static_cast<int64_t>(status.st_mtim.tv_nsec);
#endif
    // An SD card without times says 0, which says nothing.
    return out.size > 0 && out.modified > 0;
}

// More games than anybody goes back and forth between.
constexpr std::size_t kRememberedHashes = 500;
// A file written this recently could be written again without its time
// changing, so it is not remembered yet.
constexpr int64_t kSettledSeconds = 5;

}  // namespace

std::string GameConfig::hash_rom(const AppPaths& paths, const std::string& rom_path) {
    FileStamp stamp;
    if (!file_stamp(rom_path, stamp)) return Sha1::hash_file(rom_path);

    const std::string record_path = path_join(paths.data_dir, "rom-hashes.json");
    json record;
    std::vector<uint8_t> bytes;
    if (read_file(record_path, bytes, nullptr)) record = json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (!record.is_object()) record = json::object();

    const auto get_number = [](const json& entry, const char* key) {
        const auto it = entry.find(key);
        return it != entry.end() && it->is_number_integer() ? it->get<int64_t>() : int64_t{-1};
    };
    const auto known = record.find(rom_path);
    if (known != record.end() && known->is_object()) {
        const FileStamp then{get_number(*known, "size"), get_number(*known, "modified"),
                             get_number(*known, "modified_ns")};
        const std::string sha1 = get_string(*known, "sha1", "");
        if (then == stamp && sha1.size() == 40) return sha1;
    }

    const std::string sha1 = Sha1::hash_file(rom_path);
    FileStamp after;
    if (sha1.empty() || !file_stamp(rom_path, after) || !(after == stamp) ||
        static_cast<int64_t>(std::time(nullptr)) - stamp.modified < kSettledSeconds) {
        return sha1;
    }
    // Started again rather than sorted out: at worst a game is read once more.
    if (record.size() >= kRememberedHashes) record = json::object();
    record[rom_path] = {{"size", stamp.size},
                        {"modified", stamp.modified},
                        {"modified_ns", stamp.modified_ns},
                        {"sha1", sha1}};
    // A path is whatever bytes the file system has, which JSON may not take.
    const std::string text = record.dump(2, ' ', false, json::error_handler_t::replace);
    std::string error;
    if (!ensure_directory(paths.data_dir) || !write_file_atomically(record_path, text.data(), text.size(), &error)) {
        log_warn("could not remember this game's hash: " + error);
    }
    return sha1;
}

std::string iso8601_utc_now() {
    const std::time_t now = std::time(nullptr);
    std::tm utc {};
#if defined(_WIN32)
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return std::string(buffer);
}

std::string GameConfig::file_path(const AppPaths& paths, const std::string& rom_sha1) {
    return path_join(paths.games_dir, rom_sha1 + ".json");
}

GameConfig GameConfig::load_or_default(const AppPaths& paths,
                                       const Settings& settings,
                                       const std::string& rom_sha1,
                                       const std::string& display_name) {
    GameConfig config;
    config.rom_sha1 = rom_sha1;
    config.display_name = display_name;
    config.layout_id = kNewGameLayoutId;
    config.bilinear_filtering = settings.default_bilinear_filtering;
    config.render_scale = settings.default_render_scale;
    config.screen_gap = settings.default_screen_gap;
    config.right_stick_mode = settings.default_right_stick_mode;

    const std::string path = file_path(paths, rom_sha1);
    std::ifstream file(path);
    if (!file.is_open()) {
        return config;
    }

    std::stringstream contents;
    contents << file.rdbuf();
    const std::string raw = contents.str();

    json document;
    try {
        document = json::parse(raw);
    } catch (const json::exception& error) {
        log_warn("could not parse " + path + " (using defaults): " + error.what());
        return config;
    }
    if (!document.is_object()) {
        log_warn(path + " is not a JSON object; using defaults");
        return config;
    }

    config.raw_document_ = raw;
    config.layout_id = get_string(document, "layout_id", config.layout_id);
    config.bilinear_filtering = get_bool(document, "bilinear_filtering", config.bilinear_filtering);
    config.render_scale = get_int(document, "render_scale", config.render_scale);
    config.screen_gap = get_bool(document, "screen_gap", config.screen_gap);
    config.separate_screen =
        get_string(document, "separate_screen", "top") == "bottom" ? ScreenId::Bottom : ScreenId::Top;
    config.right_stick_mode = right_stick_mode_from_key(
        get_string(document, "right_stick_mode", right_stick_mode_key(config.right_stick_mode)));
    read_button_mapping(document, config.button_mapping);
    config.rumble_pak = get_bool(document, "rumble_pak", config.rumble_pak);
    config.custom_textures = get_bool(document, "custom_textures", config.custom_textures);
    config.lcd_filter = get_bool(document, "lcd_filter", config.lcd_filter);
    config.resume_from_save_state =
        get_bool(document, "resume_from_save_state", config.resume_from_save_state);
    config.screens_swapped = get_bool(document, "screens_swapped", config.screens_swapped);
    config.wii_u_options.clear();
    if (const auto found = document.find("wii_u_options");
        found != document.end() && found->is_object()) {
        for (const auto& [id, choice] : found->items()) {
            if (choice.is_number_integer()) config.wii_u_options[id] = choice.get<int>();
        }
    }
    config.wii_u_mappings.clear();
    if (const auto found = document.find("wii_u_mappings");
        found != document.end() && found->is_object()) {
        for (const auto& [key, kept] : found->items()) {
            if (kept.is_object()) config.wii_u_mappings[key] = wii_u_mapping_from_json(kept);
        }
    }
    config.wii_u_profile_switching.clear();
    if (const auto found = document.find("wii_u_profile_switching");
        found != document.end() && found->is_object()) {
        for (const auto& [key, kept] : found->items()) {
            if (kept.is_object()) config.wii_u_profile_switching[key] = profile_switching_from_json(kept);
        }
    }
    config.wii_u_gamepad_disconnected =
        get_bool(document, "wii_u_gamepad_disconnected", config.wii_u_gamepad_disconnected);
    config.last_played = get_string(document, "last_played", config.last_played);
    config.role_default = get_string(document, "role_default", config.role_default);
    config.companion_device_id = get_string(document, "companion_device_id", config.companion_device_id);
    // Prefer the name we were given (it comes from the ROM we actually loaded),
    // but keep the stored one if we have nothing better.
    if (config.display_name.empty()) {
        config.display_name = get_string(document, "display_name", std::string());
    }
    return config;
}

void GameConfig::touch_last_played() { last_played = iso8601_utc_now(); }

bool GameConfig::save(const AppPaths& paths) const {
    if (rom_sha1.empty()) {
        return false;  // nothing to key the file on
    }
    if (!ensure_directory(paths.games_dir)) {
        return false;
    }

    // Start from whatever was on disk so keys a newer build wrote survive.
    json document = json::object();
    if (!raw_document_.empty()) {
        try {
            json existing = json::parse(raw_document_);
            if (existing.is_object()) {
                document = std::move(existing);
            }
        } catch (const json::exception&) {
            // Already warned at load time.
        }
    }

    document["rom_sha1"] = rom_sha1;
    document["display_name"] = display_name;
    document["layout_id"] = layout_id;
    document["bilinear_filtering"] = bilinear_filtering;
    document["render_scale"] = render_scale;
    document["screen_gap"] = screen_gap;
    document["separate_screen"] = separate_screen == ScreenId::Bottom ? "bottom" : "top";
    document["right_stick_mode"] = right_stick_mode_key(right_stick_mode);
    write_button_mapping(button_mapping, document);
    document["rumble_pak"] = rumble_pak;
    document["custom_textures"] = custom_textures;
    document["lcd_filter"] = lcd_filter;
    document["resume_from_save_state"] = resume_from_save_state;
    document["screens_swapped"] = screens_swapped;
    document["wii_u_options"] = json::object();
    for (const auto& [id, choice] : wii_u_options) document["wii_u_options"][id] = choice;
    document["wii_u_mappings"] = json::object();
    for (const auto& [key, mapping] : wii_u_mappings) document["wii_u_mappings"][key] = wii_u_mapping_json(mapping);
    document["wii_u_profile_switching"] = json::object();
    for (const auto& [key, switching] : wii_u_profile_switching) {
        document["wii_u_profile_switching"][key] = profile_switching_json(switching);
    }
    document["wii_u_gamepad_disconnected"] = wii_u_gamepad_disconnected;
    document["last_played"] = last_played;
    // Reserved keys are written as nulls until the networked phase fills them,
    // so the shape of the file is stable from V1 onwards.
    document["role_default"] = role_default.empty() ? json(nullptr) : json(role_default);
    document["companion_device_id"] =
        companion_device_id.empty() ? json(nullptr) : json(companion_device_id);

    const std::string path = file_path(paths, rom_sha1);
    const std::string temporary = path + ".tmp";
    {
        std::ofstream file(temporary, std::ios::trunc);
        if (!file.is_open()) {
            log_error("could not write " + temporary);
            return false;
        }
        file << document.dump(2) << "\n";
        if (!file.good()) {
            log_error("could not write " + temporary);
            return false;
        }
    }
    std::string why;
    if (!replace_file(temporary, path, &why)) {
        log_error("could not save: " + why);
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}

}  // namespace ds
