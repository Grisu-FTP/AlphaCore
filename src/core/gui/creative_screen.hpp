#pragma once

// **The Creative palette**: the catalogue a Creative player takes things out
// of, drawn as a window in a1.1.2's own visual language beside the nine slots
// they land in.
//
// What is *in* it is core's and is not this file's opinion: `item::paletteSize`
// and `item::paletteItem` walk the generated item table, and
// core/item/creative_palette.hpp carries the whole argument for why a version
// with no Creative mode has a palette at all. This class is the half core
// cannot have -- a texture of rasterised icons, quads, and a GamePad.
//
// **It is not a `ContainerScreen` page, and could not be.** That screen is
// `item::ContainerSession` -- `lo`, `hx`, `id`, `ea` -- where a click *moves* a
// stack between two real inventories and `item::clickSlot` decides what
// happened. The palette holds nothing: it is a catalogue, a click on it copies,
// and there is no second inventory for a stack to come out of. Modelling it as
// a session would mean inventing 149 slots that own nothing, and `gui::
// ContainerArt` has no layout for them. So it is its own window.
//
// **Where everything is, and where the cursor goes next, is core's** --
// core/gui/creative_layout.hpp, which carries the window's picture, the nine
// columns it is nine for, and `creativeStep`'s pager. It is there rather than
// here for the reason `gui::ContainerArt` is: it decides outcomes, it needs no
// GPU, and a host test can reach it. What is left in this file is the texture,
// the quads and the GamePad.
//
// **The buttons.** A on a palette cell fills the selected hand slot with a full
// stack -- a copy, not a move, which is 3DAlpha's `takeFromPalette`. X on one is
// core's `Inventory::giveStack`: the same stack by the top-up-first rule, into
// the hand and then the backpack. **Two selections**: the cursor (bright wash)
// is where A and X act, and the hand slot (the hotbar's selection box) is where
// a take lands. L / R move the latter, and so do the right stick across and a tap
// on the slot: on a gamepad's second screen L / R are the tabs'. A on a hand cell **empties** it -- which is ours, and is the
// only way a Creative player has to throw something away without walking it out
// of the window. ZL and ZR page, the right stick up and down does, and so does the cursor running off either end
// of the grid. B closes.

#include "core/gui/creative_layout.hpp"
#include "core/gui/paint.hpp"
#include "core/gui/stick_cursor.hpp"
#include "core/gui/stick_pointer.hpp"
#include "core/item/inventory.hpp"
#include "core/util/types.hpp"
#include "core/gui/gui_draw.hpp"
#include "core/gui/gui_sheets.hpp"

#include <vector>

namespace mc::gui {

// One frame of GamePad, as this screen means it. The caller reads the pad --
// it is the only thing that knows whether this screen has the buttons at all --
// and this takes what is left.
struct CreativeInput {
    bool close = false;   // B, which backs out of every screen here
    bool take = false;    // A: a stack into the hand, or the hand slot emptied
    bool give = false;    // X: `giveStack`, into the hand and then the backpack
    int pageStep = 0;     // ZL / ZR, -1, 0 or +1 this frame
    int stepX = 0;        // d-pad, -1, 0 or +1
    int stepY = 0;
    // **L / R pick the hand slot a take lands in**, -1, 0 or +1 this frame --
    // the same buttons that walk the hotbar in the world. Wraps like it does.
    int handStep = 0;
    // **The left stick, which drives the pointer** -- ContainerInput's, and for
    // the same reason: dead zone applied, +1 is right and *down*, `dt` seconds.
    float pointerX = 0.0f, pointerY = 0.0f;
    // **The right stick**: the hand slot across, the page up and down. The stick's
    // own sign, +y is up.
    float turnX = 0.0f, turnY = 0.0f;
    float dt = 0.0f;
    bool fingerOnly = false;  // ContainerInput's
    bool touched = false;  // a new touch this frame
    // Where it landed, in the window's own pixels -- so the caller, which is
    // the only thing that knows where it drew the window, does the subtraction
    // and this does not have to learn about either screen's layout.
    int touchX = 0, touchY = 0;
    // **The mouse's pointer moved this frame**, to here in window pixels;
    // ContainerInput's. Its buttons arrive as `take` and `give`.
    bool mouseMoved = false;
    int mouseX = 0, mouseY = 0;
};

class CreativeScreen {
public:
    ~CreativeScreen() { shutdown(); }

    // `terrainRgba` and `itemsRgba` are the two 256 x 256 sheets item icons are
    // cut from, as Hud and ContainerScreen take them; they are copied.
    bool init(MakeSheet make, const std::vector<u8>& terrainRgba,
              const std::vector<u8>& itemsRgba);
    void shutdown();
    void setSheets(const std::vector<u8>& terrainRgba, const std::vector<u8>& itemsRgba);

    // **One animated tile of the items sheet, patched into this screen's own
    // copy.** The compass is a `TextureFX` and not an item (see
    // core/texture/compass_fx.hpp), so the needle only moves where the face is
    // rewritten -- and these icons are rasterised by the CPU out of the copy
    // here, not sampled from the GPU's sheet, so `Renderer::setItemsTile` does
    // not reach them. The redraw is forced rather than trusted to the
    // inventory's serial: nothing about what the player is holding changed.
    void setAnimatedItemsTile(int tile, const u8* texels);

    // **Draws up to `maxCells` icons nobody has asked for yet**, nearest page
    // first, so a page turn finds its cells already rasterised instead of
    // spending the frame on forty-five cubes. Cheap to call every frame: it
    // returns at once when every cell is cached.
    void warm(int maxCells);

    bool isOpen() const { return open_; }
    // The page and the cursor are kept across an open, so the window comes back
    // where the player left it -- a catalogue four pages long that returned to
    // page one every time would be four pages of scrolling per item.
    void open();
    void close() { open_ = false; }

    int width() const { return gui::kCreativeWidth; }
    int height() const { return gui::kCreativeHeight; }

    // a1.1.2's `((width - xSize) / 2, (height - ySize) / 2)`: where the window
    // goes when it is centred in a screen of this size.
    void centredOrigin(int screenWidth, int screenHeight, int* x, int* y) const;

    // One frame. Returns true when the screen wants to close (B). `inventory`
    // is edited in place -- there is one inventory and the hotbar draws the
    // same one -- so the caller redraws its own views when `serial` moves.
    bool update(const CreativeInput& input, item::Inventory& inventory);

    // Bumped whenever this screen changed the inventory, so the caller can
    // redraw the hotbar it is also drawing.
    u32 serial() const { return serial_; }

    // Appends the window to `list` with its top-left corner at (originX,
    // originY). `dim` draws a1.1.2's darkened backdrop behind it first, which
    // is what a screen over the world wants and a page on the GamePad, which
    // has nothing behind it, does not. `inventorySerial` is the caller's count
    // of inventory edits: the icon sheet is redrawn when it or the page moves,
    // and on no other frame.
    void build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
               const item::Inventory& inventory, u32 inventorySerial, bool dim, int originX,
               int originY);

private:
    // Moves to `page`, if there is one, and says whether it did.
    bool goToPage(int page);
    // The left stick: a light tilt steps the cursor cell to cell, a firm one
    // moves the pointer freely. Same feel as `ContainerScreen::driveStick`.
    void driveStick(const CreativeInput& input);
    // Re-derives `hovering_` and, over a cell, the cursor from the pointer.
    void updateHover();
    // Puts the pointer on the middle of the cell the cursor is on.
    void snapPointer();
    void drawPointer(GuiDraw& gui, GuiDraw::List* list, int x, int y) const;

    void redrawIcons(const item::Inventory& inventory);
    // Rasterises `id` into cache slot `slot` (see cells_).
    void drawCell(int slot, item::ItemId id);
    void invalidateCells();
    void drawPanel(GuiDraw& gui, GuiDraw::List* list, int originX, int originY) const;
    void drawIcon(GuiDraw& gui, GuiDraw::List* list, int cell, int x, int y, int count) const;

    bool open_ = false;
    // The page and the cell of the one cursor space the catalogue and the hand
    // share. See core/gui/creative_layout.hpp.
    gui::CreativeCursor cursor_;
    u32 serial_ = 1;
    // What the icon sheet currently holds, so a frame that changed neither
    // rasterises nothing. -1 is "nothing yet", which no page or serial is.
    int drawnPage_ = -1;
    u32 drawnInventory_ = 0;
    bool drawn_ = false;

    OwnedSheet icons_[2];  // alternated, so a redraw never lands under the GPU
    int current_ = 0;
    std::vector<u8> terrain_, items_;
    // **Every icon is drawn once and kept.** An icon is the same picture on
    // whichever page it is on, so a page turn, a stack moving in the hand and
    // the compass's needle each redraw only the cells that changed rather than
    // the whole sheet. Slots 0..paletteCells_ are the catalogue by palette
    // index; the nine after them are the hand, keyed by the item they hold
    // (handItems_). Each is kCell x kCell RGB565 with kKey for "nothing
    // here"; allocated in init so a redraw allocates nothing.
    std::vector<gui::Pixel> cells_;
    std::vector<u8> cellDrawn_;
    item::ItemId handItems_[gui::kCreativeColumns] = {};
    int paletteCells_ = 0;
    bool warmDone_ = false;

    // **The pointer**, in window pixels, and whether it is shown and over a
    // cell. Hidden until the stick moves it; a touch or the d-pad puts it away.
    float pointerX_ = 0.0f, pointerY_ = 0.0f;
    bool pointerShown_ = false;
    bool hovering_ = false;
    // ContainerScreen's: whether a cell is marked while the pointer is away.
    bool marked_ = true;
    bool fingerOnly_ = false;
    gui::StickPointer stick_;  // the stick's gesture so far
    gui::FirmStick turn_;      // the right one's
};

}  // namespace mc::gui
