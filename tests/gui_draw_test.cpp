// The flat drawing both consoles share, and the screens on it, over textures that are
// only memory: every list stays inside what it was given, and what is drawn is there.

#include "core/gui/container_screen.hpp"
#include "core/gui/creative_screen.hpp"
#include "core/gui/gui_draw.hpp"
#include "core/gui/gui_sheets.hpp"
#include "core/gui/hud.hpp"
#include "core/gui/menu_rows.hpp"
#include "core/item/registry.hpp"
#include "core/render/hud_mesh.hpp"
#include "core/texture/compass_fx.hpp"
#include "framework.hpp"

#include <memory>
#include <vector>

using namespace mc;
using gui::GuiDraw;

namespace {

class MemorySheet final : public gui::Sheet {
public:
    bool create(int width, int height) override
    {
        width_ = width;
        height_ = height;
        texels_.assign(usize(width) * usize(height) * 4, 0);
        return true;
    }
    void destroy() override { texels_.clear(); }
    void upload(const u8* rgba) override { texels_.assign(rgba, rgba + texels_.size()); }
    u8* row(int y) override { return texels_.data() + usize(y) * usize(width_) * 4; }
    void flush() override { ++flushes; }
    static int flushes;  // of every sheet
    bool valid() const override { return !texels_.empty(); }
    int width() const override { return width_; }
    int height() const override { return height_; }

private:
    int width_ = 0, height_ = 0;
    std::vector<u8> texels_;
};

int MemorySheet::flushes = 0;

std::unique_ptr<gui::Sheet> makeMemory()
{
    return std::make_unique<MemorySheet>();
}

class MemoryDraw final : public GuiDraw {
public:
    explicit MemoryDraw(int most) : GuiDraw(makeMemory, most), memory_(usize(most) * 2)
    {
        makeSheets();
    }
    void draw(const List&) override {}
    int count() const { return written(); }

protected:
    mesh::DetailVertex* frameVertices(int parity) override
    {
        return memory_.data() + usize(parity) * memory_.size() / 2;
    }
    void sendVertices(int, int) override {}

private:
    std::vector<mesh::DetailVertex> memory_;
};

constexpr int kRoom = 32768;

struct Screen {
    MemoryDraw draw;
    GuiDraw::List list;
    gui::GuiSheets sheets;
    std::vector<u8> tiles = std::vector<u8>(256 * 256 * 4, 0xFF);
    std::vector<u8> font = std::vector<u8>(256 * 8, 0x7E);
    bool ready = false;

    explicit Screen(int most = kRoom) : draw(most)
    {
        ready = sheets.init(makeMemory, tiles, font.data());
        draw.setFont(sheets.font);
        draw.setButtons(sheets.gui.get());
    }
    void begin(int border = 0, int scale = 100)
    {
        draw.begin();
        draw.open(&list, 1280, 720, border, scale);
    }
    // The batches follow one another, whole quads, inside the frame's vertices.
    bool sound() const
    {
        int next = list.batches.empty() ? 0 : list.batches[0].first;
        for (const GuiDraw::List::Batch& batch : list.batches) {
            if (batch.first < next || batch.count <= 0 || batch.count % 4 != 0) {
                return false;
            }
            next = batch.first + batch.count;
        }
        return next <= draw.count();
    }
};

}  // namespace

TEST(a_gui_list_keeps_to_its_vertices)
{
    Screen s(60);
    CHECK(s.ready);
    s.begin();
    for (int i = 0; i < 50; ++i) {
        s.draw.fill(&s.list, i, i, 4, 4, 0xFF112233u);
    }
    CHECK(s.draw.count() <= 60);
    CHECK(s.sound());
    // The next frame starts again.
    s.draw.end();
    s.begin();
    CHECK_EQ(s.draw.count(), 0);
    CHECK(s.list.batches.empty());
}

TEST(a_gui_list_is_smaller_inside_a_border)
{
    Screen s;
    s.begin();
    const int full = s.list.width;
    CHECK(s.list.originX <= 1);  // what whole GUI pixels leave over
    s.begin(5);
    CHECK(s.list.width < full);
    CHECK(s.list.originX > 0);
    CHECK(s.list.originX + s.list.width * s.list.scale <= 1280);
    // What is drawn past the border covers it.
    CHECK(s.list.bleedX() * s.list.scale >= s.list.originX);
}

TEST(clipped_and_wrapped_text_keep_to_their_width)
{
    Screen s;
    s.begin();
    const std::string line = "a world with a rather long name of its own";
    std::vector<std::string> lines;
    s.draw.wrap(line, 80, &lines);
    CHECK(lines.size() > 1);
    for (const std::string& part : lines) {
        CHECK(s.draw.textWidth(part) <= 80);
    }
    const int before = s.draw.count();
    s.draw.clippedText(&s.list, 0, 0, line, 80, 0xFFFFFFFFu);
    const int clipped = s.draw.count() - before;
    s.draw.text(&s.list, 0, 0, line, 0xFFFFFFFFu);
    CHECK(clipped > 0);
    CHECK(s.draw.count() - before - clipped > clipped);
    CHECK(s.sound());
}

TEST(menu_rows_are_drawn_only_where_they_fit)
{
    Screen s;
    s.begin();
    std::vector<gui::MenuRow> rows;
    for (int i = 0; i < 40; ++i) {
        rows.push_back(gui::MenuRow{i, "row", i % 2 == 0 ? "value" : "", true, 0});
        rows.back().versionMark = i % 3 - 1;
    }
    gui::RowStyle style;
    style.width = 260;
    style.height = 22;
    gui::drawMenuRows(s.draw, &s.list, rows, {36, 27, 8}, style, 5, 6);
    CHECK(s.draw.count() > 0);
    CHECK(s.sound());
    const int some = s.draw.count();
    gui::drawMenuRows(s.draw, &s.list, {}, {36, 27, 8}, style, 0, 0);
    CHECK_EQ(s.draw.count(), some);
}

TEST(a_long_name_stays_inside_its_button)
{
    Screen screen;
    CHECK(screen.ready);
    for (const int mark : {0, 1}) {
        gui::MenuRow row;
        row.name = std::string(200, 'W');
        row.versionMark = mark;
        const gui::RowStyle style{260, 22};
        screen.begin();
        const int before = screen.draw.count();
        gui::drawMenuRows(screen.draw, &screen.list, {row}, gui::RowGeometry{36, 27, 8}, style, 0,
                          0);
        const int left = (screen.list.width - style.width) / 2;
        const mesh::DetailVertex* v = screen.draw.vertices();
        for (int i = before; i < screen.draw.count(); ++i) {
            CHECK(v[i].x >= (left - 1) * render::kHudUnitsPerPixel);
            CHECK(v[i].x <= (left + style.width + 1) * render::kHudUnitsPerPixel);
        }
        screen.draw.end();
    }
}

TEST(the_hud_is_drawn_with_and_without_a_body)
{
    Screen s;
    gui::Hud hud;
    CHECK(hud.init(makeMemory, s.sheets, s.tiles, s.tiles, 4));
    item::Inventory inventory;
    gui::HudState state;
    state.inventory = &inventory;
    hud.setIconScale(3);
    s.begin();
    hud.update(state);
    hud.build(s.draw, &s.list, state);
    const int whole = s.draw.count();
    CHECK(whole > 0);
    CHECK(s.sound());
    s.draw.end();
    state.showVitals = false;
    s.begin();
    hud.update(state);
    hud.build(s.draw, &s.list, state);
    CHECK(s.draw.count() < whole);
    CHECK(s.sound());
}

// The needle moves with every turn of the player; a hotbar without a compass in it must
// not be rasterised and uploaded again for that.
TEST(a_moving_needle_redraws_only_a_hotbar_with_a_compass)
{
    const int tile = texture::compassTile();
    CHECK(tile >= 0);
    item::ItemId compass = 0;
    for (int id = 0; id < mcver::kItemTableSize; ++id) {
        const item::ItemDef& def = item::def(item::ItemId(id));
        if (def.known && def.sheet == item::IconSheet::Items && int(def.icon) == tile) {
            compass = item::ItemId(id);
        }
    }
    CHECK(compass != 0);

    Screen s;
    gui::Hud hud;
    CHECK(hud.init(makeMemory, s.sheets, s.tiles, s.tiles, 4));
    item::Inventory inventory;
    gui::HudState state;
    state.inventory = &inventory;
    state.inventorySerial = 1;
    const u8 texels[16 * 16 * 4] = {};
    const auto redraws = [&] {
        const int before = MemorySheet::flushes;
        hud.update(state);
        return MemorySheet::flushes - before;
    };
    CHECK_EQ(redraws(), 1);
    CHECK_EQ(redraws(), 0);
    hud.setAnimatedItemsTile(tile, texels);
    CHECK_EQ(redraws(), 0);

    inventory.main[8].id = decltype(inventory.main[8].id)(compass);
    inventory.main[8].count = 1;
    ++state.inventorySerial;
    CHECK_EQ(redraws(), 1);
    CHECK_EQ(redraws(), 0);
    hud.setAnimatedItemsTile(tile, texels);
    CHECK_EQ(redraws(), 1);
    CHECK_EQ(redraws(), 0);
}

TEST(the_inventory_and_the_palette_are_drawn)
{
    Screen s;
    item::Inventory inventory;
    gui::ContainerScreen container;
    CHECK(container.init(makeMemory, s.tiles, s.tiles));
    container.openInventory(inventory);
    CHECK(container.isOpen());
    s.begin();
    int x = 0, y = 0;
    container.centredOrigin(s.list.width, s.list.height, &x, &y);
    CHECK(x >= 0 && y >= 0);
    container.build(s.draw, &s.list, s.sheets, inventory, 1, true, x, y);
    container.buildCursor(s.draw, &s.list, x, y);
    CHECK(s.draw.count() > 0);
    CHECK(s.sound());
    gui::ContainerInput close;
    close.close = true;
    container.update(close, nullptr, inventory);
    item::ItemStack back[4];
    container.close(back, 4);
    CHECK(!container.isOpen());

    gui::CreativeScreen creative;
    CHECK(creative.init(makeMemory, s.tiles, s.tiles));
    creative.open();
    gui::CreativeInput take;
    take.dt = 0.016f;
    take.take = true;
    creative.update(take, inventory);
    s.draw.end();
    s.begin();
    creative.centredOrigin(s.list.width, s.list.height, &x, &y);
    creative.build(s.draw, &s.list, s.sheets, inventory, 2, true, x, y);
    CHECK(s.draw.count() > 0);
    CHECK(s.sound());
}
