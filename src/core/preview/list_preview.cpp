// See list_preview.hpp.

#include "core/preview/list_preview.hpp"

#include "core/entity/player_body.hpp"
#include "core/mesh/mesher.hpp"
#include "core/preview/pack_scene.hpp"
#include "core/preview/preview_window.hpp"
#include "core/render/player_model.hpp"
#include "core/texture/entity_skins.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

namespace mc::preview {

namespace {

// **A 3DS's bottom screen, as a unit.** Every measurement below is of a 320 x 240 one;
// the draw scales the vertical ones by the list's height over this and centres the
// horizontal ones in its width, so a wider screen is the same picture with the camera
// seeing further to the sides.
constexpr float kBaseHeight = 240.0f;

// Rows either side of the cursor kept ready, which is about how fast a cursor moves: a
// skin is 8 KB of sheet, a pack is a zip inflate, a world is up to 576 chunk reads.
constexpr int kSkinRadius = 8;
constexpr int kPackRadius = 2;
constexpr int kWorldRadius = 2;

constexpr float kSkinSpacing = 64.0f;
constexpr float kSkinPixelsPerBlock = 44.0f;
constexpr float kSkinFeetY = 170.0f;
constexpr usize kSkinPageBytes = usize(texture::kSkinPageWidth) * texture::kSkinPageHeight * 4;

// The selected character starts from the flat pose and walks into its stride over this
// long, which is what makes the swap from the flat picture seamless.
constexpr float kStrideSeconds = 0.35f;
constexpr float kSpinRadiansPerSecond = 1.0f;

// **How far a walking player's legs swing, derived rather than picked.** On the
// ground a1.1.2 adds `kGroundAcceleration` to the velocity and multiplies by
// `kGroundFrictionBase` every tick, so the step a tick settles at a / (1 - f);
// `limbYaw` chases four times the step, capped at one (mob.cpp, out of the jar),
// and `limbSwing` gains `limbYaw` a tick at twenty ticks a second.
constexpr float kWalkLimbYaw =
    4.0f * entity::kGroundAcceleration / (1.0f - entity::kGroundFrictionBase);
constexpr float kTicksPerSecond = 20.0f;

constexpr float kDioramaRadiansPerSecond = 0.35f;
constexpr float kDioramaPitch = 0.5236f;  // 30 degrees
// Close enough that the table's top fills a 3DS bottom screen's width when it is
// turned corner on, with its top high on the screen and the cube's sides running
// off the bottom edge: the ground is what is worth looking at, not the slab.
constexpr float kDioramaPixelsPerBlock = 0.55f;
constexpr float kDioramaTopCentreY = 100.0f;
// Covers the top's corners (272 blocks out) and the cube reaching 384 down.
constexpr float kDioramaDepthRadius = 450.0f;

constexpr float kPackYaw = 0.6f;
constexpr float kPackPitch = 0.5236f;
constexpr float kPackPixelsPerBlock = 22.0f;
constexpr float kPackCentreY = 118.0f;

// How often a remote world that still lacks something is asked for besides.
constexpr int kRemoteRetryFrames = 90;

// **a1.1.2's `RenderHelper.enableStandardItemLighting`**, which the inventory's
// player is drawn under: 0.4 ambient plus two 0.6 diffuse lights, in eye space
// (x right, y up, z towards the viewer). Without it every face is full white and
// the figure reads far brighter than the original's.
void shadeModelFaces(mesh::DetailVertex* vertices, int count, float yaw, float pitch = 0.0f)
{
    constexpr float kAmbient = 0.4f;
    constexpr float kDiffuse = 0.6f;
    // (0.2, 1, -0.7) and (-0.2, 1, 0.5), normalised.
    constexpr float kLight0[3] = {0.2f / 1.2288f, 1.0f / 1.2288f, -0.7f / 1.2288f};
    constexpr float kLight1[3] = {-0.2f / 1.1224f, 1.0f / 1.1224f, 0.5f / 1.1224f};
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);

    // Parts are 24 vertices of six quads. A quad's outward side is the one that
    // faces away from its part's centre, which spares knowing the winding.
    for (int part = 0; part + render::kBoxVertices <= count; part += render::kBoxVertices) {
        mesh::DetailVertex* p = vertices + part;
        float centre[3] = {0.0f, 0.0f, 0.0f};
        for (int i = 0; i < render::kBoxVertices; ++i) {
            centre[0] += float(p[i].x);
            centre[1] += float(p[i].y);
            centre[2] += float(p[i].z);
        }
        for (float& c : centre) {
            c /= float(render::kBoxVertices);
        }
        for (int q = 0; q < render::kBoxVertices; q += 4) {
            const mesh::DetailVertex* a = p + q;
            const float e1[3] = {float(a[1].x - a[0].x), float(a[1].y - a[0].y),
                                 float(a[1].z - a[0].z)};
            const float e2[3] = {float(a[3].x - a[0].x), float(a[3].y - a[0].y),
                                 float(a[3].z - a[0].z)};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                          e1[0] * e2[1] - e1[1] * e2[0]};
            const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (length <= 0.0f) {
                continue;
            }
            float outward = 0.0f;
            for (int i = 0; i < 3; ++i) {
                n[i] /= length;
            }
            outward += n[0] * (float(a[0].x) - centre[0]) + n[1] * (float(a[0].y) - centre[1])
                       + n[2] * (float(a[0].z) - centre[2]);
            if (outward < 0.0f) {
                for (float& c : n) {
                    c = -c;
                }
            }
            // Model space (y up) into eye space: the view turns by `yaw`.
            const float turned[3] = {n[0] * cy + n[2] * sy, n[1], -n[0] * sy + n[2] * cy};
            // ... and then tipped about X by `pitch`, which the lights do not follow.
            const float eye[3] = {turned[0], turned[1] * cp - turned[2] * sp,
                                  turned[1] * sp + turned[2] * cp};
            const auto lit = [&](const float* l) {
                return std::max(0.0f, eye[0] * l[0] + eye[1] * l[1] + eye[2] * l[2]);
            };
            const float shade =
                std::min(1.0f, kAmbient + kDiffuse * lit(kLight0) + kDiffuse * lit(kLight1));
            const u8 value = u8(shade * 255.0f + 0.5f);
            for (int i = 0; i < 4; ++i) {
                vertices[part + q + i].r = value;
                vertices[part + q + i].g = value;
                vertices[part + q + i].b = value;
            }
        }
    }
}

// Feet at y = 0, face towards the camera: RenderLiving's (-1, -1, 1) scale turned half
// round, so the model's -Z front faces +Z.
render::Placement standing()
{
    render::Placement place;
    place.x = 0.0;
    place.y = 24.0 * render::kModelUnit;
    place.z = 0.0;
    place.ax[0] = render::kModelUnit;
    place.ay[1] = -render::kModelUnit;
    place.az[2] = -render::kModelUnit;
    return place;
}

}  // namespace

std::vector<PreviewRow> skinRows(const std::vector<texture::SkinEntry>& skins)
{
    std::vector<PreviewRow> out;
    out.reserve(skins.size());
    for (const texture::SkinEntry& skin : skins) {
        PreviewRow row;
        row.key = "skin:" + skin.key;
        row.path = skin.path;
        row.fromPack = skin.source == texture::SkinSource::Pack;
        row.isDefault = skin.source == texture::SkinSource::Default;
        out.push_back(std::move(row));
    }
    return out;
}

PreviewRow packRow(const texture::PackEntry& pack)
{
    PreviewRow row;
    row.path = pack.builtIn ? std::string() : pack.path;
    row.key = "pack:" + row.path;
    return row;
}

std::vector<PreviewRow> worldRows(const std::vector<world::WorldEntry>& worlds, int pinned)
{
    std::vector<PreviewRow> out;
    out.reserve(worlds.size() + usize(pinned));
    out.resize(usize(pinned));
    for (const world::WorldEntry& world : worlds) {
        PreviewRow row;
        row.key = world.path;
        row.path = world.path;
        out.push_back(std::move(row));
    }
    return out;
}

Mat4 previewProjection(const PreviewFrame& frame, const PreviewCamera& camera)
{
    // The three screen axes, in pixels (and depth) per block: x right, y down, z away.
    const float cy = std::cos(camera.yaw);
    const float sy = std::sin(camera.yaw);
    const float cp = std::cos(camera.pitch);
    const float sp = std::sin(camera.pitch);
    const float s = camera.pixelsPerBlock;
    const float r = camera.depthRadius;
    const float ax[3] = {s * cy, 0.0f, s * sy};
    const float ay[3] = {-s * sp * sy, -s * cp, s * sp * cy};
    const float az[3] = {cp * sy / r, -sp / r, -cp * cy / r};
    const auto dot = [&](const float* row) {
        return row[0] * camera.originX + row[1] * camera.originY + row[2] * camera.originZ;
    };
    const float perX = 2.0f * float(frame.scale) / float(frame.deviceWidth);
    const float perY = -2.0f * float(frame.scale) / float(frame.deviceHeight);
    const float baseX = 2.0f * float(frame.originX) / float(frame.deviceWidth) - 1.0f;
    const float baseY = 1.0f - 2.0f * float(frame.originY) / float(frame.deviceHeight);

    Mat4 mvp;
    for (int i = 0; i < 3; ++i) {
        mvp.m[0][i] = perX * ax[i];
        mvp.m[1][i] = perY * ay[i];
        mvp.m[2][i] = az[i];
    }
    mvp.m[0][3] = perX * (camera.centreX - dot(ax)) + baseX;
    mvp.m[1][3] = perY * (camera.centreY - dot(ay)) + baseY;
    mvp.m[2][3] = -dot(az);
    mvp.m[3][3] = 1.0f;
    return mvp;
}

// ---------------------------------------------------------------------------
// Set-up
// ---------------------------------------------------------------------------

bool ListPreview::begin(const Config& config)
{
    config_ = config;
    config_.skinsDrawn = std::min(config.skinsDrawn, kMaxSkinsDrawn);
    ready_ = true;  // from here on `end` has something to give back

    players_ = allocVertices(usize(2 * config_.skinsDrawn + 1)
                             * usize(render::kPlayerPreviewVertices)
                             * sizeof(mesh::DetailVertex) * 2);
    if (players_ == nullptr) {
        return false;
    }

    // The pack scene, once for the life of the menu.
    mesh::MeshBuilder builder;
    buildPackScene(&builder);
    scene_.textured = u32(builder.detailVertexCount());
    if (!fillBuffer(&scene_, builder.detailVertices(),
                    usize(scene_.textured) * sizeof(mesh::DetailVertex))) {
        return false;
    }

    // The table with no world on it: the slab's top and its four sides. Its tiles do not
    // depend on the pack's colours, only on the block table.
    auto tiles = std::make_unique<DioramaColours>();
    buildDioramaColours(texture::AtlasImage{}, tiles.get());
    auto empty = std::make_unique<DioramaGrid>();
    empty->reset(0, 0);
    for (int t = 0; t < kPanoramaTiles; ++t) {
        DioramaMesh mesh;
        buildDioramaTile(*empty, t % kDioramaTiles, t / kDioramaTiles, *tiles, &mesh);
        TileBuffer& buffer = emptyTiles_[t];
        buffer.textured = u32(mesh.textured.size());
        for (int f = 0; f < mesh::kFaceCount; ++f) {
            buffer.run[f] = mesh.run[f];
        }
        if (!fillBuffer(&buffer, mesh.textured.data(),
                        mesh.textured.size() * sizeof(mesh::DetailVertex))) {
            return false;
        }
    }
    DioramaMesh sides;
    buildDioramaSides(*tiles, &sides);
    sides_.textured = u32(sides.textured.size());
    if (!fillBuffer(&sides_, sides.textured.data(),
                    sides.textured.size() * sizeof(mesh::DetailVertex))) {
        return false;
    }
    reader_.start(config_.gridLimit);
    return true;
}

void ListPreview::end()
{
    // The reader first: it writes nothing the GPU sees, but it must not be mid-job while
    // the object around it goes away.
    reader_.stop();
    reader_.clearRemotes();
    havePending_ = false;
    pending_ = PreviewResult{};
    screen_ = PreviewScreen::None;
    if (!ready_) {
        return;
    }
    for (WorldMeshes& slot : worlds_) {
        dropWorld(&slot);
    }
    for (TileBuffer& tile : emptyTiles_) {
        freeBuffer(&tile);
    }
    freeBuffer(&sides_);
    freeBuffer(&scene_);
    if (players_ != nullptr) {
        freeVertices(players_);
        players_ = nullptr;
    }
    for (PackSlot& pack : packs_) {
        pack = PackSlot{};
    }
    for (SkinPage& page : skinPages_) {
        page = SkinPage{};
    }
    for (List& l : lists_) {
        l = List{};
    }
    lastPack_ = -1;
    atlasReady_ = havePack_ = remoteShown_ = false;
    packRevision_ = 0;
    ready_ = false;
}

void ListPreview::freeBuffer(TileBuffer* buffer)
{
    if (buffer->data != nullptr) {
        freeVertices(buffer->data);
    }
    *buffer = TileBuffer{};
}

bool ListPreview::fillBuffer(TileBuffer* buffer, const void* bytes, usize size)
{
    if (size > buffer->capacity) {
        if (buffer->data != nullptr) {
            freeVertices(buffer->data);
        }
        buffer->data = allocVertices(size);
        buffer->capacity = buffer->data != nullptr ? size : 0;
        if (buffer->data == nullptr) {
            return false;
        }
    }
    if (size > 0) {
        std::memcpy(buffer->data, bytes, size);
        flushVertices(buffer->data, 0, size);
    }
    return true;
}

void ListPreview::dropWorld(WorldMeshes* slot)
{
    for (TileBuffer& tile : slot->tiles) {
        freeBuffer(&tile);
    }
    *slot = WorldMeshes{};
}

// ---------------------------------------------------------------------------
// The lists
// ---------------------------------------------------------------------------

void ListPreview::setScreen(PreviewScreen screen)
{
    if (!ready_) {
        screen = PreviewScreen::None;
    }
    if (screen == screen_) {
        return;
    }
    screen_ = screen;
    // A screen that is not up wants nothing read for it.
    if (screen_ != PreviewScreen::Skins) {
        reader_.worker().setWanted(kPreviewSkin, {});
    }
    if (screen_ != PreviewScreen::Packs) {
        reader_.worker().setWanted(kPreviewPack, {});
    }
    if (screen_ != PreviewScreen::Worlds) {
        reader_.worker().setWanted(kPreviewWorld, {});
    }
    wantedDirty_ = true;
}

void ListPreview::setRows(PreviewScreen which, std::vector<PreviewRow> rows)
{
    List& l = list(which);
    l.rows = std::move(rows);
    l.cursor = std::max(0, std::min(l.cursor, int(l.rows.size()) - 1));
    if (which == PreviewScreen::Skins) {
        writeDefaultSkin();
    }
    wantedDirty_ = true;
}

void ListPreview::setCursor(PreviewScreen which, int row)
{
    List& l = list(which);
    if (row == l.cursor) {
        return;
    }
    l.cursor = row;
    if (which == PreviewScreen::Skins) {
        // A different character starts its stride from the flat pose.
        walkSeconds_ = 0.0f;
        limbSwing_ = 0.0f;
    }
    wantedDirty_ = true;
}

const PreviewRow* ListPreview::rowUnderCursor(PreviewScreen screen)
{
    const List& l = list(screen);
    if (l.cursor < 0 || l.cursor >= int(l.rows.size()) || l.rows[usize(l.cursor)].key.empty()) {
        return nullptr;
    }
    return &l.rows[usize(l.cursor)];
}

int ListPreview::rowOf(const List& list, const std::string& key)
{
    for (usize r = 0; r < list.rows.size(); ++r) {
        if (list.rows[r].key == key) {
            return int(r);
        }
    }
    return -1;
}

void ListPreview::setActivePack(const texture::AtlasImage& atlas, u32 revision)
{
    if (!ready_ || (havePack_ && revision == packRevision_)) {
        return;
    }
    havePack_ = true;
    packRevision_ = revision;
    if (atlas.rgba.size() == texture::kAtlasBytes) {
        atlasReady_ = storeAtlas(atlas.rgba.data());
    }

    // The Default skin is the active pack's own page, which the entity sheet already
    // holds -- no file and no job.
    defaultSkin_.assign(kSkinPageBytes, 0);
    if (atlas.entityRgba.size() == texture::kEntitySheetBytes) {
        int ox = 0, oy = 0;
        texture::skinOrigin(texture::EntitySkin::Player, &ox, &oy);
        for (int y = 0; y < texture::kSkinPageHeight; ++y) {
            std::memcpy(&defaultSkin_[usize(y) * texture::kSkinPageWidth * 4],
                        &atlas.entityRgba[(usize(oy + y) * texture::kEntitySheetWidth + usize(ox))
                                          * 4],
                        usize(texture::kSkinPageWidth) * 4);
        }
    }
    writeDefaultSkin();

    auto colours = std::make_shared<DioramaColours>();
    buildDioramaColours(atlas, colours.get());
    reader_.setColours(std::move(colours));
    wantedDirty_ = true;
}

void ListPreview::writeDefaultSkin()
{
    if (!ready_ || defaultSkin_.size() != kSkinPageBytes) {
        return;
    }
    for (const PreviewRow& row : list(PreviewScreen::Skins).rows) {
        if (!row.isDefault || row.key.empty()) {
            continue;
        }
        const int page = skinPageFor(row.key, true);
        if (page >= 0 && storeSkinPage(page, defaultSkin_.data())) {
            skinPages_[page].ready = true;
        }
    }
}

void ListPreview::setRemoteWorld(u16 id, const PackedTile* tiles)
{
    setScreen(PreviewScreen::Worlds);
    if (screen_ != PreviewScreen::Worlds) {
        return;
    }
    if (!remoteShown_ || id != remoteId_) {
        remoteShown_ = true;
        remoteId_ = id;
        std::vector<PreviewRow> row(1);
        if (id != 0) {
            row[0].key = "pad:" + std::to_string(remoteConsole_) + ":" + std::to_string(int(id));
        }
        setCursor(0);
        setRows(std::move(row));
    }
    if (id == 0 || tiles == nullptr) {
        return;
    }
    const std::string& key = list(PreviewScreen::Worlds).rows[0].key;
    const int have = int(std::count_if(tiles, tiles + kPanoramaTiles,
                                       [](const PackedTile& t) { return t != nullptr; }));
    const bool came = reader_.setRemote(key, tiles, have);
    // Asked for when a tile comes, and `apply` asks again when a job ends that had fewer.
    // **And now and then besides**: a job given up because the cursor left is not started
    // again by a cursor that is back before it has stopped. Not every frame, which would
    // mesh the table over while its last one waits its turn to be uploaded.
    const int slot = worldSlotFor(key, false);
    const bool lacking = slot < 0 || worlds_[slot].applied < have;
    if (came || !lacking) {
        remoteWait_ = 0;
    }
    if (came || (lacking && ++remoteWait_ >= kRemoteRetryFrames)) {
        remoteWait_ = 0;
        wantedDirty_ = true;
    }
}

void ListPreview::clearRemote()
{
    if (!remoteShown_) {
        return;
    }
    // **Nothing waits for the worker here**: the next console's worlds have other keys, so
    // whatever it still says about these is about nobody's row.
    remoteShown_ = false;
    remoteId_ = 0;
    ++remoteConsole_;
    setScreen(PreviewScreen::None);
    setRows(PreviewScreen::Worlds, {});
    for (WorldMeshes& slot : worlds_) {
        dropWorld(&slot);
    }
    reader_.clearRemotes();
}

void ListPreview::showRemote(PreviewScreen screen, int cursor)
{
    // The table's one row goes, and `setRemoteWorld` puts it back when the list of worlds
    // is up again; its meshes stay under their key meanwhile.
    remoteShown_ = false;
    setScreen(screen);
    if (screen_ != screen) {
        return;
    }
    if (!list(screen).rows.empty()) {
        setRows({});
    }
    setCursor(cursor);
}

void ListPreview::forgetWorld(const std::string& worldPath)
{
    reader_.forget(worldPath);
    const int slot = worldSlotFor(worldPath, false);
    if (slot >= 0) {
        dropWorld(&worlds_[slot]);
    }
    wantedDirty_ = true;
}

// ---------------------------------------------------------------------------
// What is kept
// ---------------------------------------------------------------------------

template <typename Slot, int N>
int ListPreview::slotFor(Slot (&slots)[N], const List& l, int radius, const std::string& key,
                         bool claim, bool* made)
{
    *made = false;
    int free = -1;
    for (int i = 0; i < N; ++i) {
        if (slots[i].key.empty()) {
            free = free < 0 ? i : free;
        } else if (slots[i].key == key) {
            return i;
        }
    }
    if (!claim) {
        return -1;
    }
    if (free < 0) {
        int rows[N];
        for (int i = 0; i < N && free < 0; ++i) {
            rows[i] = rowOf(l, slots[i].key);
            if (rows[i] < 0) {
                free = i;  // of a row no longer listed
            }
        }
        if (free < 0) {
            free = farthestOutside(rows, N, l.cursor, radius);
        }
    }
    *made = free >= 0;
    return free;
}

int ListPreview::skinPageFor(const std::string& key, bool claim)
{
    bool made = false;
    const int page = slotFor(skinPages_, list(PreviewScreen::Skins), kSkinRadius, key, claim,
                             &made);
    if (made) {
        skinPages_[page].key = key;
        skinPages_[page].ready = false;
    }
    return page;
}

int ListPreview::packRadius() const { return kPackRadius + extraRadius(); }
int ListPreview::worldRadius() const { return kWorldRadius + extraRadius(); }

int ListPreview::packSlotFor(const std::string& key, bool claim)
{
    bool made = false;
    const int index = slotFor(packs_, list(PreviewScreen::Packs), packRadius(), key, claim,
                              &made);
    if (made) {
        if (lastPack_ == index) {
            lastPack_ = -1;
        }
        packs_[index] = PackSlot{};
        packs_[index].key = key;
    }
    // Claimed and still loading counts as there only to a caller that is about to fill it.
    return index >= 0 && !claim && !packs_[index].ready && !packs_[index].failed ? -1 : index;
}

int ListPreview::worldSlotFor(const std::string& key, bool claim)
{
    bool made = false;
    const int index = slotFor(worlds_, list(PreviewScreen::Worlds), worldRadius(), key, claim,
                              &made);
    if (made) {
        WorldMeshes& slot = worlds_[index];
        for (TileBuffer& tile : slot.tiles) {
            tile.ready = false;
            tile.coloured = 0;
            tile.textured = 0;
        }
        slot.key = key;
        slot.complete = false;
        slot.applied = 0;
        slot.revision = 0;
    }
    return index;
}

bool ListPreview::releaseFarWorld(int keep)
{
    const List& l = list(PreviewScreen::Worlds);
    for (int i = 0; i < kWorldSlots; ++i) {
        if (i == keep || worlds_[i].key.empty()) {
            continue;
        }
        const int row = rowOf(l, worlds_[i].key);
        if (row < 0 || !inWindow(l.cursor, row, worldRadius())) {
            dropWorld(&worlds_[i]);
            return true;
        }
    }
    return false;
}

void ListPreview::refreshWanted()
{
    wantedDirty_ = false;
    PreviewKind kind = kPreviewSkin;
    int radius = kSkinRadius;
    switch (screen_) {
    case PreviewScreen::Skins:
        break;
    case PreviewScreen::Packs:
        kind = kPreviewPack;
        radius = packRadius();
        break;
    case PreviewScreen::Worlds:
        kind = kPreviewWorld;
        radius = worldRadius();
        break;
    case PreviewScreen::None:
    case PreviewScreen::Plain:
        return;
    }
    const List& l = list(screen_);
    int order[64];
    const int n = wantedOrder(l.cursor, int(l.rows.size()), radius, order, 64);
    const u32 revision = reader_.coloursRevision();

    std::vector<PreviewJob> jobs;
    for (int i = 0; i < n; ++i) {
        const PreviewRow& row = l.rows[usize(order[i])];
        if (row.key.empty()) {
            continue;  // nothing behind it
        }
        if (kind == kPreviewSkin) {
            const int page = skinPageFor(row.key, false);
            if (row.isDefault || (page >= 0 && skinPages_[page].ready)) {
                continue;
            }
        } else if (kind == kPreviewPack) {
            if (packSlotFor(row.key, false) >= 0) {
                continue;
            }
        } else {
            const int slot = worldSlotFor(row.key, false);
            const bool current = slot >= 0 && worlds_[slot].revision == revision;
            if (current && worlds_[slot].complete) {
                continue;
            }
            if (row.path.empty()) {
                // Another console's, which has no more to do than has come.
                const int have = reader_.remoteTiles(row.key);
                if (have == 0 || (current && worlds_[slot].applied >= have)) {
                    continue;
                }
            }
        }
        PreviewJob job;
        job.kind = kind;
        job.index = order[i];
        job.key = row.key;
        job.path = row.path;
        jobs.push_back(std::move(job));
    }
    reader_.worker().setWanted(kind, std::move(jobs));
}

void ListPreview::update(float seconds)
{
    if (!ready_ || screen_ == PreviewScreen::None) {
        return;
    }
    parity_ ^= 1;

    // Animation first: none of it depends on what has loaded.
    const float follow = std::min(1.0f, seconds * 12.0f);
    skinScroll_ += (float(list(PreviewScreen::Skins).cursor) - skinScroll_) * follow;
    walkSeconds_ += seconds;
    const float stride = std::min(1.0f, walkSeconds_ / kStrideSeconds);
    limbSwing_ += kWalkLimbYaw * stride * kTicksPerSecond * seconds;
    dioramaAngle_ = std::fmod(dioramaAngle_ + kDioramaRadiansPerSecond * seconds, 6.2831853f);

    usize budget = config_.uploadBytesPerFrame;
    bool first = true;
    while (budget > 0 || first) {
        if (!havePending_) {
            if (!reader_.worker().poll(&pending_)) {
                break;
            }
            havePending_ = true;
        }
        const usize cost = pending_.bytes.size();
        if (!first && cost > budget) {
            break;  // next frame
        }
        apply(pending_);
        havePending_ = false;
        pending_ = PreviewResult{};
        budget = cost >= budget ? 0 : budget - cost;
        first = false;
    }
    if (wantedDirty_) {
        refreshWanted();
    }
}

void ListPreview::apply(PreviewResult& result)
{
    switch (result.kind) {
    case kPreviewSkin: {
        const int page = skinPageFor(result.key, true);
        if (page < 0) {
            break;
        }
        if (result.ok && result.bytes.size() == kSkinPageBytes) {
            storeSkinPage(page, result.bytes.data());
        }
        // A skin that would not decode keeps its page, blank, so it is not asked for again
        // on every cursor move.
        skinPages_[page].ready = true;
        wantedDirty_ = true;
        break;
    }
    case kPreviewPack: {
        const int index = packSlotFor(result.key, true);
        if (index < 0) {
            break;
        }
        // ...and so does a pack, also one there was no texture for.
        packs_[index].ready = result.ok && result.bytes.size() == texture::kAtlasBytes
                              && storePack(index, result.bytes.data());
        packs_[index].failed = !packs_[index].ready;
        wantedDirty_ = true;
        break;
    }
    case kPreviewWorld: {
        const u32 revision = reader_.coloursRevision();
        if (u32(result.value[3]) != revision) {
            wantedDirty_ = true;  // painted with a pack that is no longer live
            break;
        }
        const int index = worldSlotFor(result.key, true);
        if (index < 0) {
            break;
        }
        WorldMeshes& slot = worlds_[index];
        if (slot.revision != revision) {
            slot.revision = revision;
            slot.complete = false;
            slot.applied = 0;
        }
        const int tile = result.value[0];
        if (tile < 0) {
            slot.complete = tile == kWorldDone;
            slot.applied = result.value[1];
            wantedDirty_ = true;
            break;
        }
        if (tile >= kPanoramaTiles) {
            break;
        }
        TileBuffer& buffer = slot.tiles[tile];
        while (result.bytes.size() > buffer.capacity && !roomFor(result.bytes.size())
               && releaseFarWorld(index)) {
        }
        const usize expected =
            usize(result.value[1] + result.value[2]) * sizeof(mesh::DetailVertex);
        buffer.ready = expected == result.bytes.size()
                       && fillBuffer(&buffer, result.bytes.data(), result.bytes.size());
        if (!buffer.ready) {
            break;
        }
        buffer.coloured = u32(result.value[1]);
        buffer.textured = u32(result.value[2]);
        for (int f = 0; f < mesh::kFaceCount; ++f) {
            buffer.run[f] = u32(result.value[4 + f]);
        }
        break;
    }
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void ListPreview::drawScreen(int width, int height)
{
    PreviewSheet sheet;
    switch (screen_) {
    case PreviewScreen::Skins:
        drawSkins(width, height);
        break;
    case PreviewScreen::Packs:
        if (packShown(&sheet)) {
            drawPackScene(width, height, sheet);
        }
        break;
    case PreviewScreen::Worlds:
        drawWorlds(width, height);
        break;
    case PreviewScreen::None:
    case PreviewScreen::Plain:
        break;
    }
}

void ListPreview::drawRemoteScreen(int width, int height, const net::UiPreview& what)
{
    if (screen_ == PreviewScreen::Skins) {
        // The host sends the rows it draws round its cursor, which `showRemote` made this
        // one's; `drawSkinRow` leaves out any further off.
        int pages[2 * kMaxSkinsDrawn + 1];
        const int count = std::min(int(what.pages.size()), 2 * kMaxSkinsDrawn + 1);
        for (int i = 0; i < count; ++i) {
            pages[i] = what.pages[usize(i)] == net::kUiNoSheet ? -1 : int(what.pages[usize(i)]);
        }
        drawSkinRow(width, height, {PreviewSheet::Given}, what.first, pages, count);
    } else if (screen_ == PreviewScreen::Packs) {
        drawPackScene(width, height, {PreviewSheet::Given});
    }
}

bool ListPreview::describeScreen(net::UiPreview* out, PreviewSheet* sheet)
{
    const List& l = list(screen_);
    out->sheet = net::kUiNoSheet;
    out->cursor = i16(l.cursor);
    out->first = 0;
    out->pages.clear();
    if (!ready_) {
        return false;
    }
    if (screen_ == PreviewScreen::Packs) {
        return packShown(sheet);
    }
    if (screen_ != PreviewScreen::Skins || l.rows.empty()) {
        return false;
    }
    const int first = std::max(0, l.cursor - config_.skinsDrawn);
    const int last = std::min(int(l.rows.size()) - 1, l.cursor + config_.skinsDrawn);
    out->first = i16(first);
    for (int row = first; row <= last; ++row) {
        const int page = skinPageFor(l.rows[usize(row)].key, false);
        out->pages.push_back(page >= 0 && skinPages_[page].ready ? u8(page) : net::kUiNoSheet);
    }
    *sheet = {PreviewSheet::Skins};
    return true;
}

void ListPreview::drawSkins(int width, int height)
{
    const List& l = list(PreviewScreen::Skins);
    const int first = std::max(0, l.cursor - config_.skinsDrawn);
    const int last = std::min(int(l.rows.size()) - 1, l.cursor + config_.skinsDrawn);
    int pages[2 * kMaxSkinsDrawn + 1];
    int count = 0;
    for (int row = first; row <= last; ++row) {
        const int page = skinPageFor(l.rows[usize(row)].key, false);
        pages[count++] = page >= 0 && skinPages_[page].ready ? page : -1;
    }
    drawSkinRow(width, height, {PreviewSheet::Skins}, first, pages, count);
}

void ListPreview::drawSkinRow(int width, int height, PreviewSheet sheet, int first,
                              const int* pages, int count)
{
    if (players_ == nullptr) {
        return;
    }
    const float vs = float(height) / kBaseHeight;
    const int cursor = list(PreviewScreen::Skins).cursor;
    const int half = (2 * config_.skinsDrawn + 1) * render::kPlayerPreviewVertices;
    auto* const vertices = static_cast<mesh::DetailVertex*>(players_);
    const int base = parity_ * half;

    const render::Placement place = standing();
    render::ModelPart parts[render::kBipedParts];
    int written = 0;
    for (int i = 0; i < count; ++i) {
        const int row = first + i;
        const int page = pages[i];
        if (page < 0 || page >= kSkinPages || row < cursor - config_.skinsDrawn
            || row > cursor + config_.skinsDrawn) {
            continue;
        }
        render::bipedModel(parts);
        PreviewCamera camera;
        if (row == cursor) {
            const float stride = std::min(1.0f, walkSeconds_ / kStrideSeconds);
            render::posePlayer(parts, limbSwing_, kWalkLimbYaw * stride,
                               walkSeconds_ * kTicksPerSecond, 0.0f, 0.0f);
            camera.yaw = walkSeconds_ * kSpinRadiansPerSecond;
        }
        const int built = render::buildPlayerPreview(
            parts, place, (page % 4) * texture::kSkinPageWidth,
            (page / 4) * texture::kSkinPageHeight, vertices + base + written, half - written);
        if (built == 0) {
            continue;
        }
        flushVertices(players_, usize(base + written) * sizeof(mesh::DetailVertex),
                      usize(built) * sizeof(mesh::DetailVertex));
        camera.pixelsPerBlock = kSkinPixelsPerBlock * vs;
        camera.centreX =
            float(width) * 0.5f + (float(row) - skinScroll_) * kSkinSpacing * vs;
        camera.centreY = kSkinFeetY * vs;
        camera.depthRadius = 2.0f;
        camera.unitsPerBlock = float(mesh::kDetailUnitsPerBlock);
        setView(camera);
        drawVertices(players_, u32(base + written), u32(built), sheet);
        written += built;
    }
}

bool ListPreview::buildFigure(const PlayerPose& pose, int pageX, int pageY, bool armour,
                              float footX, float footY, float pixelsPerBlock, Figure* out)
{
    if (!ready_ || players_ == nullptr) {
        return false;
    }
    figure_ ^= 1;
    const int half = (2 * config_.skinsDrawn + 1) * render::kPlayerPreviewVertices;
    const int base = figure_ * half;
    auto* const vertices = static_cast<mesh::DetailVertex*>(players_) + base;

    const render::Placement place = standing();
    render::ModelPart parts[render::kBipedParts];
    render::bipedModel(parts);
    // The model's head turns the other way round from the doll's, and the view tips the
    // other way: the camera pitches, `tilt` tips the figure.
    constexpr float kToRadians = 3.14159265f / 180.0f;
    render::posePlayer(parts, 0.0f, 0.0f, pose.ageTicks, -pose.headYaw, pose.headPitch);
    const int count = render::buildPlayerPreview(parts, place, pageX, pageY, vertices, half);
    if (count == 0) {
        return false;
    }
    const int worn = armour ? render::buildPlayerArmour(parts, pose.armour, place,
                                                        vertices + count, half - count)
                            : 0;
    *out = Figure{};
    out->block = players_;
    out->first = u32(base);
    out->count = u32(count);
    out->armourCount = u32(worn);
    out->camera.yaw = pose.bodyYaw * kToRadians;
    out->camera.pitch = -pose.tilt * kToRadians;
    out->camera.pixelsPerBlock = pixelsPerBlock;
    out->camera.centreX = footX;
    out->camera.centreY = footY;
    out->camera.depthRadius = 2.0f;
    out->camera.unitsPerBlock = float(mesh::kDetailUnitsPerBlock);
    shadeModelFaces(vertices, count + worn, out->camera.yaw, out->camera.pitch);
    flushVertices(players_, usize(base) * sizeof(mesh::DetailVertex),
                  usize(count + worn) * sizeof(mesh::DetailVertex));
    return true;
}

bool ListPreview::packShown(PreviewSheet* out)
{
    const List& l = list(PreviewScreen::Packs);
    if (const PreviewRow* row = rowUnderCursor(PreviewScreen::Packs)) {
        const int index = packSlotFor(row->key, false);
        if (index >= 0 && packs_[index].ready) {
            lastPack_ = index;
        }
    } else if (!l.rows.empty() && atlasReady_) {
        lastPack_ = -1;  // a row with nothing behind it shows the active pack
    }
    if (lastPack_ >= 0 && packs_[lastPack_].ready) {
        *out = {PreviewSheet::Pack, lastPack_};
        return true;
    }
    *out = {PreviewSheet::Atlas};
    return atlasReady_;
}

void ListPreview::drawPackScene(int width, int height, PreviewSheet sheet)
{
    const float vs = float(height) / kBaseHeight;
    const float middle = float(kPackSceneEdge) * 0.5f;
    PreviewCamera camera;
    camera.yaw = kPackYaw;
    camera.pitch = kPackPitch;
    camera.pixelsPerBlock = kPackPixelsPerBlock * vs;
    camera.centreX = float(width) * 0.5f;
    camera.centreY = kPackCentreY * vs;
    camera.originX = middle;
    camera.originY = 2.5f;
    camera.originZ = middle;
    camera.depthRadius = 8.0f;
    camera.unitsPerBlock = float(mesh::kDetailUnitsPerBlock);
    setView(camera);
    drawVertices(scene_.data, 0, scene_.textured, sheet);
}

void ListPreview::drawWorlds(int width, int height)
{
    if (!atlasReady_) {
        return;
    }
    const float vs = float(height) / kBaseHeight;
    // Turned about the middle of the table's top.
    PreviewCamera camera;
    camera.yaw = dioramaAngle_;
    camera.pitch = kDioramaPitch;
    camera.pixelsPerBlock = kDioramaPixelsPerBlock * vs;
    camera.centreX = float(width) * 0.5f;
    camera.centreY = kDioramaTopCentreY * vs;
    camera.originY = float(dioramaTableTop());
    camera.depthRadius = kDioramaDepthRadius;
    camera.unitsPerBlock = float(kDioramaUnitsPerBlock);
    setView(camera);

    // Which of the six facing groups are worth submitting at this angle: two of
    // the four wall directions and the undersides always point away, which is
    // about a third of the table. Nothing culls them later -- the diorama draws
    // with both faces on, like the rest of the game -- so left in they would be
    // transformed and rasterised only to lose the depth test.
    bool showFace[mesh::kFaceCount];
    for (int f = 0; f < mesh::kFaceCount; ++f) {
        showFace[f] = dioramaFaceVisible(f, dioramaAngle_, kDioramaPitch);
    }

    for (int i = 0; i < 4; ++i) {
        if (!showFace[kDioramaSideOrder[i]]) {
            continue;
        }
        drawVertices(sides_.data, u32(i) * 4, 4, {PreviewSheet::Atlas});
    }

    const PreviewRow* row = rowUnderCursor(PreviewScreen::Worlds);
    const int index = row != nullptr ? worldSlotFor(row->key, false) : -1;
    const WorldMeshes* slot = index >= 0 ? &worlds_[index] : nullptr;
    for (int t = 0; t < kPanoramaTiles; ++t) {
        const TileBuffer* tile = &emptyTiles_[t];
        if (slot != nullptr && slot->tiles[t].ready) {
            tile = &slot->tiles[t];
        }
        // Neighbouring groups that are both shown go out as one draw.
        u32 at = 0;
        u32 runStart = 0;
        u32 runLength = 0;
        for (int f = 0; f <= mesh::kFaceCount; ++f) {
            const bool show = f < mesh::kFaceCount && showFace[kDioramaFaceOrder[f]];
            if (show) {
                if (runLength == 0) {
                    runStart = at;
                }
                runLength += tile->run[f];
            } else if (runLength > 0) {
                drawVertices(tile->data, runStart, runLength, {PreviewSheet::White});
                runLength = 0;
            }
            if (f < mesh::kFaceCount) {
                at += tile->run[f];
            }
        }
        drawVertices(tile->data, tile->coloured, tile->textured, {PreviewSheet::Atlas});
    }
}

}  // namespace mc::preview
