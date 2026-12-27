#pragma once

// The worlds of a menu: the list on the card, the one being made, the one whose
// settings are open, and renaming, converting and deleting it. The rows of Create World,
// World Settings and Extra Settings and what pressing them does are here; the menu turns
// `Press` into screens and draws the rows (menu_rows.hpp).

#include "core/gui/menu_rows.hpp"
#include "core/io/file_system.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/types.hpp"
#include "core/world/create_world.hpp"
#include "core/world/format/converter.hpp"
#include "core/world/size_scan.hpp"
#include "core/world/world_list.hpp"

#include <string>
#include <vector>

namespace mc::gui {

// The ids of its rows. The menu's own have to stay clear of 300 to 599 and 900 to 949.
namespace world_row {
enum : int {
    kNewName = 300,
    kNewSeed,
    kNewGamemode,
    kNewDifficulty,
    kNewFormat,
    kNewSnow,
    kNewExtra,
    kNewCreate,
    kNewBack,

    kWsInfo = 400,
    kWsGamemode,
    kWsDifficulty,
    kWsSize,
    kWsStorage,
    kWsConvert,
    kWsDelete,
    kWsExtra,
    kWsExport,
    kWsBack,

    kExOre = 500,
    kExBedrock,
    kExFence,
    kExSlab,
    kExBridge,
    kExPack,
    kExPanorama,
    kExBack,
    kExOnline,

    kConfirmYes = 900,
    kConfirmNo,
    kConvertYes,
    kConvertNo,
};
}  // namespace world_row

// What Create World asks for, handed to the caller to make.
struct NewWorld {
    std::string name = "World";
    i64 seed = 0;
    bool seedChosen = false;  // false: a fresh random one at creation
    settings::Gamemode gamemode = settings::kNewWorldGamemode;
    settings::Difficulty difficulty = settings::Difficulty::Normal;
    // a1.1.2 rolls one world in four snow-covered; the row can force it.
    using Snow = world::SnowChoice;
    Snow snow = Snow::Roll;
    settings::WorldSettings extras;  // the Extra Settings rows
    // How the chunks are stored. Either can be converted afterwards.
    world::WorldFormat format = world::WorldFormat::Folder;
};

// Only what a FAT name may hold, so the folder can be made.
std::string worldFolderName(const std::string& typed);

class WorldMenu {
public:
    // **Nothing may be reading a world while it is moved or goes.** Called with its path
    // before that, for a menu whose preview might be.
    using Forget = void (*)(void* context, const std::string& worldPath);

    void init(io::FileSystem& fs, const std::string& savesDir, world::WorldFormat newWorlds,
              Forget forget, void* context);

    void refresh();
    const std::vector<world::WorldEntry>& worlds() const { return worlds_; }
    bool has(const std::string& name) const;
    // A world by that name has just come from another console: what was chosen there
    // about being seen is not this player's choice.
    void imported(const std::string& name);
    // The first World<n> the card does not have.
    std::string freeName() const { return world::defaultWorldName(worlds_); }

    // The world being played, owned by the caller; null clears it. One that was being
    // made is made by then.
    void setLive(settings::WorldSettings* world, const std::string& dir, const std::string& name);
    const settings::WorldSettings* live() const { return live_; }
    const std::string& liveDir() const { return liveDir_; }
    const std::string& liveName() const { return liveName_; }

    void beginCreate();
    void stopCreating() { creating_ = false; }
    void choose(const world::WorldEntry& entry);  // to play it
    void edit(const world::WorldEntry& entry);    // to change its settings
    void editLive() { editingLive_ = true; }

    bool creating() const { return creating_; }
    bool editingLive() const { return editingLive_; }
    const NewWorld& newWorld() const { return newWorld_; }
    const std::string& chosenPath() const { return chosenPath_; }
    const std::string& chosenName() const { return chosenName_; }
    world::WorldFormat chosenFormat() const { return chosenFormat_; }
    const std::string& editedDir() const { return selectedDir_; }
    const std::string& editedName() const { return selectedName_; }
    // What World Settings and Extra Settings change: the world being made, played or
    // picked. Null when none is.
    const settings::WorldSettings* target() const;

    // ---- The screens --------------------------------------------------------

    // One row for each world, numbered from `firstId`: name, last played and version dot.
    void listRows(std::vector<MenuRow>* out, int firstId, u8 group) const;
    void createRows(std::vector<MenuRow>* out) const;
    void settingsRows(std::vector<MenuRow>* out, bool canExport) const;
    // `onAccount`: the port shows the online status and the console is on an account.
    void extraRows(std::vector<MenuRow>* out, bool onAccount = false) const;
    // Where the convert question's lines and its one line of two buttons go: closer
    // together on a screen made short by a big GUI scale.
    struct ConvertLayout {
        int name, format, now, after, free, chunks;
        int buttons;
        int note;  // the first of two lines
    };
    static constexpr ConvertLayout convertLayout(int height)
    {
        return height >= 230 ? ConvertLayout{40, 56, 76, 88, 100, 116, 136, height - 44}
                             : ConvertLayout{30, 42, 58, 68, 78, 88, 106, 142};
    }
    // The headings and what the two questions are about.
    void drawConvertText(GuiDraw& gui, GuiDraw::List* list) const;
    void drawDeleteText(GuiDraw& gui, GuiDraw::List* list) const;
    // World Settings is up: measures the world for its Storage Size row, on a thread.
    void measure();
    void stopMeasuring() { sizeScan_.cancel(); }
    // Whether left and right change this row's value.
    static bool steps(int id);
    // What a row does, for the line under the list; empty for a row that is not one of
    // these.
    static std::string explain(int id);

    enum class Press {
        NotMine,
        None,
        Changed,     // the settings of a world that exists, and they are saved
        TypeName,    // `setNewName`, `setSeed` and `rename` take the answers
        TypeSeed,
        TypeRename,
        Create,      // `chosenPath`, `newWorld`
        Extra,       // to Extra Settings, and ExtraBack from it
        ExtraBack,
        Leave,       // back to the list
        LeaveLive,   // back to the game
        Export,
        AskDelete,
        Deleted,
        AskConvert,  // `estimate` first
        Convert,
        Settings,    // back to World Settings
    };
    // `step` is -1 or 1 for left and right, 0 for a press.
    Press press(int id, int step);

    void setNewName(const std::string& typed);
    void setSeed(const std::string& typed);
    std::string seedText() const;
    // Renames the picked world's folder. False with why in `problem`.
    bool rename(const std::string& typed, std::string* problem);

    // ---- Converting ---------------------------------------------------------

    // What the conversion will cost, before anything is written. False with why.
    bool estimate(std::string* problem);
    using ConvertFrame = void (*)(void* context, const char* stage, u32 done, u32 total);
    // Runs to the end where it is called, and calls `frame` on the way. The original stays
    // until the copy is verified. Returns the line to show.
    std::string convert(ConvertFrame frame, void* context);

private:
    settings::WorldSettings* writable();
    void save();
    void forget(const std::string& path);

    io::FileSystem* fs_ = nullptr;
    std::string savesDir_;
    world::WorldFormat newWorlds_ = world::WorldFormat::Folder;
    Forget forget_ = nullptr;
    void* context_ = nullptr;

    std::vector<world::WorldEntry> worlds_;
    settings::WorldSettings* live_ = nullptr;
    std::string liveDir_, liveName_;
    // A world picked out of the list, read from its own file.
    settings::WorldSettings selected_;
    std::string selectedDir_, selectedName_;
    bool editingLive_ = false;
    bool creating_ = false;
    NewWorld newWorld_;
    std::string chosenPath_, chosenName_;
    // Unknown for a world being made or played.
    world::WorldFormat chosenFormat_ = world::WorldFormat::Unknown;
    world::WorldFormat convertTarget_ = world::WorldFormat::Unknown;
    world::format::ConvertEstimate estimate_;
    world::SizeScan sizeScan_;
};

}  // namespace mc::gui
