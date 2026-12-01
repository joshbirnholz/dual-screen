#include "test_support.hpp"
#include "ui/touch_keyboard.hpp"
#include "ui/text_entry.hpp"
#include "ui/game_dialog.hpp"
#include "ui/list_touch.hpp"
using namespace ds;
namespace {
int key(TouchKeyboard& keyboard,const std::string& text) {
    for(int i=2;i<100;++i) if(keyboard.key_label(i)==text) return i;
    CHECK_MSG(false,"key missing: "+text); return -1;
}
TouchKeyboardResult tap(TouchKeyboard& keyboard,int entry,bool slide=false) {
    const auto r=keyboard.entry_rect(entry,854,480);
    PointerEvent p; p.released=true; p.x=r.x+r.w/2; p.y=r.y+r.h/2;
    p.press_x=slide?0:p.x; p.press_y=slide?0:p.y;
    return keyboard.update({}, {p},"",0,854,480);
}
void test_editing_and_layout() {
    TouchKeyboard k("",5);
    auto one=k.entry_rect(key(k,"1"),854,480), q=k.entry_rect(key(k,"q"),854,480), a=k.entry_rect(key(k,"a"),854,480);
    CHECK(one.y<q.y && q.y<a.y);
    CHECK(one.y==223 && one.x==36);
    CHECK(one.h>=40 && one.h<=41);
    CHECK(k.key_label(1000)=="⌫");
    CHECK(k.entry_at(675,110,854,480)==-1); // No duplicate alert buttons.
    CHECK(k.entry_rect(1002,854,480).y==351);
    for(float scale:{1.f,2.f}) {
        const float w=854*scale,h=480*scale;
        for(int row=0;row<5;++row) {
            const int count=row==4?4:11;
            for(int col=0;col<count-1;++col) {
                auto left=k.entry_rect(2+(row==4?44:row*11)+col,w,h);
                auto right=k.entry_rect(3+(row==4?44:row*11)+col,w,h);
                CHECK(std::abs(right.x-left.x-left.w-2*scale)<.01f);
            }
            auto last=k.entry_rect(2+(row==4?47:row*11+10),w,h);
            auto action=k.entry_rect(row==0?1000:row<3?1001:1002,w,h);
            CHECK(std::abs(action.x-last.x-last.w-2*scale)<.01f);
            if(row<4) {
                auto current=k.entry_rect(2+row*11,w,h),next=k.entry_rect(2+(row+1)*11,w,h);
                CHECK(std::abs(next.y-current.y-current.h-2*scale)<.01f);
            }
        }
        auto del=k.entry_rect(1000,w,h),ret=k.entry_rect(1001,w,h),ok=k.entry_rect(1002,w,h);
        CHECK(std::abs(ret.y-del.y-del.h-2*scale)<.01f);
        CHECK(std::abs(ok.y-ret.y-ret.h-2*scale)<.01f);
    }
    for(int entry:{key(k,"Shift"),1001,1002})
        CHECK(TextRenderer::measure_width(k.key_label(entry),16.f/8.f)<=k.entry_rect(entry,854,480).w-8.f);
    tap(k,key(k,"a"),true); CHECK(k.text().empty());
    tap(k,key(k,"a")); tap(k,key(k,"b")); CHECK(k.text()=="ab");
    k.update({UiAction::PageUp},{},"",0,854,480);
    k.update({}, {},"é",0,854,480); CHECK(k.text()=="aéb");
    k.update({UiAction::Cancel},{},"",0,854,480); CHECK(k.text()=="ab"); // B deletes at cursor.
    k.update({UiAction::MenuMinus},{},"",0,854,480); tap(k,key(k,"Q")); CHECK(k.text()=="aQb");
    tap(k,key(k,"#+=")); tap(k,key(k,"€")); CHECK(k.text()=="aQ€b");
    tap(k,key(k,"ÀÁ")); tap(k,key(k,"ñ")); CHECK(k.text()=="aQ€ñb");
    k.update({}, {},"extra",0,854,480); CHECK(utf8_length(k.text())==5);
    set_menu_cursor_shown(true);
    std::vector<UiAction> to_ok(11,UiAction::Right);
    to_ok.push_back(UiAction::Down); to_ok.push_back(UiAction::Down);
    k.update(to_ok,{},"",0,854,480); CHECK(k.focus()==1002);
    CHECK(k.update({UiAction::Confirm},{},"",0,854,480).done);
    CHECK(tap(k,1002).done);
    CHECK(k.activate(2003).cancelled); // Tappable Cancel guide.
    CHECK(k.activate(2005).done); // Tappable OK guide.
    CHECK(k.update({UiAction::MenuQuit},{},"",0,854,480).cancelled);
}
void test_form_routing() {
    set_hosted_keyboard_enabled(false);
    TextEntryPopup normal; normal.open("Nickname","Link",10);
    CHECK(normal.update({UiAction::Confirm},{},"",0,854,480).done);
    set_hosted_keyboard_enabled(true);
    TextEntryPopup field; field.open("Nickname","Link",10);
    CHECK(hosted_keyboard_open());
    CHECK(!field.update({UiAction::Confirm},{},"",0,854,480).done);
    CHECK(field.text()=="Link1");
    CHECK(field.update({UiAction::MenuSettings},{},"",0,854,480).done);
    CHECK(!hosted_keyboard_open());
    field.open("Nickname","",10);
    CHECK(field.update({UiAction::MenuSettings},{},"",0,854,480).done); // Empty names remain valid.
    ExternalGameDialog request; request.kind=ExternalGameDialogKind::Keyboard;
    request.serial=42; request.title="Name your horse"; request.text="Epona"; request.max_length=9;
    GameDialogScreen dialog; dialog.show(request);
    dialog.type("é",0); auto answer=dialog.update({UiAction::MenuSettings},{},854,480);
    CHECK(answer.answered && answer.answer.serial==42 && answer.answer.text=="Eponaé");
    dialog.show(request); dialog.type("wrong",0);
    answer=dialog.update({UiAction::MenuQuit},{},854,480);
    CHECK(answer.answered && answer.answer.text=="Epona");
    set_hosted_keyboard_enabled(false);
}
}
int main() {
    if(!hosted_keyboard_supported()) return test::finish("touch-keyboard unavailable on this target");
    set_menu_cursor_shown(true);
    test_editing_and_layout(); set_menu_cursor_shown(true); test_form_routing();
    return test::finish("touch-keyboard");
}
