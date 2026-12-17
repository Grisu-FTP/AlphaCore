// The question before a world from another version is opened: when it comes up,
// what it says, its buttons and pictures, and the backup it offers.

#include "core/gui/button_art.hpp"
#include "core/gui/version_warning.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/texture/font.hpp"
#include "core/world/world_list.hpp"
#include "framework.hpp"

#include "version_config.hpp"  // generated; see tools/configure.py
#include "version_slots.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace mc;
using gui::VersionAction;
using gui::VersionChange;

namespace {

struct TempDir {
    char path[64] = {};

    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_warn_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~TempDir()
    {
        if (path[0] != '\0') {
            char command[128];
            std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
            if (std::system(command) != 0) {
                std::fprintf(stderr, "warning: could not clean up %s\n", path);
            }
        }
    }
    std::string at(const char* name) const { return std::string(path) + "/" + name; }
};

bool has(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

void countFile(void* context, u32 filesDone)
{
    *static_cast<u32*>(context) = filesDone;
}

}  // namespace

TEST(only_a_world_from_another_known_version_is_asked_about)
{
    CHECK(gui::versionChange("") == VersionChange::None);
    CHECK(gui::versionChange("???") == VersionChange::None);
    CHECK(gui::versionChange(mcver::kId) == VersionChange::None);
    CHECK(gui::versionChange("a0.0.1") == VersionChange::Upgrade);
    CHECK(gui::versionChange("b99.0") == VersionChange::Downgrade);
}

TEST(a_downgrade_is_in_red_and_an_upgrade_in_green_with_its_fixes)
{
    const std::string here = mcver::kId;
    const std::string down = gui::versionWarningText(VersionChange::Downgrade, "b99.0", 2);
    CHECK(has(down, "\xC2\xA7" "cWILL\xC2\xA7" "f"));
    CHECK(has(down, "\xC2\xA7" "cBREAK\xC2\xA7" "f"));
    CHECK(has(down, ("\xC2\xA7" "cb99.0 -> " + here + "\n\nContinue?").c_str()));
    CHECK(!has(down, "available"));
    // As recorded, with its last zero.
    CHECK(has(gui::versionWarningText(VersionChange::Downgrade, "b9.2.0", 0), "b9.2.0 -> "));

    const std::string versions = "\xC2\xA7" "aa0.0.1 -> " + here;
    CHECK(has(gui::versionWarningText(VersionChange::Upgrade, "a0.0.1", 2),
              (versions + "\n2 fixes available").c_str()));
    CHECK(has(gui::versionWarningText(VersionChange::Upgrade, "a0.0.1", 1),
              (versions + "\n1 fix available").c_str()));
    CHECK(!has(gui::versionWarningText(VersionChange::Upgrade, "a0.0.1", 0), "available"));
}

TEST(a_fix_is_available_until_it_is_on_and_an_improvement_is_not_a_fix)
{
    settings::WorldSettings settings;
    CHECK_EQ(gui::availableFixes(settings), 2);
    settings.improvedFencePlacement = true;
    CHECK_EQ(gui::availableFixes(settings), 2);
    settings.fixOreGeneration = true;
    CHECK_EQ(gui::availableFixes(settings), 1);
    settings.fixBedrockHole = true;
    CHECK_EQ(gui::availableFixes(settings), 0);
}

TEST(the_warnings_text_clears_its_buttons_at_every_gui_size)
{
    u8 widths[256];
    std::memset(widths, 7, sizeof(widths));  // wider than any font's average
    // Docked, in the hand, the 320 x 240 the original guarantees, and scaled up
    // as far as `guiScaleFor` goes, the last with the widest border.
    const int sizes[][2] = {{480, 270}, {427, 240}, {320, 240}, {320, 180}, {294, 166}};
    for (const auto& size : sizes) {
        const int w = size[0], h = size[1];
        for (const bool fixes : {false, true}) {
            const gui::VersionButtons buttons = gui::versionButtons(w, h, fixes);
            CHECK_EQ(buttons.count, fixes ? 4 : 3);
            for (int i = 0; i < buttons.count; ++i) {
                const gui::MenuRect& r = buttons.list[i].rect;
                CHECK(r.x >= 0 && r.y >= 0 && r.x + r.w <= w && r.y + r.h <= h);
                CHECK(buttons.at(r.x + 1, r.y + 1) == buttons.list[i].action);
                CHECK(buttons.at(r.x + r.w - 1, r.y + r.h - 1) == buttons.list[i].action);
                const int label = texture::textWidth(
                    widths, gui::versionActionLabel(buttons.list[i].action));
                CHECK(gui::versionButtonParts(r, label).labelX + label <= r.x + r.w);
            }
            CHECK(buttons.at(0, 0) == VersionAction::None);
            for (const VersionChange change : {VersionChange::Upgrade, VersionChange::Downgrade}) {
                const gui::VersionText text = gui::layoutVersionText(
                    widths, gui::versionWarningText(change, "a0.0.1", fixes ? 2 : 0), "", w, h);
                CHECK(!text.lines.empty());
                int last = text.heading ? text.headingY + 8 : 0;
                for (const gui::VersionTextLine& line : text.lines) {
                    CHECK(line.y >= last);
                    CHECK(texture::textWidth(widths, line.text) <= w);
                    last = line.y + 8;
                }
                CHECK(last <= buttons.list[0].rect.y);
            }
        }
    }
}

TEST(every_button_and_action_picture_is_a_full_square_of_known_colours)
{
    for (const VersionAction action : {VersionAction::Continue, VersionAction::Back,
                                       VersionAction::Fixes, VersionAction::Copy}) {
        const auto check = [](const gui::PixelArt& art, int edge, u32 (*palette)(char)) {
            CHECK_EQ(art.width, edge);
            CHECK_EQ(art.height, edge);
            for (int y = 0; y < art.height; ++y) {
                CHECK_EQ(int(std::strlen(art.rows[y])), edge);
                for (const char* c = art.rows[y]; *c != '\0'; ++c) {
                    CHECK(*c == '.' || palette(*c) != 0);
                }
            }
        };
        check(gui::versionActionButton(action), gui::kButtonArtEdge, gui::buttonArtPalette);
        check(gui::versionActionPicture(action), gui::kActionArtEdge, gui::actionArtPalette);
        CHECK(gui::versionActionLabel(action)[0] != '\0');
    }
}

TEST(a_backup_takes_a_free_name_and_reports_every_file)
{
    TempDir temp;
    io::PosixFileSystem fs;
    const std::string world = temp.at("World1");
    {
        mcver::Storage storage(fs);
        CHECK(storage.create(world, 5, 1000) == world::OpenResult::Ok);
        CHECK(storage.close(1000));
    }
    CHECK(world::backupWorldName(fs, temp.path, "World1") == "World1 Backup");

    world::WorldSize size;
    CHECK(world::worldSize(fs, world, &size));
    u32 files = 0;
    CHECK(world::copyWorld(fs, world, temp.at("World1 Backup"), &files, countFile));
    CHECK_EQ(files, size.fileCount);

    CHECK(world::backupWorldName(fs, temp.path, "World1") == "World1 Backup 2");
    CHECK(world::copyWorld(fs, world, temp.at("World1 Backup 2")));
    CHECK(world::backupWorldName(fs, temp.path, "World1") == "World1 Backup 3");
}
