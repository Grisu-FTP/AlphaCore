// See gui_draw.hpp.

#include "core/gui/gui_draw.hpp"

#include "core/gui/gui_scale.hpp"
#include "core/gui/gui_sheets.hpp"
#include "core/render/hud_mesh.hpp"
#include "core/settings/settings_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mc::gui {

namespace {

constexpr int kUnits = render::kHudUnitsPerPixel;

void setColour(mesh::DetailVertex* v, u32 argb)
{
    v->r = u8(argb >> 16);
    v->g = u8(argb >> 8);
    v->b = u8(argb);
    v->light = u8(argb >> 24);
}

// A button's edges on the sheet: the outline and the bevel inside it, whose
// shade along the bottom is two pixels.
constexpr int kButtonNear = 2;  // left and top
constexpr int kButtonRight = 2;
constexpr int kButtonBottom = 3;

struct ButtonSpan {
    int from;  // on the sheet
    int size;
};

// What covers a button from `at` on, along one axis: its near half, its far half,
// or the sheet's inside for what neither reaches.
ButtonSpan buttonSpan(int at, int size, int sheet, int farEdge)
{
    const int head = std::min(size - size / 2, sheet - farEdge);
    const int tail = std::min(size / 2, sheet - kButtonNear);
    if (at < head) {
        return {at, head - at};
    }
    if (at >= size - tail) {
        return {sheet - (size - at), size - at};
    }
    return {kButtonNear, std::min(size - tail - at, sheet - kButtonNear - farEdge)};
}

}  // namespace

void GuiDraw::scaledResolution(int width, int height, int* scale, int* scaledWidth,
                               int* scaledHeight)
{
    const int s = gui::originalGuiScale(width, height);
    *scale = s;
    *scaledWidth = width / s;
    *scaledHeight = height / s;
}

bool GuiDraw::makeSheets()
{
    // One white texel, for fills and gradients: they are quads like any other.
    if (!white_.create(make_, 4, 4)) {
        return false;
    }
    for (int y = 0; y < 4; ++y) {
        std::memset(white_.row(y), 0xFF, 16);
    }
    white_.flush();
    return true;
}

void GuiDraw::dropSheets()
{
    white_.destroy();
    fontTexture_.destroy();
    writing_ = nullptr;
}

void GuiDraw::setFont(const texture::FontImage& font)
{
    if (font.empty() || !fontTexture_.create(make_, texture::kFontEdge, texture::kFontEdge)) {
        return;
    }
    fontTexture_.upload(font.rgba.data());
    std::memcpy(fontWidths_, font.widths, sizeof(fontWidths_));
}

void GuiDraw::begin()
{
    parity_ ^= 1;
    writing_ = frameVertices(parity_);
    written_ = 0;
}

void GuiDraw::end()
{
    if (writing_ != nullptr && written_ > 0) {
        sendVertices(parity_, written_);
    }
}

void GuiDraw::open(List* list, int screenWidth, int screenHeight, int borderPercent,
                   int scalePercent)
{
    list->batches.clear();
    list->deviceWidth = screenWidth;
    list->deviceHeight = screenHeight;
    // **a1.1.2's ScaledResolution over the whole panel**, border or not: the
    // scale is what decides how big a heart is, and a player asking for a
    // border is asking for the overlay to move, not to shrink.
    list->scale = gui::guiScaleFor(screenWidth, screenHeight, scalePercent);
    list->width = screenWidth / list->scale;
    list->height = screenHeight / list->scale;
    const int border = borderPercent < 0
                           ? 0
                           : (borderPercent > settings::kMaxTvBorder ? settings::kMaxTvBorder
                                                                     : borderPercent);
    if (border > 0) {
        const int marginX = screenWidth * border / 100;
        const int marginY = screenHeight * border / 100;
        // Whole GUI pixels, so the list still lands on the pixel grid: the
        // division is what turns "4% of a panel" into "this many of a1.1.2's
        // pixels", and the remainder goes back into the margin below.
        list->width = (screenWidth - 2 * marginX) / list->scale;
        list->height = (screenHeight - 2 * marginY) / list->scale;
    }
    // **Centred, which is also what absorbs the remainder.** A 720p panel is
    // 1280 wide and three times a1.1.2's 426 is 1278, so even without a border
    // there are two pixels spare; splitting them is a pixel each side instead
    // of a 1.0016 stretch across the whole screen, which is the difference
    // between a sharp font and a nearly sharp one.
    list->originX = (screenWidth - list->width * list->scale) / 2;
    list->originY = (screenHeight - list->height * list->scale) / 2;
}

void GuiDraw::openPane(List* list, const play::Pane& pane, int windowWidth, int windowHeight,
                       int borderPercent, int scalePercent)
{
    list->batches.clear();
    list->deviceWidth = pane.width;
    list->deviceHeight = pane.height;
    list->scale = gui::paneGuiScale(pane.width, pane.height, scalePercent);
    const int border = std::max(0, std::min(settings::kMaxTvBorder, borderPercent));
    const int marginX = windowWidth * border / 100, marginY = windowHeight * border / 100;
    const int left = pane.x == 0 ? marginX : 0;
    const int right = pane.x + pane.width >= windowWidth ? marginX : 0;
    const int top = pane.y == 0 ? marginY : 0;
    const int bottom = pane.y + pane.height >= windowHeight ? marginY : 0;
    const int wide = pane.width - left - right, tall = pane.height - top - bottom;
    list->width = wide / list->scale;
    list->height = tall / list->scale;
    list->originX = left + (wide - list->width * list->scale) / 2;
    list->originY = top + (tall - list->height * list->scale) / 2;
}

mesh::DetailVertex* GuiDraw::reserve(List* list, const Sheet* texture, Blend blend, int vertices)
{
    if (writing_ == nullptr || written_ + vertices > maxVertices_) {
        return nullptr;
    }
    if (list->batches.empty() || list->batches.back().texture != texture
        || list->batches.back().blend != blend
        || list->batches.back().first + list->batches.back().count != written_) {
        list->batches.push_back(List::Batch{texture, blend, written_, 0});
    }
    mesh::DetailVertex* out = writing_ + written_;
    written_ += vertices;
    list->batches.back().count += vertices;
    return out;
}

void GuiDraw::quad(List* list, const Sheet* texture, Blend blend, int x, int y, int w, int h,
                   int u, int v, int uw, int vh, int sheetWidth, int sheetHeight, u32 argb)
{
    mesh::DetailVertex* out = reserve(list, texture, blend, 4);
    if (out == nullptr) {
        return;
    }
    constexpr int corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int c = 0; c < 4; ++c) {
        mesh::DetailVertex& vert = out[c];
        vert.x = i16((x + corner[c][0] * w) * kUnits);
        vert.y = i16((y + corner[c][1] * h) * kUnits);
        vert.z = 0;
        vert.face = 0;
        vert.u = i16((u + corner[c][0] * uw) * mesh::kUvUnitsPerAtlas / sheetWidth);
        vert.v = i16((v + corner[c][1] * vh) * mesh::kUvUnitsPerAtlas / sheetHeight);
        setColour(&vert, argb);
    }
}

void GuiDraw::stretched(List* list, const Sheet* texture, Blend blend, float x, float y,
                        float w, float h, int u, int v, int uw, int vh, int sheetWidth,
                        int sheetHeight, u32 argb)
{
    mesh::DetailVertex* out = reserve(list, texture, blend, 4);
    if (out == nullptr) {
        return;
    }
    constexpr int corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int c = 0; c < 4; ++c) {
        mesh::DetailVertex& vert = out[c];
        vert.x = i16((x + float(corner[c][0]) * w) * float(kUnits));
        vert.y = i16((y + float(corner[c][1]) * h) * float(kUnits));
        vert.z = 0;
        vert.face = 0;
        vert.u = i16((u + corner[c][0] * uw) * mesh::kUvUnitsPerAtlas / sheetWidth);
        vert.v = i16((v + corner[c][1] * vh) * mesh::kUvUnitsPerAtlas / sheetHeight);
        setColour(&vert, argb);
    }
}

void GuiDraw::fill(List* list, int x, int y, int w, int h, u32 argb)
{
    quad(list, white_.get(), Blend::Alpha, x, y, w, h, 0, 0, 4, 4, 4, 4, argb);
}

void GuiDraw::button(List* list, int x, int y, int w, int h, ButtonState state)
{
    if (buttons_ == nullptr) {
        return;
    }
    const int row = kButtonDisabledV + int(state) * kButtonHeight;
    for (int dy = 0; dy < h;) {
        const ButtonSpan down = buttonSpan(dy, h, kButtonHeight, kButtonBottom);
        for (int dx = 0; dx < w;) {
            const ButtonSpan across = buttonSpan(dx, w, kButtonSheetWidth, kButtonRight);
            quad(list, buttons_, Blend::Alpha, x + dx, y + dy, across.size, down.size,
                 across.from, row + down.from, across.size, down.size, kGuiSheetEdge,
                 kGuiSheetEdge);
            dx += across.size;
        }
        dy += down.size;
    }
}

void GuiDraw::gradient(List* list, int x, int y, int w, int h, u32 topArgb, u32 bottomArgb)
{
    quad(list, white_.get(), Blend::Alpha, x, y, w, h, 0, 0, 4, 4, 4, 4, topArgb);
    if (list->batches.empty() || list->batches.back().count < 4) {
        return;
    }
    mesh::DetailVertex* last = writing_ + written_ - 4;
    setColour(&last[2], bottomArgb);
    setColour(&last[3], bottomArgb);
}

void GuiDraw::rawInset(List* list, const Sheet* texture, Blend blend,
                       const mesh::DetailVertex* verts, int count)
{
    mesh::DetailVertex* out = reserve(list, texture, blend, count);
    if (out == nullptr) {
        return;
    }
    for (int i = 0; i + 4 <= count; i += 4) {
        const mesh::DetailVertex* in = verts + i;
        i16 u0 = in[0].u, u1 = u0, v0 = in[0].v, v1 = v0;
        for (int c = 1; c < 4; ++c) {
            u0 = std::min(u0, in[c].u);
            u1 = std::max(u1, in[c].u);
            v0 = std::min(v0, in[c].v);
            v1 = std::max(v1, in[c].v);
        }
        // One unit is 1/64 of a texel on a 256 sheet. None for a quad that is a
        // single point of its sheet.
        const int du = u1 - u0 > 2 ? 1 : 0, dv = v1 - v0 > 2 ? 1 : 0;
        for (int c = 0; c < 4; ++c) {
            mesh::DetailVertex vert = in[c];
            vert.u = i16(vert.u + (vert.u == u0 ? du : vert.u == u1 ? -du : 0));
            vert.v = i16(vert.v + (vert.v == v0 ? dv : vert.v == v1 ? -dv : 0));
            out[i + c] = vert;
        }
    }
}

void GuiDraw::raw(List* list, const Sheet* texture, Blend blend, const mesh::DetailVertex* verts,
                  int count)
{
    mesh::DetailVertex* out = reserve(list, texture, blend, count);
    if (out != nullptr) {
        std::memcpy(out, verts, sizeof(mesh::DetailVertex) * usize(count));
    }
}

int GuiDraw::textWidth(std::string_view str) const
{
    return texture::textWidth(fontWidths_, str);
}

void GuiDraw::glyphs(List* list, int x, int y, std::string_view str, u32 argb, bool shadowPass,
                     int scale)
{
    u32 colour = argb;
    const u32 alpha = argb & 0xFF000000u;
    usize pos = 0;
    while (pos < str.size()) {
        const u32 cp = texture::nextCodepoint(str, &pos);
        if (cp == 0xA7 && pos < str.size()) {
            // '§' and a colour digit, both consumed; an unrecognised digit is
            // white, the original's clamp.
            const int index = texture::colourCodeIndex(texture::nextCodepoint(str, &pos));
            const u32 rgb = texture::fontColour(index < 0 ? 15 : index) & 0xFFFFFFu;
            colour = alpha | (shadowPass ? (texture::shadowColour(rgb) & 0xFFFFFFu) : rgb);
            continue;
        }
        const int glyph = texture::fontGlyph(cp);
        if (glyph < 0) {
            continue;
        }
        const int cell = texture::kFontCellPixels;
        quad(list, fontTexture_.get(), Blend::Alpha, x, y, cell * scale, cell * scale,
             (glyph % texture::kFontGlyphsPerEdge) * cell, (glyph / texture::kFontGlyphsPerEdge) * cell,
             cell, cell, texture::kFontEdge, texture::kFontEdge, colour);
        x += int(fontWidths_[glyph]) * scale;
    }
}

void GuiDraw::text(List* list, int x, int y, std::string_view str, u32 argb, bool shadow,
                   int scale)
{
    if (!fontTexture_.valid()) {
        return;
    }
    if ((argb & 0xFF000000u) == 0) {
        argb |= 0xFF000000u;  // a1.1.2 treats a colour with no alpha as opaque
    }
    if (shadow) {
        const u32 shade = (argb & 0xFF000000u) | (texture::shadowColour(argb) & 0xFFFFFFu);
        glyphs(list, x + scale, y + scale, str, shade, true, scale);
    }
    glyphs(list, x, y, str, argb, false, scale);
}

void GuiDraw::centredText(List* list, int centreX, int y, std::string_view str, u32 argb,
                          bool shadow, int scale)
{
    text(list, centreX - textWidth(str) * scale / 2, y, str, argb, shadow, scale);
}

void GuiDraw::transformedText(List* list, float centreX, float centreY, std::string_view str,
                              u32 argb, float scale, float degrees)
{
    if (!fontTexture_.valid()) {
        return;
    }
    if ((argb & 0xFF000000u) == 0) {
        argb |= 0xFF000000u;
    }
    const float rad = degrees * 3.14159265f / 180.0f;
    const float cs = std::cos(rad);
    const float sn = std::sin(rad);
    const float cell = float(texture::kFontCellPixels);
    const float half = float(textWidth(str)) * 0.5f;
    for (int pass = 0; pass < 2; ++pass) {
        // The shadow is the text a pixel right and down, in the text's own turned space.
        const float shift = pass == 0 ? 1.0f : 0.0f;
        const u32 colour = pass == 0
            ? ((argb & 0xFF000000u) | (texture::shadowColour(argb) & 0xFFFFFFu))
            : argb;
        float pen = -half;
        usize pos = 0;
        while (pos < str.size()) {
            const u32 cp = texture::nextCodepoint(str, &pos);
            if (cp == 0xA7 && pos < str.size()) {
                texture::nextCodepoint(str, &pos);
                continue;
            }
            const int glyph = texture::fontGlyph(cp);
            if (glyph < 0) {
                continue;
            }
            mesh::DetailVertex* out = reserve(list, fontTexture_.get(), Blend::Alpha, 4);
            if (out == nullptr) {
                return;
            }
            const int gu = (glyph % texture::kFontGlyphsPerEdge) * texture::kFontCellPixels;
            const int gv = (glyph / texture::kFontGlyphsPerEdge) * texture::kFontCellPixels;
            constexpr int corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            for (int c = 0; c < 4; ++c) {
                const float lx = (pen + shift + float(corner[c][0]) * cell) * scale;
                const float ly = (-cell * 0.5f + shift + float(corner[c][1]) * cell) * scale;
                mesh::DetailVertex& vert = out[c];
                vert.x = i16((centreX + lx * cs - ly * sn) * float(kUnits));
                vert.y = i16((centreY + lx * sn + ly * cs) * float(kUnits));
                vert.z = 0;
                vert.face = 0;
                vert.u = i16((gu + corner[c][0] * texture::kFontCellPixels) * mesh::kUvUnitsPerAtlas
                             / texture::kFontEdge);
                vert.v = i16((gv + corner[c][1] * texture::kFontCellPixels) * mesh::kUvUnitsPerAtlas
                             / texture::kFontEdge);
                setColour(&vert, colour);
            }
            pen += float(fontWidths_[glyph]);
        }
    }
}

void GuiDraw::wrap(std::string_view str, int maxWidth, std::vector<std::string>* lines) const
{
    texture::wrapText(fontWidths_, str, maxWidth, lines);
}

void GuiDraw::clippedText(List* list, int x, int y, std::string_view str, int maxWidth, u32 argb,
                          bool shadow)
{
    const usize fits = texture::fitBytes(fontWidths_, str, maxWidth);
    text(list, x, y, str.substr(0, fits), argb, shadow);
}

void GuiDraw::clipTransform(const List& list, float out[4])
{
    // `scale` device pixels per GUI pixel over the panel's size, and the list's own origin
    // as the corner it starts from.
    out[0] = 2.0f * float(list.scale) / float(list.deviceWidth * kUnits);
    out[1] = 2.0f * float(list.scale) / float(list.deviceHeight * kUnits);
    out[2] = 2.0f * float(list.originX) / float(list.deviceWidth) - 1.0f;
    out[3] = 1.0f - 2.0f * float(list.originY) / float(list.deviceHeight);
}

}  // namespace mc::gui
