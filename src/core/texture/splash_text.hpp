#pragma once

// Splash texts: the yellow one-liners on the title screen.
//
// a1.1.2 keeps them in `title/splashes.txt`, one per line, inside the jar -- so a
// texture pack carries them at the same path and the jar importer copies that
// file across unchanged. A pack with its own list replaces the platform's
// built-in list entirely; the two are never mixed.

#include "core/io/file_system.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::texture {

class PackFiles;  // pack_files.hpp

// Path inside a pack (and inside the real jar).
inline constexpr char kSplashFile[] = "title/splashes.txt";

// December 1st to 25th, inclusive. `month` is 1-12.
inline constexpr bool isAdventSeason(int month, int day)
{
    return month == 12 && day >= 1 && day <= 25;
}

// One splash per line. Lines are trimmed (so CRLF files work) and empty lines
// dropped, as the original client does.
void parseSplashes(std::string_view text, std::vector<std::string>* out);

// Splashes carried by the pack at `packPath` (a .zip or a directory). Leaves
// `out` empty when the pack has no such file or it holds no lines.
void loadPackSplashes(io::FileSystem& fs, std::string_view packPath,
                      std::vector<std::string>* out);
void loadPackSplashes(PackFiles& pack, std::vector<std::string>* out);

// One of `splashes` at random, for whatever `seed` the platform has (a clock), or
// null when there are none. The client picks one each time the title opens.
const std::string* pickSplash(const std::vector<std::string>& splashes, i64 seed);

// The size `GuiMainMenu` draws the splash at: it pulses once a second between 1.7
// and 1.8 times the scale that fits `textWidth` pixels into 100 + 32.
float splashScale(i64 milliseconds, int textWidth);
inline constexpr float kSplashDegrees = -20.0f;
inline constexpr u32 kSplashColour = 0xFFFFFF00u;

}  // namespace mc::texture
