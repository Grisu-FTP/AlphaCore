#pragma once

// **Everything a texture pack is decoded into**, with what stands in for the files it does
// not have. A pack is a handful of files and not a complete set, which is a1.1.2's own
// arrangement. Read once, when the pack changes; uploading the sheets is the port's.
//
// `loadPackArt` is every sheet beside the block atlas and works in place, one sheet at a
// time, so a console short of memory never holds two of one. `loadPack` is the atlas too,
// with Dev Art under it, for a console that wants the lot.

#include "core/io/file_system.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/font.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::texture {

// `gui/gui.png` and the container windows, scaled to this square: an HD pack then lands on
// the same coordinates.
inline constexpr int kGuiSheetEdge = 256;

// The inventory, workbench, furnace and chest windows, in `gui::ArtSheet`'s order.
inline constexpr int kWindowSheetCount = 4;
extern const char* const kWindowSheetPaths[kWindowSheetCount];

// Which of the optional sheets a console draws. What it does not ask for stays empty.
struct PackWants {
    bool gui = true;      // the hotbar and the buttons
    bool windows = true;  // the container windows
    int vignetteEdge = 64;  // its size: 64, or `kGuiSheetEdge`
};

struct PackArt {
    FontImage font;  // empty without one
    std::vector<u8> background;
    // Never empty: each builder has a stand-in.
    std::vector<u8> particles, waterOverlay, shadow;
    // Empty when the pack has none, and then the thing is not drawn.
    std::vector<u8> clouds, snow, vignette, gui;
    std::vector<u8> windows[kWindowSheetCount];
    // The pack's own; empty without, and the platform has a list for that.
    std::vector<std::string> splashes;
};

// An empty `path` is Dev Art. `atlas` is the pack's, for the menus' background.
void loadPackArt(io::FileSystem& fs, std::string_view path, const AtlasImage& atlas,
                 const PackWants& wants, PackArt* out);
void loadPackArt(PackFiles& pack, const AtlasImage& atlas, const PackWants& wants, PackArt* out);

struct PackSheets {
    // Why the pack was not used, and then all of this is Dev Art. Ok for Dev Art itself.
    PackError error = PackError::Ok;
    // `atlas.rgba` and `atlas.itemsRgba` are never empty. `atlas.iconsRgba` may be.
    AtlasImage atlas;
    PackArt art;
    std::vector<u8> entities, paintings, armour;  // never empty
};

void loadPack(io::FileSystem& fs, std::string_view path, const PackWants& wants,
              PackSheets* out);

}  // namespace mc::texture
