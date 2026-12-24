#include "core/gui/container_screen.hpp"

#include "core/gui/item_icon.hpp"
#include "core/item/registry.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/gui/paint.hpp"

#include <cmath>
#include <cstdio>

namespace mc::gui {

namespace {

// a1.1.2's own GUI greys, for a pack that carries no window art. `#C6C6C6` is
// the panel, with a white bevel above and left and `#555555` below and right;
// a socket is `#8B8B8B` with the same two bevels the other way round. Nothing
// here was chosen -- they are the colours in the jar's `inventory.png`.
constexpr u32 kPanel = 0xFFC6C6C6u;
constexpr u32 kPanelLight = 0xFFFFFFFFu;
constexpr u32 kPanelDark = 0xFF555555u;
constexpr u32 kSocket = 0xFF8B8B8Bu;
constexpr u32 kSocketDark = 0xFF373737u;
// `ee` highlights the slot under the pointer with `-2130706433`. There is no
// pointer here, so it marks the slot the stick's crosshair is over.
constexpr u32 kHighlight = gui::kArtHighlight;
// a1.1.2's `drawGradientRect(0, 0, width, height, -1072689136, -804253680)`,
// the darkening every container screen puts over the world behind it.
constexpr u32 kDimTop = 0xC0101010u;
constexpr u32 kDimBottom = 0xD0101010u;

// The icon sheet: one cell per slot, `kCellScale` times a1.1.2's sixteen so a
// cube's edges land on screen pixels rather than on four-pixel stairs. Four is
// the television's own GUI scale at 1080p, which is the larger of the two
// screens and so the one that would show the stairs -- the same reasoning as
// `Hud::setIconScale`, at a fixed scale because a slot is 16 GUI pixels
// wherever this window is drawn.
constexpr int kCellScale = 4;
constexpr int kCell = gui::kArtSlot * kCellScale;
constexpr int kSheetColumns = 8;
// The most slots a window shows at once: six rows of a chest and the player's 36. One
// more cell is for the stack on the cursor. Rounded up to whole rows.
constexpr int kMaxCells = 96;
constexpr int kSheetRows = kMaxCells / kSheetColumns;
constexpr int kCursorCell = kMaxCells - 1;
// **A cell is a slot that is shown, counted in order, and not a slot's index**: a chest
// of three or more has more slots than cells, and the rows out of the window need none.
static_assert(gui::kArtChestWindowRows * 9 + item::kMainSlots <= kCursorCell);

// What drawItemIcon leaves alone reads as transparent: the Surface is RGB565
// with no alpha, so an untouched colour no icon uses stands in for it.
constexpr gui::Pixel kKey = gui::rgb565(255, 0, 255);

// Nine, because a chest row is nine slots wide wherever the screen puts it --
// the same number `container_art.cpp` lays them out in.
constexpr int kChestColumns = 9;

// `SlotArmor.backgroundIconIndex`: an empty armour slot shows the outline of
// what goes in it, items.png tiles 15, 31, 47 and 63 -- helmet first.
constexpr int kEmptyArmourTile = 15;

// The pointer's speed in window pixels a second, at a touch of the stick and
// what a full tilt adds, so a small push is precise and a full one crosses the
// window in about a second. No deadzone: the caller's stick has had its own.
constexpr gui::PointerFeel kPointerFeel{50.0f, 130.0f, 0.0f};
// How far past the window's edge the pointer may roam, in window pixels.
constexpr float kPointerMargin = 24.0f;
// How far a finger goes, in window pixels, before it carries what it picked up:
// half a slot, so that a tap at a slot's edge is still a tap.
constexpr float kCarryDistance = 9.0f;
// The scroll bar beside a tall chest: its distance from the window's right edge,
// its top and its width, less the one-pixel bevel around it.
constexpr int kScrollBarGap = 3;
constexpr int kScrollBarTop = 17;
constexpr int kScrollBarWidth = 8;

}  // namespace

// The armour type of screen slot `index` on the player's own screen (result,
// 2 x 2 grid, then the four armour slots), or -1.
int ContainerScreen::armourTypeOfSlot(int index) const
{
    if (session_.kind() != item::ScreenKind::Inventory || index < 5 || index > 8) {
        return -1;
    }
    return index - 5;
}

bool ContainerScreen::init(MakeSheet make, const std::vector<u8>& terrainRgba,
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
    drawnSerial_ = 0;
    return true;
}

void ContainerScreen::shutdown()
{
    for (OwnedSheet& t : icons_) {
        t.destroy();
    }
}

void ContainerScreen::setSheets(const std::vector<u8>& terrainRgba,
                                const std::vector<u8>& itemsRgba)
{
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    drawnSerial_ = 0;  // the icons are redrawn on the next build()
}

void ContainerScreen::resetMark()
{
    marked_ = true;
    fingerOnly_ = false;
    carried_ = false;
}

void ContainerScreen::setAnimatedItemsTile(int tile, const u8* texels)
{
    if (items_.size() != texture::kAtlasBytes) {
        return;
    }
    texture::blitTile(items_.data(), tile, texels);
    animatedTile_ = tile;
    animatedDue_ = true;
}

bool ContainerScreen::showsAnimatedTile(const item::Inventory& inventory) const
{
    const auto shows = [this](const item::ItemStack& stack) {
        if (stack.empty()) {
            return false;
        }
        const item::ItemDef& def = item::def(item::ItemId(stack.id));
        return def.known && def.sheet != item::IconSheet::Terrain
               && int(def.icon) == animatedTile_;
    };
    if (shows(session_.cursor())) {
        return true;
    }
    for (int i = 0; i < session_.slotCount(); ++i) {
        if (shows(session_.slotAt(inventory, i))) {
            return true;
        }
    }
    return false;
}

void ContainerScreen::openInventory(const item::Inventory& inventory)
{
    session_.openInventory(inventory);
    chestScroll_ = 0;
    scroll_.reset();
    drag_.reset();
    rebuildArt();
    // The first slot of the hand: where the player was already looking, and
    // the only part of this screen that was on the last one.
    cursor_ = session_.slotCount() - item::kHotbarSlots;
    snapPointer();
    pointerShown_ = false;
    touchLook_ = false;
    stick_.reset();
    resetMark();
    ++serial_;
    drawnSerial_ = 0;
}

bool ContainerScreen::openBlock(tick::TickWorld& world, tick::TickWorld::ContainerKind kind,
                                i32 x, int y, i32 z)
{
    bool opened = false;
    switch (kind) {
    case tick::TickWorld::ContainerKind::Workbench:
        // `hx` has no tile entity: the grid is the screen's own and dies with
        // it, which is why this one cannot fail.
        session_.openWorkbench(x, y, z);
        opened = true;
        break;
    case tick::TickWorld::ContainerKind::Furnace:
        opened = session_.openFurnace(world, x, y, z);
        break;
    case tick::TickWorld::ContainerKind::Chest:
        opened = session_.openChest(world, x, y, z);
        break;
    }
    if (!opened) {
        return false;
    }
    // The copy the open just pulled is not a furnace finishing something, so
    // the caller is not told to redraw for it.
    session_.takeChanged();
    chestScroll_ = 0;
    scroll_.reset();
    drag_.reset();
    rebuildArt();
    // **The first slot that takes a stack.** On a workbench that is the grid's
    // first cell and not slot 0, which is the take-only result; on a furnace and
    // a chest slot 0 is where something goes in.
    cursor_ = kind == tick::TickWorld::ContainerKind::Workbench ? 1 : 0;
    snapPointer();
    pointerShown_ = false;
    stick_.reset();
    resetMark();
    ++serial_;
    drawnSerial_ = 0;
    return true;
}

// **A chest cart's 27 slots**, which are an entity's and not a cell's:
// `player.displayGUIChest(minecart)` opens `GuiChest` on the cart itself, so the
// window, the click rules and the layout are a chest's exactly. The only thing
// that differs is what the screen is *on*, and `ContainerSession::minecartChest`
// is what says so -- a cart has no cell for a reach check to test.
bool ContainerScreen::openMinecartChest(entity::MinecartSystem& carts, u32 cartId)
{
    if (!session_.openMinecartChest(carts, cartId)) {
        return false;
    }
    session_.takeChanged();
    chestScroll_ = 0;
    scroll_.reset();
    drag_.reset();
    rebuildArt();
    cursor_ = 0;
    snapPointer();
    pointerShown_ = false;
    stick_.reset();
    resetMark();
    ++serial_;
    drawnSerial_ = 0;
    return true;
}

bool ContainerScreen::takeThrown(item::ItemStack* out)
{
    if (thrown_.empty()) {
        return false;
    }
    *out = thrown_;
    thrown_ = item::ItemStack{};
    return true;
}

int ContainerScreen::close(item::ItemStack* out, int max)
{
    const int spilled = session_.close(out, max);
    art_ = gui::ContainerArt{};
    ++serial_;
    return spilled;
}

void ContainerScreen::rebuildArt()
{
    gui::buildContainerArt(session_, &art_, chestScroll_);
    // `buildContainerArt` clamps the scroll itself and reports back what it
    // used, so what is kept here is what was drawn -- an edge test against a
    // row the window is not actually showing would scroll the wrong way.
    chestScroll_ = art_.chestFirstRow;
    if (cursor_ >= art_.slots) {
        cursor_ = art_.slots > 0 ? art_.slots - 1 : 0;
    }
}

bool ContainerScreen::scrollChest(int rows)
{
    if (art_.chestWindowRows <= 0 || art_.chestWindowRows >= art_.chestRows) {
        return false;  // every screen that fits, which is nearly all of them
    }
    const int wanted = art_.chestFirstRow + rows;
    if (wanted < 0 || wanted > art_.chestRows - art_.chestWindowRows) {
        return false;
    }
    chestScroll_ = wanted;
    rebuildArt();
    drawnSerial_ = 0;  // other slots are shown, so the cells are others'
    // **The cursor never scrolls out of sight.** A slot outside the window has
    // no rectangle, so a cursor left on one would be invisible, unmovable by
    // the d-pad -- which steps between rectangles -- and still what A clicks.
    // It comes back to the nearest row of the window, in its own column.
    if (cursor_ >= 0 && cursor_ < session_.containerSlots() && art_.rect[cursor_].w <= 0) {
        const int first = art_.chestFirstRow;
        const int last = first + art_.chestWindowRows - 1;
        int row = cursor_ / kChestColumns;
        row = row < first ? first : (row > last ? last : row);
        cursor_ = row * kChestColumns + cursor_ % kChestColumns;
    }
    return true;
}

void ContainerScreen::snapPointer()
{
    int x = 0, y = 0;
    if (cursorCentre(&x, &y)) {
        pointerX_ = float(x);
        pointerY_ = float(y);
    }
    hovering_ = true;
}

void ContainerScreen::stepCursor(int dx, int dy)
{
    // **Stepping off the top or the bottom of a scrolled chest scrolls
    // it**, and the cursor rides with the content rather than running off
    // the window. Only inside the chest's own slots, so the backpack is
    // still one press below the last row once there is nothing left to
    // scroll to. See `scrollAtChestEdge`.
    if (scrollAtChestEdge(dy)) {
        const int moved = cursor_ + dy * kChestColumns;
        if (moved >= 0 && moved < session_.containerSlots()) {
            cursor_ = moved;
        }
    } else {
        cursor_ = gui::containerArtStep(art_, cursor_, dx, dy);
    }
    snapPointer();
}

void ContainerScreen::driveStick(const ContainerInput& input)
{
    // The rule is core/gui/stick_pointer.hpp's; the cursor and the pointer are
    // this screen's, so it starts from where the pointer is each frame.
    stick_.placeAt(pointerX_, pointerY_);
    const gui::StickPointer::Result moved = stick_.tick(
        input.pointerX, input.pointerY, input.dt, -kPointerMargin, -kPointerMargin,
        float(art_.width) + 2.0f * kPointerMargin, float(art_.height) + 2.0f * kPointerMargin,
        kPointerFeel);
    if (moved.stepX != 0 || moved.stepY != 0) {
        pointerShown_ = true;
        stepCursor(moved.stepX, moved.stepY);
    } else if (moved.moved) {
        pointerShown_ = true;
        pointerX_ = stick_.x();
        pointerY_ = stick_.y();
    }
}

void ContainerScreen::updateHover()
{
    const int slot = gui::containerArtSlotAt(art_, int(pointerX_), int(pointerY_));
    hovering_ = slot >= 0;
    if (hovering_) {
        cursor_ = slot;
    }
}

bool ContainerScreen::pointerOnWindow() const
{
    const float x = pointerX_, y = pointerY_;
    if (x >= 0.0f && y >= 0.0f && x < float(art_.width) && y < float(art_.height)) {
        return true;
    }
    // The scroll bar hangs off the right side; the gap before it counts too.
    if (art_.chestWindowRows <= 0 || art_.chestRows <= art_.chestWindowRows) {
        return false;
    }
    const int bottom = kScrollBarTop + art_.chestWindowRows * gui::kArtSlotPitch + 2;
    return x >= float(art_.width)
           && x < float(art_.width + kScrollBarGap + kScrollBarWidth + 1)
           && y >= float(kScrollBarTop - 1) && y < float(bottom);
}

bool ContainerScreen::cursorCentre(int* x, int* y) const
{
    if (cursor_ < 0 || cursor_ >= art_.slots || art_.rect[cursor_].w <= 0) {
        return false;
    }
    const gui::SlotRect& r = art_.rect[cursor_];
    *x = r.x + r.w / 2;
    *y = r.y + r.h / 2;
    return true;
}

bool ContainerScreen::lookTarget(int* x, int* y) const
{
    if (pointerShown_) {
        *x = int(pointerX_);
        *y = int(pointerY_);
        return true;
    }
    if (touchLook_) {
        *x = int(lookX_);
        *y = int(lookY_);
        return true;
    }
    return cursorCentre(x, y);
}

bool ContainerScreen::scrollAtChestEdge(int dy)
{
    if (dy == 0 || art_.chestWindowRows <= 0 || art_.chestWindowRows >= art_.chestRows) {
        return false;
    }
    if (cursor_ < 0 || cursor_ >= session_.containerSlots()) {
        return false;  // the backpack and the hand scroll nothing
    }
    const int row = cursor_ / kChestColumns;
    const int edge = dy < 0 ? art_.chestFirstRow
                            : art_.chestFirstRow + art_.chestWindowRows - 1;
    if (row != edge) {
        return false;
    }
    return scrollChest(dy);
}

void ContainerScreen::centredOrigin(int screenWidth, int screenHeight, int* x, int* y) const
{
    *x = (screenWidth - art_.width) / 2;
    *y = (screenHeight - art_.height) / 2;
}

bool ContainerScreen::update(const ContainerInput& input, tick::TickWorld* world,
                             item::Inventory& inventory)
{
    if (!session_.isOpen()) {
        drag_.reset();
        return false;
    }
    // A screen whose block has gone closes, which is the only answer that
    // duplicates nothing -- see ContainerSession::pull. The player's own
    // screen has no block and always answers true.
    if (!session_.pull(world)) {
        return true;
    }
    if (session_.takeChanged()) {
        ++serial_;
        drawnSerial_ = 0;
    }
    if (input.close) {
        return true;
    }
    // The furnace's flame and arrow move without anything being clicked.
    rebuildArt();

    // **The mark comes and goes with the buttons**: a window that only a finger
    // works has none until one has been on a slot.
    if (input.fingerOnly != fingerOnly_) {
        fingerOnly_ = input.fingerOnly;
        marked_ = !fingerOnly_;
    }

    // **The right stick scrolls a tall chest smoothly**, before the pointer is
    // placed, so what it is over is what the player sees.
    const bool tall = art_.chestWindowRows > 0 && art_.chestWindowRows < art_.chestRows;
    const int rows = scroll_.step(input.scrollY, input.dt, chestScroll_,
                                  tall ? art_.chestRows - art_.chestWindowRows : 0);
    if (rows != 0) {
        scrollChest(rows);
    }

    // **The pointer follows the stick, or the finger.** A touch or the d-pad
    // puts it away and works on the slot they name; the stick brings it back.
    // Whatever it is over is the cursor.
    int stepDx = input.stepX, stepDy = input.stepY;
    if (input.touched) {
        pointerShown_ = false;
        stick_.reset();
        touchLook_ = true;
        pointerX_ = float(input.touchX);
        pointerY_ = float(input.touchY);
        updateHover();
        landedX_ = pointerX_;
        landedY_ = pointerY_;
        carried_ = false;
        marked_ = hovering_;
    } else if (stepDx != 0 || stepDy != 0) {
        pointerShown_ = false;
        stick_.reset();
        touchLook_ = false;
        marked_ = true;
    } else if (input.touchHeld) {
        // **A finger that is down moves the cursor with it**, so the highlight and
        // any drag follow it; off every slot it marks none.
        pointerShown_ = false;
        stick_.reset();
        pointerX_ = float(input.heldX);
        pointerY_ = float(input.heldY);
        updateHover();
        carried_ = carried_ || std::fabs(pointerX_ - landedX_) > kCarryDistance
                   || std::fabs(pointerY_ - landedY_) > kCarryDistance;
        marked_ = hovering_;
    } else if (input.mouseMoved) {
        // Anywhere on the screen, not only the window's margin: a click off
        // the window throws what the cursor holds, as a1.1.2's does.
        pointerShown_ = true;
        stick_.reset();
        touchLook_ = false;
        pointerX_ = float(input.mouseX);
        pointerY_ = float(input.mouseY);
    } else {
        driveStick(input);
    }
    if (input.touchHeld) {
        // Only where the player looks: hover and the cursor stay with the press.
        touchLook_ = true;
        lookX_ = float(input.heldX);
        lookY_ = float(input.heldY);
    } else if (input.touched) {
        lookX_ = pointerX_;
        lookY_ = pointerY_;
    }
    if (pointerShown_) {
        updateHover();
        marked_ = true;  // for when it is put away
    }
    bool quickMove = input.quickMove, click = input.click, rightClick = input.rightClick;
    if (!marked_ && !input.touched && !input.touchHeld
        && (quickMove || click || rightClick)) {
        // The pad's first press after a finger went off the slots shows where the
        // pad is, rather than act on a slot nobody can see.
        marked_ = true;
        quickMove = click = rightClick = false;
    }

    // **A press acts on the slot under the pointer** while it is out, on nothing
    // when it is over none, and on the d-pad's cursor while it is away. The two
    // modifiers, Y and X, are a *hold* for a finger and a *press* for the pad:
    // taking the hold for the pad too would fire every frame the button was
    // down, which empties a stack one item per frame.
    const bool aimed = input.touched || pointerShown_ ? hovering_ : marked_;
    int clicked = -1;
    int button = 0;
    bool quick = false;
    if (input.touched) {
        if (aimed) {
            clicked = cursor_;
            quick = input.quickMoveHeld;
            button = input.rightHeld ? 1 : 0;
        }
    } else if (stepDx != 0 || stepDy != 0) {
        stepCursor(stepDx, stepDy);
    } else if (quickMove) {
        if (aimed) {
            clicked = cursor_;
            quick = true;
        }
    } else if (click) {
        if (aimed) {
            clicked = cursor_;
        }
    } else if (rightClick) {
        if (aimed) {
            clicked = cursor_;
            button = 1;
        }
    }

    // **Dragging a stack over the slots**, by pad or finger. The rule is core's
    // (core/gui/stack_drag.hpp); a press it takes is not also a click.
    gui::StackDrag::Frame drag;
    drag.here = aimed && cursor_ >= 0 && cursor_ < art_.slots ? cursor_ : -1;
    drag.clicked = clicked;
    drag.one = button == 1;
    drag.quick = quick;
    drag.touched = input.touched;
    drag.touchHeld = input.touchHeld;
    drag.dropOnLift = carried_;
    drag.placePressed = click;
    drag.placeHeld = input.clickHeld;
    drag.onePressed = rightClick;
    drag.oneHeld = input.rightHeld;
    const gui::StackDrag::Result dragged = drag_.update(drag, session_, world, inventory);
    if (dragged.tookClick) {
        clicked = -1;
    }
    if (dragged.changed) {
        ++serial_;
        drawnSerial_ = 0;
    }

    // **A press outside the window throws the stack on the cursor** -- A the
    // whole of it, Y one -- `clickOutside`'s two buttons. The caller spills it.
    // On the window but off every slot it does nothing, as in a1.1.2.
    if (!aimed && !pointerOnWindow() && !(stepDx != 0 || stepDy != 0) && thrown_.empty()
        && !drag_.splitting()) {
        int throwButton = -1;
        if (input.touched) {
            throwButton = input.rightHeld ? 1 : 0;
        } else if (click) {
            throwButton = 0;
        } else if (rightClick) {
            throwButton = 1;
        }
        item::ItemStack thrown;
        if (throwButton >= 0 && session_.throwCursor(throwButton, &thrown)) {
            thrown_ = thrown;
            ++serial_;
            drawnSerial_ = 0;
        }
    }
    if (clicked < 0) {
        return false;
    }
    // **One place, two rules.** `quickMove` is `lo.a(int)`'s shift-click and
    // `click` is `slotClick`; both come back saying whether anything moved,
    // and that answer is what the icon sheet and the HUD are redrawn from.
    const item::SlotClick result = quick ? session_.quickMove(world, inventory, clicked)
                                         : session_.click(world, inventory, clicked, button);
    if (result.changed) {
        ++serial_;
        drawnSerial_ = 0;
    }
    return false;
}

void ContainerScreen::redrawIcons(const item::Inventory& inventory)
{
    const int width = kSheetColumns * kCell;
    const int height = kSheetRows * kCell;
    // **Kept, not made each time.** This is three quarters of a megabyte and
    // a redraw happens on the frame a stack moved, which is a frame like any
    // other -- see CONTRIBUTING.md on allocating inside one.
    scratch_.assign(usize(width) * usize(height), kKey);
    std::vector<gui::Pixel>& pixels = scratch_;
    gui::Surface surface;
    surface.pixels = pixels.data();
    surface.strideX = 1;
    surface.strideY = width;
    surface.width = width;
    surface.height = height;
    gui::IconSheets sheets;
    sheets.terrain = terrain_.data();
    sheets.items = items_.data();

    int next = 0;
    for (int i = 0; i < art_.slots; ++i) {
        if (art_.rect[i].w <= 0) {
            continue;  // a chest row scrolled out of the window
        }
        const int cell = next++;
        const int cellX = (cell % kSheetColumns) * kCell;
        const int cellY = (cell / kSheetColumns) * kCell;
        const item::ItemStack& stack = session_.slotAt(inventory, i);
        if (stack.empty()) {
            const int type = armourTypeOfSlot(i);
            if (type >= 0) {
                gui::drawSheetTile(surface, cellX, cellY, kCell, items_.data(),
                                   kEmptyArmourTile + type * 16);
            }
            continue;
        }
        gui::drawItemIcon(surface, cellX, cellY, kCell, sheets, item::ItemId(stack.id));
        // **The wear bar, over the icon**, which is where
        // `renderItemOverlayIntoGUI` puts it. One cell per *slot* rather than
        // per item id is what makes this possible at all: two pickaxes worn
        // differently are two cells. See `gui::drawWearBar`.
        gui::drawWearBar(surface, cellX, cellY, kCell, int(stack.damage),
                         int(item::def(item::ItemId(stack.id)).durability));
    }
    // And the stack on the cursor, in the last cell.
    if (!session_.cursor().empty()) {
        const item::ItemStack& held = session_.cursor();
        gui::drawItemIcon(surface, (kCursorCell % kSheetColumns) * kCell,
                          (kCursorCell / kSheetColumns) * kCell, kCell, sheets,
                          item::ItemId(held.id));
        // A half-worn tool picked up off a slot keeps its bar while it is on
        // the cursor, which is the only way to tell two of them apart mid-move.
        gui::drawWearBar(surface, (kCursorCell % kSheetColumns) * kCell,
                         (kCursorCell / kSheetColumns) * kCell, kCell, int(held.damage),
                         int(item::def(item::ItemId(held.id)).durability));
    }

    current_ ^= 1;
    OwnedSheet& t = icons_[current_];
    for (int y = 0; y < height; ++y) {
        u8* row = t.row(y);
        for (int x = 0; x < width; ++x) {
            const gui::Pixel p = pixels[usize(y) * usize(width) + usize(x)];
            u8* out = row + x * 4;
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
    t.flush();
}

// a1.1.2's window with no picture of it: the panel, its bevel, and a socket
// sunk into it wherever a slot is. The sockets come from `art_`, so this and
// the pack's own art cannot disagree about where a slot is.
void ContainerScreen::drawPanel(GuiDraw& gui, GuiDraw::List* list, int originX, int originY)
{
    const int w = art_.width, h = art_.height;
    gui.fill(list, originX, originY, w, h, kPanel);
    gui.fill(list, originX, originY, w, 1, kPanelLight);
    gui.fill(list, originX, originY, 1, h, kPanelLight);
    gui.fill(list, originX, originY + h - 1, w, 1, kPanelDark);
    gui.fill(list, originX + w - 1, originY, 1, h, kPanelDark);

    for (int i = 0; i < art_.slots; ++i) {
        const gui::SlotRect& r = art_.rect[i];
        if (r.w <= 0) {
            continue;  // a chest row scrolled out of the window
        }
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

// **The scroll bar of a chest cluster taller than the jar's window**, which
// the art has no room for: the grid fills the window to six pixels of its edge,
// so the bar sits just outside the window's right side, level with the rows it
// scrolls. The thumb is as much of the track as the window is of the cluster,
// never thinner than the track is wide, and rides with `chestFirstRow`.
void ContainerScreen::drawChestScrollBar(GuiDraw& gui, GuiDraw::List* list, int originX,
                                         int originY)
{
    const int rows = art_.chestRows;
    const int window = art_.chestWindowRows;
    if (window <= 0 || rows <= window) {
        return;
    }
    constexpr int kWidth = kScrollBarWidth;
    const int x = originX + art_.width + kScrollBarGap;
    const int top = originY + kScrollBarTop;
    const int height = window * gui::kArtSlotPitch + 1;

    // The groove, bevelled like a socket, then the thumb like a raised button.
    gui.fill(list, x - 1, top - 1, kWidth + 2, height + 2, kSocketDark);
    gui.fill(list, x, top, kWidth, height, kSocket);

    int thumb = height * window / rows;
    if (thumb < kWidth) {
        thumb = kWidth;
    }
    const int span = rows - window;
    const int offset = span <= 0
        ? 0
        : int((height - thumb) * (float(art_.chestFirstRow) + scroll_.fraction())
              / float(span));
    gui.fill(list, x, top + offset, kWidth, thumb, kPanel);
    gui.fill(list, x, top + offset, kWidth, 1, kPanelLight);
    gui.fill(list, x, top + offset, 1, thumb, kPanelLight);
    gui.fill(list, x, top + offset + thumb - 1, kWidth, 1, kPanelDark);
    gui.fill(list, x + kWidth - 1, top + offset, 1, thumb, kPanelDark);
}

void ContainerScreen::drawIcon(GuiDraw& gui, GuiDraw::List* list, int cell, int x, int y,
                               int count)
{
    const Sheet* sheet = icons_[current_].get();
    constexpr int sheetW = kSheetColumns * kCell;
    constexpr int sheetH = kSheetRows * kCell;
    gui.quad(list, sheet, GuiDraw::Blend::Alpha, x, y, gui::kArtSlot, gui::kArtSlot,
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

void ContainerScreen::build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
                            const item::Inventory& inventory, u32 inventorySerial, bool dim,
                            int originX, int originY)
{
    if (!session_.isOpen()) {
        return;
    }
    // **The compass only where there is one.** Its needle moves with every step of
    // a player who walks with this open, and the sheet goes over the air each time
    // it is drawn (gui_feed.hpp).
    if (serial_ != drawnSerial_ || inventorySerial != drawnInventory_
        || (animatedDue_ && showsAnimatedTile(inventory))) {
        redrawIcons(inventory);
        drawnSerial_ = serial_;
        drawnInventory_ = inventorySerial;
    }
    animatedDue_ = false;

    if (dim) {
        // Over the whole panel, television border included: a dimmed world
        // with a bright frame around it would be worse than no dim at all.
        gui.gradient(list, -list->bleedX(), -list->bleedY(),
                     list->width + 2 * list->bleedX(), list->height + 2 * list->bleedY(),
                     kDimTop, kDimBottom);
    }

    // **The pack's picture, or the same window drawn as fills.** `ArtPiece` is
    // one `drawTexturedModalRect` -- one rectangle for every screen but a
    // chest, which is two because its window grows with it.
    const Sheet* window = sheets.windowFor(art_.sheet);
    if (window != nullptr) {
        for (int i = 0; i < art_.pieces; ++i) {
            const gui::ArtPiece& p = art_.piece[i];
            gui.quad(list, window, GuiDraw::Blend::Alpha, originX + p.x, originY + p.y, p.w, p.h,
                     p.u, p.v, p.w, p.h, gui::kArtSheetEdge, gui::kArtSheetEdge);
        }
        for (int i = 0; i < art_.overlays; ++i) {
            const gui::ArtPiece& p = art_.overlay[i];
            gui.quad(list, window, GuiDraw::Blend::Alpha, originX + p.x, originY + p.y, p.w, p.h,
                     p.u, p.v, p.w, p.h, gui::kArtSheetEdge, gui::kArtSheetEdge);
        }
    } else {
        drawPanel(gui, list, originX, originY);
    }

    for (int i = 0; i < art_.titles; ++i) {
        // a field of another original class, which is drawString and not drawStringWithShadow: a1.1.2's
        // container titles are flat dark grey on the panel.
        gui.text(list, originX + art_.titleX[i], originY + art_.titleY[i], art_.title[i],
                 gui::kArtTitleColour, false);
    }

    drawChestScrollBar(gui, list, originX, originY);

    int next = 0;  // the cells as `redrawIcons` gave them out
    for (int i = 0; i < art_.slots; ++i) {
        const gui::SlotRect& r = art_.rect[i];
        if (r.w <= 0) {
            continue;
        }
        const int cell = next++;
        const item::ItemStack& stack = session_.slotAt(inventory, i);
        if (stack.empty() && armourTypeOfSlot(i) < 0) {
            continue;
        }
        drawIcon(gui, list, cell, originX + r.x, originY + r.y, int(stack.count));
    }

    // **The slot under the pointer, over its icon and not under it.** `ee`
    // draws its hovered-slot wash inside the same loop that draws the items,
    // after `a(mm)` and before the next slot -- so the highlight is on top of
    // the stack it is highlighting. With the pointer away it marks the d-pad's
    // slot instead.
    const bool marked = pointerShown_ ? hovering_ : marked_;
    if (marked && cursor_ >= 0 && cursor_ < art_.slots && art_.rect[cursor_].w > 0) {
        const gui::SlotRect& r = art_.rect[cursor_];
        gui.fill(list, originX + r.x, originY + r.y, r.w, r.h, kHighlight);
    }
    for (int i = 0; i < drag_.count(); ++i) {
        const int s = drag_.slot(i);
        if (s >= 0 && s < art_.slots && art_.rect[s].w > 0) {
            const gui::SlotRect& r = art_.rect[s];
            gui.fill(list, originX + r.x, originY + r.y, r.w, r.h, kHighlight);
        }
    }
}

// **The cursor's own list**, drawn after everything else -- the inventory's
// player included, which is a 3D pass over the GUI list and would otherwise
// hide the held stack and the pointer behind it.
void ContainerScreen::buildCursor(GuiDraw& gui, GuiDraw::List* list, int originX, int originY)
{
    if (!session_.isOpen()) {
        return;
    }
    // **The stack on the cursor hangs from the pointer**, centred on it as the
    // mouse's is in a1.1.2, and the crosshair is drawn last so that it is over
    // everything. With the pointer away it sits half a slot off the cursor's
    // slot, so the stack underneath is still readable.
    if (!session_.cursor().empty()) {
        if (pointerShown_) {
            drawIcon(gui, list, kCursorCell,
                     originX + int(std::lround(pointerX_)) - gui::kArtSlot / 2,
                     originY + int(std::lround(pointerY_)) - gui::kArtSlot / 2,
                     int(session_.cursor().count));
        } else if (cursor_ >= 0 && cursor_ < art_.slots && art_.rect[cursor_].w > 0) {
            const gui::SlotRect& r = art_.rect[cursor_];
            drawIcon(gui, list, kCursorCell, originX + r.x + gui::kArtSlot / 2,
                     originY + r.y + gui::kArtSlot / 2, int(session_.cursor().count));
        }
    }
    if (pointerShown_) {
        drawPointer(gui, list, originX + int(std::lround(pointerX_)),
                    originY + int(std::lround(pointerY_)));
    }
}

// **The LCE inventory's cursor**: a white crosshair with a small hollow box at
// its middle, outlined in black so it reads over the pack's light panel and the
// dark world alike. Drawn from fills a GUI pixel wide, eleven across; the hot
// spot is the box's centre, (x, y).
void ContainerScreen::drawPointer(GuiDraw& gui, GuiDraw::List* list, int x, int y)
{
    constexpr u32 kBlack = 0xFF000000u;
    constexpr u32 kWhite = 0xFFFFFFFFu;
    // The outline first: the box and one three-pixel bar a side.
    gui.fill(list, x - 2, y - 2, 5, 5, kBlack);
    gui.fill(list, x + 2, y - 1, 4, 3, kBlack);
    gui.fill(list, x - 5, y - 1, 4, 3, kBlack);
    gui.fill(list, x - 1, y + 2, 3, 4, kBlack);
    gui.fill(list, x - 1, y - 5, 3, 4, kBlack);
    // Then the white: the box's ring and the four one-pixel arms.
    gui.fill(list, x - 1, y - 1, 3, 3, kWhite);
    gui.fill(list, x, y, 1, 1, kBlack);
    gui.fill(list, x + 2, y, 3, 1, kWhite);
    gui.fill(list, x - 4, y, 3, 1, kWhite);
    gui.fill(list, x, y + 2, 1, 3, kWhite);
    gui.fill(list, x, y - 4, 1, 3, kWhite);
}

}  // namespace mc::gui
