#include "core/gui/hud.hpp"

#include "core/gui/item_icon.hpp"
#include "core/gui/overlay_effects.hpp"
#include "core/item/registry.hpp"
#include "core/net/name_tag.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/gui/paint.hpp"
#include "core/render/hud_mesh.hpp"

#include <algorithm>
#include <cstdio>

namespace mc::gui {

namespace {

// **The icons are rasterised at the TV's own scale, not at a1.1.2's 16 x 16.**
// core/gui/item_icon draws a block as three parallelograms by inverse-mapping
// each destination pixel, because the 3DS bottom screen has no GPU behind it --
// and at sixteen pixels across, upscaled four times by the GUI, a cube's edges
// become four-pixel stairs and that is what a hotbar on a 1080p TV looked like.
// Asking for the icon at `16 * scale` costs one raster per inventory change and
// lands every one of those pixels on a screen pixel. The tiles are still 16 x 16
// texels, so the *art* is as blocky as a1.1.2's; the silhouette no longer is.
constexpr int kIconUnits = 16;  // what a slot is in GUI units, which is a1.1.2's
int iconCell(int scale) { return kIconUnits * scale; }

// What drawItemIcon leaves alone reads as transparent: the Surface is RGB565
// with no alpha, so an untouched colour no icon uses stands in for it.
constexpr gui::Pixel kKey = gui::rgb565(255, 0, 255);

}  // namespace

bool Hud::init(MakeSheet make, const GuiSheets& sheets, const std::vector<u8>& terrainRgba,
               const std::vector<u8>& itemsRgba, int maxIconScale)
{
    shutdown();
    maxIconScale_ = maxIconScale;
    iconScale_ = std::min(iconScale_, maxIconScale);
    sheets_ = &sheets;
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    for (OwnedSheet& t : hotbar_) {
        if (!t.create(make, item::kHotbarSlots * iconCell(maxIconScale_),
                      iconCell(maxIconScale_))) {
            return false;
        }
    }
    hotbarSerial_ = 0;
    return true;
}

void Hud::setSheets(const std::vector<u8>& terrainRgba, const std::vector<u8>& itemsRgba)
{
    terrain_ = terrainRgba;
    items_ = itemsRgba;
    hotbarSerial_ = 0;  // the icons are redrawn on the next update()
}

void Hud::setAnimatedItemsTile(int tile, const u8* texels)
{
    if (items_.size() != texture::kAtlasBytes) {
        return;
    }
    texture::blitTile(items_.data(), tile, texels);
    animatedTile_ = tile;
    animatedDue_ = true;
}

bool Hud::showsAnimatedTile(const item::Inventory& inventory) const
{
    for (int slot = 0; slot < item::kHotbarSlots; ++slot) {
        const item::ItemStack& stack = inventory.main[slot];
        if (stack.empty()) {
            continue;
        }
        const item::ItemDef& def = item::def(item::ItemId(stack.id));
        if (def.known && def.sheet != item::IconSheet::Terrain
            && int(def.icon) == animatedTile_) {
            return true;
        }
    }
    return false;
}

void Hud::setIconScale(int scale)
{
    const int clamped = scale < 1 ? 1 : (scale > maxIconScale_ ? maxIconScale_ : scale);
    if (clamped == iconScale_) {
        return;
    }
    iconScale_ = clamped;
    hotbarSerial_ = 0;
}

void Hud::shutdown()
{
    for (OwnedSheet& t : hotbar_) {
        t.destroy();
    }
    sheets_ = nullptr;
}

void Hud::redrawHotbar(const item::Inventory& inventory)
{
    const int cell = iconCell(iconScale_);
    const int width = item::kHotbarSlots * cell;
    std::vector<gui::Pixel> pixels(usize(width) * usize(cell), kKey);
    gui::Surface surface;
    surface.pixels = pixels.data();
    surface.strideX = 1;
    surface.strideY = width;
    surface.width = width;
    surface.height = cell;
    gui::IconSheets sheets;
    sheets.terrain = terrain_.data();
    sheets.items = items_.data();
    for (int slot = 0; slot < item::kHotbarSlots; ++slot) {
        const item::ItemStack& stack = inventory.main[slot];
        if (stack.empty()) {
            continue;
        }
        gui::drawItemIcon(surface, slot * cell, 0, cell, sheets, item::ItemId(stack.id));
        // **The wear bar, over the icon.** `renderItemOverlayIntoGUI` draws it
        // after the sprite and in the slot's own space, so a worn pickaxe in
        // the hotbar reads as worn without the player opening anything. Items
        // that do not wear have a durability of zero and draw nothing. See
        // `gui::drawWearBar`.
        gui::drawWearBar(surface, slot * cell, 0, cell, int(stack.damage),
                         int(item::def(item::ItemId(stack.id)).durability));
    }

    hotbarCurrent_ ^= 1;
    OwnedSheet& t = hotbar_[hotbarCurrent_];
    for (int y = 0; y < cell; ++y) {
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

void Hud::update(const HudState& state)
{
    if (state.inventory == nullptr) {
        return;
    }
    if (state.inventorySerial != hotbarSerial_
        || (animatedDue_ && showsAnimatedTile(*state.inventory))) {
        redrawHotbar(*state.inventory);
        hotbarSerial_ = state.inventorySerial;
    }
    animatedDue_ = false;
}

void Hud::build(GuiDraw& gui, GuiDraw::List* list, const HudState& state) const
{
    if (sheets_ == nullptr) {
        return;
    }
    const int w = list->width, h = list->height;
    const int centre = w / 2;
    const Sheet* sheet = sheets_->gui.get();
    const Sheet* icons = sheets_->icons.get();

    if (state.vignette >= 0.0f && sheets_->hasVignette) {
        const u32 c = u32(state.vignette * 255.0f + 0.5f);
        // Over the whole panel, border and all.
        const int edge = sheets_->vignette.width();
        gui.quad(list, sheets_->vignette.get(), GuiDraw::Blend::Vignette, -list->bleedX(),
                 -list->bleedY(), w + 2 * list->bleedX(), h + 2 * list->bleedY(), 0, 0, edge,
                 edge, edge, edge, 0xFF000000u | (c << 16) | (c << 8) | c);
    }

    // `GuiIngame`'s method, in its order: hotbar, selection, crosshair, then the rows.
    gui.quad(list, sheet, GuiDraw::Blend::Alpha, centre - 91, h - 22, 182, 22, 0, 0, 182, 22,
             kGuiSheetEdge, kGuiSheetEdge);
    const int selected = state.inventory != nullptr ? state.inventory->selected : 0;
    gui.quad(list, sheet, GuiDraw::Blend::Alpha, centre - 91 - 1 + selected * 20, h - 22 - 1, 24,
             22, 0, 22, 24, 22, kGuiSheetEdge, kGuiSheetEdge);
    if (state.showCrosshair) {
        gui.quad(list, icons, GuiDraw::Blend::Invert, centre - 7, h / 2 - 7, 16, 16, 0, 0, 16,
                 16, kGuiSheetEdge, kGuiSheetEdge);
    }

    // The hearts, the armour and the bubbles -- Survival's, and not built at
    // all rather than built and drawn empty. **Scoped rather than an early
    // return**: the hotbar's nine item icons are drawn below this, and they are
    // every mode's. See `HudState::showVitals`.
    if (state.showVitals) {
        render::HudInput in;
        in.originalPlacement = true;
        in.screenWidth = w;
        in.screenHeight = h;
        in.health = state.health;
        in.prevHealth = state.prevHealth;
        in.hurtResistant = state.hurtResistant;
        in.armour = state.armour;
        in.air = state.air;
        in.eyeInWater = state.eyeInWater;
        in.updateCounter = state.ticks;
        mesh::DetailVertex rows[render::kHudMaxVertices];
        const int count = render::buildHud(in, rows, render::kHudMaxVertices);
        if (count > 0) {
            gui.raw(list, icons, GuiDraw::Blend::Alpha, rows, count);
        }
    }

    // The nine icons, each its own cell of the hotbar texture, and the stack
    // count over it. **The count is the font's, not a bitmap of our own**: it
    // is `RenderItem.renderItemOverlayIntoGUI`'s, at `x + 19 - 2 - width` and
    // `y + 6 + 3` with its shadow, and above one only.
    // **The sheet is measured by the texture and not by the cell arithmetic.**
    // It is allocated once at `maxIconScale_` and the icons are rasterised into
    // the top-left of it at whatever scale is current, so `kHotbarSlots * cell`
    // is its real width on a 1080p television and on no other. On a 720p one --
    // scale 3, and the mode most of these consoles are in -- every slot sampled
    // a 64-texel window of a 48-texel grid: each icon at three quarters of its
    // size with a slice of the next one beside it. That was "the block icon is
    // wrong and stretched", and normalising by the texture's own size is the
    // whole of the fix: the two cannot disagree again.
    const Sheet* iconsTexture = hotbar_[hotbarCurrent_].get();
    const int cell = iconCell(iconScale_);
    for (int slot = 0; slot < item::kHotbarSlots; ++slot) {
        if (state.inventory == nullptr) {
            break;
        }
        const item::ItemStack& stack = state.inventory->main[slot];
        if (stack.empty()) {
            continue;
        }
        const int x = centre - 90 + slot * 20 + 2;
        const int y = h - 16 - 3;
        const gui::IconRect icon =
            gui::pickupPop(float(x), float(y), int(stack.animationsToGo), state.partial);
        gui.stretched(list, iconsTexture, GuiDraw::Blend::Alpha, icon.x, icon.y, icon.w, icon.h,
                      slot * cell, 0, cell, cell, iconsTexture->width(), iconsTexture->height());
        if (stack.count > 1) {
            char text[8];
            std::snprintf(text, sizeof(text), "%d", int(stack.count));
            gui.text(list, x + 17 - gui.textWidth(text), y + 9, text, 0xFFFFFFFFu);
        }
    }

    // **"Now playing: C418 - 13"**: `GuiIngame`'s record message, 60 ticks, at
    // (w/2, h-48) with the text's y at -4. Fades over its last 20/256 of a
    // second's worth (alpha = f * 256 / 20, capped at 255) and cycles hue with
    // f / 50 at saturation 0.7, brightness 0.6 (`Color.HSBtoRGB`).
    u32 rgb = 0;
    int alpha = 0;
    if (state.record != nullptr
        && gui::recordMessageColour(*state.record, state.partial, &rgb, &alpha)) {
        // `kd.b` -- the jar's unshadowed draw -- not `kd.a`.
        gui.centredText(list, centre, h - 48 - 4, state.record->text,
                        rgb | (u32(alpha) << 24), /*shadow=*/false);
    }
}

void drawChat(GuiDraw& gui, GuiDraw::List* list, const gui::ChatLog& chat)
{
    for (int i = 0; i < chat.count(); ++i) {
        const gui::ChatLine& line = chat[i];
        const int alpha = gui::chatOpacity(line.age);
        if (alpha <= 0 || line.text[0] == '\0') {
            continue;
        }
        const int y = list->height - gui::kChatBottomOffset - i * gui::kChatLineSpacing;
        // `drawRect(2, y - 1, 322, y + 8)` in black at half the text's alpha.
        gui.fill(list, gui::kChatLeft, y - 1, gui::kChatStripWidth, 9,
                 u32(alpha / 2) << 24);
        const u32 ink = 0x00FFFFFFu | (u32(alpha) << 24);
        // **The tag behind a name is grey.** A name has no spaces and stands first: in
        // `<Steve#A456> hello` and in `Steve#A456 joined the session`.
        const std::string_view text(line.text);
        const usize from = text[0] == '<' ? 1 : 0;
        const std::string_view name =
            text.substr(from, text.find_first_of(from != 0 ? ">" : " ", from) - from);
        const usize tag = from + net::untagged(name).size();
        const usize end = from + name.size();
        if (tag == end) {
            gui.text(list, gui::kChatLeft, y, text, ink);
            continue;
        }
        const u32 grey = u32(net::kNameTagGrey) * 0x010101u | (u32(alpha) << 24);
        int x = gui::kChatLeft;
        gui.text(list, x, y, text.substr(0, tag), ink);
        x += gui.textWidth(text.substr(0, tag));
        gui.text(list, x, y, text.substr(tag, end - tag), grey);
        x += gui.textWidth(text.substr(tag, end - tag));
        gui.text(list, x, y, text.substr(end), ink);
    }
}

}  // namespace mc::gui
