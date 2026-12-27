#include "core/util/memory_plan.hpp"

namespace mc {
namespace {

usize alignDown(usize bytes, usize unit)
{
    return bytes / unit * unit;
}

usize minOf(usize a, usize b)
{
    return a < b ? a : b;
}

usize maxOf(usize a, usize b)
{
    return a > b ? a : b;
}

}  // namespace

MemoryPlan planMemory(usize freeBytes, usize totalBytes, int meshDistance,
                      const MemoryLimits& limits)
{
    if (meshDistance < 1) {
        meshDistance = 1;
    }
    const usize safe = maxOf(limits.safeZone, totalBytes / 5);
    const usize usable = freeBytes > safe ? freeBytes - safe : 0;

    // The grid is one ring wider than the view (a section cannot be meshed until
    // its eight neighbours are in), the view is the diameter itself.
    // **Never narrower than the simulated area**: a1.1.2 ticks (and so holds) 19x19
    // chunks whatever the render distance, so the column budget and the cache are
    // sized for that even when fewer are drawn. The meshes still follow the view.
    const int heldDistance = meshDistance > kSimulationDistance ? meshDistance : kSimulationDistance;
    const usize side = usize(2 * heldDistance + 3);
    const usize columns = side * side;
    const usize viewColumns = usize(2 * meshDistance + 1) * usize(2 * meshDistance + 1);

    MemoryPlan plan;
    plan.usableBytes = usable;
    plan.servedColumns = int(safe / 2 / kColumnBytes);

    // The columns: the grid, a quarter of slack for the ones arriving while the
    // old ones leave. A ceiling for the streamer, never below a floor that holds
    // a render distance of eight.
    const usize columnNeed = columns * kColumnBytes + columns * kColumnBytes / 4;
    plan.columnBudgetBytes = maxOf(kMinColumnBudget, minOf(columnNeed * 2, usable / 2));
    plan.dirtyCacheBytes = maxOf(kMinDirtyCache, minOf(usize(32u << 20), usable / 16));

    // What is left for meshes (counted once for every copy the heap holds) and the
    // clean cache. Wanted: twice the view's meshes, and every column in the grid
    // retained.
    const usize spent = columnNeed + plan.dirtyCacheBytes;
    const usize remaining = usable > spent ? usable - spent : 0;
    usize meshWant = viewColumns * kMeshBytesPerColumn * 2;
    if (limits.maxMeshArena > 0) {
        meshWant = minOf(meshWant, limits.maxMeshArena);
    }
    const usize cacheWant = columns * kColumnBytes;
    const usize want = meshWant * usize(limits.meshCopies) + cacheWant;

    usize mesh = meshWant;
    usize cache = cacheWant;
    if (want > remaining) {
        // Scaled together, so neither starves the other.
        if (limits.meshCopies > 0) {
            mesh = usize(double(meshWant) * double(remaining) / double(want));
        }
        cache = usize(double(cacheWant) * double(remaining) / double(want));
    }
    plan.meshArenaBytes = alignDown(maxOf(limits.minMeshArena, mesh), 192u * 64u);
    plan.meshBudgetBytes = plan.meshArenaBytes - plan.meshArenaBytes / 8;
    plan.cleanCacheBytes = maxOf(kMinCleanCache, cache);
    return plan;
}

MemoryPlan planSeat(usize freeBytes, usize promisedBytes, int meshDistance)
{
    if (meshDistance < 1) {
        meshDistance = 1;
    }
    MemoryPlan plan;
    const usize taken = promisedBytes + kMinSafeZone;
    plan.usableBytes = freeBytes > taken ? freeBytes - taken : 0;

    const usize side = usize(2 * meshDistance + 3);
    const usize view = usize(2 * meshDistance + 1);
    const usize columnNeed = side * side * kColumnBytes;
    plan.columnBudgetBytes = columnNeed + columnNeed / 2;
    // The view and half of it again: enough to turn round in.
    const usize mesh = view * view * kMeshBytesPerColumn * 3 / 2;
    plan.meshArenaBytes = alignDown(maxOf(kMinSeatArena, mesh), 192u * 64u);
    plan.meshBudgetBytes = plan.meshArenaBytes - plan.meshArenaBytes / 8;
    if (plan.meshArenaBytes * 2 + plan.columnBudgetBytes > plan.usableBytes) {
        plan.meshArenaBytes = 0;
        plan.meshBudgetBytes = 0;
        plan.columnBudgetBytes = 0;
    }
    return plan;
}

int servedDistance(int servedColumns, int players)
{
    // The square they see and a ring round it: `net::WorldServer::viewCentres`.
    int distance = 1;
    while ((2 * (distance + 2) + 1) * (2 * (distance + 2) + 1) * players <= servedColumns) {
        ++distance;
    }
    return distance;
}

}  // namespace mc
