// The rows of a menu screen: which fit, what a finger is on, where the cursor goes.

#include "core/gui/menu_rows.hpp"
#include "core/gui/world_menu.hpp"
#include "framework.hpp"

using namespace mc::gui;
using mc::u8;

namespace {

// Ten rows in two groups; row 3 and 4 share a line.
std::vector<MenuRow> tenRows()
{
    std::vector<MenuRow> rows;
    for (int i = 0; i < 10; ++i) {
        MenuRow row;
        row.id = 100 + i;
        row.group = u8(i < 6 ? 0 : 1);
        row.half = i == 3;
        rows.push_back(row);
    }
    return rows;
}

constexpr RowGeometry kAt{36, 27, 8};

}  // namespace

TEST(menu_rows_all_fit_on_a_tall_screen)
{
    const std::vector<MenuRow> rows = tenRows();
    // Nine lines and one gap: 36 + 9 * 27 + 8 + 12.
    const RowWindow all = rowWindow(rows, kAt, 299, 0);
    CHECK_EQ(all.first, 0);
    CHECK_EQ(all.visible, 10);
    CHECK_EQ(rowWindow(rows, kAt, 298, 0).visible, 9);
    // Never blank room under the last row while others are hidden above.
    CHECK_EQ(rowWindow(rows, kAt, 299, 7).first, 0);
}

TEST(a_menu_window_does_not_open_on_a_right_half)
{
    const std::vector<MenuRow> rows = tenRows();
    CHECK_EQ(rowWindow(rows, kAt, 150, 4).first, 3);
    CHECK_EQ(rowWindow(rows, kAt, 150, 99).first + rowWindow(rows, kAt, 150, 99).visible, 10);
    CHECK_EQ(rowWindow({}, kAt, 150, 3).first, 0);
}

TEST(a_finger_picks_the_row_it_is_on)
{
    const std::vector<MenuRow> rows = tenRows();
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 200, 35), -1);
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 200, 36), 100);
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 200, 36 + 24), -1);  // between two buttons
    const int pairY = 36 + 3 * 27;
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 199, pairY), 103);
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 200, pairY), 104);
    // The pair took one line, and the second group is a gap further down.
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 200, 36 + 4 * 27), 105);
    CHECK_EQ(rowAt(rows, kAt, 400, 299, 0, 200, 36 + 5 * 27 + 8), 106);
}

TEST(the_menu_cursor_moves_by_line_and_skips_rows_that_are_off)
{
    std::vector<MenuRow> rows = tenRows();
    rows[1].enabled = false;
    int cursor = 100, scroll = 0;
    moveRowCursor(rows, kAt, 299, 1, &cursor, &scroll);
    CHECK_EQ(cursor, 102);
    moveRowCursor(rows, kAt, 299, 1, &cursor, &scroll);
    CHECK_EQ(cursor, 103);
    moveRowCursor(rows, kAt, 299, 1, &cursor, &scroll);
    CHECK_EQ(cursor, 105);  // past the right half
    moveRowCursor(rows, kAt, 299, -1, &cursor, &scroll);
    CHECK_EQ(cursor, 103);  // and back to the left one
    cursor = 100;
    moveRowCursor(rows, kAt, 299, -1, &cursor, &scroll);
    CHECK_EQ(cursor, 100);  // no wrap
    CHECK_EQ(scroll, 0);
}

TEST(the_menu_scrolls_until_the_cursor_is_in_sight)
{
    const std::vector<MenuRow> rows = tenRows();
    int cursor = 100, scroll = 0;
    for (int i = 0; i < 12; ++i) {
        moveRowCursor(rows, kAt, 150, 1, &cursor, &scroll);
        const RowWindow window = rowWindow(rows, kAt, 150, scroll);
        const int at = rowIndex(rows, cursor);
        CHECK(at >= window.first && at < window.first + window.visible);
    }
    CHECK_EQ(cursor, 109);
    for (int i = 0; i < 12; ++i) {
        moveRowCursor(rows, kAt, 150, -1, &cursor, &scroll);
    }
    CHECK_EQ(cursor, 100);
    CHECK_EQ(rowWindow(rows, kAt, 150, scroll).first, 0);
    std::vector<MenuRow> none;
    moveRowCursor(none, kAt, 150, 1, &cursor, &scroll);
    CHECK_EQ(cursor, 100);
}

TEST(a_list_that_loses_room_at_its_foot_keeps_a_row_in_sight)
{
    const std::vector<MenuRow> rows = tenRows();
    RowGeometry at = kAt;
    at.foot = 48;
    const int height = 240, last = 109;
    int scroll = rowWindow(rows, kAt, height, 99).first;
    scrollToRow(rows, at, height, last, &scroll);
    const RowWindow window = rowWindow(rows, at, height, scroll);
    CHECK_EQ(window.first + window.visible, 10);
    CHECK(window.visible < rowWindow(rows, kAt, height, 99).visible);
    // What is drawn ends above the foot.
    CHECK_EQ(rowAt(rows, at, 400, height, scroll, 200, height - 48), -1);
    scrollToRow(rows, at, height, 100, &scroll);
    CHECK_EQ(scroll, 0);
    scrollToRow(rows, at, height, 999, &scroll);  // no such row
    CHECK_EQ(scroll, 0);
}

TEST(the_convert_question_has_its_buttons_clear_of_its_text)
{
    for (int height = 170; height <= 540; ++height) {
        const WorldMenu::ConvertLayout at = WorldMenu::convertLayout(height);
        const int lines[] = {16, at.name, at.format, at.now, at.after, at.free, at.chunks};
        for (int i = 1; i < 7; ++i) {
            CHECK(lines[i] >= lines[i - 1] + 10);
        }
        // A button is 26 high with a line around it, and a glyph 8.
        CHECK(at.chunks + 8 < at.buttons - 1);
        CHECK(at.buttons + 27 < at.note);
        CHECK(at.note + 18 <= height);
    }
}

TEST(menu_labels)
{
    CHECK_EQ(formatBytes(0), std::string("0 B"));
    CHECK_EQ(formatBytes(1023), std::string("1023 B"));
    CHECK_EQ(formatBytes(1536), std::string("1.5 KB"));
    CHECK_EQ(formatBytes(5ull * 1024 * 1024 * 1024), std::string("5120.0 MB"));
    CHECK_EQ(percentLabel(-1, 100), std::string("100%"));
    CHECK_EQ(percentLabel(0, 100), std::string("OFF"));
    CHECK_EQ(clampPercent(110), 100);
    CHECK_EQ(clampPercent(-10), 0);
    CHECK_EQ(whenLabel(0), std::string("never"));
    CHECK_EQ(whenLabel(1284249600000ll), std::string("12 Sep 2010"));
}
