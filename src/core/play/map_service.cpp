// Answering the gamepads' maps. See map_service.hpp.

#include "core/play/map_service.hpp"

namespace mc::play {

void MapService::visit(void* ctx, i32 chunkX, i32 chunkZ, const world::ChunkColumn* column)
{
    auto* self = static_cast<MapService*>(ctx);
    for (Survey& s : self->surveys_) {
        if (s.state.load(std::memory_order_acquire) != State::Posted || s.at.x != chunkX
            || s.at.z != chunkZ) {
            continue;
        }
        s.found = column != nullptr;
        if (column != nullptr) {
            map::sampleChunk(*column, &s.sample);
        }
        s.state.store(State::Done, std::memory_order_release);
        return;
    }
}

bool MapService::survey(render::WorldStreamer& world, int pad, map::ChunkAt at)
{
    Survey* free = nullptr;
    for (Survey& s : surveys_) {
        if (s.state.load(std::memory_order_acquire) == State::Free) {
            free = &s;
        } else if (s.at.x == at.x && s.at.z == at.z) {
            s.pads = u8(s.pads | 1u << pad);  // another one wants it too
            return true;
        }
    }
    if (free == nullptr) {
        return false;
    }
    free->at = at;
    free->pads = u8(1u << pad);
    free->found = false;
    // Before the request: the answer may be there before it returns.
    free->state.store(State::Posted, std::memory_order_release);
    if (!world.surveyColumn(at.x, at.z)) {
        free->state.store(State::Free, std::memory_order_release);
        return false;
    }
    return true;
}

void MapService::pump(render::WorldStreamer& world, net::pad::ScreenHost& screens)
{
    if (!world.surveyAvailable()) {
        return;
    }
    if (!listening_) {
        world.setColumnSurveyor(&MapService::visit, this);
        listening_ = true;
    }
    constexpr int kPads = net::pad::ScreenHost::kMax;
    static_assert(kPads <= 8);
    for (Survey& s : surveys_) {
        if (s.state.load(std::memory_order_acquire) != State::Done) {
            continue;
        }
        for (int pad = 0; pad < kPads; ++pad) {
            if ((s.pads >> pad & 1u) != 0) {
                screens.sendMap(pad, s.at, s.found ? &s.sample : nullptr);
            }
        }
        s.state.store(State::Free, std::memory_order_release);
    }

    int left = kPerPump;
    turn_ = (turn_ + 1) % kPads;
    for (int i = 0; i < kPads; ++i) {
        const int pad = (turn_ + i) % kPads;
        while (const map::ChunkAt* asked = screens.mapAsk(pad)) {
            const map::ChunkAt at = *asked;
            // What is loaded is newer than what the card has.
            const world::ChunkColumn* column = world.columnBlockSerial(at.x, at.z) != 0
                                                   ? world.residentColumn(at.x, at.z)
                                                   : nullptr;
            if (column != nullptr) {
                if (left == 0) {
                    break;
                }
                --left;
                map::sampleChunk(*column, &scratch_);
                screens.sendMap(pad, at, &scratch_);
            } else if (!survey(world, pad, at)) {
                break;
            }
            screens.dropMapAsk(pad);
        }
    }
}

void MapService::worldClosed()
{
    for (Survey& s : surveys_) {
        s.state.store(State::Free, std::memory_order_release);
    }
    listening_ = false;
}

}  // namespace mc::play
