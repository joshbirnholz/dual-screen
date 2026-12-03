#include "config/settings.hpp"

#include <nlohmann/json.hpp>

#include <unistd.h>

#if defined(_WIN32)
#include "util/win_text.hpp"
#endif

#if defined(__ANDROID__)
#include <SDL_system.h>
#include <jni.h>
#endif

#include "input/switch_console.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "util/log.hpp"

namespace ds {
namespace {

using json = nlohmann::json;

template <typename T>
T get_or(const json& object, const char* key, const T& fallback) {
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) return fallback;
    try {
        return it->get<T>();
    } catch (const json::exception&) {
        log_warn(std::string("settings.json: ignoring malformed value for '") + key + "'");
        return fallback;
    }
}

}  // namespace

namespace {

// The spellings of Settings::wii_u_screen_alone in a settings file. Not "top"
// and "bottom": those are this app's names for a console's two screens in
// general, and for a Wii U they are a television across the room and a pad in
// your hands. A person editing this file by hand should see the words that
// mean something about a Wii U.
const char* screen_alone_key(WiiUScreenAlone screen) {
    switch (screen) {
        case WiiUScreenAlone::Auto: return "auto";
        case WiiUScreenAlone::Television: return "tv";
        case WiiUScreenAlone::GamePad: return "gamepad";
    }
    return "auto";
}

WiiUScreenAlone screen_alone_from_key(const std::string& key) {
    if (key == "gamepad") return WiiUScreenAlone::GamePad;
    if (key == "tv") return WiiUScreenAlone::Television;
    // Anything else, including a file written by a version that never had
    // this, is Auto: the one answer that is right for a Deck in the hand and
    // a Deck on a dock alike.
    return WiiUScreenAlone::Auto;
}

#if defined(__ANDROID__)
// What Android calls this device -- DualscreenActivity.deviceName(). Empty
// when it cannot be asked.
std::string android_device_name() {
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (env == nullptr || activity == nullptr) return std::string();
    std::string name;
    jclass type = env->GetObjectClass(activity);
    jmethodID method = env->GetMethodID(type, "deviceName", "()Ljava/lang/String;");
    if (method != nullptr) {
        auto text = static_cast<jstring>(env->CallObjectMethod(activity, method));
        if (!env->ExceptionCheck() && text != nullptr) {
            const char* chars = env->GetStringUTFChars(text, nullptr);
            if (chars != nullptr) {
                name = chars;
                env->ReleaseStringUTFChars(text, chars);
            }
        }
        if (text != nullptr) env->DeleteLocalRef(text);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
    return name;
}
#endif

std::string default_device_name() {
#if defined(__ANDROID__)
    // Not the host name: every Android device's is "localhost".
    const std::string name = android_device_name();
    return name.empty() ? std::string("Android") : name;
#elif defined(__SWITCH__)
    // What the console is, the same name the companion gives itself -- a
    // Switch has no host name worth showing.
    return switch_console_name();
#elif defined(_WIN32)
    // The PC's name as Settings > System > About shows it, in its own case.
    wchar_t name[256] = {0};
    DWORD length = static_cast<DWORD>(sizeof(name) / sizeof(name[0]));
    if (::GetComputerNameExW(ComputerNameDnsHostname, name, &length) && length > 0) {
        return narrow(std::wstring(name, length));
    }
    return std::string("Dualscreen");
#else
    char hostname[256] = {0};
    if (::gethostname(hostname, sizeof(hostname) - 1) == 0 && hostname[0] != '\0') {
        return std::string(hostname);
    }
    return std::string("Dualscreen");
#endif
}

}  // namespace

Settings Settings::load(const AppPaths& paths) {
    Settings settings;
    settings.system_dir = paths.default_system_dir;
    settings.device_name = default_device_name();

    std::ifstream file(paths.settings_file);
    if (!file.is_open()) {
        return settings;
    }

    json document;
    try {
        file >> document;
    } catch (const json::exception& error) {
        log_warn(std::string("could not parse settings.json (using defaults): ") + error.what());
        return settings;
    }

    settings.device_name = get_or<std::string>(document, "device_name", settings.device_name);
#if defined(__ANDROID__)
    // Written by a build that took the host name, which on Android is the
    // same "localhost" everywhere: not a name anybody chose.
    if (settings.device_name.empty() || settings.device_name == "localhost") {
        settings.device_name = default_device_name();
    }
#endif
    settings.last_browse_dir = expand_user_path(get_or<std::string>(document, "last_browse_dir", settings.last_browse_dir));
    settings.amiibo_dir = expand_user_path(get_or<std::string>(document, "amiibo_dir", settings.amiibo_dir));
    settings.steamgriddb_api_key =
        get_or<std::string>(document, "steamgriddb_api_key", settings.steamgriddb_api_key);
    settings.system_dir = expand_user_path(get_or<std::string>(document, "system_dir", settings.system_dir));
    settings.core_path = expand_user_path(get_or<std::string>(document, "core_path", settings.core_path));
    settings.core_path_3ds =
        expand_user_path(get_or<std::string>(document, "core_path_3ds", settings.core_path_3ds));
    settings.wii_u_program =
        expand_user_path(get_or<std::string>(document, "wii_u_program", settings.wii_u_program));
    settings.wii_u_mlc_path =
        expand_user_path(get_or<std::string>(document, "wii_u_mlc_path", settings.wii_u_mlc_path));
    settings.pause_wii_u_in_menu =
        get_or<bool>(document, "pause_wii_u_in_menu", settings.pause_wii_u_in_menu);
    settings.ds_nickname = get_or<std::string>(document, "ds_nickname", settings.ds_nickname);
    settings.ds_favorite_color = get_or<int>(document, "ds_favorite_color", settings.ds_favorite_color);
    if (settings.ds_favorite_color < 0 || settings.ds_favorite_color > 15) {
        settings.ds_favorite_color = kDsDefaultFavoriteColor;
    }
    settings.ds_birth_month = get_or<int>(document, "ds_birth_month", settings.ds_birth_month);
    settings.ds_birth_day = get_or<int>(document, "ds_birth_day", settings.ds_birth_day);
    if (settings.ds_birth_month < 1 || settings.ds_birth_month > 12 || settings.ds_birth_day < 1 ||
        settings.ds_birth_day > ds_days_in_month(settings.ds_birth_month)) {
        settings.ds_birth_month = 1;
        settings.ds_birth_day = 1;
    }
    {
        const std::string tv = get_or<std::string>(document, "wii_u_tv_audio", "stereo");
        settings.wii_u_tv_audio = tv == "mono" ? 0 : tv == "surround" ? 2 : 1;
    }
    settings.wii_remote_rumble =
        std::clamp(get_or<int>(document, "wii_remote_rumble", settings.wii_remote_rumble), 0, 100);
    settings.wii_u_console_language =
        std::clamp(get_or<int>(document, "wii_u_console_language", settings.wii_u_console_language), 0,
                   static_cast<int>(std::size(kWiiUConsoleLanguages)) - 1);
    settings.wii_u_tv_volume = std::clamp(get_or<int>(document, "wii_u_tv_volume", settings.wii_u_tv_volume), 0, 100);
    settings.wii_u_async_shaders = get_or<bool>(document, "wii_u_async_shaders", settings.wii_u_async_shaders);
    settings.wii_u_intro_sound = get_or<bool>(document, "wii_u_intro_sound", settings.wii_u_intro_sound);
    settings.web_play = get_or<bool>(document, "web_play", settings.web_play);
    settings.web_play_port = get_or<int>(document, "web_play_port", settings.web_play_port);
    if (settings.web_play_port < 1 || settings.web_play_port > 65535) settings.web_play_port = 8443;
    settings.wii_u_notify_controller_profiles =
        get_or<bool>(document, "wii_u_notify_controller_profiles", settings.wii_u_notify_controller_profiles);
    settings.wii_u_notify_controller_battery =
        get_or<bool>(document, "wii_u_notify_controller_battery", settings.wii_u_notify_controller_battery);
    settings.wii_u_notify_shader_compiling =
        get_or<bool>(document, "wii_u_notify_shader_compiling", settings.wii_u_notify_shader_compiling);
    settings.wii_u_notify_friends = get_or<bool>(document, "wii_u_notify_friends", settings.wii_u_notify_friends);
    if (document.contains("wii_u_arguments") && document["wii_u_arguments"].is_array()) {
        settings.wii_u_arguments.clear();
        for (const auto& argument : document["wii_u_arguments"]) {
            if (argument.is_string()) {
                settings.wii_u_arguments.push_back(argument.get<std::string>());
            }
        }
    }
    settings.default_bilinear_filtering =
        get_or<bool>(document, "default_bilinear_filtering", settings.default_bilinear_filtering);
    settings.default_render_scale =
        get_or<int>(document, "default_render_scale", settings.default_render_scale);
    settings.default_screen_gap =
        get_or<bool>(document, "default_screen_gap", settings.default_screen_gap);
    settings.default_right_stick_mode = right_stick_mode_from_key(get_or<std::string>(
        document, "default_right_stick_mode",
        right_stick_mode_key(settings.default_right_stick_mode)));
    // Left alone when the file says something this build does not know, which
    // is what keeps a settings file written by a later version from resetting
    // the choice rather than merely not understanding it.
    pad_glyph_style_from_string(
        get_or<std::string>(document, "pad_glyphs", to_string(settings.pad_glyphs)),
        settings.pad_glyphs);
    confirm_button_from_string(
        get_or<std::string>(document, "confirm_button", to_string(settings.confirm_button)),
        settings.confirm_button);
    settings.video_hold = video::video_hold_from_key(
        get_or<std::string>(document, "video_hold", video::video_hold_key(settings.video_hold)),
        settings.video_hold);
    settings.run_ahead_ds = static_cast<unsigned>(
        std::clamp(get_or<int>(document, "run_ahead_ds", static_cast<int>(settings.run_ahead_ds)),
                   0, 2));
    settings.audio_target = audio_target_from_key(
        get_or<std::string>(document, "audio_target", audio_target_key(settings.audio_target)));
    const auto left_handed = document.find("left_handed_layouts");
    if (left_handed != document.end() && left_handed->is_array()) {
        for (const auto& id : *left_handed) {
            if (id.is_string()) settings.left_handed_layouts.push_back(id.get<std::string>());
        }
    } else {
        settings.legacy_left_handed =
            handedness_from_key(get_or<std::string>(document, "handedness", "right")) ==
            Handedness::Left;
    }
    // Under a new name, and the old one is not read. Every file the old name
    // is in was written by a version that stored what it had guessed from
    // the machine's shape whether or not anybody chose it, so what is there
    // is almost always a guess rather than a choice -- and carrying it over
    // would keep a Deck pinned to GamePad on the dock, the one case Auto
    // exists for.
    settings.wii_u_screen_alone = screen_alone_from_key(get_or<std::string>(
        document, "wii_u_alone", screen_alone_key(settings.wii_u_screen_alone)));
    settings.cursor_mode = cursor_mode_from_key(
        get_or<std::string>(document, "cursor_mode", cursor_mode_key(settings.cursor_mode)));
    settings.stick_deadzone = get_or<float>(document, "stick_deadzone", settings.stick_deadzone);
    settings.trigger_deadzone = get_or<float>(document, "trigger_deadzone", settings.trigger_deadzone);
    settings.vsync = get_or<bool>(document, "vsync", settings.vsync);
    settings.ui_sounds = get_or<bool>(document, "ui_sounds", settings.ui_sounds);
    settings.discord_status = get_or<bool>(document, "discord_status", settings.discord_status);
    settings.quick_start = get_or<bool>(document, "quick_start", settings.quick_start);
    settings.azahar_for_dualscreen =
        get_or<bool>(document, "azahar_for_dualscreen", settings.azahar_for_dualscreen);
    settings.nightly_updates = get_or<std::string>(document, "update_channel", "release") == "nightly";
    settings.camera = get_or<std::string>(document, "camera", settings.camera);
    settings.touch_controls = get_or<bool>(document, "touch_controls", settings.touch_controls);
    settings.picture_in_picture =
        get_or<bool>(document, "picture_in_picture", settings.picture_in_picture);

    if (settings.system_dir.empty()) {
        settings.system_dir = paths.default_system_dir;
    }
    return settings;
}

bool Settings::save(const AppPaths& paths) const {
    if (!ensure_directory(paths.config_dir)) {
        return false;
    }

    json document;
    document["device_name"] = device_name;
    document["last_browse_dir"] = last_browse_dir;
    document["amiibo_dir"] = amiibo_dir;
    if (!steamgriddb_api_key.empty()) document["steamgriddb_api_key"] = steamgriddb_api_key;
    document["system_dir"] = system_dir;
    document["core_path"] = core_path;
    document["core_path_3ds"] = core_path_3ds;
    document["azahar_for_dualscreen"] = azahar_for_dualscreen;
    document["update_channel"] = nightly_updates ? "nightly" : "release";
    if (!camera.empty()) document["camera"] = camera;
    document["wii_u_program"] = wii_u_program;
    document["wii_u_arguments"] = wii_u_arguments;
    if (!wii_u_mlc_path.empty()) document["wii_u_mlc_path"] = wii_u_mlc_path;
    document["pause_wii_u_in_menu"] = pause_wii_u_in_menu;
    if (!ds_nickname.empty()) document["ds_nickname"] = ds_nickname;
    document["ds_favorite_color"] = ds_favorite_color;
    document["ds_birth_month"] = ds_birth_month;
    document["ds_birth_day"] = ds_birth_day;
    document["wii_u_tv_audio"] = wii_u_tv_audio == 0 ? "mono" : wii_u_tv_audio == 2 ? "surround" : "stereo";
    document["wii_remote_rumble"] = wii_remote_rumble;
    document["wii_u_console_language"] = wii_u_console_language;
    document["wii_u_tv_volume"] = wii_u_tv_volume;
    document["wii_u_async_shaders"] = wii_u_async_shaders;
    document["wii_u_intro_sound"] = wii_u_intro_sound;
    document["web_play"] = web_play;
    document["web_play_port"] = web_play_port;
    document["wii_u_notify_controller_profiles"] = wii_u_notify_controller_profiles;
    document["wii_u_notify_controller_battery"] = wii_u_notify_controller_battery;
    document["wii_u_notify_shader_compiling"] = wii_u_notify_shader_compiling;
    document["wii_u_notify_friends"] = wii_u_notify_friends;
    document["default_bilinear_filtering"] = default_bilinear_filtering;
    document["default_render_scale"] = default_render_scale;
    document["default_screen_gap"] = default_screen_gap;
    document["default_right_stick_mode"] = right_stick_mode_key(default_right_stick_mode);
    document["pad_glyphs"] = to_string(pad_glyphs);
    document["confirm_button"] = to_string(confirm_button);
    document["video_hold"] = video::video_hold_key(video_hold);
    document["run_ahead_ds"] = run_ahead_ds;
    document["wii_u_alone"] = screen_alone_key(wii_u_screen_alone);
    document["audio_target"] = audio_target_key(audio_target);
    document["cursor_mode"] = cursor_mode_key(cursor_mode);
    document["left_handed_layouts"] = left_handed_layouts;
    document["stick_deadzone"] = stick_deadzone;
    document["trigger_deadzone"] = trigger_deadzone;
    document["vsync"] = vsync;
    document["ui_sounds"] = ui_sounds;
    document["discord_status"] = discord_status;
    document["quick_start"] = quick_start;
    document["touch_controls"] = touch_controls;
    document["picture_in_picture"] = picture_in_picture;

    const std::string temporary = paths.settings_file + ".tmp";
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
    if (!replace_file(temporary, paths.settings_file, &why)) {
        log_error("could not save: " + why);
        return false;
    }
    return true;
}

std::vector<std::string> core_search_paths(SystemId system) {
    // The usual places a libretro core ends up, crossed with the filenames this
    // system's cores go by. The order is preference: this app's own folder
    // first, then RetroArch's, then the distribution's.
    static const char* const kDirectories[] = {
        nullptr,  // stands in for this app's config directory, filled in below
#if defined(_WIN32)
        // RetroArch on Windows: its installer's folder, and the roaming
        // profile the Microsoft Store and Steam builds keep cores in.
        "%APPDATA%/RetroArch/cores",
        "C:/RetroArch-Win64/cores",
        "C:/RetroArch/cores",
        "C:/Program Files/RetroArch/cores",
        "C:/Program Files (x86)/Steam/steamapps/common/RetroArch/cores",
#else
        "~/.config/retroarch/cores",
        "~/.var/app/org.libretro.RetroArch/config/retroarch/cores",
        "~/.local/share/retroarch/cores",
        "/usr/lib/libretro",
        "/usr/lib64/libretro",
        "/usr/lib/x86_64-linux-gnu/libretro",
#endif
    };

    const AppPaths app_paths = AppPaths::resolve();
    const std::string own_cores = path_join(app_paths.config_dir, "cores");

    std::vector<std::string> paths;
    for (const std::string& filename : system_profile(system).core_filenames) {
        for (const char* directory : kDirectories) {
            std::string folder = (directory == nullptr) ? own_cores : expand_user_path(directory);
#if defined(_WIN32)
            if (folder.rfind("%APPDATA%", 0) == 0) {
                const char* appdata = std::getenv("APPDATA");
                if (appdata == nullptr) continue;
                folder = native_to_generic_path(appdata) + folder.substr(9);
            }
#endif
            paths.push_back(path_join(folder, filename));
        }
    }
    return paths;
}

std::vector<WiiUSettingsOption> wii_u_settings_options(const Settings& settings) {
    return {
        {kWiiUTvAudioOption, "TV audio", std::clamp(settings.wii_u_tv_audio, 0, 2)},
        {"console_language", "console language", std::clamp(settings.wii_u_console_language, 0,
                                        static_cast<int>(std::size(kWiiUConsoleLanguages)) - 1)},
        {"tv_volume", "TV volume", std::clamp(settings.wii_u_tv_volume, 0, 100)},
        {"async_compile", "async shader compile", settings.wii_u_async_shaders ? 1 : 0},
        {"play_boot_sound", "intro sound", settings.wii_u_intro_sound ? 1 : 0},
        {"notify_controller_profiles", "controller profile notifications", settings.wii_u_notify_controller_profiles ? 1 : 0},
        {"notify_controller_battery", "low battery notifications", settings.wii_u_notify_controller_battery ? 1 : 0},
        {"notify_shader_compiling", "shader compiling notifications", settings.wii_u_notify_shader_compiling ? 1 : 0},
        {"notify_friends", "friend list notifications", settings.wii_u_notify_friends ? 1 : 0},
    };
}

}  // namespace ds
