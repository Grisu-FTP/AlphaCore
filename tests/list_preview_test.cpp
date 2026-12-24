// The menu's previews without a GPU (core/preview/list_preview): what is read for which
// row, what is drawn with which sheet, and that every block is given back.

#include "framework.hpp"

#include "core/preview/list_preview.hpp"
#include "core/texture/atlas_image.hpp"

#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <thread>
#include <vector>

using namespace mc;
using namespace mc::preview;

namespace {

class FakePreview final : public ListPreview {
public:
    struct Draw {
        PreviewSheet sheet;
        u32 count;
    };

    ~FakePreview() override { end(); }
    bool open(int allowed = 1 << 20)
    {
        allowed_ = allowed;
        Config config;
        config.gridLimit = [](usize) { return usize(2); };
        return begin(config);
    }
    void close() { end(); }
    std::vector<Draw> drawn()
    {
        draws_.clear();
        overrun = false;
        drawScreen(427, 240);
        return draws_;
    }
    bool describe(net::UiPreview* out, PreviewSheet* sheet) { return describeScreen(out, sheet); }
    bool figure(Figure* out)
    {
        return buildFigure(PlayerPose{}, 0, 0, true, 50.0f, 75.0f, 30.0f, out);
    }
    static u32 firstOf(const Figure& f) { return f.first; }
    static u32 countOf(const Figure& f) { return f.count; }
    static u32 armourOf(const Figure& f) { return f.armourCount; }
    using Shape = Figure;

    std::map<void*, usize> blocks;
    int skinPages = 0, packs = 0;
    bool packRoom = true;
    bool overrun = false;

protected:
    void* allocVertices(usize bytes) override
    {
        if (allowed_-- <= 0) {
            return nullptr;
        }
        void* block = ::operator new(bytes);
        blocks[block] = bytes;
        return block;
    }
    void freeVertices(void* block) override
    {
        blocks.erase(block);
        ::operator delete(block);
    }
    void flushVertices(void* block, usize offset, usize bytes) override
    {
        overrun = overrun || offset + bytes > blocks[block];
    }
    bool storeSkinPage(int, const u8*) override { return ++skinPages > 0; }
    bool storePack(int, const u8*) override { return packRoom && ++packs > 0; }
    bool storeAtlas(const u8*) override { return true; }
    void setView(const PreviewCamera&) override {}
    void drawVertices(const void* block, u32 first, u32 count, PreviewSheet sheet) override
    {
        overrun = overrun
                  || usize(first + count) * sizeof(mesh::DetailVertex)
                         > blocks[const_cast<void*>(block)];
        if (count > 0) {
            draws_.push_back({sheet, count});
        }
    }

private:
    int allowed_ = 0;
    std::vector<Draw> draws_;
};

PreviewRow row(const char* key, bool isDefault = false)
{
    PreviewRow r;
    r.key = key;
    r.path = "/tmp/3dalpha_no_such_file";
    r.isDefault = isDefault;
    return r;
}

texture::AtlasImage atlas()
{
    texture::AtlasImage image;
    image.rgba.assign(texture::kAtlasBytes, 0x80);
    image.entityRgba.assign(texture::kEntitySheetBytes, 0x40);
    return image;
}

// Frames until `done`, or two seconds of them.
template <typename Done>
bool runUntil(FakePreview& p, Done&& done)
{
    for (int i = 0; i < 2000; ++i) {
        p.update(1.0f / 60.0f);
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

}  // namespace

TEST(list_preview_gives_back_every_block)
{
    FakePreview p;
    CHECK(p.open());
    CHECK(!p.blocks.empty());
    p.close();
    CHECK(p.blocks.empty());
    // ...also when the memory ran out half way.
    CHECK(!p.open(3));
    p.close();
    CHECK(p.blocks.empty());
    CHECK(p.drawn().empty());
}

TEST(list_preview_shows_the_skins_that_are_ready)
{
    FakePreview p;
    CHECK(p.open());
    p.setActivePack(atlas(), 1);
    p.setScreen(PreviewScreen::Skins);
    std::vector<PreviewRow> rows{row("skin:", true), row("skin:a"), row("skin:b")};
    p.setRows(rows);
    CHECK_EQ(p.skinPages, 1);  // the Default one comes from the pack at once
    CHECK_EQ(int(p.drawn().size()), 1);
    // One that does not decode is there too, so it is not asked for for ever.
    CHECK(runUntil(p, [&] { return p.drawn().size() == 3; }));
    CHECK(!p.overrun);

    net::UiPreview what;
    PreviewSheet sheet;
    p.setCursor(1);
    CHECK(p.describe(&what, &sheet));
    CHECK(sheet.which == PreviewSheet::Skins);
    CHECK_EQ(int(what.cursor), 1);
    CHECK_EQ(int(what.first), 0);
    CHECK_EQ(int(what.pages.size()), 3);
}

TEST(list_preview_falls_back_to_the_active_pack)
{
    FakePreview p;
    CHECK(p.open());
    p.setScreen(PreviewScreen::Packs);
    texture::PackEntry devArt;
    devArt.builtIn = true;
    std::vector<PreviewRow> rows{PreviewRow{}, packRow(devArt), row("pack:missing")};
    p.setRows(rows);
    CHECK(p.drawn().empty());  // no pack at all yet
    p.setActivePack(atlas(), 1);
    CHECK_EQ(int(p.drawn().size()), 1);
    CHECK(p.drawn()[0].sheet.which == PreviewSheet::Atlas);

    p.setCursor(1);
    CHECK(runUntil(p, [&] { return p.drawn()[0].sheet.which == PreviewSheet::Pack; }));
    p.setCursor(2);  // cannot be read: the last one stays up
    for (int i = 0; i < 50; ++i) {
        p.update(0.016f);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(p.drawn()[0].sheet.which == PreviewSheet::Pack);
    p.setCursor(0);
    CHECK(p.drawn()[0].sheet.which == PreviewSheet::Atlas);
}

TEST(list_preview_draws_the_table_with_or_without_a_world)
{
    FakePreview p;
    CHECK(p.open());
    p.setScreen(PreviewScreen::Worlds);
    p.setRows(worldRows({}, 1));
    CHECK(p.drawn().empty());
    p.setActivePack(atlas(), 1);
    const usize bare = p.drawn().size();
    CHECK(bare >= usize(kPanoramaTiles));
    CHECK(!p.overrun);

    p.setRemoteWorld(3, nullptr);
    CHECK_EQ(p.drawn().size(), bare);
    p.clearRemote();
    CHECK(p.screen() == PreviewScreen::None);
}

TEST(list_preview_figures_take_turns_in_their_block)
{
    FakePreview p;
    CHECK(p.open());
    FakePreview::Shape a, b;
    CHECK(p.figure(&a));
    CHECK(p.figure(&b));
    CHECK(FakePreview::firstOf(a) != FakePreview::firstOf(b));
    CHECK(FakePreview::countOf(a) > 0u);
    CHECK_EQ(FakePreview::armourOf(a), 0u);  // nothing worn
    CHECK(!p.overrun);
}

TEST(preview_projection_puts_the_origin_on_the_centre)
{
    PreviewFrame frame;
    frame.width = 427;
    frame.height = 240;
    frame.scale = 2;
    frame.originX = 10;
    frame.deviceWidth = 874;
    frame.deviceHeight = 480;
    PreviewCamera camera;
    camera.yaw = 0.7f;
    camera.pitch = 0.5f;
    camera.pixelsPerBlock = 3.0f;
    camera.centreX = 100.0f;
    camera.centreY = 60.0f;
    camera.originX = 4.0f;
    camera.originY = 5.0f;
    camera.originZ = 6.0f;
    camera.depthRadius = 8.0f;
    const Mat4 m = previewProjection(frame, camera);
    const auto at = [&](int r) {
        return m.m[r][0] * 4.0f + m.m[r][1] * 5.0f + m.m[r][2] * 6.0f + m.m[r][3];
    };
    CHECK(std::fabs(at(0) - (2.0f * 210.0f / 874.0f - 1.0f)) < 1e-4f);
    CHECK(std::fabs(at(1) - (1.0f - 2.0f * 120.0f / 480.0f)) < 1e-4f);
    CHECK(std::fabs(at(2)) < 1e-4f);
}
