#pragma once

// 2D drawing for everything that is not the world: the in-game overlay and the
// menus.
//
// Everything is quads of mesh::DetailVertex in screen space -- sixteenths of a
// scaled-GUI pixel, top-left origin, the arrangement core/render/hud_mesh and
// chat_mesh already write -- through one shader pair of the port's, which is the only part
// that is not here (`GuiDraw::draw` and the three hooks beside it). A frame
// opens one List per screen, appends quads to it, and draws it; lists batch
// consecutive quads that share a texture and a blend. The GUI size is a1.1.2's
// ScaledResolution: the largest scale that still leaves 320 x 240.
//
// Text follows a1.1.2's font model through core/texture/font: the 16 x 16
// glyph sheet, per-glyph advances, `§` colour codes, and drawStringWithShadow's
// shadow one pixel down and right in `(colour & 0xFCFCFC) >> 2`. The sheet is
// a pack's `default.png` when one is loaded (step 5), and libctru's console
// font otherwise -- data/fonts/README.md.

#include "core/gui/sheet.hpp"
#include "core/mesh/vertex.hpp"
#include "core/play/split_screen.hpp"
#include "core/texture/font.hpp"
#include "core/util/types.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace mc::gui {

class GuiDraw {
public:
    enum class Blend {
        Alpha,   // straight alpha
        Invert,  // a1.1.2's crosshair: ONE_MINUS_DST_COLOR, ONE_MINUS_SRC_COLOR
        Vignette,  // `GuiIngame`'s vignette: ZERO, ONE_MINUS_SRC_COLOR, filtered if it is small
    };

    struct List {
        int width = 0, height = 0;  // scaled GUI size
        int scale = 1;
        // **Where this list's top-left GUI pixel lands on the panel**, in
        // device pixels, and how big the panel is. Both are zero and the full
        // screen respectively unless the list was opened with a border -- see
        // `open` -- and they are what turns a GUI pixel into a clip
        // coordinate, so a list is drawn where it was laid out rather than
        // stretched to whatever it was given.
        int originX = 0, originY = 0;
        int deviceWidth = 0, deviceHeight = 0;

        // **How many of this list's own GUI pixels lie outside it on each
        // side**: the television border, plus whatever the scale did not
        // divide evenly. Nothing here clips, so a backdrop that is meant to be
        // the whole screen -- the dirt behind a menu, the dim behind a screen
        // over the world -- draws from `-bleedX()` across `width + 2 *
        // bleedX()` and covers the panel rather than leaving a black frame
        // around itself. Everything a player reads stays inside the border.
        int bleedX() const
        {
            return (std::max(originX, deviceWidth - originX - width * scale) + scale - 1) / scale;
        }
        int bleedY() const
        {
            return (std::max(originY, deviceHeight - originY - height * scale) + scale - 1)
                   / scale;
        }
        struct Batch {
            const Sheet* texture;
            Blend blend;
            int first;
            int count;
        };
        std::vector<Batch> batches;
    };

    virtual ~GuiDraw() = default;
    GuiDraw(const GuiDraw&) = delete;
    GuiDraw& operator=(const GuiDraw&) = delete;

    // The font every text call draws in.
    void setFont(const texture::FontImage& font);
    bool hasFont() const { return fontTexture_.valid(); }

    // The 256 x 256 sheet `button` cuts from, laid out as a1.1.2's `gui/gui.png`:
    // a pack's, or the stand-in (gui_sheets.hpp). Kept, not copied.
    void setButtons(const Sheet* sheet) { buttons_ = sheet; }

    // Once a frame, before any list is filled; end() once they all are.
    void begin();
    void end();
    // Starts `list` for a `screenWidth` x `screenHeight` target.
    //
    // **`borderPercent` keeps that much of each edge clear** -- a television's
    // overscan, which no console API can ask about, so the player says (see
    // `settings::GameSettings::tvBorder`). The GUI *scale* still comes from the
    // whole panel, so nothing on the screen changes size: what shrinks is the
    // number of a1.1.2 GUI pixels the list has, and `h - 22` therefore lands a
    // border above the bottom of the panel rather than on it. Zero is the
    // original's own layout, to the pixel.
    void open(List* list, int screenWidth, int screenHeight, int borderPercent = 0,
              int scalePercent = 100);

    // **...for a part of a `windowWidth` x `windowHeight` window**, whose corner is the
    // list's (0, 0): drawn with the viewport on that part. The border is the window's,
    // so only where the part lies along its edge.
    void openPane(List* list, const play::Pane& pane, int windowWidth, int windowHeight,
                  int borderPercent, int scalePercent);

    // A textured quad at GUI pixels (x, y, w, h), cut from (u, v, uw, vh) of a
    // `sheetWidth` x `sheetHeight` texture, tinted `argb`.
    void quad(List* list, const Sheet* texture, Blend blend, int x, int y, int w, int h, int u,
              int v, int uw, int vh, int sheetWidth, int sheetHeight, u32 argb = 0xFFFFFFFFu);
    // The same off the pixel grid, for a picture that is being squeezed.
    void stretched(List* list, const Sheet* texture, Blend blend, float x, float y, float w,
                   float h, int u, int v, int uw, int vh, int sheetWidth, int sheetHeight,
                   u32 argb = 0xFFFFFFFFu);
    // A solid rectangle, and a1.1.2's drawGradientRect (top colour to bottom).
    void fill(List* list, int x, int y, int w, int h, u32 argb);
    void gradient(List* list, int x, int y, int w, int h, u32 topArgb, u32 bottomArgb);
    // **A button's picture, outline and all, at any size.** a1.1.2 draws the left
    // half of the sheet's 200 x 20 row and then the right half, so both ends keep
    // their edges; the same is done downwards here, and what is larger than the
    // sheet repeats the inside of it.
    enum class ButtonState { Disabled, Normal, Hovered };  // the sheet's order
    void button(List* list, int x, int y, int w, int h, ButtonState state);
    // Vertices already in this space (hud_mesh's), four per quad.
    void raw(List* list, const Sheet* texture, Blend blend, const mesh::DetailVertex* verts,
             int count);
    // **The same for a list laid out for another panel** (gui_feed.hpp), with the
    // sheet's edges drawn in a hair. Stretched by 1.5, a quad's edge falls on the
    // very middle of a pixel, and that pixel may take the texel outside the cell: an
    // `o` wore the `_` that is above it in the font as a thin line.
    void rawInset(List* list, const Sheet* texture, Blend blend,
                  const mesh::DetailVertex* verts, int count);

    // Text. `scale` multiplies the glyphs, for titles.
    int textWidth(std::string_view str) const;
    void text(List* list, int x, int y, std::string_view str, u32 argb, bool shadow = true,
              int scale = 1);
    void centredText(List* list, int centreX, int y, std::string_view str, u32 argb,
                     bool shadow = true, int scale = 1);

    // Text centred on (centreX, centreY), scaled by a fractional `scale` and turned
    // `degrees` clockwise about that point -- a1.1.2's splash on the title.
    void transformedText(List* list, float centreX, float centreY, std::string_view str,
                         u32 argb, float scale, float degrees);

    // a1.1.2's wrap (core/texture/font), for the GamePad's explanation panel.
    void wrap(std::string_view str, int maxWidth, std::vector<std::string>* lines) const;
    // Draws `str` cut to `maxWidth`, for a name that came off a card.
    void clippedText(List* list, int x, int y, std::string_view str, int maxWidth, u32 argb,
                     bool shadow = true);

    // To the screen that is bound. After `end`.
    virtual void draw(const List& list) = 0;

    // This frame's vertices, which a batch's `first` counts in.
    const mesh::DetailVertex* vertices() const { return writing_; }

    // The font's own advances, for whoever wraps text against them without
    // drawing it here -- `gui::ChatLog` wraps at a1.1.2's 320 GUI pixels.
    const u8* fontWidths() const { return fontWidths_; }

    // a1.1.2's ScaledResolution for a whole screen without a border.
    static void scaledResolution(int width, int height, int* scale, int* scaledWidth,
                                 int* scaledHeight);

protected:
    // `maxVertices`: every quad on every screen in one frame.
    GuiDraw(MakeSheet make, int maxVertices) : make_(make), maxVertices_(maxVertices) {}

    // The white texel, for fills; false without the memory. `dropSheets` before the
    // port's GPU goes.
    bool makeSheets();
    void dropSheets();
    // **This frame's block of `maxVertices`**, of two that take turns: the one the GPU may
    // still be reading is not the one being written. Null without one.
    virtual mesh::DetailVertex* frameVertices(int parity) = 0;
    // The first `count` of it are written.
    virtual void sendVertices(int parity, int count) = 0;

    int parity() const { return parity_; }
    int written() const { return written_; }
    // **GUI sub-pixels to clip space**, as the shader's one uniform: the scale of each
    // axis and the corner the list starts from.
    static void clipTransform(const List& list, float out[4]);

private:
    mesh::DetailVertex* reserve(List* list, const Sheet* texture, Blend blend, int vertices);
    void glyphs(List* list, int x, int y, std::string_view str, u32 argb, bool shadowPass,
                int scale);

    const MakeSheet make_;
    const int maxVertices_;
    OwnedSheet white_;
    OwnedSheet fontTexture_;
    const Sheet* buttons_ = nullptr;
    u8 fontWidths_[256] = {};

    int parity_ = 0;
    int written_ = 0;
    mesh::DetailVertex* writing_ = nullptr;
};

}  // namespace mc::gui
