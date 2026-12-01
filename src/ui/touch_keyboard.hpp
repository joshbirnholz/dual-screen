#pragma once
#include <memory>
#include "ui/menu_page.hpp"
#include "render/quad_renderer.hpp"

namespace ds {
// Policy is deliberately outside the reusable keyboard. Only App's real-WUP
// host path enables it today; render=true only while drawing that pad's overlay.
void set_hosted_keyboard_enabled(bool enabled);
bool hosted_keyboard_enabled();
class ButtonGlyphSheet;
void set_hosted_keyboard_rendering(bool rendering,const ButtonGlyphSheet* glyphs=nullptr);
bool hosted_keyboard_rendering();
bool hosted_keyboard_open();
bool hosted_keyboard_supported();
struct TouchKeyboardResult { bool done=false, cancelled=false; };
class TouchKeyboard : public MenuPage {
public:
    TouchKeyboard(const std::string& initial, std::size_t maximum);
    ~TouchKeyboard();
    std::string text() const;
    void set_text(const std::string& value);
    TouchKeyboardResult update(const std::vector<UiAction>& actions, const std::vector<PointerEvent>& pointers,
                               const std::string& typed, int backspaces, float width, float height);
    TouchKeyboardResult activate(int entry);
    void render(QuadRenderer& quads, TextRenderer& text, const std::string& title, float width, float height);
    bool scroll(const std::vector<PointerEvent>&, float, float) override { return false; }
    int entry_at(float x,float y,float width,float height) const override;
    bool off_popup(float,float,float,float) const override { return false; }
    std::vector<float> scroll_state(float,float) const override { return {}; }
    void set_scroll_state(const std::vector<float>&,float,float) override {}
    PixelRect entry_rect(int entry,float width,float height) const;
    std::string key_label(int entry) const;
    int focus() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
