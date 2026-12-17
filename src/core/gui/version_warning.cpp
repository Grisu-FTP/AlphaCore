// See version_warning.hpp.

#include "core/gui/version_warning.hpp"

#include "core/gui/button_art.hpp"
#include "core/gui/version_dot.hpp"
#include "core/texture/font.hpp"

#include "version_config.hpp"  // generated; see tools/configure.py

#include <algorithm>

namespace mc::gui {

namespace {

constexpr const char* kRed = "\xC2\xA7" "c";
constexpr const char* kGreen = "\xC2\xA7" "a";
constexpr const char* kWhite = "\xC2\xA7" "f";

// Under this many GUI pixels the buttons and the gaps are the small ones.
constexpr int kRoomyHeight = 220;
constexpr int kSideMargin = 10;
constexpr int kMaxWidth = 384;
constexpr int kButtonGap = 8;

}  // namespace

VersionChange versionChange(std::string_view savedIn)
{
    const int mark = versionMark(savedIn);
    return mark < 0 ? VersionChange::Upgrade
                    : (mark > 0 ? VersionChange::Downgrade : VersionChange::None);
}

int availableFixes(const settings::WorldSettings& settings)
{
    return (settings.fixOreGeneration ? 0 : 1) + (settings.fixBedrockHole ? 0 : 1);
}

std::string versionWarningText(VersionChange change, std::string_view savedIn, int fixes)
{
    // As it was recorded: parsed and written again, "a1.2.0" comes out "a1.2".
    const usize end = savedIn.find_last_not_of(" \r\n");
    const std::string versions =
        std::string(savedIn.substr(0, end == std::string_view::npos ? 0 : end + 1)) + " -> "
        + mcver::kId;
    if (change == VersionChange::Downgrade) {
        return std::string("This World was last saved in a Game Version higher than you are "
                           "currently playing.\n\nThis ")
               + kRed + "WILL" + kWhite + " very likely " + kRed + "BREAK" + kWhite
               + " the Whole or many features of it.\n\n" + kRed + versions
               + "\n\nContinue?";
    }
    if (change == VersionChange::Upgrade) {
        std::string text =
            "This World was last saved in a prior Game Version. Once you Upgrade you can't go "
            "back to prior versions without high Risk of damaging the World.\n\n"
            "Changing Versions Also Carries a small Risk of damaging/altering the World (many "
            "bugs are retained on purpose, use appropriate fixes in the selector to mitigate "
            "issues)\n\n";
        text += kGreen + versions;
        if (fixes > 0) {
            text += "\n" + std::to_string(fixes) + (fixes == 1 ? " fix" : " fixes") + " available";
        }
        return text;
    }
    return std::string();
}

const char* versionActionLabel(VersionAction action)
{
    switch (action) {
    case VersionAction::Continue: return "Continue";
    case VersionAction::Back:     return "Back";
    case VersionAction::Fixes:    return "Fixes";
    case VersionAction::Copy:     return "Copy World and Continue";
    case VersionAction::None:     break;
    }
    return "";
}

PixelArt versionActionButton(VersionAction action)
{
    switch (action) {
    case VersionAction::Continue: return pixelArt(kButtonA);
    case VersionAction::Back:     return pixelArt(kButtonB);
    case VersionAction::Fixes:    return pixelArt(kButtonX);
    case VersionAction::Copy:     return pixelArt(kButtonY);
    case VersionAction::None:     break;
    }
    return PixelArt{};
}

PixelArt versionActionPicture(VersionAction action)
{
    switch (action) {
    case VersionAction::Continue: return pixelArt(kActionContinue);
    case VersionAction::Back:     return pixelArt(kActionBack);
    case VersionAction::Fixes:    return pixelArt(kActionFixes);
    case VersionAction::Copy:     return pixelArt(kActionCopy);
    case VersionAction::None:     break;
    }
    return PixelArt{};
}

VersionAction VersionButtons::at(int x, int y) const
{
    for (int i = 0; i < count; ++i) {
        if (list[i].rect.contains(x, y)) {
            return list[i].action;
        }
    }
    return VersionAction::None;
}

VersionButtons versionButtons(int width, int height, bool fixes)
{
    const bool roomy = height >= kRoomyHeight;
    const int buttonHeight = roomy ? 24 : 20;
    const int pitch = buttonHeight + (roomy ? 8 : 5);
    const int full = std::min(width - 2 * kSideMargin, kMaxWidth);
    const int left = (width - full) / 2;
    const int second = height - (roomy ? 12 : 4) - buttonHeight;
    const int first = second - pitch;

    VersionButtons out;
    const VersionAction shortOnes[] = {VersionAction::Continue, VersionAction::Back,
                                       VersionAction::Fixes};
    const int across = fixes ? 3 : 2;
    const int each = (full - (across - 1) * kButtonGap) / across;
    for (int i = 0; i < across; ++i) {
        // The last ends where the long one under it does, whatever the division left.
        const int x = i == across - 1 ? left + full - each : left + i * (each + kButtonGap);
        out.list[out.count++] = {shortOnes[i], {x, first, each, buttonHeight}};
    }
    out.list[out.count++] = {VersionAction::Copy, {left, second, full, buttonHeight}};
    return out;
}

VersionButtonParts versionButtonParts(const MenuRect& rect, int labelWidth)
{
    constexpr int kGap = 5, kEdge = 4, kTightGap = 3;
    const int bare = kButtonArtEdge + kTightGap + labelWidth;
    const int pictured = kButtonArtEdge + kGap + kActionArtEdge + kGap + labelWidth;

    VersionButtonParts out;
    out.picture = pictured <= rect.w - 2 * kEdge;
    out.buttonX = rect.x + std::max(2, (rect.w - (out.picture ? pictured : bare)) / 2);
    out.pictureX = out.buttonX + kButtonArtEdge + kGap;
    out.labelX = out.picture ? out.pictureX + kActionArtEdge + kGap
                             : out.buttonX + kButtonArtEdge + kTightGap;
    return out;
}

VersionText layoutVersionText(const u8* glyphWidths, std::string_view text, std::string_view note,
                              int width, int height)
{
    std::string whole;
    if (!note.empty()) {
        whole = std::string("\xC2\xA7" "6") + std::string(note) + "\n\n";
    }
    whole.append(text);
    std::vector<std::string> wrapped;
    texture::wrapText(glyphWidths, whole, std::min(width - 2 * kSideMargin, kMaxWidth), &wrapped);

    const int foot = versionButtons(width, height, false).list[0].rect.y;
    const bool roomy = height >= kRoomyHeight;
    int linePitch = roomy ? 10 : 9;
    const auto tall = [&](int gap) {
        int total = 0;
        for (const std::string& line : wrapped) {
            total += line.empty() ? gap : linePitch;
        }
        return total;
    };

    VersionText out;
    out.headingY = roomy ? 16 : 4;
    int top = out.headingY + (roomy ? 18 : 12);
    int gap = roomy ? 8 : 5;
    if (tall(gap) > foot - 4 - top) {
        gap = 3;
    }
    if (tall(gap) > foot - 4 - top) {
        out.heading = false;
        top = 2;
    }
    if (tall(gap) > foot - 4 - top) {
        linePitch = 8;
        gap = 2;
    }
    if (tall(gap) > foot - 4 - top && !note.empty()) {
        // What went wrong, alone: the question has been read by then.
        return layoutVersionText(glyphWidths, note, "", width, height);
    }
    // In the middle of what is left, so a short question does not hang off the
    // heading.
    int y = top + std::max(0, (foot - 4 - top - tall(gap)) / 2);
    for (std::string& line : wrapped) {
        if (line.empty()) {
            y += gap;
            continue;
        }
        out.lines.push_back({std::move(line), y});
        y += linePitch;
    }
    return out;
}

}  // namespace mc::gui
