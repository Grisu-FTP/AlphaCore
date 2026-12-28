#pragma once

// A menu screen as a column of rows: which of them fit, which one is under a finger,
// where the cursor goes, and how they are drawn. What the rows are and where the column
// starts is the menu's.
//
// A row is a plain button, or a name with a value on its right. Two buttons can share a
// line (`half`), for one choice with two answers.

#include "core/gui/gui_draw.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::gui {

struct MenuRow {
    int id = 0;
    std::string name;
    std::string value;  // empty: a plain button
    bool enabled = true;
    u8 group = 0;           // a gap is left where it changes
    bool dimValue = false;  // a value that is only read
    bool half = false;      // the next row is on the same line, to the right
    int versionMark = 0;    // the dot of version_dot.hpp, 0 for none
    std::string nameTag{};  // behind the name and dimmer, on a row with a value
};

// Kept clear under the last row where nothing else stands there.
inline constexpr int kRowsFoot = 12;

struct RowGeometry {
    int top = 0;
    int pitch = 0;
    int gap = 0;           // between two groups
    int foot = kRowsFoot;  // kept clear under the last row, more where text stands there
};

struct RowWindow {
    int first = 0;
    int visible = 0;
};

// The rows a screen `height` high has room for, from `scroll` or a little before it:
// never blank room under the last row while others are hidden above.
RowWindow rowWindow(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height,
                    int scroll);
// The id of the row at a point, -1 for none.
int rowAt(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int width, int height,
          int scroll, int x, int y);
// Where the row with this id is, or -1.
int rowIndex(const std::vector<MenuRow>& rows, int id);
// One line up or down to the next row that is on, scrolling it into sight. Stops at
// either end, as 3DAlpha's menus do.
void moveRowCursor(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height,
                   int delta, int* cursor, int* scroll);
// Scrolls the row with this id into sight, for a list that has just lost some of its room.
void scrollToRow(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height,
                 int id, int* scroll);

struct RowStyle {
    int width = 0;
    int height = 0;
    int halfGap = 8;         // between the two halves of a line
    int ruledGroup = -1;     // a bevelled line is drawn above this group
};

// The window of the rows centred in the list, with an arrow where there are more.
void drawMenuRows(GuiDraw& gui, GuiDraw::List* list, const std::vector<MenuRow>& rows,
                  const RowGeometry& geometry, const RowStyle& style, int scroll, int cursor);

// **The menus' button**, off the pack's `gui/gui.png`. The rectangle is its face and
// bevel; the outline goes a pixel around it.
void drawButtonFace(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    bool selected, bool enabled = true);
void drawMenuButton(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    std::string_view label, bool selected, bool enabled = true);
void drawVersionDot(GuiDraw& gui, GuiDraw::List* list, int x, int y, int mark);

// ---- What rows say --------------------------------------------------------

std::string onOff(bool on);
// "OFF" at zero; `fallback` for a setting not chosen yet (-1).
std::string percentLabel(int value, int fallback);
int clampPercent(int value);
// Coarse on purpose: "1.4 MB" answers "will this fit" better than eight digits do.
std::string formatBytes(u64 bytes);
// "12 Sep 2010", or "never" for no time at all.
std::string whenLabel(i64 millis);

}  // namespace mc::gui
