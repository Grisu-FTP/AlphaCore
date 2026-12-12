// The debug rows' text -- see debug_overlay.hpp.

#include "core/play/debug_overlay.hpp"

#include <cstdarg>
#include <cstdio>

namespace mc::play::debug {

namespace {

constexpr double kMb = 1.0 / (1024.0 * 1024.0);

}  // namespace

void Lines::add(const char* format, ...)
{
    if (count_ >= kMax) {
        return;
    }
    va_list args;
    va_start(args, format);
    std::vsnprintf(line_[count_], kLength, format, args);
    va_end(args);
    ++count_;
}

void addCoordinates(Lines* out, const Camera& eye)
{
    out->add("XYZ: %.2f / %.2f / %.2f", eye.x, eye.y, eye.z);
}

void addEntities(Lines* out, const EntityStats& live)
{
    // Two lines: in one it ran off the right of a 427-pixel screen.
    out->add("Entities: %d, %d particles",
             live.animals + live.monsters + live.drops + live.vehicles, live.particles);
    out->add("  %d animals, %d monsters, %d drops, %d vehicles", live.animals, live.monsters,
             live.drops, live.vehicles);
}

void addHeap(Lines* out, usize used, usize total)
{
    if (total == 0) {
        out->add("RAM: n/a");
        return;
    }
    out->add("RAM (heap): %u / %u MB (%u%%)", unsigned(used >> 20), unsigned(total >> 20),
             unsigned(u64(used) * 100 / total));
}

void addPools(Lines* out, const render::VboPool::Stats& meshes,
              const render::ChunkRenderer::FrameStats& walk,
              const render::WorldStreamer::Stats& world, const MemoryPlan& plan)
{
    out->add("  Meshes: %.1f used, %.1f held / %.1f MB budget (%d sections)",
             double(meshes.resident) * kMb, double(meshes.reserved) * kMb,
             double(plan.meshBudgetBytes) * kMb, meshes.residents);
    out->add("  Walk: %d reached, %d frustum, %d horizon, %d drawn", walk.sectionsVisited,
             walk.rejectedByFrustum, walk.rejectedByHorizon, walk.drawn);
    out->add("  Columns: %.1f / %.1f MB (%d resident)", double(world.blockBytes) * kMb,
             double(plan.columnBudgetBytes) * kMb, world.columnsResident);
    out->add("  Chunk cache: clean %.1f / %.1f MB, dirty %.1f / %.1f MB",
             double(world.io.cleanBytes) * kMb, double(plan.cleanCacheBytes) * kMb,
             double(world.io.dirtyBytes) * kMb, double(world.io.dirtyCapBytes) * kMb);
}

bool FrameRate::frame(i64 nowNanos)
{
    if (start_ < 0) {
        start_ = nowNanos;
        return false;
    }
    ++frames_;
    const i64 elapsed = nowNanos - start_;
    if (elapsed < 1000000000) {
        return false;
    }
    // Over the time that really passed, not a nominal second.
    fps_ = float(double(frames_) * 1e9 / double(elapsed));
    start_ = nowNanos;
    frames_ = 0;
    return true;
}

}  // namespace mc::play::debug
