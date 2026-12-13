#pragma once

// **The World screen's diorama for a screen on another console**
// (core/net/pad_screen.hpp): the cells of it, packed a tile at a time by the one
// that has the worlds, and meshed by the one that shows it.
//
// Cells and not a mesh, because they are a tenth of the size and the console
// that turns the table can mesh them on its own worker as it does for its own
// worlds. A tile is sent as soon as it is read, the middle one first, so the
// table fills in on the other screen as it does on this one.
//
// `PanoramaSource` is the reading half: it keeps the tiles of the worlds round
// the cursor, packed. It has nothing to do with a GPU, and so is separate from
// the port's own preview.

#include "core/io/file_system.hpp"
#include "core/preview/diorama.hpp"
#include "core/preview/preview_worker.hpp"
#include "core/util/types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::preview {

inline constexpr int kPanoramaTiles = kDioramaTiles * kDioramaTiles;

// A packed tile, as net::FrameBytes are handed about.
using PackedTile = std::shared_ptr<const std::vector<u8>>;

// A tile every chunk of which has been looked at. `tile` is `z * 3 + x`, and
// `scratch` is kept between calls so that nothing is allocated.
bool packDioramaTile(const DioramaGrid& grid, int tile, std::vector<u8>* scratch,
                     std::vector<u8>* out);
// Into a grid that has been `reset`. False when the bytes are not a tile, and
// `grid` is then as it was. Leaves `open` stale, as `foldChunk` does.
bool unpackDioramaTile(const u8* data, usize size, int tile, std::vector<u8>* scratch,
                       DioramaGrid* grid);

// One world of the list, as the menu knows it. An empty path is a row with no
// world behind it. `stamp` is anything that changes when the world does: with
// another one it is read again.
struct PanoramaRow {
    std::string path;
    i64 stamp = 0;
};

// **Main thread**, but for the reading.
class PanoramaSource {
public:
    PanoramaSource() = default;
    ~PanoramaSource() { stop(); }
    PanoramaSource(const PanoramaSource&) = delete;
    PanoramaSource& operator=(const PanoramaSource&) = delete;

    // `fs` is used by the worker alone and outlives this. Without `threaded` the
    // work waits for `runOne`.
    void start(io::FileSystem& fs, WorkerRole role, bool threaded = true);
    void stop();
    bool started() const { return fs_ != nullptr; }

    void setRows(const std::vector<PanoramaRow>& rows);
    // Nothing is read for a list nobody looks at.
    void setCursor(int row);
    void pause();

    // Once a frame: what the worker finished.
    void update();

    // **The world under the cursor**: a number for it, 0 for none, which is
    // another one once the world has changed; and its tiles, null until read.
    u16 id() const;
    const PackedTile* tiles() const;

    // Stops every read of this world and waits for one under way, as
    // `PreviewWorker::quiesce`: before it is opened, moved or deleted.
    void quiesce(const std::string& path) { worker_.quiesce(path); }
    // ...and throws away what is known of it.
    void forget(const std::string& path);

    // One world, on this thread. False when there was nothing to read.
    bool runOne() { return worker_.runOne(); }

private:
    struct World {
        std::string path;
        i64 stamp = 0;
        u16 id = 0;
        bool complete = false;
        PackedTile tiles[kPanoramaTiles];
    };
    // A tile on its way from `readDioramaTiles` to `post`.
    struct Reading;

    static void handle(void* self, PreviewWorker& worker, const PreviewJob& job);
    void read(PreviewWorker& worker, const PreviewJob& job);
    World* find(const std::string& path);
    const World* current() const;
    void collect();
    void want();

    io::FileSystem* fs_ = nullptr;
    std::vector<PanoramaRow> rows_;
    int cursor_ = -1;
    bool dirty_ = false;
    u16 nextId_ = 0;
    std::vector<std::unique_ptr<World>> worlds_;  // the one longest not wanted first
    // The worker's own.
    std::vector<u8> scratch_;
    // Last: its thread uses the rest.
    PreviewWorker worker_;
};

}  // namespace mc::preview
