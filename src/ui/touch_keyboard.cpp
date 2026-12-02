#include "ui/touch_keyboard.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include "ui/ui_theme.hpp"
#include "ui/text_entry.hpp"
#include "ui/control_guide.hpp"
#include <chrono>
#include "audio/ui_sounds.hpp"
#include "ui/ui_icons.hpp"
#ifdef DS_HOSTED_KEYBOARD
#include <lvgl.h>
#endif

namespace ds {
namespace {
bool enabled=false, rendering=false;
unsigned active=0;
const ButtonGlyphSheet* glyphs=nullptr;
// The last thing a keyboard did that earns a sound, for App to play: see
// take_hosted_keyboard_sound().
std::optional<HostedKeyboardSound> pending_sound;
void earn(UiSound sound,UiAction direction=UiAction::Up) { if(enabled) pending_sound=HostedKeyboardSound{sound,direction}; }
// Every map has the same 48 keys: four rows of 11, then the bottom row's
// accents, Shift, symbols and Space.
constexpr int kKeys=48;
constexpr int kAccentsKey=2+44, kShiftKey=2+45, kSymbolsKey=2+46, kSpaceKey=2+47;
struct Placement {
    float scale,x,y;
    PixelRect rect(float rx,float ry,float w,float h) const { return {x+rx*scale,y+ry*scale,w*scale,h*scale}; }
};
Placement placement(float w,float h) { float s=std::min(w/854.f,h/480.f); return {s,(w-854*s)/2,(h-480*s)/2}; }
constexpr float key_gap=2.f;
// A shared 11-column, five-row grid keeps wide keys aligned. LVGL's
// weighted-width calculation otherwise gives short bottom-row keys a
// different unit width because that row contains fewer inter-key gaps.
PixelRect grid_rect(int column,int row,int columns=1,int rows=1) {
    const float top=std::round(row*213.f/5.f);
    const float bottom=std::round((row+rows)*213.f/5.f)-key_gap;
    return {36.f+column*64.f,223.f+top,columns*64.f-key_gap,bottom-top};
}
#ifdef DS_HOSTED_KEYBOARD
Color key_ink(const Color& fill) {
    const auto linear=[](float c) { return c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f); };
    const float luminance=.2126f*linear(fill.r)+.7152f*linear(fill.g)+.0722f*linear(fill.b);
    return luminance>.179f?Color{0,0,0,1}:Color{1,1,1,1};
}
#endif

}
void set_hosted_keyboard_enabled(bool on) { enabled=on && hosted_keyboard_supported(); }
bool hosted_keyboard_enabled() { return enabled; }
void set_hosted_keyboard_rendering(bool on,const ButtonGlyphSheet* sheet) { rendering=on; glyphs=sheet; }
bool hosted_keyboard_rendering() { return rendering; }
bool hosted_keyboard_open() { return enabled && active!=0; }
std::optional<HostedKeyboardSound> take_hosted_keyboard_sound() { auto sound=pending_sound; pending_sound.reset(); return sound; }
bool hosted_keyboard_supported() {
#ifdef DS_HOSTED_KEYBOARD
    return true;
#else
    return false;
#endif
}
struct TouchKeyboard::Impl {
    int focus=2;
    bool done=false,cancelled=false;
    std::size_t maximum=0;
    // Every field is one line today: Return has nothing to add to one, so
    // it is shown but not available, and OK is what confirms.
    bool multiline=false;
    TouchKeyboardPage page=TouchKeyboardPage::Letters;
    TouchKeyboardShift shift=TouchKeyboardShift::Off;
    std::vector<GuideHit> guide_hits;
    Texture icons; bool icons_tried=false;
    // A direction that moved nothing, and when, so a held one bumps once.
    std::optional<UiAction> blocked;
    std::chrono::steady_clock::time_point blocked_at{};
#ifdef DS_HOSTED_KEYBOARD
    lv_obj_t *screen=nullptr,*keyboard=nullptr,*field=nullptr;
    void layout() const { lv_obj_update_layout(keyboard); }
    void apply_mode() {
        const bool upper=shift!=TouchKeyboardShift::Off;
        lv_keyboard_set_mode(keyboard,page==TouchKeyboardPage::Symbols?LV_KEYBOARD_MODE_SPECIAL:
            page==TouchKeyboardPage::Accents?(upper?LV_KEYBOARD_MODE_USER_2:LV_KEYBOARD_MODE_USER_1):
            (upper?LV_KEYBOARD_MODE_TEXT_UPPER:LV_KEYBOARD_MODE_TEXT_LOWER));
        layout();
    }
    static void event(lv_event_t* event) {
        auto* self=static_cast<Impl*>(lv_event_get_user_data(event));
        if(lv_event_get_code(event)==LV_EVENT_READY) self->done=true;
        if(lv_event_get_code(event)==LV_EVENT_CANCEL) self->cancelled=true;
    }
#endif
};
#ifdef DS_HOSTED_KEYBOARD
namespace {
// Switch's five-row layout. LVGL supplies map switching and text editing;
// the right-hand action column is drawn beside the button matrix.
const char* const lower[]={
 "1","2","3","4","5","6","7","8","9","0","-","\n",
 "q","w","e","r","t","y","u","i","o","p","/","\n",
 "a","s","d","f","g","h","j","k","l",":","'","\n",
 "z","x","c","v","b","n","m",",",".","?","!","\n",
 "ENG","SHIFT","1#"," ",""};
const char* const upper[]={
 "1","2","3","4","5","6","7","8","9","0","-","\n",
 "Q","W","E","R","T","Y","U","I","O","P","/","\n",
 "A","S","D","F","G","H","J","K","L",":","'","\n",
 "Z","X","C","V","B","N","M",",",".","?","!","\n",
 "ENG","SHIFT","1#"," ",""};
const char* const symbols[]={
 "1","2","3","4","5","6","7","8","9","0","=","\n",
 "@","#","$","%","&","*","(",")","[","]","+","\n",
 "~","`","_","-","/","\\","|","{","}",":",";","\n",
 "€","£","¥","¢","°","©","®","<",">","?","!","\n",
 "ENG","SHIFT","1#"," ",""};
const char* const accents[]={
 "à","á","â","ä","æ","ã","å","ā","ç","ć","č","\n",
 "è","é","ê","ë","ē","ė","ę","ì","í","î","ï","\n",
 "ñ","ń","ò","ó","ô","ö","õ","ø","ō","ù","ú","\n",
 "û","ü","ū","ý","ÿ","ß","œ","š","ž","ł","ğ","\n",
 "ENG","SHIFT","1#"," ",""};
const char* const accents_upper[]={
 "À","Á","Â","Ä","Æ","Ã","Å","Ā","Ç","Ć","Č","\n",
 "È","É","Ê","Ë","Ē","Ė","Ę","Ì","Í","Î","Ï","\n",
 "Ñ","Ń","Ò","Ó","Ô","Ö","Õ","Ø","Ō","Ù","Ú","\n",
 "Û","Ü","Ū","Ý","Ÿ","ß","Œ","Š","Ž","Ł","Ğ","\n",
 "ENG","SHIFT","1#"," ",""};
const std::vector<lv_buttonmatrix_ctrl_t>& controls() {
 static const auto values=[] { std::vector<lv_buttonmatrix_ctrl_t> v(48,static_cast<lv_buttonmatrix_ctrl_t>(1)); v.back()=static_cast<lv_buttonmatrix_ctrl_t>(8); return v; }(); return values;
}
}
#endif
TouchKeyboard::TouchKeyboard(const std::string& initial,std::size_t maximum):impl_(new Impl) {
    ++active;
    impl_->maximum=maximum;
    (void)initial;
#ifdef DS_HOSTED_KEYBOARD
    static lv_display_t* display=[] {
        lv_init();
        auto* d=lv_display_create(854,480);
        // We only ask LVGL for layout and editing. Dualscreen renders the
        // result with its own Inter font, so no LVGL draw buffers are needed.
        lv_timer_pause(lv_display_get_refr_timer(d));
        return d;
    }();
    (void)display;
    impl_->screen=lv_obj_create(nullptr);
    impl_->field=lv_textarea_create(impl_->screen);
    lv_textarea_set_one_line(impl_->field,true);
    lv_textarea_set_max_length(impl_->field,static_cast<uint32_t>(maximum?maximum:4096));
    lv_textarea_set_text(impl_->field,initial.c_str());
    lv_textarea_set_cursor_pos(impl_->field,LV_TEXTAREA_CURSOR_LAST);
    impl_->keyboard=lv_keyboard_create(impl_->screen);
    lv_keyboard_set_map(impl_->keyboard,LV_KEYBOARD_MODE_TEXT_LOWER,lower,controls().data());
    lv_keyboard_set_map(impl_->keyboard,LV_KEYBOARD_MODE_TEXT_UPPER,upper,controls().data());
    lv_keyboard_set_map(impl_->keyboard,LV_KEYBOARD_MODE_SPECIAL,symbols,controls().data());
    lv_keyboard_set_map(impl_->keyboard,LV_KEYBOARD_MODE_USER_1,accents,controls().data());
    lv_keyboard_set_map(impl_->keyboard,LV_KEYBOARD_MODE_USER_2,accents_upper,controls().data());
    lv_keyboard_set_textarea(impl_->keyboard,impl_->field);
    lv_keyboard_set_mode(impl_->keyboard,LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_set_pos(impl_->keyboard,0,0);
    lv_obj_set_size(impl_->keyboard,702,211);
    lv_obj_set_style_pad_all(impl_->keyboard,0,0);
    lv_obj_set_style_border_width(impl_->keyboard,0,0);
    lv_obj_set_style_pad_column(impl_->keyboard,2,0);
    lv_obj_set_style_pad_row(impl_->keyboard,2,0);
    lv_obj_add_event_cb(impl_->keyboard,Impl::event,LV_EVENT_READY,impl_.get());
    lv_obj_add_event_cb(impl_->keyboard,Impl::event,LV_EVENT_CANCEL,impl_.get());
    impl_->layout();
#endif
}
TouchKeyboard::~TouchKeyboard() {
    --active;
#ifdef DS_HOSTED_KEYBOARD
    lv_obj_delete(impl_->screen);
#endif
}
std::string TouchKeyboard::text() const {
#ifdef DS_HOSTED_KEYBOARD
    return lv_textarea_get_text(impl_->field);
#else
    return {};
#endif
}
void TouchKeyboard::set_text(const std::string& value) {
#ifdef DS_HOSTED_KEYBOARD
    if(value!=text()) lv_textarea_set_text(impl_->field,value.c_str());
#else
    (void)value;
#endif
}
int TouchKeyboard::focus() const { return impl_->focus; }
TouchKeyboardPage TouchKeyboard::page() const { return impl_->page; }
TouchKeyboardShift TouchKeyboard::shift() const { return impl_->shift; }
std::size_t TouchKeyboard::cursor() const {
#ifdef DS_HOSTED_KEYBOARD
    return lv_textarea_get_cursor_pos(impl_->field);
#else
    return 0;
#endif
}
bool TouchKeyboard::available(int entry) const {
    if(entry==1000) return cursor()>0;
    if(entry==1001) return impl_->multiline;
    if(entry==kShiftKey) return impl_->page!=TouchKeyboardPage::Symbols;
    return true;
}
PixelRect TouchKeyboard::entry_rect(int entry,float w,float h) const {
    const auto p=placement(w,h);
    if(entry>=1000 && entry<=1002) {
        const int row=entry==1000?0:entry==1001?1:3;
        const auto bounds=grid_rect(0,row,1,entry==1000?1:2);
        return p.rect(740,bounds.y,78,bounds.h);
    }
    if(entry>=2000 && static_cast<std::size_t>(entry-2000)<impl_->guide_hits.size()) return impl_->guide_hits[entry-2000].rect;
    const int id=entry-2;
    if(id>=0 && id<kKeys) {
        const int row=id<44?id/11:4;
        const int column=id<44?id%11:id-44;
        const auto bounds=grid_rect(column,row,id==47?8:1);
        return p.rect(bounds.x,bounds.y,bounds.w,bounds.h);
    }
    return {};
}
std::vector<int> TouchKeyboard::keys() const {
    std::vector<int> entries={1000,1001,1002};
    for(int i=2;i<kKeys+2;++i) entries.push_back(i);
    return entries;
}
int TouchKeyboard::entry_at(float x,float y,float w,float h) const {
#ifdef DS_HOSTED_KEYBOARD
    // A key that is not available is not there to a finger either.
    for(int id:keys()) if(entry_rect(id,w,h).contains(x,y)) return available(id)?id:-1;
    for(std::size_t i=0;i<impl_->guide_hits.size();++i) if(impl_->guide_hits[i].rect.contains(x,y)) return 2000+static_cast<int>(i);
#else
    (void)x;(void)y;(void)w;(void)h;
#endif
    return -1;
}
std::string TouchKeyboard::key_label(int entry) const {
    if(entry==1000) return "⌫";
    if(entry==1001) return "Return";
    if(entry==1002) return "OK";
    if(entry==0) return "Cancel";
    if(entry==1) return "OK";
#ifdef DS_HOSTED_KEYBOARD
    if(entry<2 || entry-2>=kKeys) return {};
    // The bottom row's page keys name where they go: back to letters from
    // the page they opened.
    if(entry==kAccentsKey) return impl_->page==TouchKeyboardPage::Accents?"abc":"ÀÁ";
    if(entry==kShiftKey) return "Shift";
    if(entry==kSymbolsKey) return impl_->page==TouchKeyboardPage::Symbols?"abc":"#+=";
    if(entry==kSpaceKey) return "Space";
    const char* label=lv_buttonmatrix_get_button_text(impl_->keyboard,static_cast<unsigned>(entry-2));
    return label?label:"";
#else
    return {};
#endif
}
void TouchKeyboard::press_shift() {
    if(!available(kShiftKey)) return;
    // Off, then Shift for the next letter, then Caps Lock, then off again.
    impl_->shift=impl_->shift==TouchKeyboardShift::Off?TouchKeyboardShift::Once:
                 impl_->shift==TouchKeyboardShift::Once?TouchKeyboardShift::CapsLock:TouchKeyboardShift::Off;
#ifdef DS_HOSTED_KEYBOARD
    impl_->apply_mode();
#endif
    earn(UiSound::KeyType);
}
void TouchKeyboard::inserted() {
    earn(UiSound::KeyType);
    if(impl_->shift!=TouchKeyboardShift::Once) return;
    impl_->shift=TouchKeyboardShift::Off;
#ifdef DS_HOSTED_KEYBOARD
    impl_->apply_mode();
#endif
}
void TouchKeyboard::insert(const char* value) {
#ifdef DS_HOSTED_KEYBOARD
    const std::string before=text();
    lv_textarea_add_text(impl_->field,value);
    if(text()!=before) inserted();
#else
    (void)value;
#endif
}
void TouchKeyboard::erase() {
#ifdef DS_HOSTED_KEYBOARD
    if(!available(1000)) return;
    lv_textarea_delete_char(impl_->field);
    earn(UiSound::KeyDelete);
#endif
}
void TouchKeyboard::move_caret(bool right) {
#ifdef DS_HOSTED_KEYBOARD
    const auto before=cursor();
    if(right) lv_textarea_cursor_right(impl_->field); else lv_textarea_cursor_left(impl_->field);
    if(cursor()!=before) earn(UiSound::KeyCursor);
#else
    (void)right;
#endif
}
TouchKeyboardResult TouchKeyboard::activate(int entry) {
    impl_->done=impl_->cancelled=false;
    if(entry>=2000 && entry<=2004) {
        // The guide is touchable as well as descriptive. Its actions match
        // L, R, left-stick click, X and A respectively. + is on the OK key,
        // so the guide leaves it out.
        if(entry==2003) { earn(UiSound::Cancel); return {false,true}; }
        if(entry==2004) return activate(impl_->focus);
        if(entry==2000) move_caret(false);
        if(entry==2001) move_caret(true);
        if(entry==2002) press_shift();
        return {};
    }
    if(!available(entry)) return {};
    if(entry==0) { impl_->cancelled=true; earn(UiSound::Cancel); }
    else if(entry==1 || entry==1002) { impl_->done=true; earn(UiSound::Confirm); }
    else if(entry==1000) erase();
#ifdef DS_HOSTED_KEYBOARD
    else if(entry==kShiftKey) press_shift();
    else if(entry==kAccentsKey || entry==kSymbolsKey) {
        const auto to=entry==kAccentsKey?TouchKeyboardPage::Accents:TouchKeyboardPage::Symbols;
        impl_->page=impl_->page==to?TouchKeyboardPage::Letters:to;
        impl_->apply_mode();
        earn(UiSound::KeyType);
    } else if(entry>=2 && entry-2<kKeys) insert(lv_buttonmatrix_get_button_text(impl_->keyboard,static_cast<unsigned>(entry-2)));
#endif
    return {impl_->done,impl_->cancelled};
}
TouchKeyboardResult TouchKeyboard::update(const std::vector<UiAction>& actions,const std::vector<PointerEvent>& pointers,
                                         const std::string& typed,int backspaces,float w,float h) {
#ifdef DS_HOSTED_KEYBOARD
    for(int i=0;i<backspaces;++i) lv_textarea_delete_char(impl_->field);
    // Preserve UTF-8 and let LVGL enforce the character limit at the cursor.
    std::string printable;
    for(unsigned char c:typed) if(c>=32 && c!=127) printable+=static_cast<char>(c);
    if(!printable.empty()) lv_textarea_add_text(impl_->field,printable.c_str());
    for(const auto& p:pointers) if(p.pressed) set_menu_cursor_shown(false);
    for(const int entry:take_taps(pointers,w,h)) { auto result=activate(entry); if(result.done||result.cancelled) return result; }
    for(auto action:actions) {
        if(action==UiAction::ToggleMenu || action==UiAction::MenuQuit) { earn(UiSound::Cancel); return {false,true}; }
        if(action==UiAction::Cancel) { erase(); continue; }
        if(action==UiAction::MenuReset) { insert(" "); continue; }
        if(action==UiAction::MenuSettings) { earn(UiSound::Confirm); return {true,false}; }
        if(action==UiAction::MenuMinus) { press_shift(); continue; }
        if(action==UiAction::PageUp) { move_caret(false); continue; }
        if(action==UiAction::PageDown) { move_caret(true); continue; }
        if(action!=UiAction::Confirm && action!=UiAction::Left && action!=UiAction::Right && action!=UiAction::Up && action!=UiAction::Down) continue;
        if(!menu_cursor_shown()) { set_menu_cursor_shown(true); continue; }
        if(action==UiAction::Confirm) { auto result=activate(impl_->focus); if(result.done||result.cancelled) return result; continue; }
        auto a=entry_rect(impl_->focus,w,h); float ax=a.x+a.w/2,ay=a.y+a.h/2;
        float best=std::numeric_limits<float>::max(); int next=impl_->focus;
        const bool horizontal=action==UiAction::Left||action==UiAction::Right;
        for(int i:keys()) {
            // The cursor goes past a key that is not available, as it does
            // past a row that is not.
            if(!available(i)) continue;
            auto b=entry_rect(i,w,h); float dx=b.x+b.w/2-ax,dy=b.y+b.h/2-ay;
            if(horizontal ? std::abs(dy)>a.h*.6f : std::abs(dy)<a.h*.6f) continue;
            if((action==UiAction::Left && dx>=-1)||(action==UiAction::Right&&dx<=1)||(action==UiAction::Up&&dy>=-1)||(action==UiAction::Down&&dy<=1)) continue;
            float score=horizontal?std::abs(dx)+std::abs(dy)*4:std::abs(dy)+std::abs(dx)*2;
            if(score<best) { best=score; next=i; }
        }
        const auto now=std::chrono::steady_clock::now();
        if(next!=impl_->focus) {
            impl_->focus=next; impl_->blocked.reset();
            earn(UiSound::KeyCursor);
        } else {
            // Against the edge, as a menu's ring bumps -- once for a held
            // direction, which repeats every 75 ms.
            const bool held=impl_->blocked==action && now-impl_->blocked_at<std::chrono::milliseconds(150);
            if(!held) earn(UiSound::Bump,action);
            impl_->blocked=action; impl_->blocked_at=now;
        }
    }
#else
    (void)actions;(void)pointers;(void)typed;(void)backspaces;(void)w;(void)h;
#endif
    return {};
}
void TouchKeyboard::render(QuadRenderer& quads,TextRenderer& font,const std::string& title,float w,float h) {
#ifdef DS_HOSTED_KEYBOARD
    const auto& theme=ui_theme(); const auto p=placement(w,h);
    auto label=[&](const std::string& value,float x,float y,float size,const Color& color,TextAlign align=TextAlign::Left) {
        font.draw(quads,value,p.x+x*p.scale,p.y+y*p.scale,size*p.scale/8.f,color,align);
    };
    auto panel=[&](PixelRect r,const Color& fill,float radius) { quads.draw_rounded_ring(r,radius*p.scale,r.w+r.h,fill,fill); };
    quads.draw_solid({0,0,w,h},theme.scrim);
    panel(p.rect(0,180,854,300),theme.panel,0);
    label(TextRenderer::elide_right(title,694*p.scale,18*p.scale/8),80,16,18,theme.text);
    const auto field=p.rect(80,50,694,103);
    panel(field,theme.background,7);
    quads.draw_rounded_ring(field,7*p.scale,std::max(2.f,2*p.scale),Color{1,1,1,1},Color{1,1,1,1});
    std::string value=text(); auto caret_at=lv_textarea_get_cursor_pos(impl_->field);
    std::size_t byte=0; uint32_t characters=0;
    while(byte<value.size() && characters<caret_at) { ++byte; while(byte<value.size()&&(static_cast<unsigned char>(value[byte])&0xc0)==0x80) ++byte; ++characters; }
    std::string before=value.substr(0,byte),after=value.substr(byte);
    // The text stays where it is and the cursor moves through it, between
    // two characters, without opening a gap. Only a line too long for the
    // field scrolls, just enough to keep the cursor in view.
    const float text_scale=24*p.scale/8, room=664;
    const float whole=TextRenderer::measure_width(value,text_scale)/p.scale;
    if(whole<=room) {
        label(value,94,64,24,theme.text);
        const float caret=94+TextRenderer::measure_width(before,text_scale)/p.scale;
        quads.draw_solid(p.rect(caret-1,62,2,28),theme.accent);
    } else {
        before=TextRenderer::elide_left(before,(room-8)*p.scale,text_scale);
        label(before,94,64,24,theme.text);
        const float caret=94+TextRenderer::measure_width(before,text_scale)/p.scale;
        quads.draw_solid(p.rect(caret-1,62,2,28),theme.accent);
        after=TextRenderer::elide_right(after,std::max(0.f,(94+room-caret)*p.scale),text_scale);
        label(after,caret,64,24,theme.text);
    }
    if(impl_->maximum) label(std::to_string(utf8_length(value))+" / "+std::to_string(impl_->maximum),774,158,13,theme.text_dim,TextAlign::Right);
    const bool icons=load_ui_icons(impl_->icons,impl_->icons_tried);
    // A key that is not available sinks back toward the panel, its label dim.
    const Color unavailable_fill{theme.panel.r+(theme.panel_focused.r-theme.panel.r)*.45f,
        theme.panel.g+(theme.panel_focused.g-theme.panel.g)*.45f,theme.panel.b+(theme.panel_focused.b-theme.panel.b)*.45f,1};
    Color unavailable_ink=theme.text_dim; unavailable_ink.a=.45f;
    PixelRect selected{};
    bool has_selection=false;
    for(int i:keys()) {
        auto r=entry_rect(i,w,h);
        const bool on=available(i);
        const bool held=on && pointer_holding(r);
        if(menu_cursor_shown() && impl_->focus==i) { selected=r; has_selection=true; }
        const bool accented=held || i==1002;
        const Color ink=!on?unavailable_ink:accented?key_ink(theme.accent):theme.text;
        panel(r,!on?unavailable_fill:accented?theme.accent:theme.panel_focused,1);
        const float size=16.f;
        const float middle=r.y+r.h/2;
        if(i==kShiftKey && icons) {
            // As a Switch 2 draws it: a thin arrow in the middle of the key,
            // outlined while off and filled while on, and a small dot in the
            // key's top-left corner, lit only for Caps Lock.
            const float arrow=30*p.scale, dot=4.5f*p.scale;
            draw_ui_icon(quads,impl_->icons,impl_->shift==TouchKeyboardShift::Off?UiIcon::ShiftOff:UiIcon::ShiftOn,
                         {r.x+(r.w-arrow)/2,middle-arrow/2,arrow,arrow},ink);
            Color lamp=impl_->shift==TouchKeyboardShift::CapsLock?(accented?ink:theme.accent):theme.text_dim;
            if(impl_->shift!=TouchKeyboardShift::CapsLock) lamp.a*=on?.45f:.25f;
            quads.draw_rounded_rect({r.x+7*p.scale,r.y+5*p.scale,dot,dot},dot/2,lamp);
            continue;
        }
        if(i==1000 && icons) {
            const float mark=26*p.scale;
            draw_ui_icon(quads,impl_->icons,UiIcon::Backspace,{r.x+(r.w-mark)/2,middle-mark/2,mark,mark},ink);
        }
        auto key=i==1000 && icons?std::string():key_label(i);
        const float text_scale=size*p.scale/8;
        if(glyphs && i==kSpaceKey) {
            // As a Switch 2 has it: the word centred, Y hanging off its top
            // right like a superscript.
            const float badge=20*p.scale;
            const float word=TextRenderer::measure_width(key,text_scale);
            const float top=r.y+(r.h-size*p.scale)/2;
            font.draw(quads,key,r.x+r.w/2,top,text_scale,ink,TextAlign::Center);
            glyphs->draw(quads,ButtonGlyph::Y,r.x+r.w/2+word/2-1*p.scale,top-badge/2+1*p.scale,badge,accented?ink:theme.text);
            continue;
        }
        if(glyphs && (i==1000 || i==1002)) {
            const auto badge=i==1000?ButtonGlyph::B:ButtonGlyph::Plus;
            glyphs->draw(quads,badge,r.x+r.w-25*p.scale,r.y+1*p.scale,24*p.scale,!on?unavailable_ink:accented?ink:theme.text_dim);
        }
        font.draw(quads,key,r.x+r.w/2,r.y+(r.h-size*p.scale)/2,text_scale,ink,TextAlign::Center);
    }
    if(has_selection) {
        // Draw last so neighbouring keys cannot cover the outer focus ring.
        // The dark inset keeps the accent outline distinct on the filled OK key.
        auto expanded=[&](float amount) { return PixelRect{selected.x-amount*p.scale,selected.y-amount*p.scale,
            selected.w+2*amount*p.scale,selected.h+2*amount*p.scale}; };
        Color bright=theme.accent;
        bright.r+=(1-bright.r)*.28f; bright.g+=(1-bright.g)*.28f; bright.b+=(1-bright.b)*.28f;
        quads.draw_rounded_ring(expanded(5),5*p.scale,3*p.scale,bright,theme.accent);
        quads.draw_rounded_ring(expanded(2),2*p.scale,2*p.scale,theme.background,theme.background);
    }
    impl_->guide_hits.clear();
    if(glyphs) draw_control_guide(quads,font,*glyphs,
        {{ButtonGlyph::L,"←"},{ButtonGlyph::R,"→"},{ButtonGlyph::LeftStick,"Shift"},
         {ButtonGlyph::X,"Cancel"},{ButtonGlyph::A,"Select"}},
        p.x+818*p.scale,p.y+451*p.scale,1.75f*p.scale,theme.text_dim,TextAlign::Right,&impl_->guide_hits);
#else
    (void)quads;(void)font;(void)title;(void)w;(void)h;
#endif
}
}
