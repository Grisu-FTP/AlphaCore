// A diorama for another console. See panorama_share.hpp.

#include "core/preview/panorama_share.hpp"

#include "core/preview/preview_window.hpp"
#include "core/util/compress.hpp"
#include "core/world/world_peek.hpp"

#include <algorithm>

namespace mc::preview {

namespace {

constexpr int kTileColumns = kDioramaCellsPerTile * kDioramaCellsPerTile;
constexpr usize kTileChunkCount = usize(map::kTileChunks) * map::kTileChunks;
constexpr usize kTileCells = usize(kTileColumns) * kDioramaHeight;
// Whether a chunk is there, a byte each; then the cells; then their light, a
// nibble each.
constexpr usize kTileBytes = kTileChunkCount + kTileCells + kTileCells / 2;

constexpr int kLevel = 6;

constexpr u8 kKind = 1;
// Rows either side of the cursor that are read ahead, and how many worlds are
// kept: packed, one is about a tenth of a megabyte.
constexpr int kRadius = 1;
constexpr usize kKept = 12;

// The cell at height `y` of the tile's column `i`, in the grid.
usize cellOf(int tile, int i, int y)
{
    const int cx = tile % kDioramaTiles * kDioramaCellsPerTile + i % kDioramaCellsPerTile;
    const int cz = tile / kDioramaTiles * kDioramaCellsPerTile + i / kDioramaCellsPerTile;
    return usize(DioramaGrid::cellIndex(cx, y, cz));
}

DioramaChunk& chunkOf(std::vector<DioramaChunk>& chunks, int tile, usize i)
{
    const int x = tile % kDioramaTiles * map::kTileChunks + int(i) % map::kTileChunks;
    const int z = tile / kDioramaTiles * map::kTileChunks + int(i) / map::kTileChunks;
    return chunks[usize(z * kDioramaChunks + x)];
}

}  // namespace

// **Layer by layer**, not column by column: one height of a tile is mostly one
// block, and the next one the same again.
bool packDioramaTile(const DioramaGrid& grid, int tile, std::vector<u8>* scratch,
                     std::vector<u8>* out)
{
    if (tile < 0 || tile >= kPanoramaTiles
        || !grid.tileRead(tile % kDioramaTiles, tile / kDioramaTiles)) {
        return false;
    }
    scratch->assign(kTileBytes, 0);
    u8* chunks = scratch->data();
    for (usize i = 0; i < kTileChunkCount; ++i) {
        const int x = tile % kDioramaTiles * map::kTileChunks + int(i) % map::kTileChunks;
        const int z = tile / kDioramaTiles * map::kTileChunks + int(i) / map::kTileChunks;
        chunks[i] = grid.chunks[usize(z * kDioramaChunks + x)] == DioramaChunk::Present ? 1 : 0;
    }
    u8* cells = chunks + kTileChunkCount;
    u8* light = cells + kTileCells;
    usize at = 0;
    for (int y = 0; y < kDioramaHeight; ++y) {
        for (int i = 0; i < kTileColumns; ++i, ++at) {
            const usize cell = cellOf(tile, i, y);
            cells[at] = grid.cells[cell];
            // Only air is ever read for its light.
            const u8 level = cells[at] != 0
                                 ? u8(0)
                                 : u8(grid.light[cell >> 1] >> ((cell & 1) * 4) & 0xF);
            light[at >> 1] = u8(light[at >> 1] | level << ((at & 1) * 4));
        }
    }
    out->clear();
    return zip::compress(ConstByteSpan(scratch->data(), scratch->size()), *out,
                         zip::Wrapper::Zlib, kLevel);
}

bool unpackDioramaTile(const u8* data, usize size, int tile, std::vector<u8>* scratch,
                       DioramaGrid* grid)
{
    if (tile < 0 || tile >= kPanoramaTiles || grid->empty()) {
        return false;
    }
    scratch->clear();
    if (!zip::decompress(ConstByteSpan(data, size), *scratch, zip::Wrapper::Zlib, kTileBytes + 1)
        || scratch->size() != kTileBytes) {
        return false;
    }
    const u8* chunks = scratch->data();
    const u8* cells = chunks + kTileChunkCount;
    const u8* light = cells + kTileCells;
    // It came over the air, and the colours are looked up by it.
    for (usize i = 0; i < kTileCells; ++i) {
        if (cells[i] >= mcver::kBlockTableSize) {
            return false;
        }
    }
    for (usize i = 0; i < kTileChunkCount; ++i) {
        chunkOf(grid->chunks, tile, i) =
            chunks[i] != 0 ? DioramaChunk::Present : DioramaChunk::Absent;
    }
    usize at = 0;
    for (int y = 0; y < kDioramaHeight; ++y) {
        for (int i = 0; i < kTileColumns; ++i, ++at) {
            const usize cell = cellOf(tile, i, y);
            grid->cells[cell] = cells[at];
            const u8 level = u8(light[at >> 1] >> ((at & 1) * 4) & 0xF);
            u8& pair = grid->light[cell >> 1];
            const int shift = int(cell & 1) * 4;
            pair = u8((pair & ~(0xF << shift)) | level << shift);
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// PanoramaSource

struct PanoramaSource::Reading {
    PanoramaSource* self;
    PreviewWorker* worker;
    const PreviewJob* job;
    const DioramaGrid* grid;

    static bool keepGoing(void* context)
    {
        const Reading& r = *static_cast<const Reading*>(context);
        return r.worker->stillWanted(*r.job);
    }
    static void tileDone(void* context, int tileX, int tileZ)
    {
        const Reading& r = *static_cast<const Reading*>(context);
        r.post(tileZ * kDioramaTiles + tileX);
    }
    void post(int tile) const
    {
        PreviewResult result;
        result.kind = kKind;
        result.key = job->key;
        result.index = job->index;
        result.value[0] = tile;
        result.ok = packDioramaTile(*grid, tile, &self->scratch_, &result.bytes);
        worker->post(std::move(result));
    }
};

void PanoramaSource::start(io::FileSystem& fs, WorkerRole role, bool threaded)
{
    if (fs_ != nullptr) {
        return;
    }
    fs_ = &fs;
    worker_.start(&PanoramaSource::handle, this, role);
    if (!threaded) {
        worker_.stop();  // which leaves `runOne` working
    }
}

void PanoramaSource::stop()
{
    worker_.stop();
    fs_ = nullptr;
    worlds_.clear();
    rows_.clear();
    cursor_ = -1;
}

void PanoramaSource::setRows(const std::vector<PanoramaRow>& rows)
{
    rows_ = rows;
    for (const PanoramaRow& row : rows_) {
        const World* known = find(row.path);
        if (known != nullptr && known->stamp != row.stamp) {
            forget(row.path);
        }
    }
    dirty_ = true;
}

void PanoramaSource::setCursor(int row)
{
    if (row != cursor_) {
        cursor_ = row;
        dirty_ = true;
    }
}

void PanoramaSource::pause()
{
    if (cursor_ >= 0) {
        cursor_ = -1;
        dirty_ = false;
        worker_.setWanted(kKind, {});
    }
}

PanoramaSource::World* PanoramaSource::find(const std::string& path)
{
    for (auto& world : worlds_) {
        if (world->path == path) {
            return world.get();
        }
    }
    return nullptr;
}

const PanoramaSource::World* PanoramaSource::current() const
{
    if (cursor_ < 0 || usize(cursor_) >= rows_.size() || rows_[usize(cursor_)].path.empty()) {
        return nullptr;
    }
    for (const auto& world : worlds_) {
        if (world->path == rows_[usize(cursor_)].path) {
            return world.get();
        }
    }
    return nullptr;
}

u16 PanoramaSource::id() const
{
    const World* world = current();
    return world != nullptr ? world->id : u16(0);
}

const PackedTile* PanoramaSource::tiles() const
{
    const World* world = current();
    return world != nullptr ? world->tiles : nullptr;
}

void PanoramaSource::forget(const std::string& path)
{
    worker_.quiesce(path);
    // What it had already handed over is of the world as it was.
    collect();
    worlds_.erase(std::remove_if(worlds_.begin(), worlds_.end(),
                                 [&](const auto& world) { return world->path == path; }),
                  worlds_.end());
    dirty_ = true;
}

void PanoramaSource::want()
{
    int order[2 * kRadius + 1];
    const int count = cursor_ < 0 ? 0
                                  : wantedOrder(cursor_, int(rows_.size()), kRadius, order,
                                                2 * kRadius + 1);
    std::vector<PreviewJob> jobs;
    for (int i = count; i-- > 0;) {
        const PanoramaRow& row = rows_[usize(order[i])];
        if (row.path.empty()) {
            continue;
        }
        // To the back, the nearest last: the front is what gives way.
        auto at = std::find_if(worlds_.begin(), worlds_.end(),
                               [&](const auto& world) { return world->path == row.path; });
        std::unique_ptr<World> world;
        if (at != worlds_.end()) {
            world = std::move(*at);
            worlds_.erase(at);
        } else {
            world = std::make_unique<World>();
            world->path = row.path;
            world->stamp = row.stamp;
            nextId_ = nextId_ == 0xFFFF ? u16(1) : u16(nextId_ + 1);
            world->id = nextId_;
        }
        if (!world->complete) {
            PreviewJob job;
            job.kind = kKind;
            job.index = world->id;
            job.key = world->path;
            jobs.insert(jobs.begin(), std::move(job));
        }
        worlds_.push_back(std::move(world));
    }
    while (worlds_.size() > kKept) {
        worlds_.erase(worlds_.begin());
    }
    worker_.setWanted(kKind, std::move(jobs));
}

void PanoramaSource::collect()
{
    PreviewResult result;
    while (worker_.poll(&result)) {
        World* world = find(result.key);
        if (world == nullptr || i32(world->id) != result.index) {
            continue;
        }
        const int tile = result.value[0];
        if (tile < 0) {
            world->complete = result.ok;
            // One that was scrolled past and back to while its read was stopping
            // is asked for again.
            dirty_ = dirty_ || !result.ok;
        } else if (result.ok && tile < kPanoramaTiles) {
            world->tiles[tile] = std::make_shared<std::vector<u8>>(std::move(result.bytes));
        }
    }
}

void PanoramaSource::update()
{
    collect();
    if (dirty_) {
        dirty_ = false;
        want();
    }
}

void PanoramaSource::handle(void* self, PreviewWorker& worker, const PreviewJob& job)
{
    static_cast<PanoramaSource*>(self)->read(worker, job);
}

void PanoramaSource::read(PreviewWorker& worker, const PreviewJob& job)
{
    PreviewResult done;
    done.kind = kKind;
    done.key = job.key;
    done.index = job.index;
    done.value[0] = -1;

    world::WorldPeek peek(*fs_);
    auto grid = std::make_unique<DioramaGrid>();
    const Reading reading{this, &worker, &job, grid.get()};
    void* context = const_cast<Reading*>(&reading);
    if (!openDiorama(*fs_, job.key, &peek, grid.get())) {
        // Not a world this can read, and so the bare table.
        done.ok = true;
        worker.post(std::move(done));
        return;
    }
    int tileXs[kPanoramaTiles];
    int tileZs[kPanoramaTiles];
    dioramaTileOrder(tileXs, tileZs);
    // The middle one alone first, then the rest as one batch: see
    // `readDioramaTiles`.
    done.ok = readDioramaTiles(peek, tileXs, tileZs, 1, grid.get(), &Reading::keepGoing,
                               &Reading::tileDone, context)
              && readDioramaTiles(peek, tileXs + 1, tileZs + 1, kPanoramaTiles - 1, grid.get(),
                                  &Reading::keepGoing, &Reading::tileDone, context);
    worker.post(std::move(done));
}

}  // namespace mc::preview
