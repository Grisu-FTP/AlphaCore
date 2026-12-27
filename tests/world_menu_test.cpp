// The worlds of a menu and its servers: what the rows say, what pressing them changes,
// and what is on the card afterwards.

#include "core/gui/server_menu.hpp"
#include "core/gui/world_menu.hpp"
#include "core/io/posix_file_system.hpp"
#include "framework.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace mc;
using namespace mc::gui::world_row;
using namespace mc::gui::server_row;
using gui::MenuRow;
using gui::ServerMenu;
using gui::WorldMenu;

namespace {

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_wmenu_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~TempDir()
    {
        char command[128];
        std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
        if (path[0] != '\0' && std::system(command) != 0) {
            std::fprintf(stderr, "warning: could not clean up %s\n", path);
        }
    }
};

struct Card {
    TempDir dir;
    io::PosixFileSystem fs;
    std::vector<std::string> forgotten;
    WorldMenu menu;

    Card()
    {
        menu.init(fs, dir.path, world::WorldFormat::Folder,
                  [](void* self, const std::string& path) {
                      static_cast<Card*>(self)->forgotten.push_back(path);
                  },
                  this);
    }
    void make(const char* name)
    {
        world::NewWorldPlan plan;
        plan.format = world::WorldFormat::Folder;
        i64 seed = 0;
        const bool made = world::createWorld(fs, world::worldPath(dir.path, name), plan, 1000, 42,
                                             &seed)
                          == world::CreateResult::Ok;
        if (!made) {
            mc::test::reportFailure(__FILE__, __LINE__, "no world was made");
        }
        menu.refresh();
    }
};

const MenuRow* find(const std::vector<MenuRow>& rows, int id)
{
    const int at = gui::rowIndex(rows, id);
    return at < 0 ? nullptr : &rows[usize(at)];
}

}  // namespace

TEST(a_menu_offers_the_first_free_world_name)
{
    Card card;
    card.make("World1");
    card.make("World3");
    card.menu.beginCreate();
    CHECK(card.menu.creating());
    CHECK_EQ(card.menu.newWorld().name, std::string("World2"));
    card.menu.setNewName("  ../ ");
    CHECK_EQ(card.menu.newWorld().name, std::string("World2"));
    card.menu.setNewName("My/World ");
    CHECK_EQ(card.menu.newWorld().name, std::string("MyWorld"));
    CHECK(card.menu.press(kNewCreate, 0) == WorldMenu::Press::Create);
    CHECK_EQ(card.menu.chosenPath(), world::worldPath(card.dir.path, "MyWorld"));
}

TEST(a_new_worlds_seed_is_typed_or_rolled)
{
    Card card;
    card.menu.beginCreate();
    CHECK(card.menu.press(kNewSeed, 0) == WorldMenu::Press::TypeSeed);
    CHECK(card.menu.press(kNewSeed, 1) == WorldMenu::Press::None);
    CHECK(card.menu.newWorld().seedChosen);
    card.menu.setSeed("-77");
    CHECK_EQ(card.menu.newWorld().seed, i64(-77));
    CHECK_EQ(card.menu.seedText(), std::string("-77"));
    card.menu.setSeed("");
    CHECK(!card.menu.newWorld().seedChosen);
}

TEST(a_draft_is_not_written_and_a_world_is)
{
    Card card;
    card.make("World1");
    card.menu.edit(card.menu.worlds()[0]);
    std::vector<MenuRow> rows;
    card.menu.extraRows(&rows);
    CHECK(find(rows, kNewSnow) == nullptr);
    const bool before = card.menu.target()->fixOreGeneration;
    CHECK(card.menu.press(kExOre, 0) == WorldMenu::Press::Changed);
    settings::WorldSettings read;
    settings::loadWorldSettings(card.fs, card.menu.editedDir(), &read);
    CHECK_EQ(read.fixOreGeneration, !before);

    card.menu.beginCreate();
    const bool draft = card.menu.target()->fixOreGeneration;
    CHECK(card.menu.press(kExOre, 0) == WorldMenu::Press::None);
    CHECK_EQ(card.menu.target()->fixOreGeneration, !draft);
    settings::WorldSettings again;
    settings::loadWorldSettings(card.fs, card.menu.editedDir(), &again);
    CHECK_EQ(again.fixOreGeneration, !before);
    rows.clear();
    card.menu.extraRows(&rows);
    CHECK(find(rows, kNewSnow) != nullptr);
}

TEST(a_world_being_played_can_be_changed_but_not_moved)
{
    Card card;
    card.make("World1");
    settings::WorldSettings live;
    const std::string dir = card.menu.worlds()[0].path;
    card.menu.beginCreate();
    card.menu.setLive(&live, dir, "World1");
    CHECK(!card.menu.creating());
    card.menu.editLive();
    std::vector<MenuRow> rows;
    card.menu.settingsRows(&rows, true);
    for (const int id : {kWsInfo, kWsConvert, kWsExport, kWsDelete}) {
        CHECK(find(rows, id) != nullptr && !find(rows, id)->enabled);
    }
    const settings::Difficulty before = live.difficulty;
    CHECK(card.menu.press(kWsDifficulty, 1) == WorldMenu::Press::Changed);
    CHECK(live.difficulty != before);
    settings::WorldSettings read;
    settings::loadWorldSettings(card.fs, dir, &read);
    CHECK(read.difficulty == live.difficulty);
    CHECK(card.menu.press(kWsBack, 0) == WorldMenu::Press::LeaveLive);

    // A server's world has no settings here.
    card.menu.setLive(nullptr, std::string(), "server");
    CHECK(card.menu.press(kWsGamemode, 1) == WorldMenu::Press::None);
}

TEST(renaming_a_world_moves_its_folder)
{
    Card card;
    card.make("World1");
    card.make("World2");
    card.menu.edit(card.menu.worlds()[card.menu.worlds()[0].name == "World1" ? 0 : 1]);
    const std::string old = card.menu.editedDir();
    std::string problem;
    CHECK(!card.menu.rename("World2", &problem));
    CHECK_EQ(problem, std::string("A world with that name exists."));
    CHECK_EQ(card.menu.editedDir(), old);
    CHECK(card.menu.rename("Home", &problem));
    CHECK(card.menu.has("Home"));
    CHECK(!card.menu.has("World1"));
    CHECK_EQ(card.menu.chosenPath(), world::worldPath(card.dir.path, "Home"));
    CHECK_EQ(card.forgotten.size(), usize(2));
    CHECK_EQ(card.forgotten[1], old);
}

TEST(a_menu_converts_a_world_and_deletes_it)
{
    Card card;
    card.make("World1");
    card.menu.edit(card.menu.worlds()[0]);
    CHECK(card.menu.chosenFormat() == world::WorldFormat::Folder);
    CHECK(card.menu.press(kWsConvert, 0) == WorldMenu::Press::AskConvert);
    std::string problem;
    CHECK(card.menu.estimate(&problem));
    CHECK(card.menu.press(kConvertYes, 0) == WorldMenu::Press::Convert);
    CHECK_EQ(card.menu.convert(nullptr, nullptr), std::string("Converted."));
    CHECK(card.menu.chosenFormat() == world::WorldFormat::Packed);
    CHECK_EQ(card.menu.worlds().size(), usize(1));

    CHECK(card.menu.press(kConfirmYes, 0) == WorldMenu::Press::Deleted);
    CHECK_EQ(card.forgotten.back(), card.menu.chosenPath());
    card.menu.refresh();
    CHECK(card.menu.worlds().empty());
    CHECK(card.menu.press(12345, 0) == WorldMenu::Press::NotMine);
}

TEST(a_server_is_changed_only_when_it_is_done)
{
    io::PosixFileSystem fs;
    ServerMenu menu;
    menu.init(fs);
    menu.add();
    CHECK(menu.adding());
    std::string problem;
    std::vector<MenuRow> rows;
    menu.editRows(&rows);
    CHECK(!find(rows, kSrvDone)->enabled);
    CHECK(!find(rows, kSrvDelete)->enabled);
    menu.setAddress("play.example.com:25570");
    CHECK_EQ(menu.edited().address, std::string("play.example.com"));
    CHECK_EQ(int(menu.edited().port), 25570);
    menu.setAddress("other.example.com");
    CHECK_EQ(int(menu.edited().port), 25570);
    CHECK(menu.press(kSrvPort, 0, &problem) == ServerMenu::Press::TypePort);
    CHECK(menu.press(kSrvPort, -1, &problem) == ServerMenu::Press::None);
    CHECK_EQ(int(menu.edited().port), 25569);
    menu.setPort("65535");
    menu.press(kSrvPort, 1, &problem);
    CHECK_EQ(int(menu.edited().port), 65535);
    CHECK(menu.press(kSrvBack, 0, &problem) == ServerMenu::Press::Leave);
    CHECK(menu.servers().empty());
    CHECK(problem.empty());
    CHECK(menu.press(1, 0, &problem) == ServerMenu::Press::NotMine);
}

TEST(the_online_status_is_one_worlds_and_needs_an_account)
{
    Card card;
    card.make("World1");
    card.make("World2");
    card.menu.edit(card.menu.worlds()[0]);
    const std::string shown = card.menu.editedName();
    std::vector<MenuRow> rows;
    card.menu.extraRows(&rows);
    CHECK(find(rows, kExOnline) == nullptr);
    rows.clear();
    card.menu.extraRows(&rows, true);
    CHECK(find(rows, kExOnline) != nullptr);
    CHECK(!card.menu.target()->showOnlineStatus);
    CHECK(card.menu.press(kExOnline, 0) == WorldMenu::Press::Changed);

    settings::WorldSettings read;
    settings::loadWorldSettings(card.fs, card.menu.editedDir(), &read);
    CHECK(read.showOnlineStatus);
    card.menu.edit(card.menu.worlds()[1]);
    CHECK(!card.menu.target()->showOnlineStatus);
    card.menu.beginCreate();
    CHECK(!card.menu.target()->showOnlineStatus);

    // Nor does it come along with a copy from another console.
    card.menu.imported(shown);
    settings::loadWorldSettings(card.fs, world::worldPath(card.dir.path, shown), &read);
    CHECK(!read.showOnlineStatus);
}
