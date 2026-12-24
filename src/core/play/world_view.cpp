// See world_view.hpp.

#include "core/play/world_view.hpp"

namespace mc::play {

void WorldView::prepare(const MemoryPlan& plan, int distance, bool snowHidesFloor)
{
    sizeMeshes(plan.meshArenaBytes);
    chunks = std::make_unique<render::ChunkRenderer>();
    render::ChunkRendererConfig config;
    config.meshDistance = distance;
    config.budget = {0, plan.meshBudgetBytes};
    config.meshBudgetPerFrame = 16;
    chunks->reset(&meshes_, config);

    streamer = std::make_unique<render::WorldStreamer>();
    streamer->setSnowHidesFloor(snowHidesFloor, *chunks);
    streamer->setMemoryBudget(plan.columnBudgetBytes);
    columnBudget_ = plan.columnBudgetBytes;
    fog.reset();
}

void WorldView::refit(const MemoryPlan& plan, int distance)
{
    sizeMeshes(plan.meshArenaBytes);
    render::ChunkRendererConfig config = chunks->config();
    config.meshDistance = distance;
    config.budget = {0, plan.meshBudgetBytes};
    streamer->setMemoryBudget(plan.columnBudgetBytes);
    columnBudget_ = plan.columnBudgetBytes;
    // The renderer first, then the streamer -- see WorldStreamer::setMeshDistance.
    chunks->reset(&meshes_, config);
    streamer->setMeshDistance(distance, *chunks);
}

usize WorldView::reclaimable() const
{
    return meshBytesHeld() + (streamer != nullptr ? streamer->stats().blockBytes : 0);
}

usize WorldView::promised() const
{
    if (streamer == nullptr) {
        return 0;
    }
    const usize held = streamer->stats().blockBytes;
    return (columnBudget_ > held ? columnBudget_ - held : 0) + meshBytesPromised();
}

void WorldView::drop()
{
    streamer.reset();
    if (chunks != nullptr) {
        chunks->shutdown();
        chunks.reset();
    }
}

}  // namespace mc::play
