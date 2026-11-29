// A stand-in libretro core used to exercise dualscreen end to end without the
// real melonDS DS core or a commercial ROM.
//
// It declares the same core-option keys the app forces, renders a 256x384
// framebuffer whose two halves are deliberately easy to tell apart, and draws a
// crosshair wherever the frontend says the pointer is — which makes the screen
// split, the layout compositing and the touch mapping all visible in a
// screenshot.

#include "libretro/libretro.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

// Built twice from this one source: once shaped like a DS, once like a 3DS,
// whose two screens are different widths. The 3DS build is what checks that
// nothing in the frontend still assumes the screens match.
#ifdef MOCK_CORE_3DS
constexpr unsigned kTopWidth = 400;
constexpr unsigned kTopHeight = 240;
constexpr unsigned kBottomWidth = 320;
constexpr unsigned kBottomHeight = 240;
constexpr bool kIsThreeDs = true;
#else
constexpr unsigned kTopWidth = 256;
constexpr unsigned kTopHeight = 192;
constexpr unsigned kBottomWidth = 256;
constexpr unsigned kBottomHeight = 192;
constexpr bool kIsThreeDs = false;
#endif

// Stacked with no gap, each screen centred across the buffer -- the arrangement
// both real cores are pinned to.
constexpr unsigned kFrameWidth = kTopWidth > kBottomWidth ? kTopWidth : kBottomWidth;
constexpr unsigned kFrameHeight = kTopHeight + kBottomHeight;
constexpr unsigned kTopX = (kFrameWidth - kTopWidth) / 2;
constexpr unsigned kBottomX = (kFrameWidth - kBottomWidth) / 2;

// The 3DS build renders on the GPU, the way Citra does: it asks the frontend
// for an OpenGL context and a framebuffer, draws into that framebuffer, and
// reports RETRO_HW_FRAME_BUFFER_VALID instead of handing over pixels. Without
// this the hardware-render path in the frontend would never be exercised, and
// that path is the whole reason a 3DS core loads at all.
constexpr bool kUsesHwRender = kIsThreeDs;

// How many pixels this core draws per console pixel, the way Citra's
// citra_resolution_factor works. The frame is still composed at 1x on the CPU
// and stretched on the way to the frontend's framebuffer -- what matters here
// is that the core announces a larger frame and then fills it.
int g_render_scale = 1;
constexpr int kMaxRenderScale = 10;  // as many as Citra offers

retro_environment_t g_environment = nullptr;
retro_microphone_interface g_microphone_interface{};
retro_microphone_t* g_microphone = nullptr;
bool g_mic_contract = false;
retro_video_refresh_t g_video_refresh = nullptr;
retro_audio_sample_batch_t g_audio_batch = nullptr;
retro_input_poll_t g_input_poll = nullptr;
retro_input_state_t g_input_state = nullptr;

uint32_t g_framebuffer[kFrameWidth * kFrameHeight];

// Reports what the frontend actually forwarded, the same way the GL-state
// check above does: a message a test can read back off stdout, rather than
// a rendering side effect that would be a stretch to notice by eye.
void mock_keyboard_event(bool down, unsigned keycode, uint32_t character, uint16_t key_modifiers) {
    if (g_environment == nullptr) return;
    static char text[128];
    std::snprintf(text, sizeof(text), "keyboard event: down=%d keycode=%u character=%u modifiers=%u",
                 down ? 1 : 0, keycode, character, static_cast<unsigned>(key_modifiers));
    struct retro_message message = {text, 300};
    g_environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
}

// --- the GPU path ---------------------------------------------------------
// Everything below is resolved through the frontend's get_proc_address, which
// is the only way a libretro core is allowed to reach GL.
struct retro_hw_render_callback g_hw_render;
bool g_hw_ready = false;
// Set by MOCK_CORE_PRESENT_NOTHING, for the frontend's own diagnostics.
bool g_present_nothing = false;

using GLenum_ = unsigned;
using GLuint_ = unsigned;
using GLint_ = int;
using GLsizei_ = int;
using GLbitfield_ = unsigned;

void (*gl_GenTextures)(GLsizei_, GLuint_*) = nullptr;
void (*gl_DeleteTextures)(GLsizei_, const GLuint_*) = nullptr;
void (*gl_BindTexture)(GLenum_, GLuint_) = nullptr;
void (*gl_TexImage2D)(GLenum_, GLint_, GLint_, GLsizei_, GLsizei_, GLint_, GLenum_, GLenum_,
                      const void*) = nullptr;
void (*gl_TexParameteri)(GLenum_, GLenum_, GLint_) = nullptr;
void (*gl_GenFramebuffers)(GLsizei_, GLuint_*) = nullptr;
void (*gl_DeleteFramebuffers)(GLsizei_, const GLuint_*) = nullptr;
void (*gl_BindFramebuffer)(GLenum_, GLuint_) = nullptr;
void (*gl_FramebufferTexture2D)(GLenum_, GLenum_, GLenum_, GLuint_, GLint_) = nullptr;
void (*gl_BlitFramebuffer)(GLint_, GLint_, GLint_, GLint_, GLint_, GLint_, GLint_, GLint_,
                           GLbitfield_, GLenum_) = nullptr;
void (*gl_Enable)(GLenum_) = nullptr;
void (*gl_Disable)(GLenum_) = nullptr;
void (*gl_DepthFunc)(GLenum_) = nullptr;
void (*gl_DepthMask)(unsigned char) = nullptr;
void (*gl_BlendFunc)(GLenum_, GLenum_) = nullptr;
void (*gl_UseProgram)(GLuint_) = nullptr;
void (*gl_ActiveTexture)(GLenum_) = nullptr;
void (*gl_BindVertexArray)(GLuint_) = nullptr;
void (*gl_Scissor)(GLint_, GLint_, GLsizei_, GLsizei_) = nullptr;
void (*gl_Clear)(GLbitfield_) = nullptr;
void (*gl_ClearColor)(float, float, float, float) = nullptr;
unsigned char (*gl_IsEnabled)(GLenum_) = nullptr;
void (*gl_GenSamplers)(GLsizei_, GLuint_*) = nullptr;
void (*gl_BindSampler)(GLuint_, GLuint_) = nullptr;
void (*gl_SamplerParameteri)(GLuint_, GLenum_, GLint_) = nullptr;
GLuint_ g_sampler = 0;
bool g_state_checked = false;

constexpr GLenum_ kGlTexture2d = 0x0DE1;
constexpr GLenum_ kGlRgba = 0x1908;
constexpr GLenum_ kGlBgra = 0x80E1;
constexpr GLenum_ kGlUnsignedByte = 0x1401;
constexpr GLenum_ kGlNearest = 0x2600;
constexpr GLenum_ kGlTextureMinFilter = 0x2801;
constexpr GLenum_ kGlTextureMagFilter = 0x2800;
constexpr GLenum_ kGlReadFramebuffer = 0x8CA8;
constexpr GLenum_ kGlDrawFramebuffer = 0x8CA9;
constexpr GLenum_ kGlFramebuffer = 0x8D40;
constexpr GLenum_ kGlColorAttachment0 = 0x8CE0;
constexpr GLbitfield_ kGlColorBufferBit = 0x00004000;
constexpr GLenum_ kGlDepthTest = 0x0B71;
constexpr GLenum_ kGlLess = 0x0201;
constexpr GLenum_ kGlBlend = 0x0BE2;
constexpr GLenum_ kGlOne = 1;
constexpr GLenum_ kGlZero = 0;
constexpr GLenum_ kGlCullFace = 0x0B44;
constexpr GLenum_ kGlScissorTest = 0x0C11;
constexpr GLenum_ kGlStencilTest = 0x0B90;
constexpr GLenum_ kGlNearestMipmapLinear = 0x2702;
constexpr GLenum_ kGlTexture3 = 0x84C3;

GLuint_ g_gpu_texture = 0;
GLuint_ g_gpu_framebuffer = 0;

template <typename T>
void resolve_gl(T& out, const char* name) {
    if (g_hw_render.get_proc_address == nullptr) return;
    out = reinterpret_cast<T>(g_hw_render.get_proc_address(name));
}

void RETRO_CALLCONV hw_context_reset() {
    resolve_gl(gl_GenTextures, "glGenTextures");
    resolve_gl(gl_DeleteTextures, "glDeleteTextures");
    resolve_gl(gl_BindTexture, "glBindTexture");
    resolve_gl(gl_TexImage2D, "glTexImage2D");
    resolve_gl(gl_TexParameteri, "glTexParameteri");
    resolve_gl(gl_GenFramebuffers, "glGenFramebuffers");
    resolve_gl(gl_DeleteFramebuffers, "glDeleteFramebuffers");
    resolve_gl(gl_BindFramebuffer, "glBindFramebuffer");
    resolve_gl(gl_FramebufferTexture2D, "glFramebufferTexture2D");
    resolve_gl(gl_BlitFramebuffer, "glBlitFramebuffer");
    resolve_gl(gl_Enable, "glEnable");
    resolve_gl(gl_Disable, "glDisable");
    resolve_gl(gl_DepthFunc, "glDepthFunc");
    resolve_gl(gl_DepthMask, "glDepthMask");
    resolve_gl(gl_BlendFunc, "glBlendFunc");
    resolve_gl(gl_UseProgram, "glUseProgram");
    resolve_gl(gl_ActiveTexture, "glActiveTexture");
    resolve_gl(gl_BindVertexArray, "glBindVertexArray");
    resolve_gl(gl_Scissor, "glScissor");
    resolve_gl(gl_Clear, "glClear");
    resolve_gl(gl_ClearColor, "glClearColor");
    resolve_gl(gl_IsEnabled, "glIsEnabled");
    resolve_gl(gl_GenSamplers, "glGenSamplers");
    resolve_gl(gl_BindSampler, "glBindSampler");
    resolve_gl(gl_SamplerParameteri, "glSamplerParameteri");

    g_hw_ready = gl_GenTextures != nullptr && gl_BlitFramebuffer != nullptr &&
                 gl_GenFramebuffers != nullptr && gl_TexImage2D != nullptr;
    if (!g_hw_ready) return;

    gl_GenTextures(1, &g_gpu_texture);
    gl_BindTexture(kGlTexture2d, g_gpu_texture);
    gl_TexParameteri(kGlTexture2d, kGlTextureMinFilter, static_cast<GLint_>(kGlNearest));
    gl_TexParameteri(kGlTexture2d, kGlTextureMagFilter, static_cast<GLint_>(kGlNearest));
    gl_TexImage2D(kGlTexture2d, 0, static_cast<GLint_>(kGlRgba), kFrameWidth, kFrameHeight, 0,
                  kGlBgra, kGlUnsignedByte, nullptr);
    gl_BindTexture(kGlTexture2d, 0);

    gl_GenFramebuffers(1, &g_gpu_framebuffer);
    gl_BindFramebuffer(kGlFramebuffer, g_gpu_framebuffer);
    gl_FramebufferTexture2D(kGlFramebuffer, kGlColorAttachment0, kGlTexture2d, g_gpu_texture, 0);
    gl_BindFramebuffer(kGlFramebuffer, 0);
}

// A real emulator core does not hand the GL context back the way it found it.
// This is Citra's own ResetGLState, which is what it leaves behind after every
// frame: depth testing on, blending that ignores source alpha, no program, no
// vertex array, and a texture unit that is not unit 0. Anything in the frontend
// that set its GL state once at startup and assumed it would survive is broken
// by this -- so the mock does it too, and the tests see what the real core does.
void trash_gl_state_like_a_real_core() {
    if (gl_Enable == nullptr) return;
    gl_Enable(kGlDepthTest);
    gl_DepthFunc(kGlLess);
    gl_DepthMask(1);
    gl_Enable(kGlBlend);
    gl_BlendFunc(kGlOne, kGlZero);  // source alpha ignored: alpha masks go solid
    gl_Disable(kGlCullFace);
    gl_ActiveTexture(kGlTexture3);
    gl_UseProgram(0);
    if (gl_BindVertexArray != nullptr) gl_BindVertexArray(0);
    // Citra does not turn scissoring off, so whatever rect it was last using
    // stays live -- and a scissor clips framebuffer blits as well as draws.
    gl_Enable(kGlScissorTest);
    gl_Scissor(0, 0, 4, 4);
    gl_BindTexture(kGlTexture2d, 0);

    // And a sampler object left bound to texture unit 0, which is what any
    // renderer of this kind does and none of them undo. A bound sampler
    // overrides the filter settings of whatever texture is bound to that unit,
    // so a frontend that samples a texture afterwards gets this object's rules
    // instead of its own -- and a mipmap filter on a texture with no mipmaps
    // makes it incomplete, which samples as solid black.
    if (gl_GenSamplers != nullptr && gl_BindSampler != nullptr) {
        if (g_sampler == 0) {
            gl_GenSamplers(1, &g_sampler);
            gl_SamplerParameteri(g_sampler, kGlTextureMinFilter,
                                 static_cast<GLint_>(kGlNearestMipmapLinear));
            gl_SamplerParameteri(g_sampler, kGlTextureMagFilter,
                                 static_cast<GLint_>(kGlNearest));
        }
        gl_BindSampler(0, g_sampler);
    }
}

void RETRO_CALLCONV hw_context_destroy() {
    if (g_gpu_framebuffer != 0 && gl_DeleteFramebuffers != nullptr) {
        gl_DeleteFramebuffers(1, &g_gpu_framebuffer);
    }
    if (g_gpu_texture != 0 && gl_DeleteTextures != nullptr) {
        gl_DeleteTextures(1, &g_gpu_texture);
    }
    g_gpu_framebuffer = 0;
    g_gpu_texture = 0;
    g_hw_ready = false;
}

// Puts the frame that was just drawn on the CPU into the framebuffer the
// frontend handed over. A real GPU core would render straight in; this only
// has to prove the handover works.
void present_through_gpu() {
    if (!g_hw_ready) return;

    // Reproduces the failure a real core can land in: it announces a frame, but
    // nothing it drew reaches the framebuffer the frontend gave it. The point
    // is to check that the frontend notices on its own and starts recording the
    // core's OpenGL calls, rather than needing to be asked on a second run.
    if (g_present_nothing) {
        const GLuint_ target = g_hw_render.get_current_framebuffer != nullptr
                                   ? static_cast<GLuint_>(g_hw_render.get_current_framebuffer())
                                   : 0;
        gl_BindFramebuffer(kGlFramebuffer, target);
        // Clearing but not drawing, which is what the real failure looks like:
        // the core reaches the right framebuffer and empties it.
        if (gl_ClearColor != nullptr) gl_ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        if (gl_Clear != nullptr) gl_Clear(kGlColorBufferBit);
        // A call the driver will reject, so the frontend sees an error too.
        if (gl_Scissor != nullptr) gl_Scissor(0, 0, -1, -1);
        gl_BindFramebuffer(kGlFramebuffer, 0);
        trash_gl_state_like_a_real_core();
        return;
    }

    // XRGB8888 in a uint32 is B,G,R,X in memory, so it goes up as BGRA and
    // lands in the texture in the right order.
    gl_BindTexture(kGlTexture2d, g_gpu_texture);
    gl_TexImage2D(kGlTexture2d, 0, static_cast<GLint_>(kGlRgba), kFrameWidth, kFrameHeight, 0,
                  kGlBgra, kGlUnsignedByte, g_framebuffer);
    gl_BindTexture(kGlTexture2d, 0);

    const GLuint_ target = g_hw_render.get_current_framebuffer != nullptr
                               ? static_cast<GLuint_>(g_hw_render.get_current_framebuffer())
                               : 0;
    gl_BindFramebuffer(kGlReadFramebuffer, g_gpu_framebuffer);
    gl_BindFramebuffer(kGlDrawFramebuffer, target);
    // Flipped on the way over: the frame is stored top row first, and this core
    // declares bottom_left_origin, so the frontend expects the bottom row at
    // y = 0.
    gl_BlitFramebuffer(0, 0, kFrameWidth, kFrameHeight, 0,
                       static_cast<GLint_>(kFrameHeight * g_render_scale),
                       static_cast<GLint_>(kFrameWidth * g_render_scale), 0, kGlColorBufferBit,
                       kGlNearest);
    gl_BindFramebuffer(kGlReadFramebuffer, 0);
    gl_BindFramebuffer(kGlDrawFramebuffer, 0);

    trash_gl_state_like_a_real_core();
}

int16_t g_silence[1024 * 2];
unsigned g_frame_counter = 0;
// Whether a frame has been run since the game was loaded. melonDS DS finishes
// setting itself up on its first retro_run -- renderer, screen layout -- and a
// state handed to it before then lands in a console that is only half there.
// This core refuses one instead, so a frontend that loads a state too early is
// caught here rather than on a device.
bool g_ran_since_load = false;
// A real game's own input lag, when MOCK_CORE_GAME_LAG is set: the touch read
// in one frame is drawn in the next, the way a game reads the pad in its
// logic and shows the result on the following vblank. Part of the state, as
// it would be in a real machine, so run-ahead can be seen to hide it.
struct SeenTouch {
    int16_t pressed = 0;
    int16_t x = 0;
    int16_t y = 0;
};
SeenTouch g_touch_seen;
bool game_lags() {
    return std::getenv("MOCK_CORE_GAME_LAG") != nullptr;
}
bool g_layout_option_honoured = false;
int16_t g_reported_circle_x = 0;
int16_t g_reported_circle_y = 0;
// The sensor interface, once the frontend has handed it over, and the last
// readings reported -- so a message goes out when they change rather than
// sixty times a second.
bool g_asked_for_sensors = false;
struct retro_sensor_interface g_sensors = {};
// The rumble interface, and whether it was asked for: a Rumble Pak that is in
// rumbles while A is held, the way a game would on a hit.
struct retro_rumble_interface g_rumble = {};
bool g_asked_for_rumble = false;
float g_reported_gyro_x = 0.0f;
float g_reported_accel_y = 0.0f;
int16_t g_reported_c_stick_x = 0;
int16_t g_reported_c_stick_y = 0;

// Stand-in for cartridge save RAM. The "game" stamps a magic value into it as
// it runs; on a later launch, finding that magic proves the frontend both wrote
// the save out and read it back in before the first frame.
constexpr std::size_t kSaveRamSize = 1024;
constexpr char kSaveMagic[4] = {'D', 'S', 'S', 'V'};
uint8_t g_save_ram[kSaveRamSize];
bool g_save_was_loaded = false;

const retro_core_option_v2_definition kOptions[] = {
    {"citra_layout_option", "Screen layout", nullptr, "How the two screens are arranged", nullptr,
     "screen",
     {{"Default Top-Bottom Screen", nullptr},
      {"Single Screen Only", nullptr},
      {"Side by Side", nullptr},
      {nullptr, nullptr}},
     "Default Top-Bottom Screen"},
    // Values copied from Citra's own option table, not invented. An earlier
    // version of this mock guessed "disabled|enabled" here, so the frontend
    // forcing "disabled" passed every test and was rejected by the real core.
    {"citra_swap_screen", "Prominent 3DS screen", nullptr, nullptr, nullptr, "screen",
     {{"Top", nullptr}, {"Bottom", nullptr}, {nullptr, nullptr}}, "Top"},
    {"citra_touch_touchscreen", "Simulate touchscreen interactions with touchscreen", nullptr,
     nullptr, nullptr, "screen",
     {{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
    {"citra_render_touchscreen", "Render simulated touchscreen interactions", nullptr, nullptr,
     nullptr, "screen",
     {{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
    // Citra's spelling, which is not "2" or "2.0" but "2x" -- with the first
    // value written out in words. A mock that invented "1|2|3" here would have
    // let the frontend send something the real core rejects.
    {"citra_resolution_factor", "Resolution scale factor", nullptr, nullptr, nullptr, "video",
     {{"1x (Native)", nullptr},
      {"2x", nullptr},
      {"3x", nullptr},
      {"4x", nullptr},
      {"5x", nullptr},
      {"6x", nullptr},
      {"7x", nullptr},
      {"8x", nullptr},
      {"9x", nullptr},
      {"10x", nullptr},
      {nullptr, nullptr}},
     "1x (Native)"},
    // Citra's spelling of what the right stick does; Azahar's is below. Both
    // default to driving a touchscreen pointer as well as the C-Stick, which
    // is drawn over the game.
    {"citra_analog_function", "Right Analog Function", nullptr, nullptr, nullptr, "input",
     {{"C-Stick and Touchscreen Pointer", nullptr},
      {"Touchscreen Pointer", nullptr},
      {"C-Stick", nullptr},
      {nullptr, nullptr}},
     "C-Stick and Touchscreen Pointer"},
    // A texture pack in place of the game's own, spelled as both cores spell it.
    {"citra_custom_textures", "Enable custom textures", nullptr, nullptr, nullptr, "video",
     {{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
    {"melonds_number_of_screen_layouts", "Number of layouts", nullptr,
     "How many layouts to cycle through", nullptr, "screen",
     {{"1", nullptr}, {"2", nullptr}, {nullptr, nullptr}}, "2"},
    {"melonds_screen_layout1", "Screen Layout #1", nullptr, "Layout #1", nullptr, "screen",
     {{"top-bottom", "Top/Bottom"},
      {"bottom-top", "Bottom/Top"},
      {"left-right", "Left/Right"},
      {"top", "Top Only"},
      {"bottom", "Bottom Only"},
      {nullptr, nullptr}},
     "top-bottom"},
    {"melonds_screen_gap", "Screen gap", nullptr, "Gap between screens", nullptr, "screen",
     {{"0", nullptr}, {"32", nullptr}, {nullptr, nullptr}}, "0"},
    {"melonds_render_mode", "Render mode", nullptr, nullptr, nullptr, "video",
     {{"software", "Software"}, {"opengl", "OpenGL"}, {nullptr, nullptr}}, "software"},
    {"melonds_touch_mode", "Touch mode", nullptr, nullptr, nullptr, "input",
     {{"auto", "Auto"}, {"touch", "Touch"}, {"joystick", "Joystick"}, {nullptr, nullptr}}, "auto"},
    {"melonds_show_cursor", "Show cursor", nullptr, nullptr, nullptr, "screen",
     {{"disabled", "Disabled"}, {"enabled", "Enabled"}, {nullptr, nullptr}}, "enabled"},
    // The microphone, spelled as melonDS DS 1.3.1 spells it -- copied from a
    // real one's own start-up, not invented here. A DS game that wants to be
    // blown into is unplayable without these, and the frontend insists on
    // them, so a stand-in for that core has to have them too.
    {"melonds_mic_input", "Microphone input", nullptr, "What the microphone hears", nullptr,
     "input",
     {{"silence", "Silence"},
      {"blow", "Blow Noise"},
      {"noise", "White Noise"},
      {"microphone", "Microphone"},
      {nullptr, nullptr}},
     "silence"},
    {"melonds_mic_input_active", "Microphone button", nullptr, "When the microphone is live",
     nullptr, "input",
     {{"hold", "Hold"}, {"toggle", "Toggle"}, {"always", "Always"}, {nullptr, nullptr}}, "hold"},
    {"melonds_show_mic_state", "Show microphone state", nullptr, nullptr, nullptr, "screen",
     {{"enabled", "Enabled"}, {"disabled", "Disabled"}, {nullptr, nullptr}}, "enabled"},
    // The GBA slot's device. A stand-in for how a melonDS DS might spell it,
    // not copied from one: the frontend finds it by what it offers rather
    // than by name, and this is here to prove that it does.
    {"melonds_slot2_device", "Slot-2 device", nullptr, nullptr, nullptr, "system",
     {{"none", "None"}, {"rumble-pak", "Rumble Pak"}, {"memory-expansion", "Memory Expansion"},
      {nullptr, nullptr}},
     "none"},
    {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, {{nullptr, nullptr}}, nullptr},
};

// The same 3DS core options as Azahar spells them, which is not how Citra
// spells them: the layouts are identifiers rather than sentences, the
// resolution scale is a bare number, and the two touchscreen options do not
// exist at all. Taken from what a real Azahar build reported when it refused
// the settings written for Citra, so a test can prove the frontend copes with
// either core rather than only the one this mock happens to imitate.
//
// Selected by MOCK_CORE_AZAHAR_OPTIONS; everything else about the mock is
// unchanged, since from the frontend's side that is the only difference.
const retro_core_option_v2_definition kAzaharOptions[] = {
    {"citra_layout_option", "Screen layout", nullptr, "How the two screens are arranged", nullptr,
     "screen",
     {{"default", nullptr},
      {"single_screen", nullptr},
      {"large_screen", nullptr},
      {"side_by_side", nullptr},
      {nullptr, nullptr}},
     "default"},
    {"citra_swap_screen", "Prominent 3DS screen", nullptr, nullptr, nullptr, "screen",
     {{"Top", nullptr}, {"Bottom", nullptr}, {nullptr, nullptr}}, "Top"},
    {"citra_analog_function", "Right Analog Function", nullptr, nullptr, nullptr, "input",
     {{"c_stick_and_touchscreen", nullptr},
      {"touchscreen_pointer", nullptr},
      {"c_stick", nullptr},
      {nullptr, nullptr}},
     "c_stick_and_touchscreen"},
    {"citra_resolution_factor", "Resolution scale factor", nullptr, nullptr, nullptr, "video",
     {{"1", nullptr},
      {"2", nullptr},
      {"3", nullptr},
      {"4", nullptr},
      {"5", nullptr},
      {"6", nullptr},
      {"7", nullptr},
      {"8", nullptr},
      {"9", nullptr},
      {"10", nullptr},
      {nullptr, nullptr}},
     "1"},
    // Copied from Azahar's own option table.
    {"citra_custom_textures", "Custom Textures", nullptr, nullptr, nullptr, "graphics",
     {{"enabled", "Enabled"}, {"disabled", "Disabled"}, {nullptr, nullptr}}, "disabled"},
    {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, {{nullptr, nullptr}}, nullptr},
};

// The DS options as libretro's own melonDS (0.9.3, the core a Switch build
// links in) declares them, copied from what a real one listed on a Switch:
// one screen layout rather than melonDS DS's numbered ones, the renderer as an
// on/off switch, capitalised touch modes, and no cursor, microphone-button or
// render-mode options at all.
//
// Selected by MOCK_CORE_LEGACY_MELONDS_OPTIONS.
const retro_core_option_v2_definition kLegacyMelonDsOptions[] = {
    {"melonds_screen_layout", "Screen Layout", nullptr, nullptr, nullptr, "screen",
     {{"Top/Bottom", nullptr},
      {"Bottom/Top", nullptr},
      {"Left/Right", nullptr},
      {"Right/Left", nullptr},
      {"Top Only", nullptr},
      {"Bottom Only", nullptr},
      {"Hybrid Top", nullptr},
      {"Hybrid Bottom", nullptr},
      {nullptr, nullptr}},
     "Top/Bottom"},
    {"melonds_screen_gap", "Screen Gap", nullptr, nullptr, nullptr, "screen",
     {{"0", nullptr}, {"1", nullptr}, {"2", nullptr}, {nullptr, nullptr}}, "0"},
    {"melonds_opengl_renderer", "OpenGL Renderer (Restart)", nullptr, nullptr, nullptr, "video",
     {{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
    {"melonds_threaded_renderer", "Threaded Software Renderer", nullptr, nullptr, nullptr,
     "video", {{"disabled", nullptr}, {"enabled", nullptr}, {nullptr, nullptr}}, "disabled"},
    {"melonds_touch_mode", "Touch mode", nullptr, nullptr, nullptr, "input",
     {{"Mouse", nullptr},
      {"Touch", nullptr},
      {"Joystick", nullptr},
      {"disabled", nullptr},
      {nullptr, nullptr}},
     "Mouse"},
    {"melonds_mic_input", "Microphone Input", nullptr, nullptr, nullptr, "input",
     {{"Blow Noise", nullptr}, {"White Noise", nullptr}, {nullptr, nullptr}}, "Blow Noise"},
    {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, {{nullptr, nullptr}}, nullptr},
};

bool speaks_legacy_melonds() {
    const char* set = std::getenv("MOCK_CORE_LEGACY_MELONDS_OPTIONS");
    return !kIsThreeDs && set != nullptr && set[0] != '\0' && set[0] != '0';
}

bool speaks_azahar() {
    const char* set = std::getenv("MOCK_CORE_AZAHAR_OPTIONS");
    return kIsThreeDs && set != nullptr && set[0] != '\0' && set[0] != '0';
}

const retro_core_option_v2_category kCategories[] = {
    {"screen", "Screen", nullptr},
    {"video", "Video", nullptr},
    {"input", "Input", nullptr},
    {nullptr, nullptr, nullptr},
};

std::string read_variable(const char* key) {
    if (g_environment == nullptr) return std::string();
    retro_variable variable {};
    variable.key = key;
    variable.value = nullptr;
    if (!g_environment(RETRO_ENVIRONMENT_GET_VARIABLE, &variable) || variable.value == nullptr) {
        return std::string();
    }
    return std::string(variable.value);
}

// Reads citra_resolution_factor and returns whether it changed. Parsed the way
// both cores parse it: the leading number, whether or not an 'x' follows it.
bool refresh_render_scale() {
    const std::string value = read_variable("citra_resolution_factor");
    int scale = std::atoi(value.c_str());
    if (scale < 1 || scale > kMaxRenderScale) scale = 1;
    if (scale == g_render_scale) return false;
    g_render_scale = scale;
    return true;
}

// What Citra does when its resolution changes mid-game: it hands the frontend a
// whole new av_info, with the maximum pulled down to the new base, and draws at
// that size from the very next frame.
void announce_geometry() {
    if (g_environment == nullptr) return;
    struct retro_system_av_info info {};
    info.geometry.base_width = kFrameWidth * g_render_scale;
    info.geometry.base_height = kFrameHeight * g_render_scale;
    info.geometry.max_width = info.geometry.base_width;
    info.geometry.max_height = info.geometry.base_height;
    info.geometry.aspect_ratio =
        static_cast<float>(info.geometry.base_width) / static_cast<float>(info.geometry.base_height);
    info.timing.fps = 59.8261;
    info.timing.sample_rate = 32823.6;
    g_environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);
}

inline uint32_t pack(uint8_t r, uint8_t g, uint8_t b) {
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}

void fill_rect(int x, int y, int w, int h, uint32_t color) {
    for (int row = y; row < y + h; ++row) {
        if (row < 0 || row >= static_cast<int>(kFrameHeight)) continue;
        for (int column = x; column < x + w; ++column) {
            if (column < 0 || column >= static_cast<int>(kFrameWidth)) continue;
            g_framebuffer[static_cast<unsigned>(row) * kFrameWidth + column] = color;
        }
    }
}

// The top screen: cool blues, diagonal stripes, a bar that sweeps with time.
void draw_top_screen() {
    for (unsigned y = 0; y < kTopHeight; ++y) {
        for (unsigned x = 0; x < kTopWidth; ++x) {
            const bool stripe = ((x + y) / 16) % 2 == 0;
            const uint8_t blue = static_cast<uint8_t>(120 + (y * 100) / kTopHeight);
            g_framebuffer[y * kFrameWidth + kTopX + x] =
                stripe ? pack(20, 40, blue) : pack(10, 20, static_cast<uint8_t>(blue / 2));
        }
    }
    // A red border makes it obvious if the crop takes rows from the wrong half.
    const int x0 = static_cast<int>(kTopX);
    fill_rect(x0, 0, kTopWidth, 3, pack(230, 60, 60));
    fill_rect(x0, static_cast<int>(kTopHeight) - 3, kTopWidth, 3, pack(230, 60, 60));
    fill_rect(x0, 0, 3, kTopHeight, pack(230, 60, 60));
    fill_rect(x0 + static_cast<int>(kTopWidth) - 3, 0, 3, kTopHeight, pack(230, 60, 60));

    const int bar_x = x0 + static_cast<int>((g_frame_counter * 2) % (kTopWidth - 24));
    fill_rect(bar_x, 20, 24, 24, pack(255, 255, 255));

    if (!g_layout_option_honoured) {
        // Loud failure state: the frontend did not pin the layout option.
        fill_rect(x0, 60, kTopWidth, 40, pack(255, 0, 255));
    }

    // Visible proof that save data survived a restart.
    if (g_save_was_loaded) {
        fill_rect(x0, 60, kTopWidth, 72, pack(255, 140, 0));
    }
}

// The bottom screen: warm greens, a checkerboard, and a crosshair at the touch
// point so touch mapping can be checked by eye.
void draw_bottom_screen() {
    const unsigned base = kTopHeight;
    for (unsigned y = 0; y < kBottomHeight; ++y) {
        for (unsigned x = 0; x < kBottomWidth; ++x) {
            const bool check = ((x / 16) + (y / 16)) % 2 == 0;
            g_framebuffer[(base + y) * kFrameWidth + kBottomX + x] =
                check ? pack(30, 90, 40) : pack(15, 55, 25);
        }
    }
    const int x0 = static_cast<int>(kBottomX);
    fill_rect(x0, static_cast<int>(base), kBottomWidth, 3, pack(60, 220, 220));
    fill_rect(x0, static_cast<int>(base + kBottomHeight) - 3, kBottomWidth, 3, pack(60, 220, 220));
    fill_rect(x0, static_cast<int>(base), 3, kBottomHeight, pack(60, 220, 220));
    fill_rect(x0 + static_cast<int>(kBottomWidth) - 3, static_cast<int>(base), 3, kBottomHeight,
              pack(60, 220, 220));

    if (g_input_state == nullptr) {
        return;
    }
    SeenTouch now;
    now.pressed = g_input_state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED);
    // libretro pointer coordinates span the whole framebuffer, exactly as the
    // real core reads them.
    now.x = g_input_state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
    now.y = g_input_state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
    const SeenTouch drawn = game_lags() ? g_touch_seen : now;
    g_touch_seen = now;
    if (drawn.pressed == 0) {
        return;
    }
    const int16_t pointer_x = drawn.x;
    const int16_t pointer_y = drawn.y;
    const int frame_x = static_cast<int>((pointer_x + 32767.0f) / 65534.0f * kFrameWidth);
    const int frame_y = static_cast<int>((pointer_y + 32767.0f) / 65534.0f * kFrameHeight);

    fill_rect(frame_x - 12, frame_y - 2, 24, 4, pack(255, 240, 80));
    fill_rect(frame_x - 2, frame_y - 12, 4, 24, pack(255, 240, 80));
}

void draw_button_indicators() {
    if (g_input_state == nullptr) return;
    const struct {
        unsigned id;
        int x;
    } kIndicators[] = {
        {RETRO_DEVICE_ID_JOYPAD_UP, 8},     {RETRO_DEVICE_ID_JOYPAD_DOWN, 28},
        {RETRO_DEVICE_ID_JOYPAD_LEFT, 48},  {RETRO_DEVICE_ID_JOYPAD_RIGHT, 68},
        {RETRO_DEVICE_ID_JOYPAD_A, 96},     {RETRO_DEVICE_ID_JOYPAD_B, 116},
        {RETRO_DEVICE_ID_JOYPAD_X, 136},    {RETRO_DEVICE_ID_JOYPAD_Y, 156},
        {RETRO_DEVICE_ID_JOYPAD_L, 184},    {RETRO_DEVICE_ID_JOYPAD_R, 204},
        {RETRO_DEVICE_ID_JOYPAD_START, 224}, {RETRO_DEVICE_ID_JOYPAD_SELECT, 240},
    };
    for (const auto& indicator : kIndicators) {
        const bool down = g_input_state(0, RETRO_DEVICE_JOYPAD, 0, indicator.id) != 0;
        fill_rect(static_cast<int>(kTopX) + indicator.x, static_cast<int>(kTopHeight) - 24, 14, 14,
                  down ? pack(255, 255, 120) : pack(50, 50, 60));
    }
    // A row above for the second shoulders and the stick presses, which a DS
    // core gives jobs of its own -- see MOCK_CORE_MIC_ON_L2.
    const struct {
        unsigned id;
        int x;
    } kExtraIndicators[] = {
        {RETRO_DEVICE_ID_JOYPAD_L2, 8},
        {RETRO_DEVICE_ID_JOYPAD_R2, 28},
        {RETRO_DEVICE_ID_JOYPAD_L3, 48},
        {RETRO_DEVICE_ID_JOYPAD_R3, 68},
    };
    for (const auto& indicator : kExtraIndicators) {
        const bool down = g_input_state(0, RETRO_DEVICE_JOYPAD, 0, indicator.id) != 0;
        fill_rect(static_cast<int>(kTopX) + indicator.x, static_cast<int>(kTopHeight) - 44, 14, 14,
                  down ? pack(255, 255, 120) : pack(50, 50, 60));
    }
}

// melonDS DS up to 1.2 put the microphone on L2 and the DS's lid on L3, and
// said so in its input descriptors; from 1.3 the microphone is L3. Set, the
// mock speaks the older one.
bool mic_on_l2() {
    const char* set = std::getenv("MOCK_CORE_MIC_ON_L2");
    return !kIsThreeDs && set != nullptr && set[0] != '\0' && set[0] != '0';
}

}  // namespace

extern "C" {

RETRO_API unsigned retro_api_version(void) { return RETRO_API_VERSION; }

RETRO_API void retro_set_environment(retro_environment_t callback) {
    g_environment = callback;

    bool no_game = false;
    callback(RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME, &no_game);

    unsigned options_version = 0;
    if (callback(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &options_version) &&
        options_version >= 2) {
        retro_core_options_v2 options {};
        options.categories = const_cast<retro_core_option_v2_category*>(kCategories);
        options.definitions = const_cast<retro_core_option_v2_definition*>(
            speaks_azahar()           ? kAzaharOptions
            : speaks_legacy_melonds() ? kLegacyMelonDsOptions
                                      : kOptions);
        callback(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options);
    }

    if (mic_on_l2()) {
        static const retro_input_descriptor kDescriptors[] = {
            {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "A"},
            {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L2, "Microphone"},
            {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2, "Next Screen Layout"},
            {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3, "Close Lid"},
            {0, 0, 0, 0, nullptr},
        };
        callback(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, const_cast<retro_input_descriptor*>(kDescriptors));
    }

    // Stands in for a 3DS's swkbd asking to actually receive what is typed,
    // rather than falling back to a default the moment it opens.
    retro_keyboard_callback keyboard {};
    keyboard.callback = mock_keyboard_event;
    callback(RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK, &keyboard);
}

RETRO_API void retro_set_video_refresh(retro_video_refresh_t callback) { g_video_refresh = callback; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t) {}
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t callback) {
    g_audio_batch = callback;
}
RETRO_API void retro_set_input_poll(retro_input_poll_t callback) { g_input_poll = callback; }
RETRO_API void retro_set_input_state(retro_input_state_t callback) { g_input_state = callback; }

RETRO_API void retro_init(void) {
    g_microphone=nullptr; g_microphone_interface={}; g_mic_contract=false;
    const char* mic_test=std::getenv("MOCK_CORE_REAL_MIC");
    if(mic_test && *mic_test) {
        g_microphone_interface.interface_version=RETRO_MICROPHONE_INTERFACE_VERSION;
        if(g_environment(RETRO_ENVIRONMENT_GET_MICROPHONE_INTERFACE,&g_microphone_interface)) {
            retro_microphone_params params{16000};
            g_microphone=g_microphone_interface.open_mic(&params);
            retro_microphone_params actual{}; int16_t inactive=0;
            g_mic_contract=g_microphone && !g_microphone_interface.get_mic_state(g_microphone) &&
                g_microphone_interface.get_params(g_microphone,&actual) && actual.rate==16000 &&
                g_microphone_interface.read_mic(g_microphone,&inactive,1)<0 &&
                g_microphone_interface.set_mic_state(g_microphone,true) &&
                g_microphone_interface.get_mic_state(g_microphone);
        }
    }
    std::memset(g_framebuffer, 0, sizeof(g_framebuffer));
    std::memset(g_silence, 0, sizeof(g_silence));
    std::memset(g_save_ram, 0, sizeof(g_save_ram));
    g_frame_counter = 0;
    g_touch_seen = SeenTouch();
    g_save_was_loaded = false;
    g_asked_for_rumble = false;
    g_rumble = {};
}

RETRO_API void retro_deinit(void) {
    if(g_microphone) { g_microphone_interface.close_mic(g_microphone); g_microphone=nullptr; }
}

RETRO_API void retro_get_system_info(struct retro_system_info* info) {
    std::memset(info, 0, sizeof(*info));
    info->library_name = "Mock DS";
    info->library_version = "1.0";
    info->valid_extensions = "nds";
    info->need_fullpath = false;
    info->block_extract = false;
}

RETRO_API void retro_get_system_av_info(struct retro_system_av_info* info) {
    std::memset(info, 0, sizeof(*info));
    info->geometry.base_width = kFrameWidth * g_render_scale;
    info->geometry.base_height = kFrameHeight * g_render_scale;
    // Citra declares a maximum ten times its base, because that is its largest
    // resolution multiplier, while still rendering at the base size until the
    // player asks for more. The frontend sizes the core's framebuffer from the
    // maximum, so on the GPU path the picture occupies a small corner of a much
    // larger buffer -- and anything that assumed the two matched breaks there.
    info->geometry.max_width = kFrameWidth * (kUsesHwRender ? 10 : 1);
    info->geometry.max_height = kFrameHeight * (kUsesHwRender ? 10 : 1);
    info->geometry.aspect_ratio = 0.0f;
    info->timing.fps = 59.8261;
    info->timing.sample_rate = 32823.6;
}

RETRO_API void retro_set_controller_port_device(unsigned, unsigned) {}
RETRO_API void retro_reset(void) {
    g_frame_counter = 0;
    g_touch_seen = SeenTouch();
}

RETRO_API bool retro_load_game(const struct retro_game_info*) {
    g_ran_since_load = false;
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    if (g_environment != nullptr &&
        !g_environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
        return false;
    }
    if (kUsesHwRender) {
        const char* nothing = std::getenv("MOCK_CORE_PRESENT_NOTHING");
        g_present_nothing = nothing != nullptr && nothing[0] != '\0' && nothing[0] != '0';

        // Exactly what Citra asks for, and in the same order: a 3.3 core
        // profile, bottom-left origin, no cached context. A frontend that
        // refuses gets the same "cannot load" a real 3DS core would give.
        g_hw_render.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
        g_hw_render.version_major = 3;
        g_hw_render.version_minor = 3;
        g_hw_render.context_reset = hw_context_reset;
        g_hw_render.context_destroy = hw_context_destroy;
        g_hw_render.depth = true;
        g_hw_render.stencil = false;
        g_hw_render.bottom_left_origin = true;
        if (g_environment == nullptr ||
            !g_environment(RETRO_ENVIRONMENT_SET_HW_RENDER, &g_hw_render)) {
            return false;
        }
    }

    // Report whether the frontend actually pinned the layout we depend on, in
    // whichever core's language this build speaks.
    if (kIsThreeDs) {
        // Every option the frontend depends on, not just the layout: touch is
        // ignored outright unless citra_touch_touchscreen is turned on, and the
        // split lands on the wrong screen if the prominent one is swapped.
        const std::string layout = read_variable("citra_layout_option");
        // Azahar has no touchscreen option to set and always takes the
        // pointer, so requiring one here would fail a core that is behaving.
        const bool touch_ok =
            speaks_azahar() || read_variable("citra_touch_touchscreen") == "enabled";
        g_layout_option_honoured = (layout == "Default Top-Bottom Screen" || layout == "default") &&
                                   read_variable("citra_swap_screen") == "Top" && touch_ok;
    } else if (speaks_legacy_melonds()) {
        g_layout_option_honoured = read_variable("melonds_screen_layout") == "Top/Bottom" &&
                                   read_variable("melonds_screen_gap") == "0" &&
                                   read_variable("melonds_touch_mode") == "Touch" &&
                                   read_variable("melonds_opengl_renderer") == "disabled";
    } else {
        g_layout_option_honoured = (read_variable("melonds_screen_layout1") == "top-bottom") &&
                                   (read_variable("melonds_number_of_screen_layouts") == "1") &&
                                   (read_variable("melonds_screen_gap") == "0");
    }
    if (kUsesHwRender) {
        // Before the frontend asks for the av_info, so the first frame is
        // already the size the player asked for.
        refresh_render_scale();
    }
    return true;
}

RETRO_API void retro_unload_game(void) {}

// What a core is entitled to assume when retro_run begins. A real core tracks
// GL state in a shadow object that starts at OpenGL's defaults and only issues
// the calls where its belief differs -- so anything the frontend leaves
// switched on is invisible to it and never gets switched off. Blending is the
// one that hurts: left enabled with a SRC_ALPHA function, it quietly discards
// everything the core draws that has no alpha of its own.
void check_frontend_left_default_gl_state() {
    if (!kUsesHwRender || !g_hw_ready || gl_IsEnabled == nullptr) return;
    if (g_state_checked) return;
    g_state_checked = true;

    const struct {
        GLenum_ cap;
        const char* name;
        bool expected;
    } kExpected[] = {
        {kGlBlend, "GL_BLEND", false},
        {kGlDepthTest, "GL_DEPTH_TEST", false},
        {kGlScissorTest, "GL_SCISSOR_TEST", false},
        {kGlCullFace, "GL_CULL_FACE", false},
        {kGlStencilTest, "GL_STENCIL_TEST", false},
    };
    std::string wrong;
    for (const auto& entry : kExpected) {
        const bool actual = gl_IsEnabled(entry.cap) != 0;
        if (actual != entry.expected) {
            if (!wrong.empty()) wrong += ", ";
            wrong += entry.name;
        }
    }
    if (!wrong.empty() && g_environment != nullptr) {
        static char text[128];
        std::snprintf(text, sizeof(text), "frontend left non-default GL state: %s", wrong.c_str());
        struct retro_message message = {text, 300};
        g_environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
    }
}

RETRO_API void retro_run(void) {
    if(g_microphone && g_mic_contract) {
        int16_t samples[32]={}; int count=g_microphone_interface.read_mic(g_microphone,samples,32);
        if(count==32 && samples[0]==1234) {
            struct retro_message message={"microphone: real samples at requested rate",30};
            g_environment(RETRO_ENVIRONMENT_SET_MESSAGE,&message);
        }
    }
    // And, like melonDS DS ("Layout 1/1"), a notice on the first frame -- which
    // is only ever a notice, and must not be taken for anything worse.
    if (!g_ran_since_load && g_environment != nullptr) {
        static char started[] = "mock core started";
        struct retro_message message = {started, 60};
        g_environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
    }
    g_ran_since_load = true;
    if (g_input_poll != nullptr) {
        g_input_poll();
    }
    // Options can change while the game runs; the resolution is the one that
    // changes the size of what comes out.
    bool options_changed = false;
    if (g_environment != nullptr &&
        g_environment(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &options_changed) && options_changed &&
        kUsesHwRender && refresh_render_scale()) {
        announce_geometry();
    }
    check_frontend_left_default_gl_state();

    // On the first frame, report whether the frontend restored a save. The
    // frontend must have copied the file into this buffer before now.
    if (g_frame_counter == 0) {
        g_save_was_loaded = std::memcmp(g_save_ram, kSaveMagic, sizeof(kSaveMagic)) == 0;
    }
    // Then dirty the buffer, so there is something for the frontend to write.
    std::memcpy(g_save_ram, kSaveMagic, sizeof(kSaveMagic));
    g_save_ram[4] = static_cast<uint8_t>(g_frame_counter & 0xffu);
    // Report the circle pad back, so a test can see whether the frontend's
    // analog plumbing reached the core at all. A 3DS is played with this stick;
    // a core that never receives it cannot be walked around in.
    if (g_input_state != nullptr && g_environment != nullptr) {
        const int16_t circle_x = g_input_state(0, RETRO_DEVICE_ANALOG,
                                               RETRO_DEVICE_INDEX_ANALOG_LEFT,
                                               RETRO_DEVICE_ID_ANALOG_X);
        const int16_t circle_y = g_input_state(0, RETRO_DEVICE_ANALOG,
                                               RETRO_DEVICE_INDEX_ANALOG_LEFT,
                                               RETRO_DEVICE_ID_ANALOG_Y);
        if (circle_x != g_reported_circle_x || circle_y != g_reported_circle_y) {
            g_reported_circle_x = circle_x;
            g_reported_circle_y = circle_y;
            static char text[64];
            std::snprintf(text, sizeof(text), "circle %d,%d", circle_x, circle_y);
            struct retro_message message = {text, 60};
            g_environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
        }
        // And the sensors, which a 3DS has and a DS does not. Asked for once,
        // the way a real core does it, then read every frame and reported --
        // so a test can see whether a companion's gyroscope actually reaches
        // the core rather than only reaching the frontend.
        if (!g_asked_for_sensors) {
            g_asked_for_sensors = true;
            struct retro_sensor_interface sensors = {};
            if (g_environment(RETRO_ENVIRONMENT_GET_SENSOR_INTERFACE, &sensors) &&
                sensors.set_sensor_state != nullptr && sensors.get_sensor_input != nullptr) {
                g_sensors = sensors;
                g_sensors.set_sensor_state(0, RETRO_SENSOR_ACCELEROMETER_ENABLE, 60);
                g_sensors.set_sensor_state(0, RETRO_SENSOR_GYROSCOPE_ENABLE, 60);
            }
        }
        if (g_sensors.get_sensor_input != nullptr) {
            const float gyro_x = g_sensors.get_sensor_input(0, RETRO_SENSOR_GYROSCOPE_X);
            const float accel_y = g_sensors.get_sensor_input(0, RETRO_SENSOR_ACCELEROMETER_Y);
            if (gyro_x != g_reported_gyro_x || accel_y != g_reported_accel_y) {
                g_reported_gyro_x = gyro_x;
                g_reported_accel_y = accel_y;
                static char text[96];
                // Thousandths, so the comparison in the test is over integers
                // rather than over whatever the last bit of a float does.
                std::snprintf(text, sizeof(text), "motion gyro_x=%d accel_y=%d",
                              (int)(gyro_x * 1000.0f + (gyro_x < 0 ? -0.5f : 0.5f)),
                              (int)(accel_y * 1000.0f + (accel_y < 0 ? -0.5f : 0.5f)));
                struct retro_message message = {text, 60};
                g_environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
            }
        }
        // Same idea, for the right stick -- a Circle Pad Pro or New 3DS's
        // C-Stick.
        const int16_t c_stick_x = g_input_state(0, RETRO_DEVICE_ANALOG,
                                                RETRO_DEVICE_INDEX_ANALOG_RIGHT,
                                                RETRO_DEVICE_ID_ANALOG_X);
        const int16_t c_stick_y = g_input_state(0, RETRO_DEVICE_ANALOG,
                                                RETRO_DEVICE_INDEX_ANALOG_RIGHT,
                                                RETRO_DEVICE_ID_ANALOG_Y);
        if (c_stick_x != g_reported_c_stick_x || c_stick_y != g_reported_c_stick_y) {
            g_reported_c_stick_x = c_stick_x;
            g_reported_c_stick_y = c_stick_y;
            static char text[64];
            std::snprintf(text, sizeof(text), "c_stick %d,%d", c_stick_x, c_stick_y);
            struct retro_message message = {text, 60};
            g_environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
        }
    }

    if (!kUsesHwRender && g_environment != nullptr && g_input_state != nullptr) {
        if (!g_asked_for_rumble) {
            g_asked_for_rumble = true;
            if (!g_environment(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &g_rumble)) {
                g_rumble.set_rumble_state = nullptr;
            }
        }
        if (g_rumble.set_rumble_state != nullptr) {
            const bool pak = read_variable("melonds_slot2_device") == "rumble-pak";
            const bool hit = g_input_state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A) != 0;
            g_rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, pak && hit ? 0xFFFF : 0);
        }
    }
    draw_top_screen();
    draw_bottom_screen();
    draw_button_indicators();
    ++g_frame_counter;

    if (g_video_refresh != nullptr) {
        if (kUsesHwRender) {
            present_through_gpu();
            g_video_refresh(RETRO_HW_FRAME_BUFFER_VALID, kFrameWidth * g_render_scale,
                            kFrameHeight * g_render_scale, 0);
        } else {
            g_video_refresh(g_framebuffer, kFrameWidth, kFrameHeight,
                            kFrameWidth * sizeof(uint32_t));
        }
    }
    if (g_audio_batch != nullptr) {
        g_audio_batch(g_silence, 548);
    }
}

// The rest of the libretro surface, present so the frontend's symbol lookup
// succeeds; none of it is exercised by V1.
RETRO_API unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
RETRO_API void* retro_get_memory_data(unsigned type) {
    return type == RETRO_MEMORY_SAVE_RAM ? g_save_ram : nullptr;
}
RETRO_API size_t retro_get_memory_size(unsigned type) {
    return type == RETRO_MEMORY_SAVE_RAM ? kSaveRamSize : 0;
}
// Save states: the whole of this console is its frame counter, behind a tag
// so a state from anything else is refused the way a real core refuses one.
constexpr char kStateTag[4] = {'M', 'O', 'C', 'K'};
RETRO_API size_t retro_serialize_size(void) {
    return sizeof(kStateTag) + sizeof(g_frame_counter) + sizeof(g_touch_seen);
}
RETRO_API bool retro_serialize(void* data, size_t size) {
    if (size < retro_serialize_size()) return false;
    auto* out = static_cast<uint8_t*>(data);
    std::memcpy(out, kStateTag, sizeof(kStateTag));
    std::memcpy(out + sizeof(kStateTag), &g_frame_counter, sizeof(g_frame_counter));
    std::memcpy(out + sizeof(kStateTag) + sizeof(g_frame_counter), &g_touch_seen,
                sizeof(g_touch_seen));
    return true;
}
RETRO_API bool retro_unserialize(const void* data, size_t size) {
    if (!g_ran_since_load) return false;  // see g_ran_since_load
    if (size != retro_serialize_size() || std::memcmp(data, kStateTag, sizeof(kStateTag)) != 0) {
        return false;
    }
    const auto* in = static_cast<const uint8_t*>(data);
    std::memcpy(&g_frame_counter, in + sizeof(kStateTag), sizeof(g_frame_counter));
    std::memcpy(&g_touch_seen, in + sizeof(kStateTag) + sizeof(g_frame_counter),
                sizeof(g_touch_seen));
    return true;
}
RETRO_API void retro_cheat_reset(void) {}
RETRO_API void retro_cheat_set(unsigned, bool, const char*) {}
RETRO_API bool retro_load_game_special(unsigned, const struct retro_game_info*, size_t) {
    return false;
}

}  // extern "C"
