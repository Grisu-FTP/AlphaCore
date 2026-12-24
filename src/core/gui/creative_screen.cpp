// The Creative palette window. See creative.hpp.

#include "core/gui/creative_screen.hpp"

#include "core/gui/container_art.hpp"
#include "core/gui/creative_layout.hpp"
#include "core/gui/item_icon.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/item/creative_palette.hpp"
#include "core/item/registry.hpp"

#include <cmath>
#include <cstdio>

namespace mc::gui {

namespace {

// a1.1.2's own GUI greys, the same ones container.cpp draws a window with when
// a pack carries no art. Nothing here was chosen -- they are the colours in the
// jar's `inventory.png`, and this window uses them unconditionally because
// there is no picture of a Creative window in a1.1.2 to load instead. There
// could not be: the version has no Creative mode.
constexpr u32 kPanel = 0xFFC6C6C6u;
constexpr u32 kPanelLight = 0xFFFFFFFFu;
constexpr u32 kPanelDark = 0xFF555555u;
constexpr u32 kSocket = 0xFF8B8B8Bu;
constexpr u32 kSocketDark = 0xFF373737u;
// `ee` highlights the slot under the pointer with `-2130706433`. There is no
// pointer here, so it marks the slot the d-pad cursor is on.
constexpr u32 kHighlight = gui::kArtHighlight;
// The pointer's feel, the same numbers as container.cpp's so the two windows
// move alike. See `ContainerScreen::driveStick`.
constexpr gui::PointerFeel kPointerFeel{50.0f, 130.0f, 0.0f};
constexpr float kPointerMargin = 24.0f;
// a1.1.2's `drawGradientRect(0, 0, width, height, -1072689136, -804253680)`,
// the darkening every container screen puts over the world behind it.
constexpr u32 kDimTop = 0xC0101010u;
constexpr u32 kDimBottom = 0xD0101010u;

// The icon sheet: one cell per slot, `kCellScale` times a1.1.2's sixteen so a
// cube's edges land on screen pixels rather than on four-pixel stairs. Four is
// the television's own GUI scale at 1080p, which is the larger of the two
// screens and so the one that would show the stairs -- the same reasoning, and
// the same number, as ContainerScreen's.
constexpr int kCellScale = 4;
constexpr int kCell = gui::kArtSlot * kCellScale;
constexpr int kSheetColumns = 8;
// 54 cells -- the page's 45 and the hand's 9 -- rounded up to whole rows.
constexpr int kSheetRows = (gui::kCreativeCells + kSheetColumns - 1) / kSheetColumns;

// What drawItemIcon leaves alone reads as transparent: the Surface is RGB565
// with no alpha, so an untouched colour no icon uses stands in for it.
constexpr gui::Pixel kKey = gui::rgb565(255, 0, 255);

}  // namespace

bool CreativeScreen::init(MakeSheet make, const std::vector<u8>& terrainRgba,
              const std::vector<u8>& itemsRgba)
{
    shutdown();
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    for (OwnedSheet& t : icons_) {
        if (!t.create(make, kSheetColumns * kCell, kSheetRows * kCell)) {
            return false;
        }
    }
    paletteCells_ = gui::creativePageCount() * gui::kCreativePerPage;
    cells_.assign(usize(paletteCells_ + gui::kCreativeColumns) * kCell * kCell, kKey);
    cellDrawn_.assign(usize(paletteCells_ + gui::kCreativeColumns), 0);
    warmDone_ = false;
    drawn_ = false;
    return true;
}

void CreativeScreen::shutdown()
{
    for (OwnedSheet& t : icons_) {
        t.destroy();
    }
}

void CreativeScreen::setSheets(const std::vector<u8>& terrainRgba,
                               const std::vector<u8>& itemsRgba)
{
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    invalidateCells();
    drawn_ = false;  // the icons are redrawn on the next build()
}

void CreativeScreen::setAnimatedItemsTile(int tile, const u8* texels)
{
    if (items_.size() != texture::kAtlasBytes) {
        return;
    }
    texture::blitTile(items_.data(), tile, texels);
    // Only the cells showing this tile are stale; the sheet is recomposed only
    // if one of them is on screen.
    const auto showsTile = [&](item::ItemId id) {
        if (id == 0) {
            return false;
        }
        const item::ItemDef& def = item::def(id);
        return def.known && def.sheet != item::IconSheet::Terrain && int(def.icon) == tile;
    };
    const int base = cursor_.page * gui::kCreativePerPage;
    for (int slot = 0; slot < paletteCells_; ++slot) {
        if (cellDrawn_[usize(slot)] != 0 && showsTile(item::paletteItem(slot))) {
            cellDrawn_[usize(slot)] = 0;
            warmDone_ = false;
            if (slot >= base && slot < base + gui::kCreativePerPage) {
                drawn_ = false;
            }
        }
    }
    for (int h = 0; h < gui::kCreativeColumns; ++h) {
        if (showsTile(handItems_[h])) {
            cellDrawn_[usize(paletteCells_ + h)] = 0;
            drawn_ = false;
        }
    }
}

void CreativeScreen::invalidateCells()
{
    for (u8& d : cellDrawn_) {
        d = 0;
    }
    warmDone_ = false;
}

void CreativeScreen::drawCell(int slot, item::ItemId id)
{
    gui::Pixel* pixels = cells_.data() + usize(slot) * kCell * kCell;
    for (int i = 0; i < kCell * kCell; ++i) {
        pixels[i] = kKey;
    }
    gui::Surface surface;
    surface.pixels = pixels;
    surface.strideX = 1;
    surface.strideY = kCell;
    surface.width = kCell;
    surface.height = kCell;
    gui::IconSheets sheets;
    sheets.terrain = terrain_.data();
    sheets.items = items_.data();
    gui::drawItemIcon(surface, 0, 0, kCell, sheets, id);
    cellDrawn_[usize(slot)] = 1;
}

void CreativeScreen::warm(int maxCells)
{
    if (warmDone_ || paletteCells_ == 0) {
        return;
    }
    const int pages = gui::creativePageCount();
    // The page the player is on, then the ones either side of it, outwards.
    for (int d = 0; d < pages && maxCells > 0; ++d) {
        for (int side = 0; side < 2 && maxCells > 0; ++side) {
            const int page = cursor_.page + (side == 0 ? d : -d);
            if (page < 0 || page >= pages || (d == 0 && side == 1)) {
                continue;
            }
            for (int i = 0; i < gui::kCreativePerPage && maxCells > 0; ++i) {
                const int slot = page * gui::kCreativePerPage + i;
                if (cellDrawn_[usize(slot)] == 0) {
                    const item::ItemId id = item::paletteItem(slot);
                    if (id != 0) {
                        drawCell(slot, id);
                        --maxCells;
                    }
                }
            }
        }
    }
    if (maxCells > 0) {
        warmDone_ = true;  // nothing was left to draw
    }
}

void CreativeScreen::open()
{
    open_ = true;
    // The page and the cursor are kept -- see the header. What is checked is
    // that they are still somewhere real: a zero step through `creativeStep`
    // clamps both, which is the one place that rule is written down.
    cursor_ = gui::creativeStep(cursor_, 0, 0);
    drawn_ = false;
    pointerShown_ = false;
    stick_.reset();
    turn_.reset();
    marked_ = true;
    fingerOnly_ = false;
}

bool CreativeScreen::goToPage(int page)
{
    if (page < 0 || page >= gui::creativePageCount() || page == cursor_.page) {
        return false;
    }
    cursor_.page = page;
    return true;
}

void CreativeScreen::centredOrigin(int screenWidth, int screenHeight, int* x, int* y) const
{
    *x = (screenWidth - gui::kCreativeWidth) / 2;
    *y = (screenHeight - gui::kCreativeHeight) / 2;
}

void CreativeScreen::snapPointer()
{
    const gui::SlotRect r = gui::creativeCellRect(cursor_.cell);
    pointerX_ = float(r.x + r.w / 2);
    pointerY_ = float(r.y + r.h / 2);
    hovering_ = true;
}

void CreativeScreen::updateHover()
{
    const int cell = gui::creativeCellAt(int(pointerX_), int(pointerY_));
    hovering_ = cell >= 0;
    if (hovering_) {
        cursor_.cell = cell;
    }
}

void CreativeScreen::driveStick(const CreativeInput& input)
{
    // As `ContainerScreen::driveStick`, from core/gui/stick_pointer.hpp.
    if (!pointerShown_) {
        snapPointer();
    }
    stick_.placeAt(pointerX_, pointerY_);
    const gui::StickPointer::Result moved = stick_.tick(
        input.pointerX, input.pointerY, input.dt, -kPointerMargin, -kPointerMargin,
        float(gui::kCreativeWidth) + 2.0f * kPointerMargin,
        float(gui::kCreativeHeight) + 2.0f * kPointerMargin, kPointerFeel);
    if (moved.stepX != 0 || moved.stepY != 0) {
        pointerShown_ = true;
        cursor_ = gui::creativeStep(cursor_, moved.stepX, moved.stepY);
        snapPointer();
    } else if (moved.moved) {
        pointerShown_ = true;
        pointerX_ = stick_.x();
        pointerY_ = stick_.y();
    }
}

bool CreativeScreen::update(const CreativeInput& input, item::Inventory& inventory)
{
    if (!open_) {
        return false;
    }
    if (input.close) {
        return true;
    }

    // **A copy, not a move.** The palette is a catalogue and holds nothing, so
    // taking from it fills a slot with a fresh stack and leaves the catalogue
    // exactly as it was. The count is the item's own maximum, which is what
    // Creative means by "as many as you want" without an infinite-stack concept
    // the save format has nowhere to put. This is 3DAlpha's `takeFromPalette`.
    const auto takeHere = [this, &inventory]() {
        const int index = gui::creativePaletteIndex(cursor_);
        const item::ItemId id = index < 0 ? item::ItemId(0) : item::paletteItem(index);
        if (id == 0) {
            return;  // past the end of the last page, which is short
        }
        inventory.set(inventory.selected, id, i8(item::def(id).stack));
        ++serial_;
    };

    int pageStep = input.pageStep;
    int handStep = input.handStep;
    if (input.fingerOnly) {
        turn_.reset();  // the stick is the player's, and may be held when it comes back
    } else {
        switch (turn_.step(input.turnX, input.turnY, input.dt)) {
        case gui::StickStep::Left:
            handStep = -1;
            break;
        case gui::StickStep::Right:
            handStep = 1;
            break;
        case gui::StickStep::Up:
            pageStep = -1;
            break;
        case gui::StickStep::Down:
            pageStep = 1;
            break;
        case gui::StickStep::None:
            break;
        }
    }
    if (pageStep != 0) {
        goToPage(cursor_.page + pageStep);
    }
    if (handStep != 0) {
        const int n = gui::kCreativeColumns;
        inventory.selected = ((inventory.selected + handStep) % n + n) % n;
        ++serial_;
    }

    if (input.fingerOnly != fingerOnly_) {
        fingerOnly_ = input.fingerOnly;
        marked_ = !fingerOnly_;
    }
    // **The pointer follows the stick, or the finger.** A touch or the d-pad
    // puts it away and works on the cell they name; the stick brings it back.
    if (input.touched) {
        pointerShown_ = false;
        stick_.reset();
        // A tap on the hand picks a slot and is not a place for the cursor.
        const int cell = gui::creativeCellAt(input.touchX, input.touchY);
        marked_ = cell >= gui::kCreativePerPage ? marked_ : cell >= 0;
    } else if (input.stepX != 0 || input.stepY != 0) {
        pointerShown_ = false;
        stick_.reset();
        marked_ = true;
    } else if (input.mouseMoved) {
        pointerShown_ = true;
        stick_.reset();
        pointerX_ = float(input.mouseX);
        pointerY_ = float(input.mouseY);
    } else {
        driveStick(input);
    }
    if (pointerShown_) {
        updateHover();
        marked_ = true;
    }
    // A press acts on what is under the pointer while it is out, and on
    // nothing when it is over none. With nothing marked it only brings the mark
    // back.
    const bool aimed = pointerShown_ ? hovering_ : marked_;
    if (!marked_ && !input.touched && (input.take || input.give)) {
        marked_ = true;
    }

    // A finger, which works this screen whether or not it has the buttons.
    if (input.touched) {
        const int arrow = gui::creativeArrowAt(input.touchX, input.touchY);
        if (arrow != 0) {
            goToPage(cursor_.page + arrow);
        } else {
            const int cell = gui::creativeCellAt(input.touchX, input.touchY);
            if (cell >= gui::kCreativePerPage) {
                // **The hand: the slot a take lands in.** The cursor stays where it
                // was, because A on a hand cell empties it, and the next press
                // after picking a slot is an A that should fill it.
                inventory.selected = cell - gui::kCreativePerPage;
                ++serial_;
            } else if (cell >= 0) {
                cursor_.cell = cell;
                takeHere();
            }
        }
    }

    // **The pager is part of the step**, which is core's: running off either end
    // of the catalogue turns the page. See `gui::creativeStep`.
    if (input.stepX != 0 || input.stepY != 0) {
        cursor_ = gui::creativeStep(cursor_, input.stepX, input.stepY);
    }

    if (input.take && pointerShown_) {
        const int arrow = gui::creativeArrowAt(int(pointerX_), int(pointerY_));
        if (arrow != 0) {
            goToPage(cursor_.page + arrow);
        }
    }
    if (input.take && aimed) {
        if (cursor_.cell >= gui::kCreativePerPage) {
            // **Ours: the hand slot is emptied.** A Creative player needs a way
            // to put something back that does not involve walking out of the
            // window and throwing it on the ground, and the palette is a
            // catalogue -- there is nowhere for the stack to go *to*. a1.1.2
            // has neither this button nor this problem.
            inventory.set(cursor_.cell - gui::kCreativePerPage, 0, 0);
            ++serial_;
        } else {
            takeHere();
        }
    }
    if (input.give && aimed && cursor_.cell < gui::kCreativePerPage) {
        // **The shift-click on the palette**, which is core's and documented
        // there: a full stack into the hand and then the backpack, topping up
        // what is already there first. What does not fit is not anywhere.
        const int index = gui::creativePaletteIndex(cursor_);
        const item::ItemId id = index < 0 ? item::ItemId(0) : item::paletteItem(index);
        if (id != 0 && inventory.giveStack(id)) {
            ++serial_;
        }
    }
    return false;
}

void CreativeScreen::redrawIcons(const item::Inventory& inventory)
{
    const int height = kSheetRows * kCell;
    const int base = cursor_.page * gui::kCreativePerPage;
    // The slot of each cell in cells_, or -1 for a cell with nothing in it.
    // The catalogue above, then the nine slots of the hand below it. The last
    // page is short -- 149 is not a multiple of 45 -- and `paletteItem` answers
    // 0 past the end, which draws nothing.
    int slotOf[gui::kCreativeCells];
    for (int i = 0; i < gui::kCreativeCells; ++i) {
        slotOf[i] = -1;
        if (i < gui::kCreativePerPage) {
            const item::ItemId id = item::paletteItem(base + i);
            if (id == 0 || base + i >= paletteCells_) {
                continue;
            }
            if (cellDrawn_[usize(base + i)] == 0) {
                drawCell(base + i, id);
            }
            slotOf[i] = base + i;
        } else {
            const int h = i - gui::kCreativePerPage;
            const item::ItemId id = item::ItemId(inventory.at(h).id);
            if (id == 0) {
                continue;
            }
            const int slot = paletteCells_ + h;
            if (cellDrawn_[usize(slot)] == 0 || handItems_[h] != id) {
                drawCell(slot, id);
                handItems_[h] = id;
            }
            slotOf[i] = slot;
        }
    }

    current_ ^= 1;
    OwnedSheet& t = icons_[current_];
    for (int y = 0; y < height; ++y) {
        u8* row = t.row(y);
        const int cellRow = y / kCell, inCell = y % kCell;
        for (int column = 0; column < kSheetColumns; ++column) {
            u8* out = row + column * kCell * 4;
            const int cell = cellRow * kSheetColumns + column;
            const int slot = cell < gui::kCreativeCells ? slotOf[cell] : -1;
            if (slot < 0) {
                for (int x = 0; x < kCell * 4; ++x) {
                    out[x] = 0;
                }
                continue;
            }
            const gui::Pixel* in = cells_.data() + (usize(slot) * kCell + usize(inCell)) * kCell;
            for (int x = 0; x < kCell; ++x, out += 4) {
                const gui::Pixel p = in[x];
                if (p == kKey) {
                    out[0] = out[1] = out[2] = out[3] = 0;
                    continue;
                }
                const int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
                out[0] = u8((r << 3) | (r >> 2));
                out[1] = u8((g << 2) | (g >> 4));
                out[2] = u8((b << 3) | (b >> 2));
                out[3] = 255;
            }
        }
    }
    t.flush();
}

// a1.1.2's panel, its bevel, and a socket sunk into it wherever a slot is --
// the same fills container.cpp falls back to, drawn here unconditionally.
void CreativeScreen::drawPanel(GuiDraw& gui, GuiDraw::List* list, int originX,
                               int originY) const
{
    gui.fill(list, originX, originY, gui::kCreativeWidth, gui::kCreativeHeight, kPanel);
    gui.fill(list, originX, originY, gui::kCreativeWidth, 1, kPanelLight);
    gui.fill(list, originX, originY, 1, gui::kCreativeHeight, kPanelLight);
    gui.fill(list, originX, originY + gui::kCreativeHeight - 1, gui::kCreativeWidth, 1,
             kPanelDark);
    gui.fill(list, originX + gui::kCreativeWidth - 1, originY, 1, gui::kCreativeHeight,
             kPanelDark);

    for (int i = 0; i < gui::kCreativeCells; ++i) {
        const gui::SlotRect r = gui::creativeCellRect(i);
        // The socket is the slot plus the one-pixel bevel a method of another original class
        // counts as part of it.
        const int x = originX + r.x - 1, y = originY + r.y - 1;
        const int size = r.w + 2;
        gui.fill(list, x, y, size, size, kSocket);
        gui.fill(list, x, y, size, 1, kSocketDark);
        gui.fill(list, x, y, 1, size, kSocketDark);
        gui.fill(list, x, y + size - 1, size, 1, kPanelLight);
        gui.fill(list, x + size - 1, y, 1, size, kPanelLight);
    }
}

void CreativeScreen::drawIcon(GuiDraw& gui, GuiDraw::List* list, int cell, int x, int y,
                              int count) const
{
    const Sheet* sheet = icons_[current_].get();
    constexpr int sheetW = kSheetColumns * kCell;
    constexpr int sheetH = kSheetRows * kCell;
    gui.quad(list, sheet, GuiDraw::Blend::Alpha, x, y, gui::kCreativeSlot, gui::kCreativeSlot,
             (cell % kSheetColumns) * kCell, (cell / kSheetColumns) * kCell, kCell, kCell,
             sheetW, sheetH);
    // `RenderItem.renderItemOverlayIntoGUI`: the count at the bottom right of
    // the slot, and above a count of one only.
    if (count > 1) {
        char text[8];
        std::snprintf(text, sizeof(text), "%d", count);
        gui.text(list, x + 17 - gui.textWidth(text), y + 9, text, 0xFFFFFFFFu);
    }
}

void CreativeScreen::build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
                           const item::Inventory& inventory, u32 inventorySerial, bool dim,
                           int originX, int originY)
{
    if (!open_) {
        return;
    }
    if (!drawn_ || cursor_.page != drawnPage_ || inventorySerial != drawnInventory_) {
        redrawIcons(inventory);
        drawnPage_ = cursor_.page;
        drawnInventory_ = inventorySerial;
        drawn_ = true;
    }

    if (dim) {
        // Over the whole panel, television border included: a dimmed world with
        // a bright frame around it would be worse than no dim at all.
        gui.gradient(list, -list->bleedX(), -list->bleedY(), list->width + 2 * list->bleedX(),
                     list->height + 2 * list->bleedY(), kDimTop, kDimBottom);
    }
    drawPanel(gui, list, originX, originY);

    // a field of another original class, which is drawString and not drawStringWithShadow: a1.1.2's
    // container titles are flat dark grey on the panel, and this window is
    // drawn in that language even though the mode is not that version's.
    gui.text(list, originX + gui::kCreativeMargin, originY + gui::kCreativeTitleY, "Creative",
             gui::kArtTitleColour, false);

    const int pages = gui::creativePageCount();
    char page[16];
    std::snprintf(page, sizeof(page), "%d / %d", cursor_.page + 1, pages);
    constexpr int kPageCentre =
        (gui::kCreativeBackX + gui::kCreativeArrowW + gui::kCreativeForwardX) / 2;
    gui.centredText(list, originX + kPageCentre, originY + gui::kCreativeTitleY, page,
                    gui::kArtTitleColour, false);
    // An arrow with no page behind it is drawn grey rather than left out: a
    // control that disappears takes the player's place in the row with it.
    const u32 backInk = cursor_.page > 0 ? gui::kArtTitleColour : kPanelDark;
    const u32 forwardInk = cursor_.page + 1 < pages ? gui::kArtTitleColour : kPanelDark;
    gui.centredText(list, originX + gui::kCreativeBackX + gui::kCreativeArrowW / 2,
                    originY + gui::kCreativeTitleY, "<", backInk, false);
    gui.centredText(list, originX + gui::kCreativeForwardX + gui::kCreativeArrowW / 2,
                    originY + gui::kCreativeTitleY, ">", forwardInk, false);

    const int base = cursor_.page * gui::kCreativePerPage;
    for (int i = 0; i < gui::kCreativeCells; ++i) {
        const gui::SlotRect r = gui::creativeCellRect(i);
        if (i < gui::kCreativePerPage) {
            if (item::paletteItem(base + i) == 0) {
                continue;  // past the end of the last page
            }
            // **No count on a catalogue cell.** The number a palette cell would
            // show is the stack it hands over, not a quantity it holds -- and
            // 64 stamped on 45 cells reads as an inventory that is full.
            drawIcon(gui, list, i, originX + r.x, originY + r.y, 1);
            continue;
        }
        const item::ItemStack& stack = inventory.at(i - gui::kCreativePerPage);
        if (stack.empty()) {
            continue;
        }
        drawIcon(gui, list, i, originX + r.x, originY + r.y, int(stack.count));
    }

    // **The slot the hand is holding**, which is not the cursor's and moves
    // only when it is picked: the hotbar's own selection box, so it reads as the same
    // thing it is in the world. The cursor keeps its bright wash, below. `GuiIngame`'s field draws it 4 px out of the
    // icon on each side, 24 x 24: the whole
    // sprite, where the HUD's copy of it stops two rows short.
    {
        const gui::SlotRect r = gui::creativeCellRect(gui::kCreativePerPage + inventory.selected);
        gui.quad(list, sheets.gui.get(), GuiDraw::Blend::Alpha, originX + r.x - 4, originY + r.y - 4,
                 24, 24, 0, 22, 24, 24, kGuiSheetEdge, kGuiSheetEdge);
    }
    // **The slot the cursor is on, over its icon and not under it.** `ee` draws
    // its hovered-slot wash inside the same loop that draws the items, after
    // `a(mm)` and before the next slot -- so the highlight is on top of the
    // stack it is highlighting. There is no pointer here, so what it marks is
    // where the d-pad is.
    if (pointerShown_ ? hovering_ : marked_) {
        const gui::SlotRect r = gui::creativeCellRect(cursor_.cell);
        gui.fill(list, originX + r.x, originY + r.y, r.w, r.h, kHighlight);
    }
    if (pointerShown_) {
        drawPointer(gui, list, originX + int(std::lround(pointerX_)),
                    originY + int(std::lround(pointerY_)));
    }
}

// The same crosshair as ContainerScreen's.
void CreativeScreen::drawPointer(GuiDraw& gui, GuiDraw::List* list, int x, int y) const
{
    constexpr u32 kBlack = 0xFF000000u;
    constexpr u32 kWhite = 0xFFFFFFFFu;
    gui.fill(list, x - 2, y - 2, 5, 5, kBlack);
    gui.fill(list, x + 2, y - 1, 4, 3, kBlack);
    gui.fill(list, x - 5, y - 1, 4, 3, kBlack);
    gui.fill(list, x - 1, y + 2, 3, 4, kBlack);
    gui.fill(list, x - 1, y - 5, 3, 4, kBlack);
    gui.fill(list, x - 1, y - 1, 3, 3, kWhite);
    gui.fill(list, x, y, 1, 1, kBlack);
    gui.fill(list, x + 2, y, 3, 1, kWhite);
    gui.fill(list, x - 4, y, 3, 1, kWhite);
    gui.fill(list, x, y + 2, 1, 3, kWhite);
    gui.fill(list, x, y - 4, 1, 3, kWhite);
}

}  // namespace mc::gui
