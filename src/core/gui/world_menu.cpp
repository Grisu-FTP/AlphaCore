#include "core/gui/world_menu.hpp"

#include "core/gui/menu_palette.hpp"
#include "core/gui/version_dot.hpp"
#include "core/util/java_random.hpp"
#include "core/util/seed_text.hpp"

#include <utility>

namespace mc::gui {

using namespace world_row;
using namespace palette;

namespace {

MenuRow button(int id, const char* name, bool enabled, u8 group)
{
    return MenuRow{id, name, std::string(), enabled, group, false};
}

MenuRow value(int id, const char* name, std::string text, bool enabled, u8 group)
{
    return MenuRow{id, name, std::move(text), enabled, group, !enabled};
}

settings::Gamemode stepped(settings::Gamemode mode, int by)
{
    return settings::Gamemode((int(mode) + by + 3) % 3);
}

settings::Difficulty stepped(settings::Difficulty level, int by)
{
    return settings::Difficulty((int(level) + by + 4) % 4);
}

const char* snowLabel(NewWorld::Snow snow)
{
    return snow == NewWorld::Snow::Roll ? "Roll" : snow == NewWorld::Snow::Yes ? "Yes" : "No";
}

bool convertible(world::WorldFormat format)
{
    return format == world::WorldFormat::Folder || format == world::WorldFormat::Packed;
}

}  // namespace

std::string worldFolderName(const std::string& typed)
{
    std::string name;
    for (const char c : typed) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                        || c == ' ' || c == '-' || c == '_';
        if (ok) {
            name.push_back(c);
        }
    }
    while (!name.empty() && name.back() == ' ') {
        name.pop_back();
    }
    return name;
}

void WorldMenu::init(io::FileSystem& fs, const std::string& savesDir,
                     world::WorldFormat newWorlds, Forget forget, void* context)
{
    fs_ = &fs;
    savesDir_ = savesDir;
    newWorlds_ = newWorlds;
    forget_ = forget;
    context_ = context;
}

void WorldMenu::refresh()
{
    worlds_.clear();
    world::listWorlds(*fs_, savesDir_, &worlds_);
}

bool WorldMenu::has(const std::string& name) const
{
    for (const world::WorldEntry& entry : worlds_) {
        if (entry.name == name) {
            return true;
        }
    }
    return false;
}

void WorldMenu::imported(const std::string& name)
{
    const std::string dir = world::worldPath(savesDir_, name);
    settings::WorldSettings world;
    if (settings::loadWorldSettings(*fs_, dir, &world) && world.showOnlineStatus) {
        world.showOnlineStatus = false;
        settings::saveWorldSettings(*fs_, dir, world);
    }
}

void WorldMenu::setLive(settings::WorldSettings* world, const std::string& dir,
                        const std::string& name)
{
    live_ = world;
    liveDir_ = dir;
    liveName_ = name;
    // **Made, so no longer being made.** Left on, `target` would hand the pause menu's World
    // Settings the Create World screen's draft: rows that change and neither apply nor save.
    creating_ = false;
}

void WorldMenu::beginCreate()
{
    creating_ = true;
    newWorld_ = NewWorld{};
    newWorld_.format = newWorlds_;
    newWorld_.name = freeName();
}

void WorldMenu::choose(const world::WorldEntry& entry)
{
    creating_ = false;
    chosenName_ = entry.name;
    chosenPath_ = entry.path;
}

void WorldMenu::edit(const world::WorldEntry& entry)
{
    choose(entry);
    editingLive_ = false;
    selectedName_ = entry.name;
    selectedDir_ = entry.path;
    chosenFormat_ = entry.format;
    selected_ = settings::WorldSettings{};
    settings::loadWorldSettings(*fs_, selectedDir_, &selected_);
}

const settings::WorldSettings* WorldMenu::target() const
{
    return creating_ ? &newWorld_.extras : editingLive_ ? live_ : &selected_;
}

settings::WorldSettings* WorldMenu::writable()
{
    return creating_ ? &newWorld_.extras : editingLive_ ? live_ : &selected_;
}

// The settings of the world its two screens edit, and only from them: at any other time
// `selected_` is a copy of a file somebody else may have written since.
void WorldMenu::save()
{
    const std::string& dir = editingLive_ ? liveDir_ : selectedDir_;
    const settings::WorldSettings* world = target();
    if (!creating_ && world != nullptr && !dir.empty()) {
        settings::saveWorldSettings(*fs_, dir, *world);
    }
}

void WorldMenu::forget(const std::string& path)
{
    sizeScan_.cancel();
    if (forget_ != nullptr) {
        forget_(context_, path);
    }
}

void WorldMenu::measure()
{
    if (!editingLive_ && !selectedDir_.empty()) {
        sizeScan_.start(*fs_, selectedDir_);
    }
}

// ---------------------------------------------------------------------------
// The rows.

void WorldMenu::listRows(std::vector<MenuRow>* out, int firstId, u8 group) const
{
    for (usize i = 0; i < worlds_.size(); ++i) {
        const world::WorldEntry& entry = worlds_[i];
        MenuRow row{firstId + int(i), entry.name, whenLabel(entry.lastPlayed), true, group, true};
        row.versionMark = versionMark(entry.savedIn);
        out->push_back(std::move(row));
    }
}

void WorldMenu::createRows(std::vector<MenuRow>* out) const
{
    const NewWorld& w = newWorld_;
    out->push_back(value(kNewName, "Name", w.name, true, 0));
    out->push_back(value(kNewSeed, "Seed",
                         w.seedChosen ? std::to_string(w.seed) : std::string("(random)"), true, 0));
    out->push_back(value(kNewGamemode, "Gamemode", settings::gamemodeLabel(w.gamemode), true, 1));
    out->push_back(
        value(kNewDifficulty, "Difficulty", settings::difficultyLabel(w.difficulty), true, 1));
    out->push_back(value(kNewFormat, "Format",
                         w.format == world::WorldFormat::Packed ? "Packed" : "Folder", true, 2));
    out->push_back(button(kNewExtra, "Extra Settings...", true, 3));
    out->push_back(button(kNewCreate, "Create World", true, 4));
    out->push_back(button(kNewBack, "Back", true, 5));
}

void WorldMenu::settingsRows(std::vector<MenuRow>* out, bool canExport) const
{
    const settings::WorldSettings* w = target();
    const bool have = w != nullptr;
    const std::string none = "-";
    out->push_back(
        value(kWsInfo, "World Name", editingLive_ ? liveName_ : selectedName_, !editingLive_, 0));
    out->push_back(value(kWsDifficulty, "Difficulty",
                         have ? settings::difficultyLabel(w->difficulty) : none, have, 0));
    out->push_back(value(kWsGamemode, "Gamemode",
                         have ? settings::gamemodeLabel(w->gamemode) : none, have, 0));

    std::string size = none;
    world::WorldSize measured;
    if (!editingLive_ && sizeScan_.result(&measured)) {
        size = formatBytes(measured.onDiskBytes);
    } else if (!editingLive_ && sizeScan_.running()) {
        size = "loading...";
    }
    out->push_back(value(kWsSize, "Storage Size", size, false, 1));

    // **Not the world that is streaming**: a conversion rewrites every file in it, and a
    // delete or an export needs it closed as well.
    const bool known = !editingLive_ && convertible(chosenFormat_);
    const bool packed = chosenFormat_ == world::WorldFormat::Packed;
    out->push_back(value(kWsStorage, "Storage Type",
                         !known ? none : std::string(packed ? "Packed" : "Folder"), false, 1));
    out->push_back(button(kWsConvert, packed ? "Convert to Folder..." : "Convert to Packed...",
                          known, 1));
    out->push_back(button(kWsExtra, "Extra Settings...", have, 2));
    out->push_back(button(kWsExport, "Export over the Internet...",
                          have && !editingLive_ && canExport, 2));
    out->push_back(button(kWsDelete, "Delete World...", !editingLive_, 3));
    out->push_back(button(kWsBack, "Back", true, 4));
}

void WorldMenu::extraRows(std::vector<MenuRow>* out, bool onAccount) const
{
    const settings::WorldSettings* w = target();
    const auto flag = [&](int id, const char* name, bool settings::WorldSettings::*which) {
        out->push_back(
            value(id, name, w != nullptr ? onOff(w->*which) : std::string("-"), w != nullptr, 0));
    };
    flag(kExOre, "Fix ore generation", &settings::WorldSettings::fixOreGeneration);
    flag(kExBedrock, "Fix bedrock holes", &settings::WorldSettings::fixBedrockHole);
    flag(kExFence, "Improved fences", &settings::WorldSettings::improvedFencePlacement);
    flag(kExSlab, "Improved slabs", &settings::WorldSettings::improvedSlabPlacement);
    flag(kExBridge, "Bedrock-Style Bridging", &settings::WorldSettings::bedrockBridging);
    if (onAccount) {
        flag(kExOnline, "Show Online Status", &settings::WorldSettings::showOnlineStatus);
    }
    if (creating_) {
        // It belongs to the world and is written into level.dat when it is made, so the
        // row is only here while one is being created.
        out->push_back(value(kNewSnow, "Snow", snowLabel(newWorld_.snow), true, 0));
    }
    out->push_back(value(kExPack, "Texture pack", "Default", false, 1));
    out->push_back(value(kExPanorama, "Panorama", "Spawn", false, 1));
    out->push_back(button(kExBack, "Back", true, 2));
}

void WorldMenu::drawConvertText(GuiDraw& gui, GuiDraw::List* list) const
{
    const int x = list->width / 2;
    const ConvertLayout at = convertLayout(list->height);
    gui.centredText(list, x, 16, "Convert World", kInk);
    gui.centredText(list, x, at.name, "'" + chosenName_ + "'", kInkDim);
    gui.centredText(list, x, at.format,
                    convertTarget_ == world::WorldFormat::Packed
                        ? "Folder -> Packed region files"
                        : "Packed -> Folder of chunk files",
                    kInk);
    gui.centredText(list, x, at.now, "On the card now: " + formatBytes(estimate_.sourceOnDisk),
                    kInkDim);
    gui.centredText(list, x, at.after, "After converting: " + formatBytes(estimate_.targetOnDisk),
                    kInkDim);
    gui.centredText(list, x, at.free, "Free: " + formatBytes(estimate_.freeBytes), kInkDim);
    gui.centredText(list, x, at.chunks,
                    std::to_string(estimate_.chunks) + " chunks, "
                        + std::to_string(estimate_.files) + " files",
                    kInkDim);
    gui.centredText(list, x, at.note, "Nothing is lost; the original stays until", kInkDim);
    gui.centredText(list, x, at.note + 10, "the copy has been checked.", kInkDim);
}

void WorldMenu::drawDeleteText(GuiDraw& gui, GuiDraw::List* list) const
{
    const int x = list->width / 2;
    gui.centredText(list, x, 16, "Delete World", kInk);
    gui.centredText(list, x, list->height / 2 - 40, "'" + chosenName_ + "' will be lost forever!",
                    kInkWarn);
}

bool WorldMenu::steps(int id)
{
    switch (id) {
    case kNewSeed:
    case kNewGamemode:
    case kNewDifficulty:
    case kNewFormat:
    case kNewSnow:
    case kWsDifficulty:
    case kWsGamemode:
    case kExOre:
    case kExBedrock:
    case kExFence:
    case kExSlab:
    case kExBridge:
    case kExOnline:
        return true;
    default:
        return false;
    }
}

std::string WorldMenu::explain(int id)
{
    switch (id) {
    case kWsInfo:
        return "Renames the world's folder.\n\xC2\xA7\x37" "A opens the keyboard.";
    case kNewName:
        return "The folder the world is written to.\n\xC2\xA7\x37" "A opens the keyboard.";
    case kNewSeed:
        return "The number the world is generated from.\n\xC2\xA7\x37"
               "A types one; left and right roll one.\n\xC2\xA7\x37"
               "A word is hashed, as a1.1.2 hashes it.";
    case kNewGamemode:
        return "Survival is a1.1.2's own way to play.\n\xC2\xA7\x37"
               "Creative: Y opens the palette, double-tap B to fly.\n\xC2\xA7\x37"
               "Spectator flies through the world and cannot be hurt.";
    case kNewDifficulty:
    case kWsDifficulty:
        return "How hard the world is.\n\xC2\xA7\x37"
               "Peaceful removes monsters; it also scales damage.";
    case kNewSnow:
        return "a1.1.2 rolls one world in four snow-covered.\n\xC2\xA7\x37"
               "Roll leaves it to the seed.";
    case kNewFormat:
        return "How chunks are stored.\n\xC2\xA7\x37"
               "Folder: one file per chunk, like the original.\n\xC2\xA7\x37"
               "Packed: region files, far fewer files on the card.\n\xC2\xA7\x37"
               "Either can be converted later in World Settings.";
    case kWsConvert:
        return "Rewrites the world in the other shape,\nlosing nothing. The original is kept "
               "until\nthe copy is checked.";
    case kWsGamemode:
        return "How this world is played.\n\xC2\xA7\x37"
               "In Creative, Y opens the palette and a\n\xC2\xA7\x37"
               "double-tapped B takes off.";
    case kWsDelete:
        return "Removes the world and everything in it.";
    case kWsExtra:
    case kNewExtra:
        return "Fixes and choices a1.1.2 never offered.";
    case kWsExport:
        return "Uploads this world to AlphaComputer and gives you a\n\xC2\xA7\x37"
               "code to pass on. The world stays here, untouched.";
    case kExOre:
        return "Ore veins generate as often in the negative\nquadrants as in the positive one.";
    case kExBedrock:
        return "Lays bedrock at y = 0 whatever the roll said,\nso the world has no holes to fall "
               "through.";
    case kExFence:
        return "Fences connect the way later versions make them.";
    case kExBridge:
        return "Place blocks in the air at your feet to bridge\nlike Bedrock Edition, without "
               "sneaking to the edge.";
    case kExOnline:
        return "Your friends on AlphaComputer see that you are\nplaying singleplayer. Only for "
               "this world, whose\nname is not sent.";
    case kExSlab:
        return "Slabs can go on the top half of a block and\nmerge into a double slab like later "
               "versions.";
    case kExPack:
    case kExPanorama:
        return "Comes with texture packs.";
    default:
        return std::string();
    }
}

// ---------------------------------------------------------------------------
// What pressing them does.

WorldMenu::Press WorldMenu::press(int id, int step)
{
    const int forward = step == 0 ? 1 : step;
    switch (id) {
    case kNewName:
        return Press::TypeName;
    case kNewSeed:
        if (step == 0) {
            return Press::TypeSeed;
        }
        // Left and right roll one rather than asking for it.
        newWorld_.seed =
            JavaRandom(i64(worlds_.size()) * 2654435761LL + newWorld_.seed + 1).nextLong();
        newWorld_.seedChosen = true;
        return Press::None;
    case kNewGamemode:
        newWorld_.gamemode = stepped(newWorld_.gamemode, forward);
        return Press::None;
    case kNewDifficulty:
        newWorld_.difficulty = stepped(newWorld_.difficulty, forward);
        return Press::None;
    case kNewFormat:
        newWorld_.format = newWorld_.format == world::WorldFormat::Packed
                               ? world::WorldFormat::Folder
                               : world::WorldFormat::Packed;
        return Press::None;
    case kNewSnow:
        newWorld_.snow = NewWorld::Snow((int(newWorld_.snow) + forward + 3) % 3);
        return Press::None;
    case kNewExtra:
    case kWsExtra:
        return Press::Extra;
    case kNewCreate:
        chosenName_ = newWorld_.name;
        chosenPath_ = world::worldPath(savesDir_, newWorld_.name);
        return Press::Create;
    case kNewBack:
        creating_ = false;
        return Press::Leave;

    case kWsInfo:
        return Press::TypeRename;
    case kWsGamemode:
    case kWsDifficulty: {
        settings::WorldSettings* w = writable();
        if (w == nullptr) {
            return Press::None;
        }
        if (id == kWsGamemode) {
            w->gamemode = stepped(w->gamemode, forward);
        } else {
            w->difficulty = stepped(w->difficulty, forward);
        }
        save();
        return Press::Changed;
    }
    case kWsConvert:
        return Press::AskConvert;
    case kWsDelete:
        return Press::AskDelete;
    case kWsExport:
        return Press::Export;
    case kWsBack:
        return editingLive_ ? Press::LeaveLive : Press::Leave;

    case kExOre:
    case kExBedrock:
    case kExFence:
    case kExSlab:
    case kExBridge:
    case kExOnline: {
        settings::WorldSettings* w = writable();
        if (w == nullptr) {
            return Press::None;
        }
        bool& flag = id == kExOre       ? w->fixOreGeneration
                     : id == kExBedrock ? w->fixBedrockHole
                     : id == kExFence   ? w->improvedFencePlacement
                     : id == kExSlab    ? w->improvedSlabPlacement
                     : id == kExOnline  ? w->showOnlineStatus
                                        : w->bedrockBridging;
        flag = !flag;
        save();
        return creating_ ? Press::None : Press::Changed;
    }
    case kExBack:
        return Press::ExtraBack;

    case kConfirmYes:
        forget(chosenPath_);
        world::deleteWorld(*fs_, chosenPath_);
        return Press::Deleted;
    case kConfirmNo:
    case kConvertNo:
        return Press::Settings;
    case kConvertYes:
        return Press::Convert;
    default:
        return Press::NotMine;
    }
}

void WorldMenu::setNewName(const std::string& typed)
{
    const std::string name = worldFolderName(typed);
    if (!name.empty()) {
        newWorld_.name = name;
    }
}

void WorldMenu::setSeed(const std::string& typed)
{
    i64 seed = 0;
    if (typed.empty()) {
        newWorld_.seedChosen = false;
    } else if (seedFromText(typed, &seed)) {
        newWorld_.seed = seed;
        newWorld_.seedChosen = true;
    }
}

std::string WorldMenu::seedText() const
{
    return newWorld_.seedChosen ? std::to_string(newWorld_.seed) : std::string();
}

bool WorldMenu::rename(const std::string& typed, std::string* problem)
{
    const std::string name = worldFolderName(typed);
    if (name.empty() || name == selectedName_) {
        return true;
    }
    forget(selectedDir_);
    bool ok = true;
    switch (world::renameWorld(*fs_, savesDir_, name, &selectedDir_)) {
    case world::RenameResult::Renamed:
        selectedName_ = chosenName_ = name;
        chosenPath_ = selectedDir_;
        refresh();
        break;
    case world::RenameResult::Taken:
        *problem = "A world with that name exists.";
        ok = false;
        break;
    case world::RenameResult::Failed:
        *problem = "Could not rename the world.";
        ok = false;
        break;
    case world::RenameResult::Same:
        break;
    }
    sizeScan_.start(*fs_, selectedDir_);
    return ok;
}

// ---------------------------------------------------------------------------
// Converting.

bool WorldMenu::estimate(std::string* problem)
{
    forget(chosenPath_);
    convertTarget_ = chosenFormat_ == world::WorldFormat::Packed ? world::WorldFormat::Folder
                                                                 : world::WorldFormat::Packed;
    estimate_ = world::format::ConvertEstimate();
    const world::format::ConvertResult result =
        world::format::estimateConversion(*fs_, chosenPath_, convertTarget_, &estimate_);
    if (result != world::format::ConvertResult::Ok) {
        *problem = world::format::describeConvertResult(result);
        return false;
    }
    return true;
}

std::string WorldMenu::convert(ConvertFrame frame, void* context)
{
    struct Pump {
        ConvertFrame frame;
        void* context;

        static bool observe(void* self, const world::format::ConvertProgress& progress)
        {
            const Pump* pump = static_cast<const Pump*>(self);
            if (pump->frame != nullptr) {
                pump->frame(pump->context, progress.stage, progress.filesDone,
                            progress.filesTotal);
            }
            return true;
        }
    };
    Pump pump{frame, context};
    world::format::ConvertOptions options;
    options.context = &pump;
    options.observe = &Pump::observe;
    const world::format::ConvertResult result =
        world::format::convertWorld(*fs_, chosenPath_, convertTarget_, options);

    // Either way the card may have changed shape and size: read again rather than patched.
    refresh();
    chosenFormat_ = world::detectFormat(*fs_, chosenPath_);
    return result == world::format::ConvertResult::Ok
               ? std::string("Converted.")
               : std::string(world::format::describeConvertResult(result));
}

}  // namespace mc::gui
