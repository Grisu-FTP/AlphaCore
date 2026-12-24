#pragma once

// **The part of a world one player sees**: the columns around them, the meshes made of
// those, and the memory both live in. The world itself is somebody else's to open and to
// close (`render::WorldStreamer`, open_world.hpp); this is what every way of opening one
// needs first, and what is left of it when it is over.
//
// Every player of a split screen has one of their own. It cannot be shared: the grid has
// one middle, and nobody could walk away from whoever that was.

#include "core/render/chunk_renderer.hpp"
#include "core/render/guest_fog.hpp"
#include "core/render/vbo_pool.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/memory_plan.hpp"
#include "core/util/types.hpp"

#include <memory>

namespace mc::play {

class WorldView {
public:
    // `meshes` is where the vertices go, and outlives the view's contents: a port that
    // keeps it in a class of its own calls `drop` before it goes.
    explicit WorldView(render::VboAllocator& meshes) : meshes_(meshes) {}
    virtual ~WorldView() = default;
    WorldView(const WorldView&) = delete;
    WorldView& operator=(const WorldView&) = delete;

    // An empty view `distance` chunks far, out of what `plan` has for it. The streamer is
    // there and not open yet.
    void prepare(const MemoryPlan& plan, int distance, bool snowHidesFloor);
    // Another distance for the world that is open. `plan(reclaimed)` is asked for once
    // the old meshes have been given back.
    template <typename Plan>
    void resize(int distance, Plan&& plan);
    // What the open world holds that a `resize` would give back.
    usize reclaimable() const;
    // What it was planned and has not taken from the heap yet.
    usize promised() const;
    // Everything goes. The streamer is closed by now, if it was ever open.
    void drop();

    std::unique_ptr<render::ChunkRenderer> chunks;
    std::unique_ptr<render::WorldStreamer> streamer;
    // The fog a world that arrives over a link is seen through, reset outside one.
    render::GuestFog fog;

protected:
    // **For a console whose meshes live in one arena of a fixed size**: make it this big
    // (nothing is allocated from it now), what it holds of the heap, and what it is still
    // going to take. One that takes each mesh from the heap has nothing to say.
    virtual void sizeMeshes(usize /*arenaBytes*/) {}
    virtual usize meshBytesHeld() const { return 0; }
    virtual usize meshBytesPromised() const { return 0; }

private:
    void refit(const MemoryPlan& plan, int distance);

    render::VboAllocator& meshes_;
    usize columnBudget_ = 0;
};

template <typename Plan>
void WorldView::resize(int distance, Plan&& plan)
{
    // The pool is emptied first, so its blocks go back to where they came from and what
    // the open world already holds counts as free again.
    const usize reclaim = reclaimable();
    chunks->shutdown();
    refit(plan(reclaim), distance);
}

}  // namespace mc::play
