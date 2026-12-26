// See preview_reader.hpp.

#include "core/preview/preview_reader.hpp"

#include "core/mesh/vertex.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/world/world_peek.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace mc::preview {

namespace {

PreviewResult resultFor(const PreviewJob& job)
{
    PreviewResult result;
    result.kind = job.kind;
    result.index = job.index;
    result.key = job.key;
    return result;
}

}  // namespace

struct PreviewReader::Pass {
    PreviewReader* self;
    const PreviewJob* job;
    DioramaGrid* grid;
    const DioramaColours* colours;
    u32 revision;
};

void PreviewReader::start(GridLimit limit)
{
    gridLimit_ = limit;
    // Not the drawing thread's core: it is drawing the menu this feeds.
    worker_.start(&PreviewReader::handleJob, this, WorkerRole::Generation);
}

void PreviewReader::stop()
{
    worker_.stop();
    grids_.clear();
    gridOrder_.clear();
}

void PreviewReader::setColours(std::shared_ptr<const DioramaColours> colours)
{
    std::lock_guard<std::mutex> guard(coloursLock_);
    colours_ = std::move(colours);
    ++coloursRevision_;
}

u32 PreviewReader::coloursRevision() const
{
    std::lock_guard<std::mutex> guard(coloursLock_);
    return coloursRevision_;
}

void PreviewReader::forget(const std::string& key)
{
    // **Quiesce first, and that is what makes touching `grids_` legal here.** It is the
    // worker's map everywhere else; after it there is no job about this world running or
    // queued, so the caller owns the entry for as long as it takes to erase it.
    worker_.quiesce(key);
    grids_.erase(key);
    gridOrder_.erase(std::remove(gridOrder_.begin(), gridOrder_.end(), key), gridOrder_.end());
}

bool PreviewReader::setRemote(const std::string& key, const PackedTile* tiles, int have)
{
    std::lock_guard<std::mutex> guard(remoteLock_);
    auto at = std::find_if(remotes_.begin(), remotes_.end(),
                           [&](const Remote& r) { return r.key == key; });
    if (at == remotes_.end()) {
        if (remotes_.size() == kRemotes) {
            remotes_.erase(remotes_.begin());
        }
        remotes_.emplace_back();
        at = remotes_.end() - 1;
        at->key = key;
    }
    if (at->have == have) {
        return false;
    }
    at->have = have;
    std::copy(tiles, tiles + kPanoramaTiles, at->tiles);
    return true;
}

int PreviewReader::remoteTiles(const std::string& key) const
{
    std::lock_guard<std::mutex> guard(remoteLock_);
    for (const Remote& remote : remotes_) {
        if (remote.key == key) {
            return remote.have;
        }
    }
    return 0;
}

void PreviewReader::clearRemotes()
{
    std::lock_guard<std::mutex> guard(remoteLock_);
    remotes_.clear();
}

void PreviewReader::handleJob(void* context, PreviewWorker&, const PreviewJob& job)
{
    PreviewReader& self = *static_cast<PreviewReader*>(context);
    switch (job.kind) {
    case kPreviewSkin:
        self.runSkinJob(job);
        break;
    case kPreviewPack:
        self.runPackJob(job);
        break;
    case kPreviewWorld:
        self.runWorldJob(job);
        break;
    default:
        break;
    }
}

void PreviewReader::runSkinJob(const PreviewJob& job)
{
    PreviewResult result = resultFor(job);
    const bool fromPack = job.key.compare(0, 10, "skin:pack:") == 0;
    result.ok = texture::decodePlayerSkinPage(fs_, job.path, fromPack, &result.bytes);
    worker_.post(std::move(result));
}

void PreviewReader::runPackJob(const PreviewJob& job)
{
    texture::AtlasImage image;
    PreviewResult result = resultFor(job);
    result.ok = texture::buildTerrainAtlas(fs_, job.path, &image) == texture::PackError::Ok
                && image.rgba.size() == texture::kAtlasBytes;
    if (result.ok) {
        result.bytes = std::move(image.rgba);
    }
    worker_.post(std::move(result));
}

bool PreviewReader::stillWanted(void* context)
{
    const Pass& pass = *static_cast<const Pass*>(context);
    return pass.self->worker_.stillWanted(*pass.job);
}

// `readDioramaTiles`' hand-over: meshes and posts the tile whose last chunk just landed,
// without waiting for the rest of the batch.
void PreviewReader::postReadyTile(void* context, int tileX, int tileZ)
{
    const Pass& pass = *static_cast<const Pass*>(context);
    // The tile, and any neighbour that has ground of its own: its walls along the shared
    // edge were standing against a table that is now terrain. A neighbour still unread is
    // bare table and has no mesh yet.
    constexpr int kSteps[5][2] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const auto& step : kSteps) {
        const int x = tileX + step[0], z = tileZ + step[1];
        if (x >= 0 && z >= 0 && x < kDioramaTiles && z < kDioramaTiles
            && pass.grid->tileRead(x, z)) {
            pass.self->postTile(pass, z * kDioramaTiles + x);
        }
    }
}

void PreviewReader::postTile(const Pass& pass, int tile)
{
    DioramaMesh mesh;
    buildDioramaTile(*pass.grid, tile % kDioramaTiles, tile / kDioramaTiles, *pass.colours,
                     &mesh);
    PreviewResult result = resultFor(*pass.job);
    result.ok = true;
    result.value[0] = tile;
    result.value[1] = i32(mesh.coloured.size());
    result.value[2] = i32(mesh.textured.size());
    result.value[3] = i32(pass.revision);
    for (int f = 0; f < mesh::kFaceCount; ++f) {
        result.value[4 + f] = i32(mesh.run[f]);
    }
    const usize colouredBytes = mesh.coloured.size() * sizeof(mesh::DetailVertex);
    const usize texturedBytes = mesh.textured.size() * sizeof(mesh::DetailVertex);
    result.bytes.resize(colouredBytes + texturedBytes);
    if (colouredBytes > 0) {
        std::memcpy(result.bytes.data(), mesh.coloured.data(), colouredBytes);
    }
    if (texturedBytes > 0) {
        std::memcpy(result.bytes.data() + colouredBytes, mesh.textured.data(), texturedBytes);
    }
    worker_.post(std::move(result));
}

void PreviewReader::postState(const Pass& pass, i32 state, int have)
{
    PreviewResult result = resultFor(*pass.job);
    result.ok = true;
    result.value[0] = state;
    result.value[1] = have;
    result.value[3] = i32(pass.revision);
    worker_.post(std::move(result));
}

std::unique_ptr<DioramaGrid>& PreviewReader::keepGrid(const std::string& key)
{
    // A grid is 1.8 MB, so far fewer are kept than there are worlds with a mesh. Dropping
    // one only costs the reads again if the cursor comes back to it.
    const usize limit = std::max<usize>(gridLimit_ != nullptr ? gridLimit_(gridOrder_.size()) : 1,
                                        1);
    gridOrder_.erase(std::remove(gridOrder_.begin(), gridOrder_.end(), key), gridOrder_.end());
    gridOrder_.push_back(key);
    while (gridOrder_.size() > limit) {
        grids_.erase(gridOrder_.front());
        gridOrder_.erase(gridOrder_.begin());
    }
    return grids_[key];
}

void PreviewReader::runWorldJob(const PreviewJob& job)
{
    std::shared_ptr<const DioramaColours> colours;
    Pass pass{this, &job, nullptr, nullptr, 0};
    {
        std::lock_guard<std::mutex> guard(coloursLock_);
        colours = colours_;
        pass.revision = coloursRevision_;
    }
    if (colours == nullptr) {
        return;
    }
    pass.colours = colours.get();

    std::unique_ptr<DioramaGrid>& grid = keepGrid(job.key);
    const bool fresh = grid == nullptr;
    if (fresh) {
        grid = std::make_unique<DioramaGrid>();
    }
    pass.grid = grid.get();
    if (job.path.empty()) {
        if (fresh) {
            grid->reset(0, 0);
        }
        runRemoteJob(pass);
        return;
    }
    world::WorldPeek peek(fs_);
    if (fresh) {
        openDiorama(fs_, job.path, &peek, grid.get());
    }

    // What is known already, straight away -- which for a world seen before is
    // everything. A grid with nothing in it yet is the bare table, which the draw already
    // has, so it is not worth a mesh.
    bool anyRead = false;
    for (int t = 0; t < kPanoramaTiles; ++t) {
        anyRead = anyRead || grid->tileRead(t % kDioramaTiles, t / kDioramaTiles);
    }
    for (int t = 0; anyRead && t < kPanoramaTiles; ++t) {
        // A world is opened from this screen, and opening it joins this worker.
        if (!stillWanted(&pass)) {
            return;
        }
        postTile(pass, t);
    }

    int tileXs[kPanoramaTiles];
    int tileZs[kPanoramaTiles];
    dioramaTileOrder(tileXs, tileZs);

    // **Two reads for nine tiles, not nine.** The centre alone first, so the table has
    // something on it as soon as the card can manage it, then the other eight as one
    // batch: what a batch saves is card operations, and eight tiles together coalesce
    // into far fewer reads than eight apart. Over a real packed world's 576 chunks: 576
    // reads a chunk at a time, 164 a tile at a time, 86 this way. The meshing does not
    // wait for the batch: each tile is handed over the moment its last chunk lands.
    constexpr int kPasses[2][2] = {{0, 1}, {1, kPanoramaTiles - 1}};
    for (const auto& part : kPasses) {
        bool owed = false;
        for (int i = part[0]; i < part[0] + part[1]; ++i) {
            owed = owed || !grid->tileRead(tileXs[i], tileZs[i]);
        }
        if (!owed) {
            continue;
        }
        if (!peek.isOpen() && !peek.open(job.path)) {
            std::fill(grid->chunks.begin(), grid->chunks.end(), DioramaChunk::Absent);
            break;
        }
        if (!readDioramaTiles(peek, &tileXs[part[0]], &tileZs[part[0]], part[1], grid.get(),
                              &PreviewReader::stillWanted, &PreviewReader::postReadyTile,
                              &pass)) {
            return;
        }
    }
    finishWorld(pass);
}

// **The same for the tiles another console sent**: those that have come and are not in
// the grid yet, and then the rest of the work once all of them are.
void PreviewReader::runRemoteJob(Pass& pass)
{
    Remote remote;
    {
        std::lock_guard<std::mutex> guard(remoteLock_);
        for (const Remote& r : remotes_) {
            if (r.key == pass.job->key) {
                remote = r;
            }
        }
    }
    int tileXs[kPanoramaTiles];
    int tileZs[kPanoramaTiles];
    dioramaTileOrder(tileXs, tileZs);
    int missing = 0;
    for (int i = 0; i < kPanoramaTiles; ++i) {
        const int tile = tileZs[i] * kDioramaTiles + tileXs[i];
        if (pass.grid->tileRead(tileXs[i], tileZs[i])) {
            continue;
        }
        if (remote.tiles[tile] == nullptr) {
            ++missing;
            continue;
        }
        if (!stillWanted(&pass)) {
            return;
        }
        const std::vector<u8>& bytes = *remote.tiles[tile];
        if (!unpackDioramaTile(bytes.data(), bytes.size(), tile, &unpackScratch_, pass.grid)) {
            // Nothing will make it better: its part of the table stays bare.
            for (int z = 0; z < map::kTileChunks; ++z) {
                for (int x = 0; x < map::kTileChunks; ++x) {
                    pass.grid->chunks[usize((tileZs[i] * map::kTileChunks + z) * kDioramaChunks
                                            + tileXs[i] * map::kTileChunks + x)] =
                        DioramaChunk::Absent;
                }
            }
        }
        openDioramaAir(pass.grid, DioramaOpen::Sky);
        postReadyTile(&pass, tileXs[i], tileZs[i]);
    }
    if (missing == 0) {
        finishWorld(pass);
    } else {
        postState(pass, kWorldPartly, remote.have);
    }
}

// The whole table is read: now the air is worth following sideways, which is what puts
// the underside on an overhang and the inside on a cave mouth. Every tile is meshed once
// more against it.
void PreviewReader::finishWorld(Pass& pass)
{
    if (!stillWanted(&pass)) {
        return;
    }
    openDioramaAir(pass.grid, DioramaOpen::Full);
    for (int t = 0; t < kPanoramaTiles; ++t) {
        if (!stillWanted(&pass)) {
            return;
        }
        postTile(pass, t);
    }
    postState(pass, kWorldDone, kPanoramaTiles);
}

}  // namespace mc::preview
