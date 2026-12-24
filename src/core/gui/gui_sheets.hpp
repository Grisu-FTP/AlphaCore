#pragma once

// The images every 2D screen draws from, uploaded once: a field of another original class (hotbar,
// selection, buttons), `icons.png` (crosshair, hearts, armour, air), the dirt
// backdrop, and the font.
//
// **Until texture packs load (step 5) they are stand-ins, laid out on the real
// sheets' coordinates** so a pack's sheet drops in with no change to anything
// that draws: a field of another original class's hotbar at (0, 0), selection at (0, 22) and the three
// button rows at v = 46, 66, 86 (disabled, normal, hovered -- `fk`'s
// `46 + 20 * state`); `icons.png`'s crosshair at (0, 0) beside core's heart,
// armour and bubble cells. The art is this project's own: plain dark boxes, a
// bevel, a thin plus. The backdrop is a1.1.2's rule applied to whatever dirt
// the atlas has (core/texture/background), and the font is libctru's console
// font through core/gui/text (data/fonts/README.md).

#include "core/gui/container_art.hpp"
#include "core/gui/sheet.hpp"
#include "core/texture/font.hpp"
#include "core/texture/pack_sheets.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::gui {

// The sizes and the order are the core's: see core/texture/pack_sheets.hpp.
using texture::kGuiSheetEdge;
using texture::kWindowSheetCount;

// `fk`'s sprite rows, by state.
inline constexpr int kButtonDisabledV = 46;
inline constexpr int kButtonNormalV = 66;
inline constexpr int kButtonHoveredV = 86;
inline constexpr int kButtonSheetWidth = 200;
inline constexpr int kButtonHeight = 20;

struct GuiSheets {
    OwnedSheet gui;
    OwnedSheet icons;
    OwnedSheet background;  // one 32 x 32 tile, darkened -- texture::kBackgroundEdge
    // `misc/vignette.png`, square. No stand-in: a pack without it has no dark ring, and
    // the jar's file is never shipped.
    OwnedSheet vignette;
    bool hasVignette = false;
    texture::FontImage font;

    // **A pack's container windows, and nothing when it has none.** Unlike
    // a field of another original class and `icons.png` these have no stand-in: a1.1.2's window art is
    // a picture of a panel with sockets punched in it, and the screen that
    // draws it already knows where every socket is (`gui::ContainerArt`), so
    // a pack with no `inventory.png` gets the same panel drawn as fills rather
    // than a second, worse copy of the picture. See container.cpp.
    OwnedSheet window[kWindowSheetCount];
    bool hasWindow[kWindowSheetCount] = {};

    const Sheet* windowFor(gui::ArtSheet sheet) const
    {
        const int i = int(sheet);
        return hasWindow[i] ? window[i].get() : nullptr;
    }

    // `terrainRgba` is the 256 x 256 terrain atlas the dirt backdrop is cut
    // from when there is no dirt.png; `consoleFont` is libctru's 256 glyphs of 8 rows.
    bool init(MakeSheet make, const std::vector<u8>& terrainRgba, const u8* consoleFont);
    void shutdown();

    // A texture pack's own `icons.png` and dirt backdrop, or the stand-ins
    // again when it has none. `iconsRgba` is 256 x 256; `tile` is one
    // kBackgroundEdge square.
    void setIcons(const std::vector<u8>& iconsRgba);
    // A pack's own a field of another original class -- the hotbar, its selection box and the buttons.
    // Empty puts the stand-in back. The sheet is scaled to 256 x 256, as the
    // atlases are, so an HD pack lands on the same coordinates.
    void setGui(const std::vector<u8>& guiRgba);
    // One of the four container windows, scaled to 256 x 256 the same way.
    // Empty means the pack has none and the screen draws its own panel.
    void setWindow(gui::ArtSheet sheet, const std::vector<u8>& rgba);
    // Of whichever size the pack's was read at, or empty for a pack without one.
    void setVignette(const std::vector<u8>& rgba);
    void setBackground(const std::vector<u8>& tile);
    // The font drawn when a pack supplies none -- libctru's, built once.
    const texture::FontImage& fallbackFont() const { return fallbackFont_; }

private:
    MakeSheet make_ = nullptr;
    texture::FontImage fallbackFont_;
};

}  // namespace mc::gui
