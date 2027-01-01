#include "core/external_input.hpp"
#include "net/host_session.hpp"
#include <csignal>
#include <iostream>
#include <thread>

static volatile std::sig_atomic_t done;
int main() {
    using namespace ds;
    using namespace ds::net;
    std::signal(SIGINT, [](int){ done = 1; });
    std::signal(SIGTERM, [](int){ done = 1; });
    ExternalFrameLink link;
    std::string error;
    if (!link.listen(ExternalFrameLink::default_socket_path()+".gameshare", &error)) {
        std::cerr << error << std::endl;
        return 1;
    }
    HostSession host;
    HostSession::Config cfg;
    cfg.guest_only = true;
    cfg.game_title = "Age of Decomp - Player 2";
    cfg.device_name = "GameShare";
    cfg.system = SystemId::WiiU;
    cfg.audio_sample_rate = 48000;
    host.set_media_off_thread(true);
    if (!host.start(cfg, &error)) {
        std::cerr << error << std::endl;
        return 1;
    }
    HostSession::SharedState state;
    state.layout_id = "upper_on_tv";
    state.per_device_layout = true;
    host.set_session_state(state);
    ExternalFrame frame;
    std::vector<int16_t> audio;
    std::cout << "GameShare listening on LAN. Ctrl+C to stop." << std::endl;
    while (!done) {
        host.poll(monotonic_millis());
        RequestMessage request;
        while (host.take_request(request)) {} // No remote host commands.
        // The relay serves one GameShare session, then stops advertising.
        if (!link.poll(&error)) {
            std::cerr << error << std::endl;
            break;
        }
        if (link.connected()) {
            bool live = host.has_companion();
            link.request_screen(live ? std::optional<ScreenId>(ScreenId::Bottom) : std::nullopt,
                                1280, 720, ScreenId::Top);
            link.send_input(live ? to_external_input(host.companion_input()) : ExternalInput{});
            if (link.take_frame(ScreenId::Bottom, frame) && live && frame.valid()) {
                host.note_frame_ran(frame.serial);
                host.publish_screens({}, {frame.pixels.data(), frame.width, frame.height,
                                      frame.width, PixelChannelOrder::Rgba}, frame.serial);
            }
            audio.clear();
            link.take_audio(ScreenId::Bottom, audio);
            if (live && !audio.empty())
                host.publish_audio(AudioStreamId::BottomDevice, audio.data(), audio.size()/2, 48000);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
