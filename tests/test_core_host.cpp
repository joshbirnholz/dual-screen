// Exercises the libretro hosting layer against the mock core: option forcing,
// geometry, video capture, button mapping and touch-to-pointer conversion.
//
// Most of it needs no GL context. The 3DS core does: it renders on the GPU, the
// way Citra does, so that test builds a real context and skips where there is
// none.

#include "test_support.hpp"

#include <SDL.h>

#include "render/gl_loader.hpp"
#include "render/menu_backdrop.hpp"
#include "render/quad_renderer.hpp"
#include "render/texture.hpp"

#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>

#include "config/paths.hpp"
#include "core/libretro_core.hpp"
#include "core/libretro_screen_source.hpp"
#include "input/ds_input.hpp"

using namespace ds;

namespace {

std::string mock_core_path() {
    const char* from_environment = std::getenv("DUALSCREEN_MOCK_CORE");
    return from_environment != nullptr ? std::string(from_environment) : std::string();
}

std::string make_fake_rom() {
    char pattern[] = "/tmp/dualscreen-rom-XXXXXX";
    const char* directory = mkdtemp(pattern);
    if (directory == nullptr) return std::string();
    const std::string path = path_join(directory, "fake.nds");
    std::ofstream file(path, std::ios::binary);
    file << "not a real rom, the mock core does not look";
    return path;
}

void test_recorded_microphone_input_reaches_the_core() {
    SDL_setenv("MOCK_CORE_REAL_MIC","1",1);
    int calls=0;
    {
        LibretroCore core;
        core.set_microphone_callback([&](int16_t* samples,std::size_t frames,uint32_t rate) {
            CHECK_EQ(rate,16000u); ++calls;
            for(std::size_t i=0;i<frames;++i) samples[i]=1234;
            return static_cast<int>(frames);
        });
        std::string error;
        CHECK_MSG(core.load(mock_core_path(),&error),error);
        CHECK_MSG(core.load_game(make_fake_rom(),&error),error);
        core.run_frame();
        bool heard=false;
        for(const auto& message:core.core_messages()) if(message=="microphone: real samples at requested rate") heard=true;
        CHECK(heard); CHECK(calls>0);
        core.unload();
    }
    SDL_setenv("MOCK_CORE_REAL_MIC","",1);
}

void test_core_loads_and_runs() {
    const std::string core_path = mock_core_path();
    CHECK_MSG(!core_path.empty(), "DUALSCREEN_MOCK_CORE is not set");
    if (core_path.empty()) return;

    LibretroCore core;
    DsInputState input;
    core.set_input_state(&input);

    // The same options the real source pins.
    core.force_option("melonds_number_of_screen_layouts", "1");
    core.force_option("melonds_screen_layout1", "top-bottom");
    core.force_option("melonds_screen_gap", "0");
    core.force_option("melonds_render_mode", "software");
    core.force_option("melonds_touch_mode", "touch");
    core.force_option("melonds_show_cursor", "disabled");
    // ...plus one that does not exist, to prove the validation actually fires.
    core.force_option("melonds_not_a_real_option", "whatever");

    std::string error;
    CHECK_MSG(core.load(core_path, &error), error);
    CHECK_STR_EQ(core.core_name(), "Mock DS");

    // Every real option was accepted; only the invented one is complained about.
    CHECK_EQ(core.option_warnings().size(), static_cast<std::size_t>(1));
    if (!core.option_warnings().empty()) {
        CHECK(core.option_warnings()[0].find("melonds_not_a_real_option") != std::string::npos);
    }
    CHECK_STR_EQ(core.option_value("melonds_screen_layout1"), "top-bottom");
    // An option we did not force keeps the core's own default.
    CHECK(core.declared_options().count("melonds_touch_mode") == 1);

    std::size_t audio_frames = 0;
    core.set_audio_callback([&audio_frames](const int16_t*, std::size_t frames) {
        audio_frames += frames;
    });

    const std::string rom = make_fake_rom();
    CHECK(!rom.empty());
    CHECK_MSG(core.load_game(rom, &error), error);

    CHECK_EQ(core.av_info().base_width, 256u);
    CHECK_EQ(core.av_info().base_height, 384u);
    CHECK(core.av_info().fps > 59.0 && core.av_info().fps < 60.0);

    // The circle pad has to reach the core. A 3DS is played with it, and a DS
    // core simply ignores it, so it is always sent.
    input.circle_x = -20000;
    input.circle_y = 15000;
    // Same for the right stick, standing in for a Circle Pad Pro or New
    // 3DS's C-Stick.
    input.c_stick_x = 9000;
    input.c_stick_y = -4000;
    core.run_frame();
    bool saw_circle = false;
    bool saw_c_stick = false;
    for (const std::string& message : core.core_messages()) {
        if (message == "circle -20000,15000") saw_circle = true;
        if (message == "c_stick 9000,-4000") saw_c_stick = true;
    }
    CHECK_MSG(saw_circle, "the circle pad never reached the core");
    CHECK_MSG(saw_c_stick, "the C-Stick never reached the core");

    // Motion, through libretro's own sensor interface -- the path a 3DS game
    // reads its gyroscope over, and the one a companion's readings arrive on.
    // Two conversions are worth pinning here, and the mock happens to report
    // exactly the two axes that show both.
    //
    // The unit: this app carries acceleration in metres per second squared and
    // libretro asks for g, so one g reads 1.0 rather than 9.8.
    //
    // The frame: not SDL's. libretro never says what its sensor axes mean, so
    // they mean whatever the core reading them assumes, and the core here is
    // Azahar, which hands these straight to the 3DS's own motion device. Its
    // SDL path defines the difference -- acceleration's second component
    // negated, rotation's first and third -- so a reading of +1g upward
    // arrives as -1, and rotation about x arrives with its sign turned over.
    // Passing these through unchanged is what had a 3DS game steering the
    // wrong way while a Wii U game, which does its own conversion, was fine.
    input.motion.present = true;
    input.motion.gyro_x = 1.5f;                 // radians a second
    input.motion.accel_y = 9.80665f;            // one g upward
    core.run_frame();
    bool saw_motion = false;
    for (const std::string& message : core.core_messages()) {
        if (message == "motion gyro_x=-1500 accel_y=-1000") saw_motion = true;
    }
    CHECK_MSG(saw_motion, "motion never reached the core, or arrived in the wrong units or frame");

    // And a core that has turned its sensors back off stops being given
    // readings, rather than quietly keeping them.
    CHECK(core.on_set_sensor_state(0, 1 /* RETRO_SENSOR_ACCELEROMETER_DISABLE */, 60));
    CHECK(core.on_sensor_input(0, 1 /* RETRO_SENSOR_ACCELEROMETER_Y */) == 0.0f);
    CHECK(core.on_sensor_input(0, 3 /* RETRO_SENSOR_GYROSCOPE_X */) == -1.5f);

    const CoreVideoFrame& frame = core.video_frame();
    CHECK(frame.valid());
    CHECK_EQ(frame.width, 256u);
    CHECK_EQ(frame.height, 384u);
    CHECK(audio_frames > 0);

    // The mock paints a magenta band across the top screen if the frontend
    // failed to pin the layout option, so a plain pixel check catches that.
    bool magenta_band = false;
    for (unsigned x = 0; x < frame.width; ++x) {
        const uint32_t pixel = frame.pixels[70u * frame.stride_pixels + x] & 0x00ffffffu;
        if (pixel == 0x00ff00ffu) {
            magenta_band = true;
            break;
        }
    }
    CHECK_MSG(!magenta_band, "the core reported that its layout options were not honoured");

    // The two halves must not be identical, or the split would be untestable.
    bool halves_differ = false;
    for (unsigned x = 0; x < frame.width && !halves_differ; ++x) {
        const uint32_t top = frame.pixels[10u * frame.stride_pixels + x];
        const uint32_t bottom = frame.pixels[(192u + 10u) * frame.stride_pixels + x];
        halves_differ = (top != bottom);
    }
    CHECK(halves_differ);

    core.unload();
}

// A reset restarts the core's own internal state, the way a console's reset
// button would -- not just a fresh video frame, but retro_reset() actually
// reaching the core.
void test_reset_restarts_the_core() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    LibretroCore core;
    DsInputState input;
    core.set_input_state(&input);
    core.force_option("melonds_number_of_screen_layouts", "1");
    core.force_option("melonds_screen_layout1", "top-bottom");
    core.force_option("melonds_screen_gap", "0");
    core.force_option("melonds_render_mode", "software");
    core.force_option("melonds_touch_mode", "touch");
    core.force_option("melonds_show_cursor", "disabled");

    std::string error;
    CHECK_MSG(core.load(core_path, &error), error);
    const std::string rom = make_fake_rom();
    CHECK_MSG(core.load_game(rom, &error), error);

    // A no-op with nothing loaded must not crash.
    LibretroCore unloaded;
    unloaded.reset();

    // The mock mirrors its own frame counter into byte 4 of its save RAM on
    // every frame, which is a simpler way to see whether retro_reset() reached
    // it than decoding the moving bar out of the video frame.
    auto save_counter_byte = [&]() {
        return static_cast<const uint8_t*>(core.save_ram_data())[4];
    };
    core.run_frame();
    core.run_frame();
    core.run_frame();
    CHECK_EQ(static_cast<int>(save_counter_byte()), 2);

    core.reset();
    core.run_frame();
    CHECK_MSG(save_counter_byte() == 0,
              "resetting the core did not restart its internal state");

    core.unload();
}

// Save points go through the core's own save states: what is saved is the
// whole console, so loading one puts the game back where it was -- here, the
// mock's frame counter, which it mirrors into its save RAM every frame.
void test_save_states_round_trip() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    LibretroCore unloaded;
    CHECK(!unloaded.has_save_states());
    CHECK_EQ(unloaded.state_size(), static_cast<std::size_t>(0));
    std::vector<uint8_t> nothing;
    CHECK(!unloaded.save_state(nothing));

    LibretroCore core;
    DsInputState input;
    core.set_input_state(&input);
    std::string error;
    CHECK_MSG(core.load(core_path, &error), error);
    CHECK_MSG(core.load_game(make_fake_rom(), &error), error);
    CHECK(core.has_save_states());
    CHECK(core.state_size() > 0);

    auto counter_byte = [&]() { return static_cast<const uint8_t*>(core.save_ram_data())[4]; };
    core.run_frame();
    core.run_frame();
    core.run_frame();
    std::vector<uint8_t> state;
    CHECK(core.save_state(state));
    CHECK_EQ(state.size(), core.state_size());

    core.run_frame();
    core.run_frame();
    core.run_frame();
    CHECK_EQ(static_cast<int>(counter_byte()), 5);

    CHECK(core.load_state(state));
    core.run_frame();
    CHECK_MSG(counter_byte() == 3, "loading the state did not put the game back where it was");

    // Something that is not this core's state is refused, not half-applied.
    std::vector<uint8_t> foreign(state.size(), 0xAB);
    CHECK(!core.load_state(foreign));
    CHECK(!core.load_state({}));

    core.unload();
}

// Run-ahead hides a game's own input lag: the mock, told to behave like a
// game, draws a touch the frame after it reads it, and running one frame ahead
// puts it on screen in the frame it was read. Only the frame that counts is
// heard, and the machine is left where that frame left it.
void test_run_ahead_hides_the_games_own_lag() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    setenv("MOCK_CORE_GAME_LAG", "1", 1);
    LibretroCore core;
    DsInputState input;
    core.set_input_state(&input);
    std::size_t audio_frames = 0;
    core.set_audio_callback([&audio_frames](const int16_t*, std::size_t frames) {
        audio_frames += frames;
    });
    std::string error;
    CHECK_MSG(core.load(core_path, &error), error);
    CHECK_MSG(core.load_game(make_fake_rom(), &error), error);

    // The crosshair the mock draws where the touch is.
    const auto touch_shown = [&core]() {
        const CoreVideoFrame& frame = core.video_frame();
        for (unsigned y = frame.height / 2; y < frame.height; ++y) {
            for (unsigned x = 0; x < frame.width; ++x) {
                if ((frame.pixels[y * frame.stride_pixels + x] & 0x00ffffffu) == 0x00fff050u) {
                    return true;
                }
            }
        }
        return false;
    };

    core.run_frame();
    input.touching = true;
    input.touch_x = 128;
    input.touch_y = 96;
    core.run_frame();
    CHECK_MSG(!touch_shown(), "the mock is meant to lag a frame here, like a game");
    core.run_frame();
    CHECK(touch_shown());
    input.touching = false;
    core.run_frame();
    core.run_frame();
    CHECK(!touch_shown());

    core.set_run_ahead(1);
    CHECK_EQ(core.run_ahead(), 1u);
    std::vector<uint8_t> before;
    CHECK(core.save_state(before));
    audio_frames = 0;
    input.touching = true;
    core.run_frame();
    CHECK_MSG(touch_shown(), "running a frame ahead did not show the touch in the frame it was read");
    CHECK_EQ(audio_frames, static_cast<std::size_t>(548));

    // One frame on from where it was -- not two -- which is the same state
    // running that one frame the ordinary way reaches.
    std::vector<uint8_t> after;
    CHECK(core.save_state(after));
    core.set_run_ahead(0);
    CHECK(core.load_state(before));
    core.run_frame();
    std::vector<uint8_t> ordinary;
    CHECK(core.save_state(ordinary));
    CHECK_MSG(after == ordinary, "running ahead left the game somewhere other than one frame on");

    core.unload();
    unsetenv("MOCK_CORE_GAME_LAG");
}

// A DS game stays on melonDS's software renderer, and takes a Rumble Pak
// where the core offers one -- found by what the option offers, not by name.
void test_a_ds_game_takes_a_rumble_pak() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    CHECK_EQ(system_profile(SystemId::Ds).max_render_scale, 1);

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.core_path = core_path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    // A scale left over from when a DS had one is not taken.
    config.render_scale = 2;
    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK_EQ(source.render_scale(), 1);
    CHECK_STR_EQ(source.core_option_for_test("melonds_render_mode"), "software");

    // Out unless asked for, and in when it is: found by its "rumble" value.
    CHECK(source.offers_rumble_pak());
    CHECK(!source.rumble_pak());
    CHECK_STR_EQ(source.core_option_for_test("melonds_slot2_device"), "none");
    // Custom textures are a 3DS core's, and a DS game is not offered them.
    CHECK(!source.offers_custom_textures());

    std::vector<bool> felt;
    source.set_rumble_callback([&felt](bool active) { felt.push_back(active); });
    DsInputState hit;
    hit.set(DsButton::A, true);
    source.input_sink().submit(hit);
    source.advance_frame(&error);
    CHECK_MSG(felt.empty(), "a game with no Rumble Pak in rumbled anyway");

    source.set_rumble_pak(true);
    CHECK_STR_EQ(source.core_option_for_test("melonds_slot2_device"), "rumble-pak");
    source.advance_frame(&error);
    CHECK_MSG(felt.size() == 1 && felt[0], "a Rumble Pak's motor never reached the frontend");
    source.input_sink().submit(DsInputState());
    source.advance_frame(&error);
    CHECK_MSG(felt.size() == 2 && !felt[1], "the motor was never let go");
    source.close();
}

void test_screen_source_reports_a_valid_split() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.core_path = core_path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK(source.split().valid);
    CHECK_EQ(source.split().top_width, 256);
    CHECK_EQ(source.split().top_height, 192);
    CHECK_EQ(source.split().bottom_width, 256);
    CHECK_EQ(source.split().bottom_height, 192);
    CHECK_EQ(source.screens_geometry().top.width, 256);
    CHECK_EQ(source.screens_geometry().bottom.height, 192);
    CHECK(source.warnings().empty());

    CHECK_MSG(source.advance_frame(&error), error);
    source.close();
}

// A window and an OpenGL context, for the tests that need one. A 3DS core
// renders on the GPU, so without a real context there is nothing for it to draw
// into and it will not load a game at all -- which is exactly what the frontend
// should do, and exactly why this cannot be tested against a dummy driver.
// Reads one pixel back out of a texture, which is the only way to check what
// the GPU actually put there.
bool read_texture_pixel(const Texture& texture, int x, int y, uint8_t out_rgba[4]) {
    if (!texture.valid() || gl::GenFramebuffers == nullptr) return false;
    GLuint framebuffer = 0;
    gl::GenFramebuffers(1, &framebuffer);
    gl::BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture.id(), 0);
    const bool complete = gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (complete) {
        gl::ReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out_rgba);
    }
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl::DeleteFramebuffers(1, &framebuffer);
    return complete;
}

class GlFixture {
public:
    bool start() {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) return false;
        initialized_ = true;
        SDL_GL_ResetAttributes();
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        window_ = SDL_CreateWindow("test", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (window_ == nullptr) return false;
        context_ = SDL_GL_CreateContext(window_);
        if (context_ == nullptr) return false;
        SDL_GL_MakeCurrent(window_, context_);
        std::string error;
        return gl::load(false, &error) && gl::at_least(3, 3);
    }

    ~GlFixture() {
        if (context_ != nullptr) {
            gl::unload();
            SDL_GL_DeleteContext(context_);
        }
        if (window_ != nullptr) SDL_DestroyWindow(window_);
        if (initialized_) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }

private:
    SDL_Window* window_ = nullptr;
    SDL_GLContext context_ = nullptr;
    bool initialized_ = false;
};

// A streamed screen keeps one texture while its frames change form under it:
// 5-6-5 tiles, the planes of a video frame, four bytes a pixel. At the same
// size each time, which is the case that went wrong -- storage made for one
// form written in another, cut down to the old form's channels.
void test_a_screen_texture_follows_its_frames_from_one_form_to_another() {
    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        test::skip("no OpenGL 3.3 context available");
        return;
    }
    constexpr int kWidth = 64;
    constexpr int kHeight = 48;
    Texture texture;

    // Tiles first: 5-6-5, pure blue.
    const std::vector<uint16_t> blue(static_cast<std::size_t>(kWidth) * kHeight, 0x001f);
    texture.upload_rgb565(reinterpret_cast<const uint8_t*>(blue.data()), kWidth, kHeight);
    uint8_t rgba[4] = {};
    CHECK(read_texture_pixel(texture, 10, 10, rgba));
    CHECK_MSG(rgba[0] < 16 && rgba[1] < 16 && rgba[2] > 240, "5-6-5 blue did not arrive blue");

    // Then a video frame's planes, which leave one channel of storage behind.
    const std::vector<uint8_t> luma(static_cast<std::size_t>(kWidth) * kHeight, 128);
    const std::vector<uint8_t> chroma(static_cast<std::size_t>(kWidth) * kHeight / 2, 128);
    texture.upload_nv12(luma.data(), kWidth, chroma.data(), kWidth, kWidth, kHeight);
    CHECK(texture.channel_order() == ChannelOrder::Nv12);

    // Then four bytes a pixel at the same size: a warm orange, every channel
    // different, so storage still one channel wide shows at once.
    const std::vector<uint32_t> orange(static_cast<std::size_t>(kWidth) * kHeight, 0x00f08020u);
    texture.upload_xrgb8888(orange.data(), kWidth, kHeight, kWidth);
    CHECK(read_texture_pixel(texture, 10, 10, rgba));
    // Stored in the byte order it arrived in and swizzled by the shader, so
    // B,G,R here -- all three, which is the point.
    CHECK_MSG(rgba[0] == 0x20 && rgba[1] == 0x80 && rgba[2] == 0xf0,
              "four bytes a pixel after a video frame came out as " + std::to_string(rgba[0]) +
                  "," + std::to_string(rgba[1]) + "," + std::to_string(rgba[2]));

    // And back to 5-6-5.
    texture.upload_rgb565(reinterpret_cast<const uint8_t*>(blue.data()), kWidth, kHeight);
    CHECK(read_texture_pixel(texture, 10, 10, rgba));
    CHECK_MSG(rgba[0] < 16 && rgba[1] < 16 && rgba[2] > 240,
              "5-6-5 blue after four bytes a pixel did not arrive blue");
    texture.destroy();
}

// The menu's blurred backdrop is copied from whatever the window is drawn
// into, and has to leave that bound. On a desktop that is framebuffer 0; on an
// iPhone, iPad or Apple TV, SDL draws the window into a framebuffer of its own,
// and binding 0 back after the copy left every later frame drawn into nothing
// -- a picture frozen from the moment the menu opened, with the sound going on.
void test_the_menu_backdrop_leaves_the_windows_framebuffer_bound() {
    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        test::skip("no OpenGL 3.3 context available");
        return;
    }
    constexpr int kWidth = 160;
    constexpr int kHeight = 120;
    // Standing in for SDL's own on iOS: a framebuffer that is not 0, with the
    // frame to copy in it.
    Texture window_colour;
    window_colour.allocate_rgba(kWidth, kHeight);
    GLuint window = 0;
    gl::GenFramebuffers(1, &window);
    gl::BindFramebuffer(GL_FRAMEBUFFER, window);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                             window_colour.id(), 0);
    CHECK(gl::CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    gl::Viewport(0, 0, kWidth, kHeight);
    gl::ClearColor(0.9f, 0.2f, 0.1f, 1.0f);
    gl::Clear(GL_COLOR_BUFFER_BIT);
    gl::take_error();

    MenuBackdrop backdrop;
    backdrop.capture(kWidth, kHeight, 1);

    GLint bound = -1;
    gl::GetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    CHECK_MSG(bound == static_cast<GLint>(window),
              "the backdrop left framebuffer " + std::to_string(bound) +
                  " bound, not the window's " + std::to_string(window));
    CHECK_MSG(gl::take_error().empty(), "copying the backdrop was an OpenGL error");
    CHECK(backdrop.matches(1));

    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl::DeleteFramebuffers(1, &window);
    backdrop.forget();
    window_colour.destroy();
}

// Every quad of a frame goes in a slot of its own in the vertex buffer, and
// the buffer starts afresh when it fills: more quads than it holds, in one
// frame, all still land where they were put -- the ones before the refill and
// the ones after.
void test_a_frame_of_many_quads_draws_every_one() {
    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        test::skip("no OpenGL 3.3 context available");
        return;
    }
    constexpr int kSize = 100;
    Texture target;
    target.allocate_rgba(kSize, kSize);
    GLuint framebuffer = 0;
    gl::GenFramebuffers(1, &framebuffer);
    gl::BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    gl::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.id(), 0);

    QuadRenderer quads;
    std::string error;
    CHECK_MSG(quads.initialize(&error), error);
    quads.begin_frame(kSize, kSize);
    quads.clear(Color{0.0f, 0.0f, 0.0f, 1.0f});
    // Ten thousand one-pixel quads across the whole picture, row by row, red
    // on the left half and blue on the right: twice round the buffer and more.
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const Color colour = x < kSize / 2 ? Color{1.0f, 0.0f, 0.0f, 1.0f}
                                               : Color{0.0f, 0.0f, 1.0f, 1.0f};
            quads.draw_solid(PixelRect{static_cast<float>(x), static_cast<float>(y), 1.0f, 1.0f},
                             colour);
        }
    }
    std::vector<uint8_t> rgba(static_cast<std::size_t>(kSize) * kSize * 4);
    gl::ReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    int wrong = 0;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const uint8_t* pixel = rgba.data() + (static_cast<std::size_t>(y) * kSize + x) * 4;
            const bool red = x < kSize / 2;
            if ((red && (pixel[0] < 200 || pixel[2] > 50)) ||
                (!red && (pixel[2] < 200 || pixel[0] > 50))) {
                ++wrong;
            }
        }
    }
    CHECK_MSG(wrong == 0, std::to_string(wrong) + " of " + std::to_string(kSize * kSize) +
                              " quads did not land where they were drawn");
    CHECK(gl::take_error().empty());
    quads.shutdown();
    gl::BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl::DeleteFramebuffers(1, &framebuffer);
    target.destroy();
}

// The same frontend against a core shaped like a 3DS: two screens of different
// widths, the narrower one centred under the wider, drawn on the GPU rather
// than handed over as pixels. Every step from the core option through the
// hardware-render handshake and the crop to the reported geometry has to follow
// the console rather than a remembered 256x192.
void test_screen_source_handles_a_3ds_core() {
    const char* path = std::getenv("DUALSCREEN_MOCK_CORE_3DS");
    if (path == nullptr || path[0] == '\0') return;

    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        // No GL here at all, so there is nothing this test can say. It runs
        // under Xvfb in CI; skipping is better than a failure that means
        // "this machine has no display".
        test::skip("no OpenGL 3.3 context available for the 3DS core");
        return;
    }

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.system = SystemId::ThreeDs;
    config.core_path = path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK_MSG(source.split().valid, "the 3DS framebuffer did not split");
    CHECK_EQ(source.split().top_width, 400);
    CHECK_EQ(source.split().top_height, 240);
    CHECK_EQ(source.split().bottom_width, 320);
    CHECK_EQ(source.split().bottom_height, 240);
    CHECK_EQ(source.split().bottom_x, 40);
    CHECK_EQ(source.split().bottom_y, 240);
    CHECK_EQ(source.screens_geometry().top.width, 400);
    CHECK_EQ(source.screens_geometry().bottom.width, 320);
    // The core reports whether the layout option actually reached it, and it
    // paints a loud magenta band across the upper screen when it did not.
    CHECK_MSG(source.warnings().empty(), "the 3DS core refused an option we pin");
    // Custom textures: offered, and off unless asked for.
    CHECK(source.offers_custom_textures());
    CHECK(!source.custom_textures());
    CHECK_STR_EQ(source.core_option_for_test("citra_custom_textures"), "disabled");

    CHECK_MSG(source.advance_frame(&error), error);

    // The frame is a texture, not pixels: the core drew it into the framebuffer
    // the frontend handed over. Anything still reaching for frame.pixels here
    // would be reading a null pointer.
    const CoreVideoFrame& frame = source.core_frame_for_test();
    CHECK_MSG(frame.source == FrameSource::Texture, "the 3DS core did not render on the GPU");
    CHECK_MSG(frame.valid(), "the GPU frame did not describe a usable texture");
    CHECK_MSG(frame.pixels == nullptr, "a GPU frame should carry no CPU pixels");
    CHECK_MSG(frame.bottom_left_origin, "the core's origin convention was not carried through");
    CHECK_EQ(static_cast<int>(frame.width), 400);
    CHECK_EQ(static_cast<int>(frame.height), 480);

    // And the crop really lands on the right part of it: the mock draws the
    // upper screen in blues and the touch screen in greens, so reading the two
    // screen textures back tells us the split and the vertical flip are right.
    const ScreenTextures& screens = source.screens();
    CHECK_MSG(screens.top != nullptr && screens.bottom != nullptr,
              "the GPU frame did not become two screen textures");
    if (screens.top != nullptr && screens.bottom != nullptr) {
        CHECK_EQ(screens.top->width(), 400);
        CHECK_EQ(screens.bottom->width(), 320);
        uint8_t top_rgba[4] = {0, 0, 0, 0};
        uint8_t bottom_rgba[4] = {0, 0, 0, 0};
        CHECK(read_texture_pixel(*screens.top, 200, 120, top_rgba));
        CHECK(read_texture_pixel(*screens.bottom, 160, 120, bottom_rgba));
        CHECK_MSG(top_rgba[2] > top_rgba[1], "the upper screen was not where it should be");
        CHECK_MSG(bottom_rgba[1] > bottom_rgba[2], "the touch screen was not where it should be");
    }
    source.close();
}

// The same 3DS core options, spelled the way Azahar spells them rather than the
// way Citra does.
//
// Two cores run this system and they do not agree on the words: Citra's screen
// layout is "Default Top-Bottom Screen" and Azahar's is "default", Citra's
// resolution scale is "3x" and Azahar's is "3", and Azahar has no touchscreen
// options at all. A frontend that sends Citra's spellings to Azahar gets a
// refusal for every one of them and a game running in whatever layout the core
// happened to default to -- which is exactly what happened the first time
// someone installed Azahar. So the mock can speak either dialect, and the
// frontend has to get the same pinned layout out of both.
void test_a_3ds_core_that_spells_its_options_differently() {
    const char* path = std::getenv("DUALSCREEN_MOCK_CORE_3DS");
    if (path == nullptr || path[0] == '\0') return;

    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        test::skip("no OpenGL 3.3 context available for the 3DS core");
        return;
    }

    ::setenv("MOCK_CORE_AZAHAR_OPTIONS", "1", 1);
    struct Restore {
        ~Restore() { ::unsetenv("MOCK_CORE_AZAHAR_OPTIONS"); }
    } restore;

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.system = SystemId::ThreeDs;
    config.core_path = path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    config.render_scale = 3;
    config.custom_textures = true;

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    // A game's custom textures, on from the start when its settings say so,
    // and off again while it runs.
    CHECK(source.offers_custom_textures());
    CHECK(source.custom_textures());
    CHECK_STR_EQ(source.core_option_for_test("citra_custom_textures"), "enabled");
    source.set_custom_textures(false);
    CHECK(!source.custom_textures());
    CHECK_STR_EQ(source.core_option_for_test("citra_custom_textures"), "disabled");
    // Nothing to report: the layout and the scale were sent in this core's own
    // words, and the two options it does not have were not insisted on.
    for (const std::string& warning : source.warnings()) {
        CHECK_MSG(false, "the Azahar-spelling core refused: " + warning);
    }
    CHECK_MSG(source.split().valid, "the 3DS framebuffer did not split for the other spelling");
    CHECK_EQ(source.split().top_width, 1200);
    CHECK_EQ(source.split().bottom_width, 960);
    CHECK_EQ(source.split().bottom_x, 120);
    CHECK_EQ(source.screens_geometry().top.width, 400);
    CHECK_MSG(source.advance_frame(&error), error);
    CHECK_EQ(static_cast<int>(source.core_frame_for_test().width), 1200);
    source.close();
}

// The same for a DS: melonDS DS and libretro's older melonDS, which is the one
// a Switch build links in, name nearly every option differently. Sent melonDS
// DS's names, the older core refused six of them and the player was greeted
// with a list of refusals before the game began -- so the mock speaks that
// dialect too, and the frontend has to get the same split out of it, quietly.
void test_the_older_melonds_takes_its_own_option_names() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    ::setenv("MOCK_CORE_LEGACY_MELONDS_OPTIONS", "1", 1);
    struct Restore {
        ~Restore() { ::unsetenv("MOCK_CORE_LEGACY_MELONDS_OPTIONS"); }
    } restore;

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.core_path = core_path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    for (const std::string& warning : source.warnings()) {
        CHECK_MSG(false, "the older melonDS refused: " + warning);
    }
    CHECK_MSG(source.split().valid, "the DS framebuffer did not split for the older core");
    CHECK_EQ(source.split().top_height, 192);
    CHECK_EQ(source.split().bottom_height, 192);
    CHECK_STR_EQ(source.core_option_for_test("melonds_touch_mode"), "Touch");
    CHECK_STR_EQ(source.core_option_for_test("melonds_threaded_renderer"), "enabled");
    CHECK_STR_EQ(source.core_option_for_test("melonds_mic_input"), "Blow Noise");
    CHECK_MSG(source.advance_frame(&error), error);
    source.close();
}

// The microphone button goes wherever the core says its microphone is. melonDS
// DS up to 1.2 has it on L2 and closes the DS's lid on L3 -- sent as L3, the
// press meant to blow into the microphone blanked both screens and paused the
// game until it was pressed again. Whichever button a core calls "Microphone"
// is the one, and L3 is left alone; a core that names none keeps L3.
std::string extra_buttons_lit(const CoreVideoFrame& frame) {
    // mock_core.cpp's second indicator row: L2, R2, L3, R3.
    const struct {
        const char* name;
        int x;
    } kExtra[] = {{"L2", 8}, {"R2", 28}, {"L3", 48}, {"R3", 68}};
    const int row = 192 - 44 + 6;
    std::string lit;
    for (const auto& indicator : kExtra) {
        const uint32_t pixel = frame.pixels[static_cast<std::size_t>(row) * frame.stride_pixels +
                                            static_cast<std::size_t>(indicator.x) + 6] &
                               0x00ffffffu;
        if (pixel == 0x00ffff78u) {  // pack(255, 255, 120)
            if (!lit.empty()) lit += ",";
            lit += indicator.name;
        }
    }
    return lit;
}

std::string buttons_the_microphone_presses(bool mic_on_l2) {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return "skipped";
    if (mic_on_l2) ::setenv("MOCK_CORE_MIC_ON_L2", "1", 1);
    struct Restore {
        ~Restore() { ::unsetenv("MOCK_CORE_MIC_ON_L2"); }
    } restore;

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.core_path = core_path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    std::string error;
    if (!source.open(config, &error)) return "open failed: " + error;
    DsInputState blowing;
    blowing.set(DsButton::LeftStick, true);
    source.input_sink().submit(blowing);
    if (!source.advance_frame(&error)) return "frame failed: " + error;
    const std::string lit = extra_buttons_lit(source.core_frame_for_test());
    source.close();
    return lit;
}

void test_the_microphone_is_whichever_button_the_core_says() {
    const std::string older = buttons_the_microphone_presses(true);
    if (older == "skipped") return;
    CHECK_STR_EQ(older, "L2");
    CHECK_STR_EQ(buttons_the_microphone_presses(false), "L3");
}

// Rendering at 2x changes how much the core draws and nothing else. The two
// screens have to come out of the larger buffer whole, in the same places, and
// the geometry the layouts are built from has to stay the console's own -- a
// render scale that moved the screens around would be a different feature.
void test_render_scale_only_changes_the_resolution() {
    const char* path = std::getenv("DUALSCREEN_MOCK_CORE_3DS");
    if (path == nullptr || path[0] == '\0') return;

    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        test::skip("no OpenGL 3.3 context available for the 3DS core");
        return;
    }

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.system = SystemId::ThreeDs;
    config.core_path = path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    config.render_scale = 2;

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK_MSG(source.warnings().empty(), "the core refused the resolution we asked for");
    CHECK_EQ(source.render_scale(), 2);
    CHECK_MSG(source.advance_frame(&error), error);

    const CoreVideoFrame& frame = source.core_frame_for_test();
    CHECK_EQ(static_cast<int>(frame.width), 800);
    CHECK_EQ(static_cast<int>(frame.height), 960);
    CHECK_EQ(source.split().top_width, 800);
    CHECK_EQ(source.split().top_height, 480);
    CHECK_EQ(source.split().bottom_width, 640);
    CHECK_EQ(source.split().bottom_y, 480);
    // Still centred, at the larger size: the narrower screen sits 80 pixels in
    // rather than 40.
    CHECK_EQ(source.split().bottom_x, 80);
    // The part every layout is built from, which must not have moved.
    CHECK_EQ(source.screens_geometry().top.width, 400);
    CHECK_EQ(source.screens_geometry().top.height, 240);
    CHECK_EQ(source.screens_geometry().bottom.width, 320);

    const ScreenTextures& screens = source.screens();
    CHECK_MSG(screens.top != nullptr && screens.bottom != nullptr,
              "the upscaled frame did not become two screen textures");
    if (screens.top != nullptr && screens.bottom != nullptr) {
        CHECK_EQ(screens.top->width(), 800);
        CHECK_EQ(screens.top->height(), 480);
        CHECK_EQ(screens.bottom->width(), 640);
        // The same two screens, still the right way up and not swapped: the
        // crop followed the scale instead of reading the old rectangles.
        uint8_t top_rgba[4] = {0, 0, 0, 0};
        uint8_t bottom_rgba[4] = {0, 0, 0, 0};
        CHECK(read_texture_pixel(*screens.top, 400, 240, top_rgba));
        CHECK(read_texture_pixel(*screens.bottom, 320, 240, bottom_rgba));
        CHECK_MSG(top_rgba[2] > top_rgba[1], "the upper screen was not where it should be at 2x");
        CHECK_MSG(bottom_rgba[1] > bottom_rgba[2], "the touch screen was not where it should be at 2x");
    }

    // Changed while the game runs, which is the only way the menu can change
    // it. The core picks the option up on its next frame and resizes itself.
    source.set_render_scale(1);
    CHECK_EQ(source.render_scale(), 1);
    CHECK_MSG(source.advance_frame(&error), error);
    CHECK_EQ(static_cast<int>(source.core_frame_for_test().width), 400);
    CHECK_EQ(source.split().top_width, 400);
    CHECK_EQ(source.split().bottom_x, 40);
    CHECK_EQ(source.screens_geometry().top.width, 400);

    // More than this system offers is clamped rather than sent to the core,
    // which would reject a value it never declared.
    source.set_render_scale(99);
    CHECK_EQ(source.render_scale(), source.max_render_scale());
    CHECK_MSG(source.advance_frame(&error), error);
    CHECK_MSG(source.warnings().empty(), "a clamped render scale still reached the core");
    source.close();
}

// read_screen()'s target size is a hint, not an instruction: the picture it
// hands back is never sharper than what the core actually rendered, and never
// softer than the console's own resolution, whatever the caller asks for.
void test_read_screen_bounds_the_target_size() {
    const char* path = std::getenv("DUALSCREEN_MOCK_CORE_3DS");
    if (path == nullptr || path[0] == '\0') return;

    GlFixture gl_fixture;
    if (!gl_fixture.start()) {
        test::skip("no OpenGL 3.3 context available for the 3DS core");
        return;
    }

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.system = SystemId::ThreeDs;
    config.core_path = path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    config.render_scale = 2;  // rendered at 800x480 / 640x480

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK_MSG(source.advance_frame(&error), error);

    ScreenReadback top;

    // No hint at all -- the default every caller got before this existed --
    // is still the console's own resolution, not the rendered one. A caller
    // that does not know better should not accidentally start sending more.
    CHECK(source.read_screen(ScreenId::Top, top));
    CHECK_EQ(top.width, 400);
    CHECK_EQ(top.height, 240);

    // Between native and rendered: honoured exactly. This is the ordinary
    // case -- a companion whose window makes this screen some size in between.
    CHECK(source.read_screen(ScreenId::Top, top, 600, 360));
    CHECK_EQ(top.width, 600);
    CHECK_EQ(top.height, 360);

    // More than was ever rendered: there is nothing sharper to send, so this
    // clamps down to what 2x actually produced rather than upscaling into a
    // bigger, blurrier picture that costs more to send for no more detail.
    CHECK(source.read_screen(ScreenId::Top, top, 4000, 4000));
    CHECK_EQ(top.width, 800);
    CHECK_EQ(top.height, 480);

    // Smaller than the console's own resolution: clamped up rather than down,
    // since a picture duller than native stops being worth looking at, and
    // every other part of this app already treats native as the floor.
    CHECK(source.read_screen(ScreenId::Top, top, 10, 10));
    CHECK_EQ(top.width, 400);
    CHECK_EQ(top.height, 240);

    // And the picture itself is still correct at an arbitrary in-between size
    // -- not just the right dimensions but the right screen, right way up.
    CHECK(source.read_screen(ScreenId::Top, top, 600, 360));
    ScreenReadback bottom;
    CHECK(source.read_screen(ScreenId::Bottom, bottom, 480, 360));
    CHECK_EQ(bottom.width, 480);
    CHECK_EQ(bottom.height, 360);
    const uint32_t top_pixel = top.pixels[(top.height / 2) * top.stride_pixels + top.width / 2];
    const uint32_t bottom_pixel =
        bottom.pixels[(bottom.height / 2) * bottom.stride_pixels + bottom.width / 2];
    // A GPU readback comes back R,G,B,A off the card rather than XRGB8888, and
    // is tagged as such rather than paying to swizzle it -- see ChannelOrder.
    CHECK(top.channel_order == ChannelOrder::Rgba);
    CHECK(bottom.channel_order == ChannelOrder::Rgba);
    // Red in the low byte, green next, blue the one above that.
    CHECK_MSG(((top_pixel >> 16) & 0xff) > (top_pixel & 0xff) &&
                  ((top_pixel >> 16) & 0xff) > ((top_pixel >> 8) & 0xff),
              "the upper screen was not where it should be at an arbitrary size");
    CHECK_MSG(((bottom_pixel >> 8) & 0xff) > (bottom_pixel & 0xff) &&
                  ((bottom_pixel >> 8) & 0xff) > ((bottom_pixel >> 16) & 0xff),
              "the touch screen was not where it should be at an arbitrary size");

    source.close();
}

// melonDS is pinned to its software renderer, so there is no scale to set and
// asking for one changes nothing.
void test_render_scale_is_ignored_where_there_is_none() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.core_path = core_path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    config.render_scale = 2;

    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK_EQ(source.render_scale(), 1);
    CHECK_MSG(source.advance_frame(&error), error);
    CHECK_EQ(source.split().top_width, 256);

    // A software-rendered core has nothing above native to offer, so a target
    // size hint has nothing to act on: read_screen() hands back the same
    // view into the core's own framebuffer regardless of what is asked for.
    ScreenReadback top;
    CHECK(source.read_screen(ScreenId::Top, top, 4000, 4000));
    CHECK_EQ(top.width, 256);
    CHECK_EQ(top.height, 192);

    source.set_render_scale(3);
    CHECK_EQ(source.render_scale(), 1);
    source.close();
}

void test_screen_source_reports_missing_files_clearly() {
    LibretroCoreScreenSource source;
    std::string error;

    LibretroSourceConfig no_core;
    no_core.rom_path = "/tmp/whatever.nds";
    CHECK(!source.open(no_core, &error));
    CHECK(error.find("core") != std::string::npos);

    LibretroSourceConfig bad_core;
    bad_core.core_path = "/tmp/definitely-not-here.so";
    bad_core.rom_path = "/tmp/whatever.nds";
    CHECK(!source.open(bad_core, &error));
    CHECK(error.find("no emulator at /tmp/definitely-not-here.so") != std::string::npos);

    const std::string core_path = mock_core_path();
    if (!core_path.empty()) {
        LibretroSourceConfig missing_rom;
        missing_rom.core_path = core_path;
        missing_rom.rom_path = "/tmp/definitely-not-here.nds";
        CHECK(!source.open(missing_rom, &error));
        CHECK(error.find("no file at /tmp/definitely-not-here.nds") != std::string::npos);
    }
}

// Saves are the frontend's job in libretro: the core never touches the
// filesystem for cartridge SRAM. This covers the whole contract.
void test_save_ram_round_trip() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    const std::string rom = make_fake_rom();
    const std::string save_path = path_dirname(rom) + "/save.srm";
    std::string error;

    // First session: no save file exists, so the game starts fresh and the
    // frontend writes one out when the core dirties the buffer.
    {
        LibretroCoreScreenSource source;
        LibretroSourceConfig config;
        config.core_path = core_path;
        config.rom_path = rom;
        config.system_directory = "/tmp";
        config.save_directory = "/tmp";
        config.save_path = save_path;

        CHECK_MSG(source.open(config, &error), error);
        CHECK_MSG(source.has_save_ram(), "the core reported no save RAM");
        CHECK(!file_exists(save_path));

        // Nothing has changed yet, so there is nothing to write.
        CHECK(!source.flush_save_ram(false));

        CHECK_MSG(source.advance_frame(&error), error);
        CHECK_MSG(source.flush_save_ram(false), "a changed save buffer was not written");
        CHECK(file_exists(save_path));

        // A second flush with nothing changed in between must be a no-op.
        CHECK(!source.flush_save_ram(false));
        // ...but a forced one always writes.
        CHECK(source.flush_save_ram(true));

        source.close();
    }

    std::vector<uint8_t> written;
    CHECK(read_file(save_path, written, &error));
    CHECK_EQ(written.size(), static_cast<std::size_t>(1024));
    // The mock stamps this magic as it runs.
    CHECK(written.size() >= 4 && written[0] == 'D' && written[1] == 'S' && written[2] == 'S' &&
          written[3] == 'V');

    // Second session: the frontend must load that file into the core's buffer
    // *before* the first frame, which is what the mock checks for.
    {
        LibretroCoreScreenSource source;
        LibretroSourceConfig config;
        config.core_path = core_path;
        config.rom_path = rom;
        config.system_directory = "/tmp";
        config.save_directory = "/tmp";
        config.save_path = save_path;

        CHECK_MSG(source.open(config, &error), error);
        CHECK_MSG(source.advance_frame(&error), error);

        // The mock paints an orange band across the top screen when it found
        // the magic in its save RAM on the first frame.
        const CoreVideoFrame& frame = source.core_frame_for_test();
        bool found_marker = false;
        for (unsigned x = 0; x < frame.width && !found_marker; ++x) {
            const uint32_t pixel = frame.pixels[80u * frame.stride_pixels + x] & 0x00ffffffu;
            found_marker = (pixel == 0x00ff8c00u);
        }
        CHECK_MSG(found_marker, "the core did not see its save data on the first frame");
        source.close();
    }
}

void test_save_ram_is_skipped_without_a_path() {
    const std::string core_path = mock_core_path();
    if (core_path.empty()) return;

    LibretroCoreScreenSource source;
    LibretroSourceConfig config;
    config.core_path = core_path;
    config.rom_path = make_fake_rom();
    config.system_directory = "/tmp";
    config.save_directory = "/tmp";
    // No save_path: saving is off, and nothing should blow up.
    std::string error;
    CHECK_MSG(source.open(config, &error), error);
    CHECK(!source.has_save_ram());
    CHECK(!source.flush_save_ram(true));
    source.close();
}

}  // namespace

int main() {
    test_recorded_microphone_input_reaches_the_core();
    test_core_loads_and_runs();
    test_reset_restarts_the_core();
    test_save_states_round_trip();
    test_run_ahead_hides_the_games_own_lag();
    test_screen_source_reports_a_valid_split();
    test_a_ds_game_takes_a_rumble_pak();
    test_a_screen_texture_follows_its_frames_from_one_form_to_another();
    test_the_menu_backdrop_leaves_the_windows_framebuffer_bound();
    test_a_frame_of_many_quads_draws_every_one();
    test_screen_source_handles_a_3ds_core();
    test_a_3ds_core_that_spells_its_options_differently();
    test_the_older_melonds_takes_its_own_option_names();
    test_the_microphone_is_whichever_button_the_core_says();
    test_render_scale_only_changes_the_resolution();
    test_read_screen_bounds_the_target_size();
    test_render_scale_is_ignored_where_there_is_none();
    test_screen_source_reports_missing_files_clearly();
    test_save_ram_round_trip();
    test_save_ram_is_skipped_without_a_path();
    return test::finish("core-host");
}
