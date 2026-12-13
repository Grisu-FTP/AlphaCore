// What a map asks another console for. See map_fetch.hpp.

#include "core/map/map_fetch.hpp"

#include "core/util/math.hpp"

#include <algorithm>
#include <cstdlib>

namespace mc::map {

namespace {

// As many as a window can show, and some; past that everything is forgotten.
constexpr usize kMaxNothing = 4096;
// A settled window is looked through again this often, for what was pushed out of
// the store.
constexpr u32 kLookAgainMs = 1000;

i64 keyOf(i32 x, i32 z)
{
    return i64(u64(u32(x)) << 32 | u32(z));
}

bool sameWindow(const MapWindow& a, const MapWindow& b)
{
    return a.originBlockX == b.originBlockX && a.originBlockZ == b.originBlockZ
           && a.width == b.width && a.height == b.height && a.zoom == b.zoom;
}

}  // namespace

MapFetch::MapFetch()
{
    nothing_.reserve(kMaxNothing);
}

void MapFetch::reset()
{
    askedCount_ = 0;
    nothing_.clear();
    settled_ = false;
}

bool MapFetch::asked(i32 x, i32 z) const
{
    for (int i = 0; i < askedCount_; ++i) {
        if (asked_[i].at.x == x && asked_[i].at.z == z) {
            return true;
        }
    }
    return false;
}

bool MapFetch::nothingAt(i32 x, i32 z) const
{
    return std::binary_search(nothing_.begin(), nothing_.end(), keyOf(x, z));
}

void MapFetch::answered(ChunkAt at, bool found)
{
    for (int i = 0; i < askedCount_; ++i) {
        if (asked_[i].at.x == at.x && asked_[i].at.z == at.z) {
            asked_[i] = asked_[--askedCount_];
            break;
        }
    }
    if (found) {
        return;
    }
    if (nothing_.size() >= kMaxNothing) {
        nothing_.clear();
    }
    const i64 key = keyOf(at.x, at.z);
    const auto where = std::lower_bound(nothing_.begin(), nothing_.end(), key);
    if (where == nothing_.end() || *where != key) {
        nothing_.insert(where, key);
    }
}

int MapFetch::pick(const MapWindow& window, const MapStore& store,
                   bool (*coming)(void* ctx, i32 chunkX, i32 chunkZ), void* ctx, u32 nowMs,
                   ChunkAt* out)
{
    i32 minX = 0, minZ = 0, maxX = 0, maxZ = 0;
    windowChunkRange(window, &minX, &minZ, &maxX, &maxZ);
    // A store that cannot hold the window would be asking for ever.
    if (maxX < minX || maxZ < minZ
        || i64(maxX - minX + 1) * i64(maxZ - minZ + 1) > i64(store.capacity())) {
        return 0;
    }
    const i32 midX =
        floorDiv(window.originBlockX + mapWindowBlocks(window.width, window.zoom) / 2, kChunkPixels);
    const i32 midZ = floorDiv(
        window.originBlockZ + mapWindowBlocks(window.height, window.zoom) / 2, kChunkPixels);

    if (u32(nowMs - nothingMs_) >= kNothingMs
        || std::max(std::abs(midX - nothingFrom_.x), std::abs(midZ - nothingFrom_.z))
               >= kNothingChunks) {
        nothing_.clear();
        nothingMs_ = nowMs;
        nothingFrom_ = {midX, midZ};
        settled_ = false;
    }
    for (int i = 0; i < askedCount_;) {
        if (u32(nowMs - asked_[i].ms) >= kAnswerMs) {
            asked_[i] = asked_[--askedCount_];
            settled_ = false;
        } else {
            ++i;
        }
    }
    // In batches: the walk below is over the whole window.
    if (askedCount_ > kOutstanding / 2
        || (settled_ && sameWindow(window, settledAt_)
            && u32(nowMs - settledMs_) < kLookAgainMs)) {
        return 0;
    }

    int count = 0;
    const i32 reach = std::max(std::max(midX - minX, maxX - midX),
                               std::max(midZ - minZ, maxZ - midZ));
    for (i32 ring = 0; ring <= reach && askedCount_ < kOutstanding; ++ring) {
        for (i32 z = std::max(minZ, midZ - ring); z <= std::min(maxZ, midZ + ring); ++z) {
            const bool edge = z == midZ - ring || z == midZ + ring;
            // Inside the ring there are only its two sides.
            const i32 step = edge || ring == 0 ? 1 : 2 * ring;
            for (i32 x = midX - ring; x <= midX + ring && askedCount_ < kOutstanding; x += step) {
                if (x < minX || x > maxX || store.find(x, z) != nullptr || coming(ctx, x, z)
                    || nothingAt(x, z) || asked(x, z)) {
                    continue;
                }
                asked_[askedCount_++] = {{x, z}, nowMs};
                out[count++] = {x, z};
            }
        }
    }
    settled_ = count == 0;
    settledMs_ = nowMs;
    settledAt_ = window;
    return count;
}

}  // namespace mc::map
