#include "input/real_wiimotes.hpp"

#include <SDL.h>

#include <algorithm>
#include <cwchar>

#include "util/log.hpp"

#if (defined(__linux__) && !defined(__ANDROID__)) || defined(_WIN32)
#define DS_READS_REAL_WIIMOTES 1
#else
#define DS_READS_REAL_WIIMOTES 0
#endif

namespace ds {

namespace {

constexpr uint32_t bit(ExternalButton button) { return 1u << static_cast<unsigned>(button); }

}  // namespace

RawPadState real_wiimote_raw(const ExternalRealWiimote& wiimote) {
    RawPadState raw;
    const auto set = [&](ExternalButton button, SDL_GameControllerButton as) {
        if (wiimote.pressed(button)) raw.buttons[as] = true;
    };
    set(ExternalButton::RemoteA, SDL_CONTROLLER_BUTTON_B);  // east
    set(ExternalButton::RemoteB, SDL_CONTROLLER_BUTTON_A);  // south
    set(ExternalButton::One, SDL_CONTROLLER_BUTTON_X);      // west
    set(ExternalButton::Two, SDL_CONTROLLER_BUTTON_Y);      // north
    set(ExternalButton::RemotePlus, SDL_CONTROLLER_BUTTON_START);
    set(ExternalButton::RemoteMinus, SDL_CONTROLLER_BUTTON_BACK);
    set(ExternalButton::RemoteHome, SDL_CONTROLLER_BUTTON_GUIDE);
    set(ExternalButton::RemoteUp, SDL_CONTROLLER_BUTTON_DPAD_UP);
    set(ExternalButton::RemoteDown, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    set(ExternalButton::RemoteLeft, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    set(ExternalButton::RemoteRight, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    set(ExternalButton::NunchukC, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    if (wiimote.pressed(ExternalButton::NunchukZ)) raw.axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = 32767;
    if (wiimote.attachment == ExternalRealWiimote::Attachment::Nunchuk) {
        raw.axes[SDL_CONTROLLER_AXIS_LEFTX] = wiimote.stick_x;
        raw.axes[SDL_CONTROLLER_AXIS_LEFTY] = wiimote.stick_y;
    }
    return raw;
}

std::string real_wiimote_name(const ExternalRealWiimote& wiimote) {
    switch (wiimote.attachment) {
        case ExternalRealWiimote::Attachment::Nunchuk: return "Wii Remote + Nunchuk";
        case ExternalRealWiimote::Attachment::Classic: return "Wii Remote + Classic Controller";
        default: return "Wii Remote";
    }
}

bool real_wiimote_report_buttons(const uint8_t* report, std::size_t size, uint32_t& buttons) {
    if (report == nullptr || size < 3) return false;
    const uint8_t id = report[0];
    // Status, read and acknowledge replies, and every data report but 0x3d,
    // which is all extension bytes.
    const bool carries = id == 0x20 || id == 0x21 || id == 0x22 || (id >= 0x30 && id <= 0x3f && id != 0x3d);
    if (!carries) return false;
    const uint8_t first = report[1];
    const uint8_t second = report[2];
    buttons = 0;
    if (first & 0x01) buttons |= bit(ExternalButton::RemoteLeft);
    if (first & 0x02) buttons |= bit(ExternalButton::RemoteRight);
    if (first & 0x04) buttons |= bit(ExternalButton::RemoteDown);
    if (first & 0x08) buttons |= bit(ExternalButton::RemoteUp);
    if (first & 0x10) buttons |= bit(ExternalButton::RemotePlus);
    if (second & 0x01) buttons |= bit(ExternalButton::Two);
    if (second & 0x02) buttons |= bit(ExternalButton::One);
    if (second & 0x04) buttons |= bit(ExternalButton::RemoteB);
    if (second & 0x08) buttons |= bit(ExternalButton::RemoteA);
    if (second & 0x10) buttons |= bit(ExternalButton::RemoteMinus);
    if (second & 0x80) buttons |= bit(ExternalButton::RemoteHome);
    return true;
}

#if DS_READS_REAL_WIIMOTES

struct RealWiimoteReader::Impl {
    struct Open {
        std::string path;
        SDL_hid_device* device = nullptr;
        ExternalRealWiimote wiimote;
    };
    std::vector<Open> open;
    uint32_t next_id = 1;
    uint64_t looked_ms = 0;
    bool initialized = false;
    // Paths already said to be unopenable, so it is said once each.
    std::vector<std::string> said_unopenable;

    void close_all() {
        for (Open& each : open) SDL_hid_close(each.device);
        if (!open.empty()) log_info("letting go of the Wii Remotes, for the game to read");
        open.clear();
    }

    void look_for_new() {
        SDL_hid_device_info* found = SDL_hid_enumerate(0x057e, 0);
        for (SDL_hid_device_info* info = found; info != nullptr; info = info->next) {
            if (info->product_id != 0x0306 && info->product_id != 0x0330) continue;
            // A Wii U Pro Controller says it is a 0x0330 too.
            if (info->product_string != nullptr && std::wcscmp(info->product_string, L"Nintendo RVL-CNT-01-UC") == 0) {
                continue;
            }
            const std::string path = info->path != nullptr ? info->path : "";
            const bool known = std::any_of(open.begin(), open.end(), [&](const Open& each) { return each.path == path; });
            if (known) continue;
            SDL_hid_device* device = SDL_hid_open_path(path.c_str(), 0);
            if (device == nullptr) {
                if (std::find(said_unopenable.begin(), said_unopenable.end(), path) == said_unopenable.end()) {
                    said_unopenable.push_back(path);
                    log_warn("found a Wii Remote but couldn't open it (" + path + "): " + SDL_GetError() +
                             ". On Linux it needs read and write access to its hidraw device.");
                }
                continue;
            }
            SDL_hid_set_nonblocking(device, 1);
            // Its first light, so it stops blinking.
            const unsigned char led[2] = {0x11, 0x10};
            SDL_hid_write(device, led, sizeof(led));
            Open opened;
            opened.path = path;
            opened.device = device;
            opened.wiimote.id = next_id++;
            open.push_back(std::move(opened));
            log_info("a Wii Remote connected");
        }
        SDL_hid_free_enumeration(found);
    }

    void read_all() {
        for (auto each = open.begin(); each != open.end();) {
            bool gone = false;
            unsigned char report[32];
            for (int reads = 0; reads < 64; ++reads) {
                const int size = SDL_hid_read(each->device, report, sizeof(report));
                if (size < 0) {
                    gone = true;
                    break;
                }
                if (size == 0) break;
                uint32_t buttons = 0;
                if (real_wiimote_report_buttons(report, static_cast<std::size_t>(size), buttons)) {
                    each->wiimote.buttons = buttons;
                }
            }
            if (gone) {
                SDL_hid_close(each->device);
                log_info("a Wii Remote went away");
                each = open.erase(each);
            } else {
                ++each;
            }
        }
    }
};

RealWiimoteReader::RealWiimoteReader() : impl_(std::make_unique<Impl>()) {}

RealWiimoteReader::~RealWiimoteReader() {
    impl_->close_all();
    if (impl_->initialized) SDL_hid_exit();
}

void RealWiimoteReader::update(bool wanted) {
    if (!wanted) {
        impl_->close_all();
        wiimotes_.clear();
        return;
    }
    if (!impl_->initialized) {
        if (SDL_hid_init() != 0) return;
        impl_->initialized = true;
    }
    // Looking is slow on some systems, and pairing one takes seconds anyway.
    constexpr uint64_t kLookEveryMs = 2000;
    const uint64_t now = SDL_GetTicks64();
    if (impl_->looked_ms == 0 || now - impl_->looked_ms >= kLookEveryMs) {
        impl_->looked_ms = now;
        impl_->look_for_new();
    }
    impl_->read_all();
    wiimotes_.clear();
    for (const Impl::Open& each : impl_->open) wiimotes_.push_back(each.wiimote);
}

#else

struct RealWiimoteReader::Impl {};
RealWiimoteReader::RealWiimoteReader() : impl_(std::make_unique<Impl>()) {}
RealWiimoteReader::~RealWiimoteReader() = default;
void RealWiimoteReader::update(bool) {}

#endif

}  // namespace ds
