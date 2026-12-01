#include "ui/touch_keyboard.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include "ui/ui_theme.hpp"
#include "ui/text_entry.hpp"
#include "ui/control_guide.hpp"
#ifdef DS_HOSTED_KEYBOARD
#include <lvgl.h>
// LVGL 9.2.2 has no public button-rectangle accessor. This read-only adapter
// is isolated here and tied to the pinned version; layout/editing remain LVGL's.
#include <src/widgets/buttonmatrix/lv_buttonmatrix_private.h>
#endif

namespace ds {
namespace {
bool enabled=false, rendering=false;
unsigned active=0;
const ButtonGlyphSheet* glyphs=nullptr;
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
Color key_ink(const Color& fill) {
    const auto linear=[](float c) { return c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f); };
    const float luminance=.2126f*linear(fill.r)+.7152f*linear(fill.g)+.0722f*linear(fill.b);
    return luminance>.179f?Color{0,0,0,1}:Color{1,1,1,1};
}

}
void set_hosted_keyboard_enabled(bool on) { enabled=on && hosted_keyboard_supported(); }
bool hosted_keyboard_enabled() { return enabled; }
void set_hosted_keyboard_rendering(bool on,const ButtonGlyphSheet* sheet) { rendering=on; glyphs=sheet; }
bool hosted_keyboard_rendering() { return rendering; }
bool hosted_keyboard_open() { return enabled && active!=0; }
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
    std::vector<GuideHit> guide_hits;
#ifdef DS_HOSTED_KEYBOARD
    lv_obj_t *screen=nullptr,*keyboard=nullptr,*field=nullptr;
    lv_buttonmatrix_t* matrix() const { return reinterpret_cast<lv_buttonmatrix_t*>(keyboard); }
    void layout() const { lv_obj_update_layout(keyboard); }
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
 "ENG","ABC","1#"," ",""};
const char* const upper[]={
 "1","2","3","4","5","6","7","8","9","0","-","\n",
 "Q","W","E","R","T","Y","U","I","O","P","/","\n",
 "A","S","D","F","G","H","J","K","L",":","'","\n",
 "Z","X","C","V","B","N","M",",",".","?","!","\n",
 "ENG","abc","1#"," ",""};
const char* const symbols[]={
 "1","2","3","4","5","6","7","8","9","0","=","\n",
 "@","#","$","%","&","*","(",")","[","]","+","\n",
 "~","`","_","-","/","\\","|","{","}",":",";","\n",
 "€","£","¥","¢","°","©","®","<",">","?","!","\n",
 "ENG","ABC","abc"," ",""};
const char* const accents[]={
 "à","á","â","ä","æ","ã","å","ā","ç","ć","č","\n",
 "è","é","ê","ë","ē","ė","ę","ì","í","î","ï","\n",
 "ñ","ń","ò","ó","ô","ö","õ","ø","ō","ù","ú","\n",
 "û","ü","ū","ý","ÿ","ß","œ","š","ž","ł","ğ","\n",
 "ENG","ABC","abc"," ",""};
const std::vector<lv_buttonmatrix_ctrl_t>& controls() {
 static const auto values=[] { std::vector<lv_buttonmatrix_ctrl_t> v(48,static_cast<lv_buttonmatrix_ctrl_t>(1)); v.back()=static_cast<lv_buttonmatrix_ctrl_t>(8); return v; }(); return values;
}
}
#endif
TouchKeyboard::TouchKeyboard(const std::string& initial,std::size_t maximum):impl_(new Impl) {
    ++active;
    impl_->maximum=maximum;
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
PixelRect TouchKeyboard::entry_rect(int entry,float w,float h) const {
    const auto p=placement(w,h);
    if(entry>=1000 && entry<=1002) {
        const int row=entry==1000?0:entry==1001?1:3;
        const auto bounds=grid_rect(0,row,1,entry==1000?1:2);
        return p.rect(740,bounds.y,78,bounds.h);
    }
    if(entry>=2000 && static_cast<std::size_t>(entry-2000)<impl_->guide_hits.size()) return impl_->guide_hits[entry-2000].rect;
#ifdef DS_HOSTED_KEYBOARD
    impl_->layout();
    auto* m=impl_->matrix(); int id=entry-2;
    if(id>=0 && static_cast<uint32_t>(id)<m->btn_cnt) {
        const int row=id<44?id/11:4;
        const int column=id<44?id%11:id-44;
        const auto bounds=grid_rect(column,row,id==47?8:1);
        return p.rect(bounds.x,bounds.y,bounds.w,bounds.h);
    }
#endif
    return {};
}
int TouchKeyboard::entry_at(float x,float y,float w,float h) const {
#ifdef DS_HOSTED_KEYBOARD
    for(int id:{1000,1001,1002}) if(entry_rect(id,w,h).contains(x,y)) return id;
    for(std::size_t i=0;i<impl_->guide_hits.size();++i) if(impl_->guide_hits[i].rect.contains(x,y)) return 2000+static_cast<int>(i);
    for(unsigned i=2;i<impl_->matrix()->btn_cnt+2;++i) if(entry_rect(static_cast<int>(i),w,h).contains(x,y)) return static_cast<int>(i);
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
    if(entry<2 || static_cast<unsigned>(entry-2)>=impl_->matrix()->btn_cnt) return {};
    const char* label=lv_buttonmatrix_get_button_text(impl_->keyboard,static_cast<unsigned>(entry-2));
    if(!label) return {};
    const std::string value=label;
    if(value==LV_SYMBOL_BACKSPACE) return "⌫";
    if(value==LV_SYMBOL_NEW_LINE || value==LV_SYMBOL_OK) return "OK";
    if(value==LV_SYMBOL_CLOSE || value==LV_SYMBOL_KEYBOARD) return "Cancel";
    if(value==LV_SYMBOL_LEFT) return "←";
    if(value==LV_SYMBOL_RIGHT) return "→";
    if(value==" ") return "Space";
    if(value=="ABC") return "Shift";
    if(value=="abc") return "Shift";
    if(value=="ENG") return "ÀÁ";
    if(value=="1#") return "#+=";
    return value;
#else
    return {};
#endif
}
TouchKeyboardResult TouchKeyboard::activate(int entry) {
    impl_->done=impl_->cancelled=false;
    if(entry>=2000 && entry<=2005) {
        // The guide is touchable as well as descriptive. Its actions match
        // L, R, left-stick click, X, A and + respectively.
        if(entry==2003) return {false,true};
        if(entry==2005) return {true,false};
        if(entry==2004) return activate(impl_->focus);
#ifdef DS_HOSTED_KEYBOARD
        if(entry==2000) lv_textarea_cursor_left(impl_->field);
        if(entry==2001) lv_textarea_cursor_right(impl_->field);
        if(entry==2002) {
            lv_keyboard_set_mode(impl_->keyboard,lv_keyboard_get_mode(impl_->keyboard)==LV_KEYBOARD_MODE_TEXT_UPPER?LV_KEYBOARD_MODE_TEXT_LOWER:LV_KEYBOARD_MODE_TEXT_UPPER);
            impl_->layout();
        }
#endif
        return {};
    }
    if(entry==0) impl_->cancelled=true;
    else if(entry==1 || entry==1001 || entry==1002) impl_->done=true;
#ifdef DS_HOSTED_KEYBOARD
    else if(entry==1000) lv_textarea_delete_char(impl_->field);
    else if(entry>=2 && static_cast<unsigned>(entry-2)<impl_->matrix()->btn_cnt) {
        lv_buttonmatrix_set_selected_button(impl_->keyboard,static_cast<unsigned>(entry-2));
        // Single-line Return is confirmation rather than an ignored newline.
        if(key_label(entry)=="OK") impl_->done=true;
        else if(key_label(entry)=="ÀÁ") lv_keyboard_set_mode(impl_->keyboard,lv_keyboard_get_mode(impl_->keyboard)==LV_KEYBOARD_MODE_USER_1?LV_KEYBOARD_MODE_TEXT_LOWER:LV_KEYBOARD_MODE_USER_1);
        else lv_obj_send_event(impl_->keyboard,LV_EVENT_VALUE_CHANGED,nullptr);
        impl_->layout();
        impl_->focus=std::min(impl_->focus,static_cast<int>(impl_->matrix()->btn_cnt)+1);
    }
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
    bool pointer=false;
    for(const auto& p:pointers) if(p.pressed) { set_menu_cursor_shown(false); pointer=true; }
    (void)pointer;
    for(const int entry:take_taps(pointers,w,h)) { auto result=activate(entry); if(result.done||result.cancelled) return result; }
    for(auto action:actions) {
        if(action==UiAction::ToggleMenu || action==UiAction::MenuQuit) return {false,true};
        if(action==UiAction::Cancel) { lv_textarea_delete_char(impl_->field); continue; }
        if(action==UiAction::MenuReset) { lv_textarea_add_text(impl_->field," "); continue; }
        if(action==UiAction::MenuSettings) return {true,false};
        if(action==UiAction::MenuMinus) { activate(2002); continue; }
        if(action==UiAction::PageUp) { lv_textarea_cursor_left(impl_->field); continue; }
        if(action==UiAction::PageDown) { lv_textarea_cursor_right(impl_->field); continue; }
        if(action!=UiAction::Confirm && action!=UiAction::Left && action!=UiAction::Right && action!=UiAction::Up && action!=UiAction::Down) continue;
        if(!menu_cursor_shown()) { set_menu_cursor_shown(true); continue; }
        if(action==UiAction::Confirm) { auto result=activate(impl_->focus); if(result.done||result.cancelled) return result; continue; }
        auto a=entry_rect(impl_->focus,w,h); float ax=a.x+a.w/2,ay=a.y+a.h/2;
        float best=std::numeric_limits<float>::max(); int next=impl_->focus;
        std::vector<int> entries={1000,1001,1002};
        for(unsigned i=2;i<impl_->matrix()->btn_cnt+2;++i) entries.push_back(static_cast<int>(i));
        for(int i:entries) {
            auto b=entry_rect(static_cast<int>(i),w,h); float dx=b.x+b.w/2-ax,dy=b.y+b.h/2-ay;
            bool horizontal=action==UiAction::Left||action==UiAction::Right;
            if(horizontal ? std::abs(dy)>a.h*.6f : std::abs(dy)<a.h*.6f) continue;
            if((action==UiAction::Left && dx>=-1)||(action==UiAction::Right&&dx<=1)||(action==UiAction::Up&&dy>=-1)||(action==UiAction::Down&&dy<=1)) continue;
            float score=horizontal?std::abs(dx)+std::abs(dy)*4:std::abs(dy)+std::abs(dx)*2;
            if(score<best) { best=score; next=static_cast<int>(i); }
        }
        impl_->focus=next;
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
    std::string value=text(); auto cursor=lv_textarea_get_cursor_pos(impl_->field);
    std::size_t byte=0; uint32_t characters=0;
    while(byte<value.size() && characters<cursor) { ++byte; while(byte<value.size()&&(static_cast<unsigned char>(value[byte])&0xc0)==0x80) ++byte; ++characters; }
    std::string before=value.substr(0,byte),after=value.substr(byte);
    before=TextRenderer::elide_left(before,656*p.scale,24*p.scale/8);
    label(before,94,64,24,theme.text);
    const float caret=94+TextRenderer::measure_width(before,24*p.scale/8)/p.scale;
    quads.draw_solid(p.rect(caret+2,62,2,28),theme.accent);
    after=TextRenderer::elide_right(after,std::max(0.f,(758-caret)*p.scale),24*p.scale/8);
    label(after,caret+6,64,24,theme.text);
    if(impl_->maximum) label(std::to_string(lv_textarea_get_text(impl_->field)?utf8_length(value):0)+" / "+std::to_string(impl_->maximum),774,158,13,theme.text_dim,TextAlign::Right);
    std::vector<int> entries={1000,1001,1002};
    for(unsigned i=2;i<impl_->matrix()->btn_cnt+2;++i) entries.push_back(static_cast<int>(i));
    PixelRect selected{};
    bool has_selection=false;
    for(int i:entries) {
        auto r=entry_rect(static_cast<int>(i),w,h); bool held=pointer_holding(r); bool focused=menu_cursor_shown()&&impl_->focus==static_cast<int>(i);
        const bool accented=held || i==1002;
        const Color ink=accented?key_ink(theme.accent):theme.text;
        panel(r,accented?theme.accent:theme.panel_focused,1);
        if(focused) { selected=r; has_selection=true; }
        auto key=key_label(static_cast<int>(i)); const float size=16.f;
        if(glyphs && (i==1000 || i==1002 || key=="Space")) {
            const auto badge=i==1000?ButtonGlyph::B:i==1002?ButtonGlyph::Plus:ButtonGlyph::Y;
            glyphs->draw(quads,badge,r.x+r.w-25*p.scale,r.y+1*p.scale,24*p.scale,accented?ink:theme.text_dim);
        }
        font.draw(quads,key,r.x+r.w/2,r.y+(r.h-size*p.scale)/2,size*p.scale/8,ink,TextAlign::Center);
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
         {ButtonGlyph::X,"Cancel"},{ButtonGlyph::A,"Select"},{ButtonGlyph::Plus,"OK"}},
        p.x+818*p.scale,p.y+451*p.scale,1.75f*p.scale,theme.text_dim,TextAlign::Right,&impl_->guide_hits);
#else
    (void)quads;(void)font;(void)title;(void)w;(void)h;
#endif
}
}
