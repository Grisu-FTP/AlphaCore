#pragma once

// **The debug menu's rows over the world**, as text: where the player is, what
// is alive, and what the frame and the memory pools look like. A port draws the
// lines down its left edge and adds the ones only its console can answer (the
// processors' load). Nothing here runs unless its switch is on.

#include "core/play/camera.hpp"
#include "core/play/entities.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/memory_plan.hpp"
#include "core/util/types.hpp"

namespace mc::play::debug {

// Off at boot and never saved.
struct Options {
    bool coordinates = false;
    bool entities = false;
    bool performance = false;

    bool any() const { return coordinates || entities || performance; }
};

// Where the lines go. Fixed, so a frame that draws them allocates nothing.
class Lines {
public:
    static constexpr int kMax = 20;
    static constexpr int kLength = 96;

    // printf's, cut at `kLength`. A line past `kMax` is dropped.
    void add(const char* format, ...) __attribute__((format(printf, 2, 3)));
    void clear() { count_ = 0; }
    int count() const { return count_; }
    const char* operator[](int i) const { return line_[i]; }

private:
    char line_[kMax][kLength] = {};
    int count_ = 0;
};

void addCoordinates(Lines* out, const Camera& eye);
void addEntities(Lines* out, const EntityStats& live);
// `used` of `total` heap bytes; "n/a" for a total of zero.
void addHeap(Lines* out, usize used, usize total);
// The pools the heap is shared out into, each against its budget in `plan`, and
// what the visibility walk did this frame.
void addPools(Lines* out, const render::VboPool::Stats& meshes,
              const render::ChunkRenderer::FrameStats& walk,
              const render::WorldStreamer::Stats& world, const MemoryPlan& plan);

// Frames a second, counted over whole seconds of the clock it is handed.
class FrameRate {
public:
    // Once a frame. True on the frame a second closed and `fps` changed.
    bool frame(i64 nowNanos);
    // -1 until the first second has closed.
    float fps() const { return fps_; }
    void reset() { *this = FrameRate{}; }

private:
    i64 start_ = -1;
    int frames_ = 0;
    float fps_ = -1.0f;
};

}  // namespace mc::play::debug
