#pragma once

// **The sign editor**: the screen a freshly placed sign puts up, in the shape
// Legacy Console Edition gives it -- "Edit sign message:", the board itself with
// the four lines on it, a `>` and `<` at the board's edges on the line the
// cursor is on, and a Done button at the foot of the screen.
//
//              Edit sign message:
//          +------------------------+
//          | >      line one      < |
//          |        line two        |
//          |                        |
//          |                        |
//          +----------+  +----------+
//                     |  |
//                     |  |
//       +------------------------------+
//       |             Done             |
//       +------------------------------+
//
// **One keyboard per line, not one for the whole sign.** a1.1.2's `GuiEditSign`
// is a caret walking four lines with a keyboard already on the desk. A console
// has a system keyboard instead -- a modal panel on every one of them -- so the
// line is what is picked here and the console's keyboard is what writes it.
// Up / down (d-pad or stick, repeating when held) or a tap picks a line; accept
// on it asks the port for a keyboard over what the line already says, capped at
// the editor's fifteen characters, and a line can be written again as often as
// the player likes. Accept on Done, or back anywhere, closes the screen -- the
// text is on the sign by then, since every line is written the moment its
// keyboard returns.
//
// **Everything but the keyboard and the quads is here**, for the reason
// creative_layout.hpp gives: it decides outcomes, it needs no GPU, and a host
// test can reach it. A port reads its pad into a `SignEditorInput`, calls
// `update`, opens its keyboard on `EditLine` and hands the answer to
// `finishLine`, and draws `buildSignEditor`'s items with whatever it draws a GUI
// with.

#include "core/util/types.hpp"
#include "core/gui/stick_cursor.hpp"
#include "core/world/sign_store.hpp"

#include <string_view>

namespace mc::gui {

// The rows the cursor walks: the four lines, then Done.
inline constexpr int kSignEditorDone = world::kSignLines;
inline constexpr int kSignEditorRows = kSignEditorDone + 1;

// a1.1.2's sign line pitch, in font pixels, and the font's glyph height.
inline constexpr int kSignEditorLinePitch = 10;
inline constexpr int kSignEditorGlyphHeight = 8;

// **Where everything goes**, in the GUI pixels of a `width` x `height` screen.
struct SignEditorLayout {
    int width = 0;
    int height = 0;
    // GUI pixels per font pixel: 2 where the screen has room -- the console
    // editions' big board -- and 1 on a small one.
    int scale = 1;
    int titleY = 0;
    int boardX = 0, boardY = 0, boardW = 0, boardH = 0;
    int postX = 0, postY = 0, postW = 0, postH = 0;  // postH may be 0: no room
    int lineTop = 0;  // the first line's glyph top
    int doneX = 0, doneY = 0, doneW = 0, doneH = 0;
};

SignEditorLayout signEditorLayout(int width, int height);

// The row a GUI point lands on -- a line, `kSignEditorDone`, or -1. **The
// whole board is a target**: each line owns the band half a pitch either side
// of it, and the margins go to the outer lines.
int signEditorRowAt(const SignEditorLayout& layout, int x, int y);

// **What to draw**, front to back, with no idea what it is drawn with. A port
// walks the items and draws each with its own GUI calls; text is always the
// port's own font, at `scale` times its pixels.
struct SignEditorItem {
    enum class Kind : u8 {
        Text,    // `text` at (x, y), `argb`, with or without the shadow
        Board,   // a cut of the entity sheet -- (u, v, uw, vh) in its texels --
                 // stretched over (x, y, w, h)
        Fill,    // a plain rectangle
        Button,  // the port's own button over (x, y, w, h), labelled `text`
    };
    Kind kind = Kind::Fill;
    int x = 0, y = 0, w = 0, h = 0;
    int u = 0, v = 0, uw = 0, vh = 0;
    u32 argb = 0xFFFFFFFFu;
    std::string_view text;
    int scale = 1;
    bool shadow = true;
    bool selected = false;  // a Button the cursor is on
};

struct SignEditorPicture {
    static constexpr int kMaxItems = 16;
    SignEditorItem items[kMaxItems];
    int count = 0;
};

// The picture of `sign` with the cursor on `cursor`. `hasSheet` says whether
// the port has the pack's entity sheet: with it the board and post are cut
// from `item/sign.png`'s page, without it they are plain wood-coloured fills.
// `widths` is the font's 256 advances (texture::textWidth's table), for the
// centring. The items' text points into `sign`, so draw before the store moves.
void buildSignEditor(const SignEditorLayout& layout, const world::SignText& sign, int cursor,
                     bool hasSheet, const u8* widths, SignEditorPicture* out);

// One frame of pad and touch. The port decides whether the screen has the
// buttons; this is what is left of them.
struct SignEditorInput {
    bool back = false;    // pressed this frame: closes
    bool accept = false;  // pressed this frame: the line's keyboard, or Done
    int padY = 0;         // d-pad *held*, +1 up and -1 down: it repeats too
    float stickX = 0.0f;  // the stick that picks, +y up
    float stickY = 0.0f;
    float dt = 0.0f;      // seconds
    bool touched = false;  // a finger landed this frame, at GUI pixels
    int touchX = 0;
    int touchY = 0;
};

// UTF-8 bytes of `text` that fit a sign line: at most fifteen, cut at a whole
// character. A console keyboard counts characters and the store counts bytes,
// and a cut through the middle of one would leave half a character on the
// board.
usize signLineBytes(std::string_view text);

class SignEditor {
public:
    // `stickX` / `stickY` is the stick as it is now: a stick still held from
    // walking up to the sign is not a pick, and is ignored until it comes back
    // to the middle.
    void open(i32 x, int y, i32 z, float stickX = 0.0f, float stickY = 0.0f);
    void close();
    bool isOpen() const { return open_; }

    // The block being written on. Held as a block rather than a store index:
    // the world keeps ticking behind the screen and the keyboard, and a column
    // evicted meanwhile frees that slot for the next sign placed anywhere.
    i32 x() const { return x_; }
    int y() const { return y_; }
    i32 z() const { return z_; }
    int cursor() const { return cursor_; }
    // The store index of the sign, looked up now, or -1 when it is gone.
    int find(const world::SignStore& signs) const;

    enum class Action : u8 {
        None,
        // Open a keyboard over line `cursor()` of the sign, at most
        // `world::kSignLineLength` characters, and hand its answer to
        // `finishLine`.
        EditLine,
        // The screen shut: Done, back, or the sign is gone (broken, or
        // streamed out). `isOpen()` is already false.
        Closed,
    };

    // Once a frame while open. `layout` is the one the screen is drawn with, so
    // a touch lands on what the player sees.
    Action update(const SignEditorInput& in, const world::SignStore& signs,
                  const SignEditorLayout& layout);

    // Waiting for the keyboard `EditLine` asked for: `update` does nothing
    // until `finishLine`.
    bool awaitingLine() const { return awaiting_; }

    // The keyboard's answer: `typed` is the line, or null when it was
    // cancelled or never opened. Writes the line onto the sign (cut by
    // `signLineBytes`) and returns true when it did -- the caller marks the
    // column modified then, because text is not a block and nothing else does.
    // **The next `update` ignores the buttons**: the press that dismissed the
    // keyboard can still read as a fresh one, and a back there would close the
    // editor the player meant to stay in.
    bool finishLine(world::SignStore& signs, const std::string_view* typed);

private:
    bool open_ = false;
    bool awaiting_ = false;
    bool skipButtons_ = false;
    bool stickLocked_ = false;
    i32 x_ = 0;
    int y_ = 0;
    i32 z_ = 0;
    int cursor_ = 0;
    StickRepeat repeat_;
};

}  // namespace mc::gui
