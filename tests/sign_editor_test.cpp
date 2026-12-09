// The sign editor: the line picker a placed sign puts up, with the console's
// own keyboard writing each line. The keyboard is a console applet and cannot
// be tested here; which line it is opened for, what comes back onto the sign,
// and when the screen closes can.

#include "core/gui/sign_editor.hpp"
#include "core/texture/entity_skins.hpp"
#include "framework.hpp"

#include <cstring>
#include <string_view>

using namespace mc;
using namespace mc::gui;

namespace {

// a1.1.2's 720p GUI: 1280 x 720 at scale 3.
constexpr int kWidth = 426;
constexpr int kHeight = 240;

struct Widths {
    u8 table[256];
    Widths() { std::memset(table, 6, sizeof(table)); }
};

// A store with one sign at (3, 64, -5), and an editor open on it.
struct Bench {
    world::SignStore signs;
    SignEditor editor;
    SignEditorLayout layout = signEditorLayout(kWidth, kHeight);

    Bench()
    {
        signs.put(3, 64, -5, false, 0);
        editor.open(3, 64, -5);
    }

    SignEditor::Action press(SignEditorInput in)
    {
        if (in.dt == 0.0f) {
            in.dt = 1.0f / 60.0f;
        }
        return editor.update(in, signs, layout);
    }
    SignEditor::Action accept()
    {
        SignEditorInput in;
        in.accept = true;
        return press(in);
    }
    SignEditor::Action back()
    {
        SignEditorInput in;
        in.back = true;
        return press(in);
    }
    // One d-pad press: down for a frame, then up for a frame.
    void step(int padY)
    {
        SignEditorInput in;
        in.padY = padY;
        press(in);
        press(SignEditorInput{});
    }
    const char* line(int i) const { return signs[signs.find(3, 64, -5)].lines[i]; }
};

}  // namespace

TEST(the_board_sits_above_done_with_the_post_between_and_space_before_done)
{
    const SignEditorLayout l = signEditorLayout(kWidth, kHeight);
    CHECK_EQ(l.scale, 2);
    CHECK_EQ(l.boardX + l.boardW / 2, kWidth / 2);
    CHECK(l.titleY >= 0);
    CHECK(l.titleY < l.boardY);
    CHECK_EQ(l.doneY + l.doneH, kHeight - 8);
    CHECK_EQ(l.postY, l.boardY + l.boardH);
    CHECK(l.postH > 0);
    CHECK(l.postY + l.postH <= l.doneY - 10 * l.scale);
    // The four lines are inside the board.
    CHECK(l.lineTop >= l.boardY);
    CHECK(l.lineTop + 3 * kSignEditorLinePitch * l.scale + kSignEditorGlyphHeight * l.scale
          <= l.boardY + l.boardH);
}

TEST(a_small_screen_keeps_the_original_size)
{
    CHECK_EQ(signEditorLayout(320, 200).scale, 1);
    const SignEditorLayout l = signEditorLayout(320, 200);
    CHECK(l.boardX >= 0);
    CHECK(l.boardX + l.boardW <= 320);
    CHECK(l.doneY > l.boardY + l.boardH);
}

TEST(a_tap_on_the_board_is_the_nearest_line_and_off_it_is_nothing)
{
    const SignEditorLayout l = signEditorLayout(kWidth, kHeight);
    const int cx = kWidth / 2;
    for (int i = 0; i < world::kSignLines; ++i) {
        const int y = l.lineTop + i * kSignEditorLinePitch * l.scale + 2;
        CHECK_EQ(signEditorRowAt(l, cx, y), i);
    }
    // The board's top and bottom margins go to the outer lines.
    CHECK_EQ(signEditorRowAt(l, cx, l.boardY), 0);
    CHECK_EQ(signEditorRowAt(l, cx, l.boardY + l.boardH - 1), world::kSignLines - 1);
    CHECK_EQ(signEditorRowAt(l, cx, l.doneY + 5), kSignEditorDone);
    CHECK_EQ(signEditorRowAt(l, 2, l.boardY + 5), -1);
    CHECK_EQ(signEditorRowAt(l, cx, l.postY + 2), -1);
    CHECK_EQ(signEditorRowAt(SignEditorLayout{}, 0, 0), -1);
}

TEST(the_cursor_walks_five_rows_and_wraps)
{
    Bench b;
    CHECK_EQ(b.editor.cursor(), 0);
    b.step(1);  // up from the first line is Done
    CHECK_EQ(b.editor.cursor(), kSignEditorDone);
    b.step(-1);
    CHECK_EQ(b.editor.cursor(), 0);
    b.step(-1);
    b.step(-1);
    CHECK_EQ(b.editor.cursor(), 2);
}

TEST(accept_on_a_line_asks_for_its_keyboard_and_the_answer_lands_on_that_line)
{
    Bench b;
    b.step(-1);
    CHECK(b.accept() == SignEditor::Action::EditLine);
    CHECK(b.editor.awaitingLine());
    // Nothing moves while the keyboard is up.
    CHECK(b.back() == SignEditor::Action::None);
    CHECK(b.editor.isOpen());
    const std::string_view typed = "hello";
    CHECK(b.editor.finishLine(b.signs, &typed));
    CHECK(std::strcmp(b.line(1), "hello") == 0);
    CHECK(std::strcmp(b.line(0), "") == 0);
    CHECK(b.editor.isOpen());
}

TEST(a_line_can_be_written_again)
{
    Bench b;
    const std::string_view first = "first";
    const std::string_view second = "second";
    b.accept();
    b.editor.finishLine(b.signs, &first);
    b.press(SignEditorInput{});  // the frame back from the keyboard
    CHECK(b.accept() == SignEditor::Action::EditLine);
    b.editor.finishLine(b.signs, &second);
    CHECK(std::strcmp(b.line(0), "second") == 0);
}

TEST(a_cancelled_keyboard_leaves_the_line_alone)
{
    Bench b;
    const std::string_view text = "kept";
    b.accept();
    b.editor.finishLine(b.signs, &text);
    b.press(SignEditorInput{});
    b.accept();
    CHECK(!b.editor.finishLine(b.signs, nullptr));
    CHECK(std::strcmp(b.line(0), "kept") == 0);
    CHECK(b.editor.isOpen());
}

TEST(the_press_that_dismissed_the_keyboard_does_not_also_close_the_editor)
{
    Bench b;
    b.accept();
    b.editor.finishLine(b.signs, nullptr);
    CHECK(b.back() == SignEditor::Action::None);
    CHECK(b.editor.isOpen());
    CHECK(b.back() == SignEditor::Action::Closed);
    CHECK(!b.editor.isOpen());
}

TEST(done_or_back_closes)
{
    Bench b;
    b.step(1);
    CHECK(b.accept() == SignEditor::Action::Closed);
    CHECK(!b.editor.isOpen());

    Bench c;
    c.step(-1);
    CHECK(c.back() == SignEditor::Action::Closed);
}

TEST(a_tap_picks_and_acts_at_once)
{
    Bench b;
    SignEditorInput in;
    in.touched = true;
    in.touchX = kWidth / 2;
    in.touchY = b.layout.lineTop + 2 * kSignEditorLinePitch * b.layout.scale + 1;
    CHECK(b.press(in) == SignEditor::Action::EditLine);
    CHECK_EQ(b.editor.cursor(), 2);
    b.editor.finishLine(b.signs, nullptr);
    b.press(SignEditorInput{});
    in.touchY = b.layout.doneY + 4;
    CHECK(b.press(in) == SignEditor::Action::Closed);
}

TEST(a_sign_that_goes_while_the_editor_is_up_closes_it)
{
    Bench b;
    b.signs.erase(3, 64, -5);
    CHECK(b.press(SignEditorInput{}) == SignEditor::Action::Closed);
    CHECK(!b.editor.isOpen());
}

TEST(a_stick_held_from_walking_up_is_not_a_pick_until_it_is_let_go)
{
    world::SignStore signs;
    signs.put(0, 70, 0, false, 0);
    SignEditor editor;
    editor.open(0, 70, 0, 0.0f, 1.0f);
    const SignEditorLayout layout = signEditorLayout(kWidth, kHeight);
    SignEditorInput held;
    held.stickY = 1.0f;
    held.dt = 0.1f;
    for (int i = 0; i < 20; ++i) {
        editor.update(held, signs, layout);
    }
    CHECK_EQ(editor.cursor(), 0);
    SignEditorInput centred;
    centred.dt = 0.1f;
    editor.update(centred, signs, layout);
    SignEditorInput down;
    down.stickY = -1.0f;
    down.dt = 0.1f;
    editor.update(down, signs, layout);
    CHECK_EQ(editor.cursor(), 1);
}

TEST(a_held_direction_repeats)
{
    Bench b;
    SignEditorInput in;
    in.padY = -1;
    in.dt = 0.05f;
    b.press(in);  // the first step lands at once
    CHECK_EQ(b.editor.cursor(), 1);
    for (int i = 0; i < 6; ++i) {  // 0.3 s: still inside the first wait
        b.press(in);
    }
    CHECK_EQ(b.editor.cursor(), 1);
    for (int i = 0; i < 4; ++i) {
        b.press(in);
    }
    CHECK(b.editor.cursor() > 1);
}

TEST(a_line_is_cut_at_fifteen_bytes_and_never_inside_a_character)
{
    CHECK_EQ(signLineBytes("short"), usize(5));
    CHECK_EQ(signLineBytes("exactly fifteen"), usize(15));
    CHECK_EQ(signLineBytes("sixteen letters!"), usize(15));
    // Fourteen letters and a two-byte character: the character does not fit.
    CHECK_EQ(signLineBytes("aaaaaaaaaaaaaa\xC3\xA9"), usize(14));
    // Thirteen and one: it does.
    CHECK_EQ(signLineBytes("aaaaaaaaaaaaa\xC3\xA9z"), usize(15));

    Bench b;
    const std::string_view typed = "aaaaaaaaaaaaaa\xC3\xA9";
    b.accept();
    b.editor.finishLine(b.signs, &typed);
    CHECK_EQ(std::strlen(b.line(0)), usize(14));
}

TEST(the_picture_cuts_the_board_from_the_sign_page_and_marks_the_cursor_line)
{
    world::SignText sign;
    std::strcpy(sign.lines[1], "hi");
    const Widths widths;
    const SignEditorLayout l = signEditorLayout(kWidth, kHeight);
    SignEditorPicture picture;
    buildSignEditor(l, sign, 1, true, widths.table, &picture);

    int pageX = 0, pageY = 0;
    texture::skinOrigin(texture::EntitySkin::Sign, &pageX, &pageY);
    int boards = 0, markers = 0, buttons = 0;
    bool sawLine = false;
    for (int i = 0; i < picture.count; ++i) {
        const SignEditorItem& item = picture.items[i];
        if (item.kind == SignEditorItem::Kind::Board) {
            ++boards;
            CHECK(item.u >= pageX && item.u + item.uw <= pageX + texture::kSkinPageWidth);
            CHECK(item.v >= pageY && item.v + item.vh <= pageY + texture::kSkinPageHeight);
        } else if (item.kind == SignEditorItem::Kind::Text
                   && (item.text == ">" || item.text == "<")) {
            ++markers;
            CHECK_EQ(item.y, l.lineTop + kSignEditorLinePitch * l.scale);
        } else if (item.kind == SignEditorItem::Kind::Text && item.text == "hi") {
            sawLine = true;
            CHECK_EQ(item.argb, 0xFF000000u);
            CHECK(!item.shadow);
            CHECK_EQ(item.x, kWidth / 2 - 12 * l.scale / 2);
        } else if (item.kind == SignEditorItem::Kind::Button) {
            ++buttons;
            CHECK(!item.selected);
        }
    }
    CHECK_EQ(boards, 2);  // the board and the post
    CHECK_EQ(markers, 2);
    CHECK_EQ(buttons, 1);
    CHECK(sawLine);
}

TEST(without_an_entity_sheet_the_board_is_plain_wood_and_done_can_be_selected)
{
    const world::SignText sign;
    const Widths widths;
    SignEditorPicture picture;
    buildSignEditor(signEditorLayout(kWidth, kHeight), sign, kSignEditorDone, false,
                    widths.table, &picture);
    int markers = 0;
    for (int i = 0; i < picture.count; ++i) {
        const SignEditorItem& item = picture.items[i];
        CHECK(item.kind != SignEditorItem::Kind::Board);
        if (item.kind == SignEditorItem::Kind::Text && (item.text == ">" || item.text == "<")) {
            ++markers;
        }
        if (item.kind == SignEditorItem::Kind::Button) {
            CHECK(item.selected);
        }
    }
    CHECK_EQ(markers, 0);
}
