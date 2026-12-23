// A GUI as quads. See ui_stream.hpp.

#include "core/net/ui_stream.hpp"

#include "core/net/wire.hpp"
#include "core/util/compress.hpp"

namespace mc::net {

namespace {

using mesh::DetailVertex;

constexpr int kShorts = 6;  // x, y, z, face, u, v
constexpr int kBytes = 4;   // r, g, b, light
constexpr usize kVertexBytes = kShorts * 2 + kBytes;
constexpr usize kFixed = 1 + 7 * 2 + 2 + 2 + 1 + 2 + 2;
constexpr usize kMaxPlain = kFixed + usize(kMaxUiTextures) * 4 + usize(kMaxUiBatches) * 4
                            + usize(kMaxUiQuads) * 4 * kVertexBytes;

// Speed over size: this runs on a console for every change on the screen, and
// the planes below have done most of the work.
constexpr int kLevel = 2;

// `zip` writes behind what is there, and these buffers are used again.
bool squeeze(const u8* data, usize size, std::vector<u8>* out)
{
    out->clear();
    return zip::compress(ConstByteSpan(data, size), *out, zip::Wrapper::Zlib, kLevel);
}

bool expand(const u8* data, usize size, usize most, std::vector<u8>* out)
{
    out->clear();
    return zip::decompress(ConstByteSpan(data, size), *out, zip::Wrapper::Zlib, most + 1)
           && out->size() <= most;
}

i16 shortOf(const DetailVertex& v, int field)
{
    switch (field) {
    case 0: return v.x;
    case 1: return v.y;
    case 2: return v.z;
    case 3: return v.face;
    case 4: return v.u;
    default: return v.v;
    }
}

void setShort(DetailVertex* v, int field, i16 value)
{
    switch (field) {
    case 0: v->x = value; break;
    case 1: v->y = value; break;
    case 2: v->z = value; break;
    case 3: v->face = value; break;
    case 4: v->u = value; break;
    default: v->v = value; break;
    }
}

u8* byteOf(DetailVertex* v, int field)
{
    switch (field) {
    case 0: return &v->r;
    case 1: return &v->g;
    case 2: return &v->b;
    default: return &v->light;
    }
}

}  // namespace

void UiFrame::clear()
{
    textures.clear();
    batches.clear();
    vertices.clear();
    dollBefore = 0;
    panorama = 0;
    preview.sheet = kUiNoSheet;
    preview.cursor = preview.first = 0;
    preview.pages.clear();
    kind = UiKind::Overlay;
}

// **Each field in a plane of its own, as the difference from the same corner of
// the quad before**: a row of letters or hearts is then one number over and over.
bool packUi(const UiFrame& frame, std::vector<u8>* scratch, std::vector<u8>* out)
{
    const usize count = frame.vertices.size();
    if (frame.textures.size() > usize(kMaxUiTextures)
        || frame.batches.size() > usize(kMaxUiBatches) || count > usize(kMaxUiQuads) * 4
        || count % 4 != 0 || frame.preview.pages.size() > usize(kMaxUiPreviewPages)) {
        return false;
    }
    const bool preview = frame.kind == UiKind::Skins || frame.kind == UiKind::Packs;
    scratch->clear();
    ByteWriter w(scratch);
    w.putU8(u8(frame.kind));
    for (const i16 v : {frame.width, frame.height, frame.scale, frame.originX, frame.originY,
                        frame.deviceWidth, frame.deviceHeight}) {
        w.putI16(v);
    }
    w.putI16(i16(frame.dollBefore));
    w.putI16(i16(frame.panorama));
    w.putU8(u8(frame.textures.size()));
    w.putI16(i16(frame.batches.size()));
    w.putI16(i16(count / 4));
    if (preview) {
        w.putU8(frame.preview.sheet);
        w.putI16(frame.preview.cursor);
        w.putI16(frame.preview.first);
        w.putU8(u8(frame.preview.pages.size()));
        for (const u8 page : frame.preview.pages) {
            w.putU8(page);
        }
    }
    for (const UiTexture& t : frame.textures) {
        w.putI16(i16(t.id));
        w.putI16(i16(t.serial));
    }
    for (const UiBatch& b : frame.batches) {
        w.putU8(b.texture);
        w.putU8(b.blend);
        w.putI16(i16(b.quads));
    }
    const usize at = scratch->size();
    scratch->resize(at + count * kVertexBytes);
    u8* plane = scratch->data() + at;
    for (int field = 0; field < kShorts; ++field) {
        for (usize i = 0; i < count; ++i) {
            const u16 before = i >= 4 ? u16(shortOf(frame.vertices[i - 4], field)) : u16(0);
            const u16 delta = u16(u16(shortOf(frame.vertices[i], field)) - before);
            plane[i] = u8(delta >> 8);
            plane[count + i] = u8(delta);
        }
        plane += 2 * count;
    }
    for (int field = 0; field < kBytes; ++field) {
        for (usize i = 0; i < count; ++i) {
            DetailVertex now = frame.vertices[i];
            DetailVertex before = i >= 4 ? frame.vertices[i - 4] : DetailVertex{};
            plane[i] = u8(*byteOf(&now, field) - *byteOf(&before, field));
        }
        plane += count;
    }
    return squeeze(scratch->data(), scratch->size(), out);
}

bool unpackUi(const u8* data, usize size, std::vector<u8>* scratch, UiFrame* out)
{
    out->clear();
    if (!expand(data, size, kMaxPlain, scratch)) {
        return false;
    }
    ByteReader in(scratch->data(), scratch->size());
    u8 kind = 0;
    if (!in.getU8(&kind) || kind > u8(UiKind::Packs)) {
        return false;
    }
    out->kind = UiKind(kind);
    for (i16* v : {&out->width, &out->height, &out->scale, &out->originX, &out->originY,
                   &out->deviceWidth, &out->deviceHeight}) {
        if (!in.getI16(v)) {
            return false;
        }
    }
    i16 doll = 0, panorama = 0, batches = 0, quads = 0;
    u8 textures = 0;
    if (!in.getI16(&doll) || !in.getI16(&panorama) || !in.getU8(&textures) || !in.getI16(&batches) || !in.getI16(&quads)
        || out->width <= 0 || out->height <= 0 || out->scale <= 0 || out->deviceWidth <= 0
        || out->deviceHeight <= 0 || textures > kMaxUiTextures || batches < 0
        || batches > kMaxUiBatches || quads < 0 || quads > kMaxUiQuads || doll < 0
        || doll > batches) {
        return false;
    }
    out->dollBefore = u16(doll);
    out->panorama = u16(panorama);
    if (out->kind == UiKind::Skins || out->kind == UiKind::Packs) {
        u8 pages = 0;
        if (!in.getU8(&out->preview.sheet) || !in.getI16(&out->preview.cursor)
            || !in.getI16(&out->preview.first) || !in.getU8(&pages)
            || pages > kMaxUiPreviewPages
            || (out->preview.sheet != kUiNoSheet && out->preview.sheet >= textures)) {
            return false;
        }
        for (int i = 0; i < int(pages); ++i) {
            u8 page = 0;
            if (!in.getU8(&page)) {
                return false;
            }
            out->preview.pages.push_back(page);
        }
    }
    const usize count = usize(quads) * 4;
    if (in.remaining() != usize(textures) * 4 + usize(batches) * 4 + count * kVertexBytes) {
        return false;
    }
    for (int i = 0; i < int(textures); ++i) {
        i16 id = 0, serial = 0;
        in.getI16(&id);
        in.getI16(&serial);
        out->textures.push_back({u16(id), u16(serial)});
    }
    int total = 0;
    for (int i = 0; i < int(batches); ++i) {
        UiBatch b;
        i16 n = 0;
        in.getU8(&b.texture);
        in.getU8(&b.blend);
        in.getI16(&n);
        if (b.texture >= textures || n < 0) {
            return false;
        }
        b.quads = u16(n);
        total += n;
        out->batches.push_back(b);
    }
    if (total != int(quads)) {
        return false;
    }
    const u8* plane = scratch->data() + in.consumed();
    out->vertices.assign(count, DetailVertex{});
    for (int field = 0; field < kShorts; ++field) {
        for (usize i = 0; i < count; ++i) {
            const u16 before = i >= 4 ? u16(shortOf(out->vertices[i - 4], field)) : u16(0);
            const u16 delta = u16(u16(plane[i]) << 8 | plane[count + i]);
            setShort(&out->vertices[i], field, i16(u16(before + delta)));
        }
        plane += 2 * count;
    }
    for (int field = 0; field < kBytes; ++field) {
        for (usize i = 0; i < count; ++i) {
            const u8 before = i >= 4 ? *byteOf(&out->vertices[i - 4], field) : u8(0);
            *byteOf(&out->vertices[i], field) = u8(before + plane[i]);
        }
        plane += count;
    }
    return true;
}

bool packImage(const UiImage& now, const UiImage* before, std::vector<u8>* scratch,
               std::vector<u8>* out)
{
    const usize bytes = usize(now.width) * usize(now.height) * 4;
    if (now.width <= 0 || now.height <= 0 || now.width > kMaxUiTextureSide
        || now.height > kMaxUiTextureSide || now.rgba.size() != bytes) {
        return false;
    }
    if (before == nullptr || before->width != now.width || before->height != now.height
        || before->rgba.size() != bytes) {
        return squeeze(now.rgba.data(), bytes, out);
    }
    scratch->resize(bytes);
    for (usize i = 0; i < bytes; ++i) {
        (*scratch)[i] = u8(now.rgba[i] ^ before->rgba[i]);
    }
    return squeeze(scratch->data(), bytes, out);
}

bool unpackImage(const u8* data, usize size, int width, int height, bool whole,
                 std::vector<u8>* scratch, UiImage* image)
{
    if (width <= 0 || height <= 0 || width > kMaxUiTextureSide || height > kMaxUiTextureSide) {
        return false;
    }
    const usize bytes = usize(width) * usize(height) * 4;
    if (!whole && (image->width != width || image->height != height
                   || image->rgba.size() != bytes)) {
        return false;
    }
    if (!expand(data, size, bytes, scratch) || scratch->size() != bytes) {
        return false;
    }
    if (whole) {
        image->width = width;
        image->height = height;
        image->rgba.swap(*scratch);
        return true;
    }
    for (usize i = 0; i < bytes; ++i) {
        image->rgba[i] = u8(image->rgba[i] ^ (*scratch)[i]);
    }
    return true;
}

}  // namespace mc::net
