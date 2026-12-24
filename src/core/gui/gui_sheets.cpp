// See gui_sheets.hpp.

#include "core/gui/gui_sheets.hpp"

#include "core/io/posix_file_system.hpp"
#include "core/item/inventory.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/background.hpp"
#include "core/texture/icon_sheet.hpp"

namespace mc::gui {

namespace {

void put(std::vector<u8>& rgba, int x, int y, u8 r, u8 g, u8 b, u8 a)
{
    u8* p = &rgba[(usize(y) * kGuiSheetEdge + usize(x)) * 4];
    p[0] = r;
    p[1] = g;
    p[2] = b;
    p[3] = a;
}

// One 200 x 20 button row in a1.1.2's shape: a one-pixel outline, a light edge
// along the top and left, and a dark one along the right and, two pixels thick,
// the bottom. The corners where the two meet are the face's. `light` and `dark`
// equal to `face` make the flat, disabled one.
void buttonRow(std::vector<u8>& rgba, int top, u32 face, u32 light, u32 dark)
{
    constexpr int kRight = kButtonSheetWidth - 1, kBottom = kButtonHeight - 1;
    for (int y = 0; y < kButtonHeight; ++y) {
        for (int x = 0; x < kButtonSheetWidth; ++x) {
            const bool lit = x == 1 || y == 1;
            const bool shaded = x == kRight - 1 || y >= kBottom - 2;
            u32 c = lit == shaded ? face : lit ? light : dark;
            if (x == 0 || y == 0 || x == kRight || y == kBottom) {
                c = 0;
            }
            put(rgba, x, top + y, u8(c >> 16), u8(c >> 8), u8(c), 255);
        }
    }
}

// A stand-in a field of another original class; see the header for what goes where and why.
void buildGuiStandIn(std::vector<u8>* out)
{
    std::vector<u8>& rgba = *out;
    rgba.assign(usize(kGuiSheetEdge) * kGuiSheetEdge * 4, 0);
    // The hotbar strip, 182 x 22, with nine bevelled slots 20 apart.
    for (int y = 0; y < 22; ++y) {
        for (int x = 0; x < 182; ++x) {
            const bool edge = x == 0 || y == 0 || x == 181 || y == 21;
            if (edge) {
                put(rgba, x, y, 16, 16, 16, 230);
            } else {
                put(rgba, x, y, 58, 58, 62, 200);
            }
        }
    }
    for (int slot = 0; slot < item::kHotbarSlots; ++slot) {
        const int left = 2 + slot * 20;
        for (int y = 2; y < 20; ++y) {
            for (int x = left; x < left + 18; ++x) {
                const bool dark = x == left || y == 2;
                const bool light = x == left + 17 || y == 19;
                if (dark) {
                    put(rgba, x, y, 22, 22, 26, 230);
                } else if (light) {
                    put(rgba, x, y, 112, 112, 118, 230);
                } else {
                    put(rgba, x, y, 38, 38, 42, 210);
                }
            }
        }
    }
    // The selection box, 24 x 22: a two-pixel light frame.
    for (int y = 0; y < 22; ++y) {
        for (int x = 0; x < 24; ++x) {
            if (x < 2 || y < 2 || x >= 22 || y >= 20) {
                put(rgba, x, 22 + y, 236, 236, 236, 255);
            }
        }
    }
    // The three button rows.
    // Plain colours as light and as far apart as a1.1.2's, so the menus read the
    // same with a pack and without.
    buttonRow(rgba, kButtonDisabledV, 0x2C2C2C, 0x2C2C2C, 0x2C2C2C);
    buttonRow(rgba, kButtonNormalV, 0x6F6F6F, 0xAAAAAA, 0x565656);
    buttonRow(rgba, kButtonHoveredV, 0x7E88BF, 0xBEC7FF, 0x5C669D);
}

// Core's heart/armour/bubble stand-in, plus the crosshair `icons.png` keeps
// in its first 16 x 16 cell: a thin plus, white, for the inverting blend.
void buildIconsStandIn(std::vector<u8>* out)
{
    texture::buildIconStandIn(out);
    std::vector<u8>& rgba = *out;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            put(rgba, x, y, 0, 0, 0, 0);
        }
    }
    for (int i = 3; i <= 11; ++i) {
        put(rgba, i, 7, 255, 255, 255, 255);
        put(rgba, 7, i, 255, 255, 255, 255);
    }
}

// libctru's console font, **each glyph left-aligned by its own empty
// columns**, then measured by core with a1.1.2's rule (last lit column + 2).
//
// core/gui/text's fontFromBitmap removes only the margin every glyph shares,
// which keeps a console font's grid: libctru centres its glyphs in the cell,
// so "l" and "A" advance 7 and 8 and text reads nearly monospaced. On the 3DS
// that suits a small panel; on a TV it pushed a1.1.2's own labels ("Render
// distance: NORMAL") out of the 150-wide buttons the original sized for its
// proportional font. Aligning per glyph gives the proportions the layouts
// assume. The space keeps core's forced advance.
void buildFallbackFont(const u8* table, texture::FontImage* out)
{
    out->rgba.assign(texture::kFontBytes, 0);
    out->sourceEdge = texture::kFontEdge;
    for (int code = 0; code < 256; ++code) {
        const u8* rows = table + usize(code) * 8;
        u8 used = 0;
        for (int row = 0; row < 8; ++row) {
            used |= rows[row];
        }
        int shift = 0;
        while (shift < 7 && used != 0 && (used & (0x80 >> shift)) == 0) {
            ++shift;
        }
        const int cellX = (code % texture::kFontGlyphsPerEdge) * texture::kFontCellPixels;
        const int cellY = (code / texture::kFontGlyphsPerEdge) * texture::kFontCellPixels;
        for (int row = 0; row < 8; ++row) {
            const u8 bits = u8(rows[row] << shift);
            for (int col = 0; col < 8; ++col) {
                if ((bits & (0x80 >> col)) != 0) {
                    u8* texel = &out->rgba[(usize(cellY + row) * texture::kFontEdge
                                            + usize(cellX + col)) * 4];
                    texel[0] = texel[1] = texel[2] = texel[3] = 255;
                }
            }
        }
    }
    texture::measureGlyphWidths(out->rgba.data(), out->widths);
}

}  // namespace

bool GuiSheets::init(MakeSheet make, const std::vector<u8>& terrainRgba, const u8* consoleFont)
{
    make_ = make;
    std::vector<u8> sheet;
    buildGuiStandIn(&sheet);
    if (!gui.create(make_, kGuiSheetEdge, kGuiSheetEdge)) {
        return false;
    }
    gui.upload(sheet.data());

    buildIconsStandIn(&sheet);
    if (!icons.create(make_, kGuiSheetEdge, kGuiSheetEdge)) {
        return false;
    }
    icons.upload(sheet.data());

    // No pack path: core falls back to the atlas's own dirt tile.
    io::PosixFileSystem fs;
    texture::AtlasImage atlas;
    atlas.rgba = terrainRgba;
    std::vector<u8> tile;
    texture::buildBackground(fs, "", atlas, &tile);
    if (tile.size() == texture::kBackgroundBytes
        && background.create(make_, texture::kBackgroundEdge, texture::kBackgroundEdge)) {
        background.upload(tile.data());
    }

    buildFallbackFont(consoleFont, &fallbackFont_);
    font = fallbackFont_;
    return !font.empty();
}

void GuiSheets::setGui(const std::vector<u8>& guiRgba)
{
    if (guiRgba.size() == usize(kGuiSheetEdge) * kGuiSheetEdge * 4) {
        gui.upload(guiRgba.data());
        return;
    }
    std::vector<u8> sheet;
    buildGuiStandIn(&sheet);
    gui.upload(sheet.data());
}

void GuiSheets::setWindow(gui::ArtSheet sheet, const std::vector<u8>& rgba)
{
    const int i = int(sheet);
    if (rgba.size() != usize(kGuiSheetEdge) * kGuiSheetEdge * 4) {
        // The pack has none. The texture is left alone rather than destroyed:
        // `hasWindow` is what the screen reads, and a texture the GPU may
        // still be holding is not something to free mid-frame.
        hasWindow[i] = false;
        return;
    }
    if (!window[i].valid() && !window[i].create(make_, kGuiSheetEdge, kGuiSheetEdge)) {
        hasWindow[i] = false;
        return;
    }
    window[i].upload(rgba.data());
    hasWindow[i] = true;
}

void GuiSheets::setVignette(const std::vector<u8>& rgba)
{
    int edge = 1;
    while (usize(edge) * usize(edge) * 4 < rgba.size()) {
        edge *= 2;
    }
    hasVignette = !rgba.empty() && usize(edge) * usize(edge) * 4 == rgba.size()
                  && ((vignette.valid() && vignette.width() == edge)
                      || vignette.create(make_, edge, edge));
    if (hasVignette) {
        vignette.upload(rgba.data());
    }
}

void GuiSheets::setIcons(const std::vector<u8>& iconsRgba)
{
    if (iconsRgba.size() == usize(kGuiSheetEdge) * kGuiSheetEdge * 4) {
        icons.upload(iconsRgba.data());
        return;
    }
    std::vector<u8> sheet;
    buildIconsStandIn(&sheet);
    icons.upload(sheet.data());
}

void GuiSheets::setBackground(const std::vector<u8>& tile)
{
    if (tile.size() == texture::kBackgroundBytes && background.valid()) {
        background.upload(tile.data());
    }
}

void GuiSheets::shutdown()
{
    gui.destroy();
    icons.destroy();
    background.destroy();
    vignette.destroy();
    hasVignette = false;
    for (int i = 0; i < kWindowSheetCount; ++i) {
        window[i].destroy();
        hasWindow[i] = false;
    }
}

}  // namespace mc::gui
