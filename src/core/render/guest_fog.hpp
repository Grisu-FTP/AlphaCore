#pragma once

// **A guest's fog ends where the ground it has been sent does.** A host sends
// columns nearest first, as fast as its link allows, so on a guest the fog
// follows the largest complete ring (`WorldStreamer::completeRadius`) instead of
// the render distance: it opens as columns arrive and closes in when the player
// outruns them. Eased, because the ring grows by whole chunks.

namespace mc::render {

class GuestFog {
public:
    // Once a frame. `limit` is as far as ground can come: the render distance or
    // the server's own reach, whichever is less. `complete` is the ring that is
    // whole, -1 for none. Returns the fog's end in chunks.
    //
    // A ring's meshes need the ring beyond it, so the fog stops one short,
    // unless the ring is as far as anything is sent at all.
    float step(int limit, int complete, float dt)
    {
        const int reach = complete - 1 > kLeast ? complete - 1 : kLeast;
        const float target = float(complete >= limit ? limit : (reach < limit ? reach : limit));
        if (chunks_ <= 0.0f) {
            chunks_ = target;  // a world just opened: no fade from nothing
            return chunks_;
        }
        // Chunks a second for each chunk of the gap; closing in is the urgent one.
        const float rate = dt * (target > chunks_ ? 1.5f : 4.0f);
        chunks_ += (target - chunks_) * (rate < 1.0f ? rate : 1.0f);
        return chunks_;
    }

    void reset() { chunks_ = 0.0f; }

private:
    static constexpr int kLeast = 2;  // never closer than this, even with nothing sent
    float chunks_ = 0.0f;
};

}  // namespace mc::render
