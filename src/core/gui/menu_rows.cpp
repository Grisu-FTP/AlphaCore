#include "core/gui/menu_rows.hpp"

#include "core/gui/menu_palette.hpp"
#include "core/gui/version_dot.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace mc::gui {

using namespace palette;

namespace {

constexpr int kValueX = 130;  // a name has this much of its row, if it needs it
constexpr int kDotGap = 6;   // between the version dot and whatever is left of it

bool rightHalf(const std::vector<MenuRow>& rows, int i)
{
    return i > 0 && rows[usize(i - 1)].half;
}

bool startsGroup(const std::vector<MenuRow>& rows, int i)
{
    return i > 0 && rows[usize(i)].group != rows[usize(i - 1)].group;
}

// **Counted from the row the window starts at**, not from the top of the list: the
// groups' gaps and the paired lines differ from one stretch of it to the next.
int fitsFrom(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height, int from)
{
    const int room = height - geometry.top - geometry.foot;
    int fits = 0, used = 0;
    for (int i = from; i < int(rows.size()); ++i) {
        // **A right half costs no line of its own**, but it still counts as a row, so that
        // `first` and `visible` stay indices into the list. One the count starts at has its
        // line counted here, or the last row could be taken for one that fits.
        if (i == from || !rightHalf(rows, i)) {
            used += geometry.pitch + (i > from && startsGroup(rows, i) ? geometry.gap : 0);
        }
        if (used > room) {
            break;
        }
        ++fits;
    }
    return std::max(fits, 1);
}

void drawRow(GuiDraw& gui, GuiDraw::List* list, const MenuRow& row, int x, int y,
             const RowStyle& style, bool selected)
{
    drawButtonFace(gui, list, x, y, style.width, style.height, selected, row.enabled);
    const u32 ink = buttonInk(selected, row.enabled);
    const int textY = y + (style.height - 8) / 2;
    if (row.value.empty()) {
        // Clipped as well, and clear of the dot on both sides, being centred.
        const int margin = 10 + (row.versionMark != 0 ? kVersionDotSize + kDotGap : 0);
        const int width = std::min(gui.textWidth(row.name), style.width - 2 * margin);
        gui.clippedText(list, x + style.width / 2 - width / 2, textY, row.name, width, ink);
    } else {
        // **The value is right-aligned and the name is clipped to what is left of it.** A
        // pack's or a skin's name is a file name off a card, as long as FAT allows. What a
        // short name leaves over is the value's.
        const int markRoom = row.versionMark != 0 ? kVersionDotSize + kDotGap : 0;
        const int nameRoom = std::min(
            kValueX, 10 + gui.textWidth(row.name) + gui.textWidth(row.nameTag) + 6);
        const int valueRoom = style.width - nameRoom - 10 - markRoom;
        const int valueWidth = std::min(gui.textWidth(row.value), valueRoom);
        const int valueX = x + style.width - 10 - markRoom - valueWidth;
        const int nameWidth = gui.textWidth(row.name);
        gui.clippedText(list, x + 10, textY, row.name, valueX - (x + 10) - 6, kInkDim);
        const int tagRoom = valueX - (x + 10) - 6 - nameWidth;
        if (!row.nameTag.empty() && tagRoom > 0) {
            gui.clippedText(list, x + 10 + nameWidth, textY, row.nameTag, tagRoom, kInkTag);
        }
        gui.clippedText(list, valueX, textY, row.value, valueWidth, row.dimValue ? kInkDim : ink);
    }
    if (row.versionMark != 0) {
        drawVersionDot(gui, list, x + style.width - 10 - kVersionDotSize,
                       y + (style.height - kVersionDotSize) / 2, row.versionMark);
    }
}

}  // namespace

RowWindow rowWindow(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height,
                    int scroll)
{
    const int total = int(rows.size());
    int start = std::max(0, std::min(scroll, total - 1));
    while (start > 0 && start - 1 + fitsFrom(rows, geometry, height, start - 1) >= total) {
        --start;
    }
    // A window does not open on the right half of a pair.
    if (rightHalf(rows, start)) {
        --start;
    }
    return RowWindow{start, fitsFrom(rows, geometry, height, start)};
}

int rowAt(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int width, int height,
          int scroll, int x, int y)
{
    const RowWindow window = rowWindow(rows, geometry, height, scroll);
    const int end = std::min(window.first + window.visible, int(rows.size()));
    int lineY = geometry.top;
    for (int i = window.first; i < end; ++i) {
        if (rightHalf(rows, i)) {
            continue;  // on the line of the row before it
        }
        if (i > window.first && startsGroup(rows, i)) {
            lineY += geometry.gap;
        }
        if (y >= lineY && y < lineY + geometry.pitch - 4) {
            // A paired line is split down the middle of the screen, which is also the gap
            // between the two buttons.
            const bool second = rows[usize(i)].half && i + 1 < int(rows.size()) && x >= width / 2;
            return rows[usize(second ? i + 1 : i)].id;
        }
        lineY += geometry.pitch;
    }
    return -1;
}

int rowIndex(const std::vector<MenuRow>& rows, int id)
{
    for (usize i = 0; i < rows.size(); ++i) {
        if (rows[i].id == id) {
            return int(i);
        }
    }
    return -1;
}

void moveRowCursor(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height,
                   int delta, int* cursor, int* scroll)
{
    const int total = int(rows.size());
    int index = std::max(rowIndex(rows, *cursor), 0);
    for (int step = 0; step < total; ++step) {
        index += delta;
        // **Up and down move by line, not by row**: left and right are what move between
        // two halves, so a right half is stepped past.
        if (index > 0 && index < total && rightHalf(rows, index)) {
            index += delta < 0 ? -1 : 1;
        }
        if (index < 0 || index >= total) {
            return;
        }
        if (rows[usize(index)].enabled) {
            break;
        }
    }
    if (total == 0 || !rows[usize(index)].enabled) {
        return;
    }
    *cursor = rows[usize(index)].id;
    scrollToRow(rows, geometry, height, *cursor, scroll);
}

void scrollToRow(const std::vector<MenuRow>& rows, const RowGeometry& geometry, int height,
                 int id, int* scroll)
{
    const int total = int(rows.size());
    const int index = rowIndex(rows, id);
    if (index < 0) {
        return;
    }
    RowWindow window = rowWindow(rows, geometry, height, *scroll);
    if (index < window.first) {
        *scroll = index;
    } else if (index >= window.first + window.visible) {
        *scroll = index - window.visible + 1;
        // How many fit depends on where the window starts, so step on until the row
        // really is inside it.
        for (int guard = 0; guard < total; ++guard) {
            window = rowWindow(rows, geometry, height, *scroll);
            if (index < window.first + window.visible) {
                break;
            }
            ++*scroll;
        }
    }
}

void drawMenuRows(GuiDraw& gui, GuiDraw::List* list, const std::vector<MenuRow>& rows,
                  const RowGeometry& geometry, const RowStyle& style, int scroll, int cursor)
{
    const RowWindow window = rowWindow(rows, geometry, list->height, scroll);
    const int end = std::min(window.first + window.visible, int(rows.size()));
    const int x = (list->width - style.width) / 2;
    int y = geometry.top;
    for (int i = window.first; i < end; ++i) {
        const MenuRow& row = rows[usize(i)];
        if (rightHalf(rows, i)) {
            continue;
        }
        if (i > window.first && startsGroup(rows, i)) {
            if (int(row.group) == style.ruledGroup) {
                const int ruleY = y + geometry.gap / 2;
                gui.fill(list, x - 2, ruleY - 1, style.width + 4, 1, kBevelDark);
                gui.fill(list, x - 2, ruleY, style.width + 4, 1, kBevelLight);
            }
            y += geometry.gap;
        }
        if (row.half && i + 1 < int(rows.size())) {
            // Two buttons in the width one row would have had.
            const MenuRow& right = rows[usize(i + 1)];
            const int width = (style.width - style.halfGap) / 2;
            drawMenuButton(gui, list, x, y, width, style.height, row.name, row.id == cursor,
                           row.enabled);
            drawMenuButton(gui, list, x + style.width - width, y, width, style.height, right.name,
                           right.id == cursor, right.enabled);
        } else {
            drawRow(gui, list, row, x, y, style, row.id == cursor);
        }
        y += geometry.pitch;
    }
    // Which way there is more list.
    if (window.first > 0) {
        gui.centredText(list, x + style.width + 12, geometry.top, "^", kInkDim);
    }
    if (end < int(rows.size())) {
        gui.centredText(list, x + style.width + 12, y - geometry.pitch, "v", kInkDim);
    }
}

void drawButtonFace(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    bool selected, bool enabled)
{
    gui.button(list, x - 1, y - 1, w + 2, h + 2,
               !enabled   ? GuiDraw::ButtonState::Disabled
               : selected ? GuiDraw::ButtonState::Hovered
                          : GuiDraw::ButtonState::Normal);
}

void drawMenuButton(GuiDraw& gui, GuiDraw::List* list, int x, int y, int w, int h,
                    std::string_view label, bool selected, bool enabled)
{
    drawButtonFace(gui, list, x, y, w, h, selected, enabled);
    gui.centredText(list, x + w / 2, y + (h - 8) / 2, label, buttonInk(selected, enabled));
}

void drawVersionDot(GuiDraw& gui, GuiDraw::List* list, int x, int y, int mark)
{
    for (int row = 0; row < kVersionDotSize; ++row) {
        for (int col = 0; col < kVersionDotSize; ++col) {
            const u32 colour = versionDotPixel(mark, col, row);
            if (colour != 0) {
                gui.fill(list, x + col, y + row, 1, 1, colour);
            }
        }
    }
}

// ---------------------------------------------------------------------------

std::string onOff(bool on)
{
    return on ? "ON" : "OFF";
}

std::string percentLabel(int value, int fallback)
{
    const int shown = value < 0 ? fallback : value;
    return shown <= 0 ? std::string("OFF") : std::to_string(shown) + "%";
}

int clampPercent(int value)
{
    return std::max(0, std::min(value, 100));
}

std::string formatBytes(u64 bytes)
{
    char text[32];
    if (bytes < 1024ull) {
        std::snprintf(text, sizeof(text), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ull * 1024ull) {
        std::snprintf(text, sizeof(text), "%.1f KB", double(bytes) / 1024.0);
    } else {
        std::snprintf(text, sizeof(text), "%.1f MB", double(bytes) / (1024.0 * 1024.0));
    }
    return text;
}

std::string whenLabel(i64 millis)
{
    if (millis <= 0) {
        return "never";
    }
    const std::time_t seconds = std::time_t(millis / 1000);
    std::tm parts = {};
    if (gmtime_r(&seconds, &parts) == nullptr) {
        return "";
    }
    char text[32];
    std::strftime(text, sizeof(text), "%d %b %Y", &parts);
    return text;
}

}  // namespace mc::gui
