#pragma once

// **The container screen**: a1.1.2's own 176 x 166 window, drawn out of the
// texture pack's `gui/inventory.png` and its three neighbours.
//
// Everything that decides an outcome is core's: `item::ContainerSession` is
// the model of `lo`, `hx`, `id` and `ea`, `item::clickSlot` is what a click
// does, and `gui::buildContainerArt` is where every slot and every rectangle
// of the sheet is. This class is the half core cannot have -- a texture of
// rasterised icons, quads, and a GamePad.
//
// **It used to be laid out in the 3DS bottom screen's 320 x 240**, on
// `gui::buildContainerLayout`, with 24-pixel slots drawn as flat fills. That
// layout is still core's and still right for a 3DS: a 176-pixel window on a
// 320-pixel resistive screen is an 18-pixel target for a fingertip. It is not
// right here. a1.1.2's window fits twice over on either of this console's
// screens, and the pack's art is drawn for it and for nothing else -- so this
// screen is the game's own, and the pack's inventory picture is the picture
// the player sees. See docs/wiiu-port.md: port what a1.1.2 decided, not what
// the 3DS's limits forced.
//
// **A pack with no window art gets the same window drawn as fills.** The art
// is a panel with sockets punched in it and `ContainerArt` already says where
// every socket is, so the fallback is a1.1.2's own greys over the same
// rectangles rather than a second, worse copy of the picture.
//
// The window is drawn wherever the caller puts it -- centred over the darkened
// world on the television, and inside the GamePad's own page on the bottom
// screen, which is the one a finger reaches.

#include "core/gui/container_art.hpp"
#include "core/gui/paint.hpp"
#include "core/gui/smooth_scroll.hpp"
#include "core/gui/stack_drag.hpp"
#include "core/gui/stick_pointer.hpp"
#include "core/item/container_session.hpp"
#include "core/item/inventory.hpp"
#include "core/tick/tick_world.hpp"
#include "core/util/types.hpp"
#include "core/gui/gui_draw.hpp"
#include "core/gui/gui_sheets.hpp"

#include <vector>

namespace mc::gui {

// One frame of GamePad, as the screen means it.
struct ContainerInput {
    bool close = false;        // B, which backs out of every screen here
    bool click = false;        // A pressed, or a touch
    bool rightClick = false;   // Y pressed
    // A held: with a stack on the cursor, dragging over slots selects them and
    // letting go splits the stack evenly between them. Y held drops one in each.
    bool clickHeld = false;
    bool rightHeld = false;    // Y held: makes a touch the right click
    // **X is the shift-click** -- `quickMove`, the whole stack straight to the
    // other half of the screen. X opened this screen and B closes it, so while
    // it is up X has nothing else to do, and this is the one thing a container
    // screen is asked for more than any other.
    bool quickMove = false;    // X or ZR pressed
    bool quickMoveHeld = false;  // ...held: makes a touch the shift-click
    int stepX = 0;             // d-pad, -1, 0 or +1: snaps to the next slot
    int stepY = 0;
    // **The left stick, which drives the pointer.** Dead zone already applied,
    // +1 is right and *down* (the screen's own axes, unlike `PadVec2`). `dt` is
    // the frame's seconds: the pointer moves in pixels per second. A small
    // tilt does not move it freely but steps the cursor slot to slot -- see
    // `ContainerScreen::driveStick`.
    float pointerX = 0.0f, pointerY = 0.0f;
    float dt = 0.0f;
    // **The right stick scrolls an oversized chest**, +1 is down, dead zone
    // already applied. Held, it scrolls at a speed that follows the tilt.
    float scrollY = 0.0f;
    // **Nobody has the buttons here**: the window is worked with a finger alone,
    // and then no slot is marked but the one a finger was on last.
    bool fingerOnly = false;
    bool touched = false;      // a new touch this frame
    // Where it landed, in the window's own pixels -- so the caller, which is
    // the only thing that knows where it drew the window, does the subtraction
    // and this does not have to learn about either screen's layout.
    int touchX = 0, touchY = 0;
    // **A finger that is down**, wherever it has dragged to, in the same window
    // pixels. The inventory's player follows it; it clicks nothing.
    bool touchHeld = false;
    int heldX = 0, heldY = 0;
    // **The mouse's pointer moved this frame**, to here in the same
    // window pixels: the pointer jumps to it and is shown, as the stick's is.
    // Its buttons arrive as `click` / `rightClick` and their holds.
    bool mouseMoved = false;
    int mouseX = 0, mouseY = 0;
};

class ContainerScreen {
public:
    ~ContainerScreen() { shutdown(); }

    // `terrainRgba` and `itemsRgba` are the two 256 x 256 sheets item icons
    // are cut from, as Hud takes them; they are copied.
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

    bool isOpen() const { return session_.isOpen(); }
    // The model behind the screen, for a caller that needs to know what it is on.
    const item::ContainerSession& session() const { return session_; }
    const gui::ContainerArt& art() const { return art_; }

    // `lo`. The cursor starts on the first slot of the hand, which is where
    // the player was already looking.
    void openInventory(const item::Inventory& inventory);

    // **The three screens a block opens** -- `hx` the workbench, `id` the
    // furnace and `ea` a chest, named by `TickWorld::ContainerKind` because that
    // is the seam the click comes through. False, and nothing opened, when the
    // block is not the container it should be: broken, or out of a resident
    // column, between the click and this call.
    //
    // The cursor starts on the first slot that *takes* a stack -- a crafting
    // grid's first cell rather than its take-only result -- which is where the
    // player who clicked the block is about to put something.
    bool openBlock(tick::TickWorld& world, tick::TickWorld::ContainerKind kind, i32 x, int y,
                   i32 z);

    // **The fourth, and it is a chest with no cell.** `EntityMinecart` implements
    // `IInventory` itself, so a chest minecart opens `GuiChest` on the entity --
    // same window, same rules, addressed by the cart's stable id. False when
    // that id is not a live chest cart, which is what a cart broken between the
    // click and this call looks like. See core/item/container_session.hpp.
    bool openMinecartChest(entity::MinecartSystem& carts, u32 cartId);

    // Closes and writes what the screen was holding -- the stack on the cursor
    // and anything left in the crafting grid -- into `out`, returning how many
    // stacks that is. a1.1.2 drops both on the ground; the caller has the pool.
    int close(item::ItemStack* out, int max);

    // One frame. `world` may be null. Returns true when the screen wants to
    // close (B, or the block it was on has gone).
    bool update(const ContainerInput& input, tick::TickWorld* world,
                item::Inventory& inventory);

    // **What a press outside the window threw off the cursor** -- A all of it, Y one.
    // True once per throw, with the stack in `out`; the caller has the pool.
    bool takeThrown(item::ItemStack* out);

    // Bumped whenever a click moved anything, so the caller can redraw its own
    // views of the inventory.
    u32 serial() const { return serial_; }

    // a1.1.2's `((width - xSize) / 2, (height - ySize) / 2)`: where the window
    // goes when it is centred in a screen of this size.
    void centredOrigin(int screenWidth, int screenHeight, int* x, int* y) const;
    // The middle of the slot the cursor is on, in window pixels, for the
    // inventory's player to look at. False when it is on no drawn slot.
    bool cursorCentre(int* x, int* y) const;
    // Where the inventory's player should look: the stick's pointer while it
    // is out, the last touch until the d-pad takes over, else the cursor's slot.
    bool lookTarget(int* x, int* y) const;
    // **The pointer** the left stick moves, in window pixels -- the LCE
    // inventory's crosshair. It is only drawn once the stick has moved it, and
    // is put away again by a touch or the d-pad; `cursor_` is the slot it was
    // last over and what a press acts on while the pointer is away.

    // Appends the window to `list` with its top-left corner at (originX,
    // originY). `dim` draws a1.1.2's darkened backdrop behind it first, which
    // is what a screen over the world wants and a page on the GamePad, which
    // has nothing behind it, does not. `inventorySerial` is the caller's count
    // of inventory edits: a stack picked up while the window is open moves it
    // and no click of this screen's, and the icon sheet is redrawn for either.
    void build(GuiDraw& gui, GuiDraw::List* list, const GuiSheets& sheets,
               const item::Inventory& inventory, u32 inventorySerial, bool dim, int originX,
               int originY);

    // The stack on the cursor and the pointer, for a list drawn over the
    // inventory's player; `build` no longer draws them.
    void buildCursor(GuiDraw& gui, GuiDraw::List* list, int originX, int originY);

private:
    void rebuildArt();
    void redrawIcons(const item::Inventory& inventory);
    int armourTypeOfSlot(int index) const;
    // Marks the cursor's slot again, or not, for a window that has just opened.
    void resetMark();
    bool showsAnimatedTile(const item::Inventory& inventory) const;
    // The window with no pack art behind it: a1.1.2's panel and its sockets,
    // drawn as fills over the rectangles `art_` already names.
    void drawPanel(GuiDraw& gui, GuiDraw::List* list, int originX, int originY);
    void drawIcon(GuiDraw& gui, GuiDraw::List* list, int cell, int x, int y, int count);
    // The LCE crosshair, its hot spot at (x, y).
    void drawPointer(GuiDraw& gui, GuiDraw::List* list, int x, int y);
    // Puts the pointer on the middle of the slot the cursor is on.
    void snapPointer();
    // The cursor one slot over (the d-pad's step, and a flick of the stick's),
    // scrolling a chest at its edge.
    void stepCursor(int dx, int dy);
    // **The stick, LCE's way**: a small tilt snaps slot to slot like the d-pad
    // -- a flick and release steps once, a held light tilt repeats -- and a
    // firm one moves the pointer freely.
    void driveStick(const ContainerInput& input);
    // Re-derives `hovering_` and, over a slot, `cursor_` from the pointer.
    void updateHover();
    // Whether the pointer is on the window or its scroll bar, slot or not.
    bool pointerOnWindow() const;
    void drawChestScrollBar(GuiDraw& gui, GuiDraw::List* list, int originX, int originY);
    // **A chest cluster taller than the jar's own window scrolls under it.**
    // `container.png` is drawn for six rows at most -- a double chest -- and
    // `tick::chestInventoryParts` gathers up to five chests, so a row of three
    // is nine rows and the last three of them get a zero-sized rectangle:
    // drawn by nothing, hit by nothing (see core/gui/container_art.hpp). These
    // two move the window instead, so no slot is unreachable. `scrollChest`
    // moves it by `rows` and answers whether it could; `scrollAtChestEdge` is
    // it applied to a d-pad press that is about to leave the window.
    bool scrollChest(int rows);

    bool scrollAtChestEdge(int dy);

    item::ContainerSession session_;
    gui::ContainerArt art_;
    OwnedSheet icons_[2];  // alternated, so a redraw never lands under the GPU
    int current_ = 0;
    int cursor_ = 0;
    // The pointer, in window pixels, and whether it is over a slot. A click
    // acts on `cursor_` only while it is.
    float pointerX_ = 0.0f, pointerY_ = 0.0f;
    bool hovering_ = false;
    item::ItemStack thrown_;
    // Y held drops one item in every slot the cursor enters; A held shares the
    // cursor's stack out over the slots it crosses.
    gui::StackDrag drag_;
    // **Whether a slot is marked while the pointer is away.** A finger that came
    // down or went off every slot marks none, and none stays marked when it lifts;
    // the next press of the pad brings the mark back.
    bool marked_ = true;
    bool fingerOnly_ = false;  // `ContainerInput::fingerOnly` of the last frame
    // Where the finger that is down landed, and whether it has gone somewhere.
    float landedX_ = 0.0f, landedY_ = 0.0f;
    bool carried_ = false;
    // Whether the crosshair is out: from the first stick movement until a
    // touch or the d-pad.
    bool pointerShown_ = false;
    // The last touch is where the pointer sits until the d-pad moves the cursor.
    bool touchLook_ = false;
    float lookX_ = 0.0f, lookY_ = 0.0f;  // where the finger is, or last was
    gui::StickPointer stick_;  // the stick's gesture so far
    // The top chest row the window shows. Zero on every screen that fits, which
    // is every screen but a cluster of three chests or more.
    int chestScroll_ = 0;
    // The part of a row the stick has scrolled but not stepped; the scroll
    // bar's thumb rides it.
    gui::SmoothScroll scroll_;
    u32 serial_ = 1;
    u32 drawnSerial_ = 0;
    u32 drawnInventory_ = 0;  // the caller's `inventorySerial` at the last redraw
    int animatedTile_ = -1;  // the last `setAnimatedItemsTile`, not drawn yet if due
    bool animatedDue_ = false;
    std::vector<u8> terrain_, items_;
    // The icon sheet is rasterised into this and then converted into the
    // texture; it is held so a redraw allocates nothing. See redrawIcons.
    std::vector<gui::Pixel> scratch_;
};

}  // namespace mc::gui
