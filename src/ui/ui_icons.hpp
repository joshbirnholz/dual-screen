#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "render/distance_field.hpp"
#include "render/embedded_assets.hpp"
#include "render/png_image.hpp"
#include "render/quad_renderer.hpp"
#include "render/texture.hpp"
#include "util/log.hpp"

namespace ds {

// The cells of assets/ui_icons.png, in order -- see assets/make_ui_icons.py.
// Each is coverage only, tinted for whatever it is drawn on.
enum class UiIcon {
    Get,
    Send,
    History,
    Delete,
    SteamDeck,
    Switch,
    Pc,
    Sync,
    Android,
    WiiUGamePad,
    Tv,
    // What a Wii U game has a player as.
    WiiUPro,
    ClassicPro,
    WiiRemote,
    WiiRemoteNunchuk,
    WiiRemoteClassic,
    // A controller picked up, to be moved up or down the line.
    Reorder,
    // A Wii Remote a game has held on its side -- see WiiUMapping::sideways.
    WiiRemoteSideways,
    // The GamePad keyboard's Shift key: an arrow up, outlined while Shift is
    // off, filled while it is on -- see TouchKeyboard.
    ShiftOff,
    ShiftOn,
    // Its Backspace key.
    Backspace,
    Count
};

// The icon for what a Wii U game has a player as, in Cemu's words or the
// menus' -- see wii_u_type_name() -- or Count for none.
inline UiIcon wii_u_type_icon(const std::string& type) {
    if (type == "Pro Controller" || type == "Wii U Pro Controller") return UiIcon::WiiUPro;
    if (type == "Classic Controller") return UiIcon::ClassicPro;
    if (type == "Wii Remote") return UiIcon::WiiRemote;
    if (type == "Wii Remote + Nunchuk") return UiIcon::WiiRemoteNunchuk;
    if (type == "Wii Remote + Classic Controller" || type == "Wii Classic Controller") {
        return UiIcon::WiiRemoteClassic;
    }
    if (type == "Wii U GamePad") return UiIcon::WiiUGamePad;
    return UiIcon::Count;
}

// The strip, loaded into `texture` the first time it is wanted. False, once
// and with a line in the log, when it will not load.
inline bool load_ui_icons(Texture& texture, bool& tried) {
    if (texture.valid()) return true;
    if (tried) return false;
    tried = true;
    // The strip as a distance field, so the edges stay sharp drawn large and
    // smooth drawn small -- see distance_field.hpp. Worked out once however
    // many pages upload it: it is the slow part.
    struct Field {
        std::vector<uint8_t> texels;
        int width = 0;
        int height = 0;
    };
    static const Field field = [] {
        Field made;
        DecodedImage image;
        std::string error;
        if (!decode_png(assets::kUiIconsPng, assets::kUiIconsPng_size, image, &error)) {
            log_warn("the menus' icons would not load: " + error);
            return made;
        }
        std::vector<uint8_t> coverage(image.pixels.size());
        for (std::size_t index = 0; index < image.pixels.size(); ++index) {
            coverage[index] = static_cast<uint8_t>(image.pixels[index] >> 24);
        }
        // The strip's cells are large enough that twice their size finds
        // the edge closely enough.
        made.texels = coverage_to_distance_field(coverage, image.width, image.height, 2);
        made.width = image.width;
        made.height = image.height;
        return made;
    }();
    if (field.texels.empty()) return false;
    texture.upload_alpha8(field.texels.data(), field.width, field.height);
    texture.set_linear_filtering(true);
    return texture.valid();
}

// One cell, square, into `rect`. A device sits in a band across the middle of
// its cell, half as tall as it is wide.
inline void draw_ui_icon(QuadRenderer& quads, const Texture& texture, UiIcon icon,
                         const PixelRect& rect, const Color& color) {
    const float cells = static_cast<float>(static_cast<int>(UiIcon::Count));
    const float cell = static_cast<float>(static_cast<int>(icon));
    quads.draw_distance_field(rect, texture, color, cell / cells, 0.0f, (cell + 1.0f) / cells, 1.0f);
}

}  // namespace ds
