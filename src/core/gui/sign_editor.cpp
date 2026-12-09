// The sign editor's layout, picture and cursor. See sign_editor.hpp.

#include "core/gui/sign_editor.hpp"

#include "core/texture/entity_skins.hpp"
#include "core/texture/font.hpp"

#include <algorithm>

namespace mc::gui {

namespace {

// **`item/sign.png`'s two faces**, in the page's own texels. `ModelSign`'s board
// is a 24 x 12 x 2 box at texture offset (0, 0) and its post a 2 x 14 x 2 box at
// (0, 14); a box's front face starts one depth in from its offset on both axes.
constexpr int kBoardU = 2, kBoardV = 2, kBoardTexW = 24, kBoardTexH = 12;
constexpr int kPostU = 2, kPostV = 16, kPostTexW = 2, kPostTexH = 14;

// **Tenths of a GUI pixel per board texel**, at scale 1. 4.6 puts the fifteen
// characters a line holds (about ninety pixels) in the middle of a 110-pixel
// board with room either side for the `>` and `<`.
constexpr int kTexelTenths = 46;
constexpr int texels(int n, int k)
{
    return n * kTexelTenths * k / 10;
}

constexpr int kDoneWidth = 200;
constexpr int kDoneHeight = 20;

// The sign's own ink: `TileEntitySignRenderer` draws its text in black, with no
// shadow, and so does this.
constexpr u32 kSignInk = 0xFF000000u;
constexpr u32 kTitleInk = 0xFFFFFFFFu;
// Plain wood, for a port with no entity sheet to cut the board from.
constexpr u32 kWood = 0xFF9C7F4Eu;
constexpr u32 kWoodDark = 0xFF6B5532u;

constexpr std::string_view kTitle = "Edit sign message:";

SignEditorItem* add(SignEditorPicture* out, SignEditorItem::Kind kind)
{
    if (out->count >= SignEditorPicture::kMaxItems) {
        return nullptr;
    }
    SignEditorItem* item = &out->items[out->count++];
    *item = SignEditorItem{};
    item->kind = kind;
    return item;
}

void addText(SignEditorPicture* out, int x, int y, std::string_view text, u32 argb, int scale,
             bool shadow)
{
    if (SignEditorItem* item = add(out, SignEditorItem::Kind::Text)) {
        item->x = x;
        item->y = y;
        item->text = text;
        item->argb = argb;
        item->scale = scale;
        item->shadow = shadow;
    }
}

void addRect(SignEditorPicture* out, SignEditorItem::Kind kind, int x, int y, int w, int h)
{
    if (SignEditorItem* item = add(out, kind)) {
        item->x = x;
        item->y = y;
        item->w = w;
        item->h = h;
    }
}

}  // namespace

SignEditorLayout signEditorLayout(int width, int height)
{
    SignEditorLayout l;
    l.width = width;
    l.height = height;
    // **Twice the size where it fits**, which is the console editions' big
    // board; a small GUI (a raised GUI scale, a small screen) keeps a1.1.2's
    // own size.
    l.scale = width >= texels(kBoardTexW, 2) + 20 && height >= 230 ? 2 : 1;
    const int k = l.scale;
    l.boardW = texels(kBoardTexW, k);
    l.boardH = texels(kBoardTexH, k);
    l.boardX = (width - l.boardW) / 2;
    // Above the middle by 22 pixels and a tenth of the screen, so the post has
    // room to run down and still end with clear space before Done. The title
    // over it is 16 pixels higher, so never above 20.
    l.boardY = std::max(20, (height - l.boardH) / 2 - 22 - height / 10);
    l.titleY = l.boardY - 16;
    const int block = (world::kSignLines - 1) * kSignEditorLinePitch * k
                      + kSignEditorGlyphHeight * k;
    l.lineTop = l.boardY + (l.boardH - block) / 2;
    // Done at the foot of the screen, as the console editions put it.
    l.doneW = std::min(kDoneWidth, width - 20);
    l.doneH = kDoneHeight;
    l.doneX = (width - l.doneW) / 2;
    l.doneY = height - l.doneH - 8;
    // **The post has everything between**, stopping short of Done so the two
    // read as separate -- the whole fourteen texels where there is room.
    l.postW = texels(kPostTexW, k);
    l.postX = width / 2 - l.postW / 2;
    l.postY = l.boardY + l.boardH;
    l.postH = std::max(0, std::min(texels(kPostTexH, k), l.doneY - 10 * k - l.postY));
    return l;
}

int signEditorRowAt(const SignEditorLayout& l, int x, int y)
{
    if (l.width <= 0 || l.height <= 0) {
        return -1;
    }
    if (x >= l.doneX && x < l.doneX + l.doneW && y >= l.doneY && y < l.doneY + l.doneH) {
        return kSignEditorDone;
    }
    if (x < l.boardX || x >= l.boardX + l.boardW || y < l.boardY || y >= l.boardY + l.boardH) {
        return -1;
    }
    const int pitch = kSignEditorLinePitch * l.scale;
    const int half = (pitch - kSignEditorGlyphHeight * l.scale) / 2;
    // Floor, not truncation: a point above the first line's band is negative.
    const int offset = y - l.lineTop + half;
    const int row = offset < 0 ? -1 : offset / pitch;
    return std::clamp(row, 0, world::kSignLines - 1);
}

void buildSignEditor(const SignEditorLayout& l, const world::SignText& sign, int cursor,
                     bool hasSheet, const u8* widths, SignEditorPicture* out)
{
    out->count = 0;
    const int k = l.scale;
    const int centre = l.width / 2;

    // a1.1.2's title, in white over the world.
    addText(out, centre - texture::textWidth(widths, kTitle) / 2, l.titleY, kTitle, kTitleInk, 1,
            true);

    // The post, then the board over it.
    int pageX = 0, pageY = 0;
    texture::skinOrigin(texture::EntitySkin::Sign, &pageX, &pageY);
    if (l.postH > 0) {
        if (hasSheet) {
            addRect(out, SignEditorItem::Kind::Board, l.postX, l.postY, l.postW, l.postH);
            SignEditorItem& post = out->items[out->count - 1];
            // As many texels as the post is long, so a cut post is not squashed.
            const int texel10 = kTexelTenths * k;
            post.u = pageX + kPostU;
            post.v = pageY + kPostV;
            post.uw = kPostTexW;
            post.vh = std::clamp((l.postH * 10 + texel10 / 2) / texel10, 1, kPostTexH);
        } else {
            addRect(out, SignEditorItem::Kind::Fill, l.postX, l.postY, l.postW, l.postH);
            out->items[out->count - 1].argb = kWoodDark;
        }
    }
    if (hasSheet) {
        addRect(out, SignEditorItem::Kind::Board, l.boardX, l.boardY, l.boardW, l.boardH);
        SignEditorItem& board = out->items[out->count - 1];
        board.u = pageX + kBoardU;
        board.v = pageY + kBoardV;
        board.uw = kBoardTexW;
        board.vh = kBoardTexH;
    } else {
        addRect(out, SignEditorItem::Kind::Fill, l.boardX - k, l.boardY - k, l.boardW + 2 * k,
                l.boardH + 2 * k);
        out->items[out->count - 1].argb = kWoodDark;
        addRect(out, SignEditorItem::Kind::Fill, l.boardX, l.boardY, l.boardW, l.boardH);
        out->items[out->count - 1].argb = kWood;
    }

    // The four lines, centred as the board in the world centres them, and the
    // markers at the board's edges on the line the cursor is on -- three pixels
    // in, which is clear of a full fifteen-character line.
    for (int i = 0; i < world::kSignLines; ++i) {
        const int y = l.lineTop + i * kSignEditorLinePitch * k;
        const std::string_view text(sign.lines[i]);
        addText(out, centre - texture::textWidth(widths, text) * k / 2, y, text, kSignInk, k,
                false);
        if (i == cursor) {
            const int inset = 3 * k;
            addText(out, l.boardX + inset, y, ">", kSignInk, k, false);
            addText(out, l.boardX + l.boardW - inset - texture::textWidth(widths, "<") * k, y,
                    "<", kSignInk, k, false);
        }
    }

    addRect(out, SignEditorItem::Kind::Button, l.doneX, l.doneY, l.doneW, l.doneH);
    SignEditorItem& done = out->items[out->count - 1];
    done.text = "Done";
    done.selected = cursor == kSignEditorDone;
}

usize signLineBytes(std::string_view text)
{
    usize n = std::min(text.size(), usize(world::kSignLineLength));
    if (n < text.size()) {
        // Back off a continuation byte at the cut to the start of its character.
        while (n > 0 && (u8(text[n]) & 0xC0u) == 0x80u) {
            --n;
        }
    }
    return n;
}

void SignEditor::open(i32 x, int y, i32 z, float stickX, float stickY)
{
    open_ = true;
    awaiting_ = false;
    skipButtons_ = false;
    x_ = x;
    y_ = y;
    z_ = z;
    cursor_ = 0;
    repeat_.reset();
    stickLocked_ = stickDirection(stickX, stickY) != StickStep::None;
}

void SignEditor::close()
{
    open_ = false;
    awaiting_ = false;
    skipButtons_ = false;
    repeat_.reset();
}

int SignEditor::find(const world::SignStore& signs) const
{
    return open_ ? signs.find(x_, y_, z_) : -1;
}

SignEditor::Action SignEditor::update(const SignEditorInput& in, const world::SignStore& signs,
                                      const SignEditorLayout& layout)
{
    if (!open_) {
        return Action::None;
    }
    // **Broken, or streamed out, while the screen was up**: nothing left to
    // write on.
    if (signs.find(x_, y_, z_) < 0) {
        close();
        return Action::Closed;
    }
    if (awaiting_) {
        return Action::None;
    }

    // The stick, unless it is still the push the player walked up with.
    float stickX = in.stickX;
    float stickY = in.stickY;
    if (stickLocked_) {
        if (stickDirection(stickX, stickY) == StickStep::None) {
            stickLocked_ = false;
        }
        stickX = stickY = 0.0f;
    }
    // A held d-pad wins over the stick and repeats the same way.
    if (in.padY != 0) {
        stickX = 0.0f;
        stickY = in.padY > 0 ? 1.0f : -1.0f;
    }
    const StickStep step = repeat_.step(stickX, stickY, in.dt);

    if (skipButtons_) {
        skipButtons_ = false;
        return Action::None;
    }

    // **A tap picks and acts at once**: on a line it is the keyboard for that
    // line, on Done it is the way out.
    if (in.touched) {
        const int row = signEditorRowAt(layout, in.touchX, in.touchY);
        if (row >= 0) {
            cursor_ = row;
            if (row == kSignEditorDone) {
                close();
                return Action::Closed;
            }
            awaiting_ = true;
            return Action::EditLine;
        }
    }
    if (in.back) {
        close();
        return Action::Closed;
    }
    // Five rows, wrapping, so Done is one step up from the first line.
    if (step == StickStep::Up) {
        cursor_ = (cursor_ + kSignEditorRows - 1) % kSignEditorRows;
    } else if (step == StickStep::Down) {
        cursor_ = (cursor_ + 1) % kSignEditorRows;
    }
    if (in.accept) {
        if (cursor_ == kSignEditorDone) {
            close();
            return Action::Closed;
        }
        awaiting_ = true;
        return Action::EditLine;
    }
    return Action::None;
}

bool SignEditor::finishLine(world::SignStore& signs, const std::string_view* typed)
{
    if (!open_ || !awaiting_) {
        return false;
    }
    awaiting_ = false;
    skipButtons_ = true;
    const int at = signs.find(x_, y_, z_);
    if (typed == nullptr || at < 0) {
        return false;
    }
    signs.setLine(at, cursor_, typed->substr(0, signLineBytes(*typed)));
    return true;
}

}  // namespace mc::gui
