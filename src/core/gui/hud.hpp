#pragma once

// The in-game overlay on the TV and the GamePad: a1.1.2's GuiIngame (`GuiIngame`)
// with its hotbar back at the bottom of the screen it belongs to.
//
// Layout is the jar's, read off `GuiIngame`'s method: the hotbar 182 x 22 at
// (w/2 - 91, h - 22), the selection box one pixel outside slot `n` at
// (w/2 - 92 + 20n, h - 23), item icons at (w/2 - 88 + 20n, h - 19), the
// crosshair 16 x 16 at (w/2 - 7, h/2 - 7) drawn with the inverting blend, and
// the hearts, armour and air through core/render/hud_mesh in its original
// placement. The sheets are core/gui/gui_sheets'; stack counts use
// 3DAlpha's 3 x 5 digits until the pack font can draw them.

#include "core/gui/chat_log.hpp"
#include "core/gui/record_message.hpp"
#include "core/item/inventory.hpp"
#include "core/util/types.hpp"
#include "core/gui/gui_draw.hpp"
#include "core/gui/gui_sheets.hpp"

#include <vector>

namespace mc::gui {

struct HudState {
    // **The rows are Survival's alone.** `GuiIngame` draws the hearts, the armour and
    // the bubbles only while `PlayerController.shouldDrawHUD` is true, and a
    // Creative player has nothing for any of the three to count: nothing hurts
    // them (`PlayerVitals::invulnerable`), so a full row of hearts would be a
    // gauge that can only ever read full, and the bubbles would count down an
    // air supply that never runs out. The hotbar and the crosshair stay --
    // Creative still has a hand and still aims. 3DAlpha draws the same line, in
    // `runGame`'s `setHud`/`clearHud` pair.
    //
    // **Dead or alive**, as there: the game-over screen is drawn over the
    // overlay rather than instead of it, so this is not a liveness test.
    bool showVitals = true;
    // Off in third person, where the camera is not the player's eye and a
    // crosshair at the screen's middle aims at nothing.
    bool showCrosshair = true;
    // `GuiIngame`'s eased vignette level, 0..1, or negative for none. Drawn
    // first, under everything else, as the jar does.
    float vignette = -1.0f;
    int health = 20;
    int prevHealth = 20;
    int hurtResistant = 0;
    int armour = 0;
    int air = 300;
    bool eyeInWater = false;
    u32 ticks = 0;  // `GuiIngame`'s field, the overlay's update counter
    float partial = 0.0f;  // the frame's tick fraction, for the pickup pop
    // The record-playing text (`GuiIngame.recordPlayingMessage` and its
    // countdown, 60 ticks), null for none.
    const gui::RecordMessage* record = nullptr;
    const item::Inventory* inventory = nullptr;
    u32 inventorySerial = 0;
};

class Hud {
public:
    ~Hud() { shutdown(); }

    // `terrainRgba` and `itemsRgba` are the two 256 x 256 sheets item icons are
    // cut from; they are copied. `maxIconScale` is the largest GUI scale the icons are
    // drawn sharp at.
    bool init(MakeSheet make, const GuiSheets& sheets, const std::vector<u8>& terrainRgba,
              const std::vector<u8>& itemsRgba, int maxIconScale);
    void shutdown();

    // A texture pack changed: the two sheets item icons are cut from.
    void setSheets(const std::vector<u8>& terrainRgba, const std::vector<u8>& itemsRgba);


    // **One animated tile of the items sheet, patched into this screen's own
    // copy.** The compass is a `TextureFX` and not an item (see
    // core/texture/compass_fx.hpp), so the needle only moves where the face is
    // rewritten -- and these icons are rasterised by the CPU out of the copy
    // here, not sampled from the GPU's sheet, so `Renderer::setItemsTile` does
    // not reach them. `update` then redraws whatever the inventory's
    // serial says, but only a hotbar that shows the tile: the needle moves with
    // every turn of the player, compass or not.
    void setAnimatedItemsTile(int tile, const u8* texels);

    // The GUI scale the icons are rasterised for -- the TV's, which is the
    // larger of the two screens' and so the one that would show the stairs.
    // The GamePad draws the same cells at half of it.
    void setIconScale(int scale);

    // Redraws the hotbar icons if the inventory changed. Once a frame, before
    // build().
    void update(const HudState& state);
    // Appends the overlay to `list`.
    void build(GuiDraw& gui, GuiDraw::List* list, const HudState& state) const;

private:
    void redrawHotbar(const item::Inventory& inventory);
    bool showsAnimatedTile(const item::Inventory& inventory) const;

    const GuiSheets* sheets_ = nullptr;
    OwnedSheet hotbar_[2];  // alternated, so a redraw never lands under the GPU
    int hotbarCurrent_ = 0;
    u32 hotbarSerial_ = 0;
    int animatedTile_ = -1;
    bool animatedDue_ = false;  // the tile changed since the last update()
    int maxIconScale_ = 4;
    int iconScale_ = 4;
    std::vector<u8> terrain_, items_;
};

// **The message list in the bottom left**, which is the other half of `GuiIngame`'s
// overlay: `GuiIngame`'s method walks the first ten lines, skips any aged 200 ticks
// or more, and fades the rest -- line `i` at `i * 9` pixels above
// `height - 48`, white with a shadow over a black strip at half its alpha.
// See core/gui/chat_log.hpp for where those numbers were read from.
//
// Free rather than a member of `Hud` because the log is the App's: it outlives
// the overlay's own state and a single-player world posts to it too.
void drawChat(GuiDraw& gui, GuiDraw::List* list, const gui::ChatLog& chat);

}  // namespace mc::gui
