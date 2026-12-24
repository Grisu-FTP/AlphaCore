#pragma once

// **The picture beside the menu's Skins, Texture Pack and World lists**: a row of players
// wearing the listed skins, a little scene in the pack under the cursor, and a turning
// diorama of the world under it. Everything but the GPU: what is read for which row, what
// is kept, how it moves, and which vertices are drawn with which sheet under which camera.
// A port fills in the hooks.
//
//   * **Skins.** One 256 x 256 sheet of 64 x 32 pages, a page per skin near the cursor.
//     Every character is the player model drawn head-on; the selected one is the same
//     model at the same place that starts to walk and turn, so the swap cannot be seen.
//   * **Packs.** One 256 x 256 atlas per pack near the cursor. The scene's vertices never
//     change, so changing pack is changing the sheet.
//   * **Worlds.** Nine tile buffers per world near the cursor, filled in as they are read,
//     over a table that is always complete.
//
// **Nothing here reads the card in a frame.** `PreviewReader` does, for the rows around
// the cursor, nearest first; `update` hands over what came back, a bounded number of
// bytes a frame. A row that is not ready draws what it can, so the cursor never waits.

#include "core/net/ui_stream.hpp"
#include "core/preview/diorama.hpp"
#include "core/preview/panorama_share.hpp"
#include "core/preview/preview_reader.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/pack_list.hpp"
#include "core/texture/skin_list.hpp"
#include "core/util/math.hpp"
#include "core/util/types.hpp"
#include "core/world/world_list.hpp"

#include <string>
#include <vector>

namespace mc::preview {

enum class PreviewScreen : u8 {
    None,
    Skins,
    Packs,
    Worlds,
    Plain,  // a backdrop of the port's own: nothing is read for it and nothing drawn
};

// One row of a list. The menu builds these; an empty key is a row with nothing behind it
// ("+ Create New World"), which shows the bare table or the active pack.
struct PreviewRow {
    std::string key;
    std::string path;
    bool fromPack = false;   // skins: the page lives inside the pack
    bool isDefault = false;  // skins: the active pack's own char.png
};

// The rows of the lists the menu holds. A built-in pack has no path, which is what every
// builder in core/texture reads as "the generated pack"; the `pinned` first rows of the
// world list have no world behind them.
std::vector<PreviewRow> skinRows(const std::vector<texture::SkinEntry>& skins);
PreviewRow packRow(const texture::PackEntry& pack);
std::vector<PreviewRow> worldRows(const std::vector<world::WorldEntry>& worlds, int pinned);

// Which of the port's textures something is drawn with.
struct PreviewSheet {
    enum Which : u8 {
        White,  // one white texel: the colour is in the vertex
        Atlas,  // the active pack's terrain
        Skins,
        Pack,   // of slot `pack`
        Given,  // one the port was handed for this draw
    };
    Which which = White;
    int pack = 0;
};

// Where the picture goes, in the list's own scaled GUI pixels, and where those land on the
// panel.
struct PreviewFrame {
    int width = 0, height = 0;
    int scale = 1;
    int originX = 0, originY = 0;
    int deviceWidth = 0, deviceHeight = 0;
};

// An orthographic camera turned by `yaw` about the vertical and tipped down by `pitch`
// (radians), in GUI pixels: `origin` is the point in blocks that lands on `centre`.
struct PreviewCamera {
    float yaw = 0.0f, pitch = 0.0f;
    float pixelsPerBlock = 1.0f;
    float centreX = 0.0f, centreY = 0.0f;
    float originX = 0.0f, originY = 0.0f, originZ = 0.0f;
    float depthRadius = 1.0f;     // blocks either side of it that have a depth
    float unitsPerBlock = 1.0f;   // the mesh's own scale
};

// The clip space matrix of it, over positions in blocks, for a GPU that clears its depth
// to 1 and keeps what is nearer: x and y through the frame's scale and corner, as the GUI
// drawn over it goes.
Mat4 previewProjection(const PreviewFrame& frame, const PreviewCamera& camera);

class ListPreview {
public:
    virtual ~ListPreview() = default;
    ListPreview(const ListPreview&) = delete;
    ListPreview& operator=(const ListPreview&) = delete;

    PreviewScreen screen() const { return screen_; }
    // Which list is up. Switching stops every read for the one that is not.
    void setScreen(PreviewScreen screen);

    // What the active pack is: the atlas the table's slab and the Default skin come from.
    // Cheap when `revision` has not changed.
    void setActivePack(const texture::AtlasImage& atlas, u32 revision);

    // The rows of a list, when they change, and where its cursor is, every frame. Without
    // a screen, of the one that is up.
    void setRows(PreviewScreen list, std::vector<PreviewRow> rows);
    void setRows(std::vector<PreviewRow> rows) { setRows(screen_, std::move(rows)); }
    void setCursor(PreviewScreen list, int row);
    void setCursor(int row) { setCursor(screen_, row); }

    // Stops every read of this key and waits for one in flight to notice: before a world
    // is opened, deleted or copied.
    void quiesce(const std::string& key) { reader_.worker().quiesce(key); }
    // The same, and then forgets the world, so the next pass reads it from scratch --
    // **including its `alpha.ini`**, which is how a panorama moved in World Settings takes
    // effect without leaving the screen.
    void forgetWorld(const std::string& worldPath);

    // Once a frame, before drawing: takes in finished work within this frame's allowance
    // and moves the animations on.
    void update(float seconds);

    // **A world of another console's list**, for a console that is its gamepad: the tiles
    // there are of world `id` (`kPanoramaTiles` of them, null where there is none yet, or
    // null altogether), drawn as `Worlds`. 0 is the table with nothing on it. Every frame
    // while it is shown; `clearRemote` when there is no such console any more, whose
    // numbers mean nothing to the next one.
    void setRemoteWorld(u16 id, const PackedTile* tiles);
    void clearRemote();
    // Another console's Skins or Texture Packs list is up, with its cursor there. Every
    // frame while it is shown, before `update`.
    void showRemote(PreviewScreen screen, int cursor);

    // **One player's pose**, for the picture in an inventory's black square, where
    // a1.1.2's `lo` draws `RenderPlayer`. Degrees, as `gui::DollPose` has them.
    struct PlayerPose {
        float bodyYaw = 0.0f;
        float headYaw = 0.0f;
        float headPitch = 0.0f;
        // The whole figure tipped about the feet's X axis (`lo`'s `glRotatef(.., 1, 0, 0)`).
        float tilt = 0.0f;
        float ageTicks = 0.0f;
        // `ItemArmor.renderIndex` per worn slot, helmet first; -1 for none.
        int armour[4] = {-1, -1, -1, -1};
    };

protected:
    struct Config {
        int skinsDrawn = 4;  // either side of the selected one, `kMaxSkinsDrawn` at most
        usize uploadBytesPerFrame = 2u << 20;
        PreviewReader::GridLimit gridLimit = nullptr;
    };
    static constexpr int kMaxSkinsDrawn = 4;
    static constexpr int kPackTextures = 7;

    ListPreview() = default;

    // Everything that never changes, and the reader. The port's textures exist by now.
    // False without the memory; `end` either way.
    bool begin(const Config& config);
    // **Before the port's part goes**: it gives back what the hooks gave out.
    void end();
    bool ready() const { return ready_; }

    // --- what a port fills in ----------------------------------------------------------
    // A block of vertices the GPU can read, null without the memory. `flushVertices` after
    // the CPU has written that part of one.
    virtual void* allocVertices(usize bytes) = 0;
    virtual void freeVertices(void* block) = 0;
    virtual void flushVertices(void* block, usize offset, usize bytes) = 0;
    // RGBA8 into the textures: one 64 x 32 page of the skin sheet, a pack's 256 x 256
    // atlas, the active one's. False when there is no texture to put it in.
    virtual bool storeSkinPage(int page, const u8* rgba) = 0;
    virtual bool storePack(int index, const u8* rgba) = 0;
    virtual bool storeAtlas(const u8* rgba) = 0;
    // The camera for what follows, and `count` vertices of quads from `first` on.
    virtual void setView(const PreviewCamera& camera) = 0;
    virtual void drawVertices(const void* block, u32 first, u32 count, PreviewSheet sheet) = 0;
    // More rows either side of the cursor to read packs and worlds for, when there is room.
    virtual int extraRadius() const { return 0; }
    // Whether that much is there for a tile that has to grow. While it is not, worlds away
    // from the cursor give theirs back.
    virtual bool roomFor(usize /*bytes*/) const { return true; }

    // --- drawing, once the port's pipeline is bound -------------------------------------
    // The screen that is up, on a list this large.
    void drawScreen(int width, int height);
    // The page that shows another console's list, out of the sheet it sent (`Given`).
    void drawRemoteScreen(int width, int height, const net::UiPreview& what);
    // What such a console is told of the list that is up, and the sheet it needs for it.
    // False with nothing to show yet.
    bool describeScreen(net::UiPreview* out, PreviewSheet* sheet);

    // **A figure's vertices**, in `block()`: `count` for its skin (page corner `pageX,
    // pageY` of its sheet), then `armourCount` for the armour sheet.
    struct Figure {
        const void* block = nullptr;
        u32 first = 0, count = 0, armourCount = 0;
        PreviewCamera camera;
    };
    // Standing with its feet at `footX, footY`. False when there is nothing to draw.
    bool buildFigure(const PlayerPose& pose, int pageX, int pageY, bool armour, float footX,
                     float footY, float pixelsPerBlock, Figure* out);

private:
    static constexpr int kSkinPages = 32;
    // A world already read keeps its mesh and costs nothing to come back to, so there are
    // far more slots than are read ahead.
    static constexpr int kWorldSlots = 16;

    struct List {
        std::vector<PreviewRow> rows;
        int cursor = 0;
    };
    struct SkinPage {
        std::string key;
        bool ready = false;
    };
    struct PackSlot {
        std::string key;
        bool ready = false;
        bool failed = false;
    };
    // Vertices that grow to whatever is put into them.
    struct TileBuffer {
        void* data = nullptr;
        usize capacity = 0;
        u32 coloured = 0;
        u32 textured = 0;
        // How `coloured` splits into facing groups, in `kDioramaFaceOrder`: only the ones
        // the camera can be looking at are drawn.
        u32 run[mesh::kFaceCount] = {};
        bool ready = false;
    };
    struct WorldMeshes {
        std::string key;
        u32 revision = 0;
        bool complete = false;
        int applied = 0;  // of a remote world's tiles
        TileBuffer tiles[kPanoramaTiles];
    };

    List& list(PreviewScreen screen) { return lists_[int(screen)]; }
    const PreviewRow* rowUnderCursor(PreviewScreen screen);
    static int rowOf(const List& list, const std::string& key);

    bool fillBuffer(TileBuffer* buffer, const void* bytes, usize size);
    void freeBuffer(TileBuffer* buffer);
    void dropWorld(WorldMeshes* slot);
    bool releaseFarWorld(int keep);
    // The slot of a key, -1 for none; with `claim` one is made for it, from the row
    // furthest from the cursor when they are all taken.
    template <typename Slot, int N>
    int slotFor(Slot (&slots)[N], const List& list, int radius, const std::string& key,
                bool claim, bool* made);
    int skinPageFor(const std::string& key, bool claim);
    int packSlotFor(const std::string& key, bool claim);
    int worldSlotFor(const std::string& key, bool claim);
    int packRadius() const;
    int worldRadius() const;
    void writeDefaultSkin();
    void refreshWanted();
    void apply(PreviewResult& result);

    void drawSkins(int width, int height);
    // The characters of rows `first` on, `pages[i]` the page row `first + i` wears, or -1
    // for one not there yet; only those near the cursor.
    void drawSkinRow(int width, int height, PreviewSheet sheet, int first, const int* pages,
                     int count);
    // The pack under the cursor once it is here, else the last one shown, else the active.
    bool packShown(PreviewSheet* out);
    void drawPackScene(int width, int height, PreviewSheet sheet);
    void drawWorlds(int width, int height);

    Config config_;
    bool ready_ = false;
    PreviewScreen screen_ = PreviewScreen::None;
    List lists_[5];
    PreviewReader reader_;
    bool wantedDirty_ = false;
    PreviewResult pending_;
    bool havePending_ = false;

    SkinPage skinPages_[kSkinPages];
    std::vector<u8> defaultSkin_;
    float skinScroll_ = 0.0f;
    float walkSeconds_ = 0.0f;
    float limbSwing_ = 0.0f;
    // Two rows of models in one block: the half the GPU may still be reading is not the
    // half being written. `figure_` is which one `buildFigure` wrote last; nothing draws
    // the lists while a world is up.
    void* players_ = nullptr;
    int parity_ = 0;
    int figure_ = 0;

    PackSlot packs_[kPackTextures];
    int lastPack_ = -1;
    TileBuffer scene_;

    WorldMeshes worlds_[kWorldSlots];
    float dioramaAngle_ = 0.0f;
    TileBuffer emptyTiles_[kPanoramaTiles];
    TileBuffer sides_;

    bool atlasReady_ = false;
    u32 packRevision_ = 0;
    bool havePack_ = false;

    u16 remoteId_ = 0;
    u32 remoteConsole_ = 0;  // in the keys: another console's numbers begin again
    int remoteWait_ = 0;
    bool remoteShown_ = false;
};

}  // namespace mc::preview
