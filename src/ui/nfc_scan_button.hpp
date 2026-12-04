#pragma once
#include <SDL.h>
#include <algorithm>
#include "peripheral/client_peripherals.hpp"
#include "render/quad_renderer.hpp"

namespace ds {
// Capture before InputManager so tapping the scanner never touches the game.
class NfcScanButton {
public:
    static PixelRect bounds(float width,float height,SDL_Window* window=nullptr) {
        int w=0,h=0; if(window) SDL_GetWindowSize(window,&w,&h);
        const float scale=w>0 && h>0?std::max(width/w,height/h):1.0f;
        const float size=std::max(48.0f*scale,height*0.085f),margin=std::max(12.0f*scale,height*0.02f);
        return {width-margin-size,margin,size,size};
    }
    bool event(const SDL_Event& e,SDL_Window* window,float width,float height,bool visible) {
        if(e.type==SDL_APP_WILLENTERBACKGROUND ||
           (e.type==SDL_WINDOWEVENT && e.window.event==SDL_WINDOWEVENT_FOCUS_LOST)) {
            finger_held_=mouse_held_=false;
            return false;
        }
        float x=0,y=0; bool down=false,up=false,touch=false;
        if(e.type==SDL_FINGERDOWN || e.type==SDL_FINGERUP || e.type==SDL_FINGERMOTION) {
            touch=true; x=e.tfinger.x*width; y=e.tfinger.y*height;
            down=e.type==SDL_FINGERDOWN; up=e.type==SDL_FINGERUP;
        } else if(e.type==SDL_MOUSEBUTTONDOWN || e.type==SDL_MOUSEBUTTONUP || e.type==SDL_MOUSEMOTION) {
            const bool motion=e.type==SDL_MOUSEMOTION;
            if(!motion && e.button.button!=SDL_BUTTON_LEFT) return false;
            int w=1,h=1; SDL_GetWindowSize(window,&w,&h);
            x=(motion?e.motion.x:e.button.x)*width/std::max(1,w);
            y=(motion?e.motion.y:e.button.y)*height/std::max(1,h);
            // SDL's duplicate touch mouse must not press the scanner twice.
            if((motion?e.motion.which:e.button.which)==SDL_TOUCH_MOUSEID)
                return visible && bounds(width,height,window).contains(x,y);
            down=e.type==SDL_MOUSEBUTTONDOWN; up=e.type==SDL_MOUSEBUTTONUP;
        } else return false;
        bool& held=touch?finger_held_:mouse_held_;
        if(touch && held && e.tfinger.fingerId!=finger_) return false;
        if(down && visible && bounds(width,height,window).contains(x,y)) {
            held=true; if(touch) finger_=e.tfinger.fingerId;
            return true;
        }
        if(!held) return false;
        if(up) {
            held=false;
            if(visible && bounds(width,height,window).contains(x,y)) peripheral::client().start_nfc_scan();
        }
        return true;
    }
    static void draw(QuadRenderer& quads,float width,float height,SDL_Window* window) {
        const auto box=bounds(width,height,window);
        quads.draw_capsule(box,Color{0.08f,0.09f,0.11f,0.85f});
        // GamePad NFC touch point: one closed loop and an open stroke
        // above it that rounds the top-right corner and ends on the right.
        const float s=box.w;
        const Color ink{1,1,1,0.95f};
        const PixelRect mark{box.x+s*0.25f,box.y+s*0.34f,s*0.48f,s*0.32f};
        quads.draw_rounded_ring(mark,s*0.045f,s*0.025f,ink,ink);
        const bool clipped=quads.clipped();
        const PixelRect previous_clip=quads.clip();
        PixelRect stroke{mark.x+s*0.05f,mark.y-s*0.06f,mark.w+s*0.01f,mark.h+s*0.02f};
        if(clipped) {
            const float right=std::min(stroke.x+stroke.w,previous_clip.x+previous_clip.w);
            const float bottom=std::min(stroke.y+stroke.h,previous_clip.y+previous_clip.h);
            stroke.x=std::max(stroke.x,previous_clip.x);
            stroke.y=std::max(stroke.y,previous_clip.y);
            stroke.w=std::max(0.0f,right-stroke.x);
            stroke.h=std::max(0.0f,bottom-stroke.y);
        }
        quads.set_clip(stroke);
        quads.draw_rounded_ring({mark.x-s*0.05f,mark.y-s*0.06f,mark.w+s*0.11f,mark.h+s*0.12f},
                                s*0.10f,s*0.025f,ink,ink);
        if(clipped) quads.set_clip(previous_clip);
        else quads.clear_clip();
    }
private:
    bool finger_held_=false,mouse_held_=false;
    SDL_FingerID finger_=0;
};
}
