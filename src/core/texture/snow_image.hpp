#pragma once

// **`snow.png`, the picture the falling snow is drawn from.**
//
// `EntityRenderer.renderSnow` (a1.1.2_01: `iq.h(F)V`) binds `/snow.png` and
// draws a column of two crossed quads over every cell around the camera in a
// world that rolled `SnowCovered`. The file is 64 x 256 in the jar: flakes on a
// transparent ground, repeated. This build never ships the jar's, so there is
// snowfall when the pack (or an imported `minecraft.jar`) supplies the file and
// none without it, the same bargain the clouds make.
//
// The file is at the **root** of the pack; see docs/assets.md. Any size is
// resampled to 64 x 256, so an HD pack keeps its flakes.

#include "core/io/file_system.hpp"
#include "core/util/types.hpp"

#include <string_view>
#include <vector>

namespace mc::texture {

class PackFiles;  // pack_files.hpp

inline constexpr int kSnowSheetWidth = 64;
inline constexpr int kSnowSheetHeight = 256;
inline constexpr usize kSnowSheetBytes = usize(kSnowSheetWidth) * kSnowSheetHeight * 4;
inline constexpr usize kMaxSnowPixels = 1024u * 1024u;
inline constexpr char kSnowFile[] = "snow.png";

// Fills `out` with `kSnowSheetBytes` of RGBA when the pack has a usable
// `snow.png`, and clears it otherwise. Returns whether it filled it. An empty
// `packPath` (Dev Art) has none.
bool buildSnowSheet(io::FileSystem& fs, std::string_view packPath, std::vector<u8>* out);
bool buildSnowSheet(PackFiles& pack, std::vector<u8>* out);

// **A smaller copy of a sheet, for snow seen from further off.**
//
// A column's texture repeats twice a block, so a few blocks away the screen
// steps over several texels at a time, and each step is a fetch from somewhere
// else in the sheet. A renderer with mip levels can read a small copy instead.
//
// It takes every `1 << level`-th texel and **never averages**: the flakes are
// under one texel in a hundred, and averaged with the nothing round them they
// would fade below the alpha test and the snow would stop a few blocks out.
// Picking texels is what the screen was doing already. Which ones are picked is
// the choice of start whose share of flakes is nearest the whole sheet's, so the
// snow is neither thicker nor thinner in the distance.
//
// `rgba` is width x height; `out` becomes (width >> level) x (height >> level).
void buildSnowLevel(const u8* rgba, int width, int height, int level, std::vector<u8>* out);

// One texel of the sheet that has something on it.
struct SnowFlake {
    u8 x;
    u8 y;
};
inline constexpr usize kMaxSnowFlakes = 256;

// The sheet's flakes, top row first, for snow drawn as flakes rather than as a
// sheet of mostly nothing: the original's has 129. Empty when there are more
// than `kMaxSnowFlakes`, where the sheet is the cheaper way to draw them.
// `rgba` is a whole sheet, `kSnowSheetBytes` long.
void listSnowFlakes(const u8* rgba, std::vector<SnowFlake>* out);

// Whether every texel is a grey whose brightness and alpha a 4-bit channel holds
// exactly, as the original's sheet is: white flakes on nothing.
bool snowSheetFitsFourBits(const u8* rgba, int width, int height);

}  // namespace mc::texture
