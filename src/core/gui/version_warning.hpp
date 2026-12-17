#pragma once

// **The question before a world from another version of the game is opened**:
// what it says, where its lines and buttons go, and what each button is.
//
// Saving a world stamps it with this build's version, so the question comes up
// once per change and not every time. A world with no record of its version,
// which is every world only a real Minecraft has saved, is never asked about:
// there is nothing to compare.

#include "core/gui/controller_menu.hpp"
#include "core/gui/pixel_art.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::gui {

enum class VersionChange : u8 {
    None,
    Upgrade,    // last saved by an older version than this build
    Downgrade,  // last saved by a newer one
};
VersionChange versionChange(std::string_view savedIn);

// How many of the Extra Settings that repair a bug of the original this world
// does not have on. The "Improved ..." rows are a choice, not a repair.
int availableFixes(const settings::WorldSettings& settings);

// The whole text, with `§` colours. An empty line is a small gap.
std::string versionWarningText(VersionChange change, std::string_view savedIn, int fixes);

enum class VersionAction : u8 { None, Continue, Back, Fixes, Copy };

const char* versionActionLabel(VersionAction action);
PixelArt versionActionButton(VersionAction action);   // A, B, X or Y
PixelArt versionActionPicture(VersionAction action);

struct VersionButton {
    VersionAction action = VersionAction::None;
    MenuRect rect;
};

// The buttons, in two lines at the foot: the short ones beside each other, and
// the copy, whose label is the long one, under them.
struct VersionButtons {
    VersionButton list[4];
    int count = 0;

    VersionAction at(int x, int y) const;
};
VersionButtons versionButtons(int width, int height, bool fixes);

// What is in one, from the left and centred together: the button to press, the
// picture of what it does where there is room for it, and the label.
struct VersionButtonParts {
    int buttonX = 0, pictureX = 0, labelX = 0;
    bool picture = true;
};
VersionButtonParts versionButtonParts(const MenuRect& rect, int labelWidth);

// Where the text goes, between the heading and the buttons.
struct VersionTextLine {
    std::string text;
    int y = 0;
};
struct VersionText {
    // Off where the GUI is scaled up so far that only the text fits.
    bool heading = true;
    int headingY = 0;
    std::vector<VersionTextLine> lines;
};
// `glyphWidths` is the font's table (texture/font.hpp). `note` is said in front
// of the rest, for a copy that failed; empty is none.
VersionText layoutVersionText(const u8* glyphWidths, std::string_view text, std::string_view note,
                              int width, int height);

}  // namespace mc::gui
