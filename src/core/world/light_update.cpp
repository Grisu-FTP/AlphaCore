#include "core/world/light_update.hpp"

#include "core/world/lighting.hpp"

namespace mc::world {
namespace {

// The six faces, as offsets. Order does not matter here the way it does for
// neighbour notification -- light is a fixed point and reaching it in a
// different order reaches the same numbers.
constexpr int kDx[6] = {-1, 1, 0, 0, 0, 0};
constexpr int kDy[6] = {0, 0, -1, 1, 0, 0};
constexpr int kDz[6] = {0, 0, 0, 0, -1, 1};

// `Section::index` taken apart: four bits each of x, z and y, from the top. A
// step along an axis adds or takes that axis's one, and off the end of a
// section it wraps to the far side of the next.
constexpr int kLocal = Section::kSize - 1;
constexpr int kAxisShift[3] = {8, 0, 4};  // x, y, z
static_assert(Section::kSize == 16 && Section::index(1, 0, 0) == 1 << kAxisShift[0]
                  && Section::index(0, 1, 0) == 1 << kAxisShift[1]
                  && Section::index(0, 0, 1) == 1 << kAxisShift[2],
              "the steps below are Section::index's own layout");

int localOf(i32 v) { return int(v & 15); }

}  // namespace

LightUpdater::LightUpdater(LightAccess access) : access_(access)
{
    for (int k = 0; k < 2; ++k) {
        remove_[k].reserve();
        add_[k].reserve();
    }
}

ChunkColumn* LightUpdater::columnAt(i32 chunkX, i32 chunkZ)
{
    if (ChunkColumn* held = columns_.find(chunkX, chunkZ)) return held;
    if (access_.column == nullptr) return nullptr;
    ChunkColumn* column = access_.column(access_.ctx, chunkX, chunkZ);
    columns_.keep(chunkX, chunkZ, column);
    return column;
}

LightUpdater::Spot LightUpdater::spotAt(i32 x, int y, i32 z)
{
    Spot at;
    at.x = x;
    at.y = y;
    at.z = z;
    if (y < 0 || y >= kHeight) return at;
    at.column = columnAt(x >> 4, z >> 4);
    if (at.column == nullptr) return at;
    at.section = &at.column->section(y >> 4);
    at.index = Section::index(localOf(x), y & kLocal, localOf(z));
    return at;
}

LightUpdater::Spot LightUpdater::beside(const Spot& from, int d)
{
    const int shift = kAxisShift[d >> 1];
    const int along = (from.index >> shift) & kLocal;
    // Off this section's edge, which one step in sixteen is.
    if (along == ((d & 1) != 0 ? kLocal : 0)) {
        return spotAt(from.x + kDx[d], from.y + kDy[d], from.z + kDz[d]);
    }
    Spot at = from;
    at.index += (d & 1) != 0 ? 1 << shift : -(1 << shift);
    at.x += kDx[d];
    at.y += kDy[d];
    at.z += kDz[d];
    return at;
}

void LightUpdater::setLightAt(Kind kind, const Spot& at, u8 value)
{
    NibbleArray& light = plane(kind, *at.section);
    if (light.get(at.index) == value) return;
    light.set(at.index, value);
    ++stats_.cellsSettled;
    noteSectionLit(at.x, at.y, at.z);
}

u8 LightUpdater::sourceAt(Kind kind, const Spot& at)
{
    if (kind == Kind::Block) {
        return emittedLight(at.section->block(at.index));
    }

    // Sky: everything at or above the height map sees the sky and is 15. The
    // height map is the one piece of derived state a tick already maintains --
    // `TickWorld::refreshHeight` moves it on every write -- so this needs no
    // separate notion of what changed.
    const int lx = at.index >> kAxisShift[0];
    const int lz = (at.index >> kAxisShift[2]) & kLocal;
    if (at.y >= int(at.column->heightMap[usize(lz * 16 + lx)])) return 15;

    // The floor and the ceiling are sky sources too: outside the world
    // vertically, `getSavedLightValue` answers with the light type's default,
    // which is 15 for the sky. The cell at y = 127 sees that from above and the
    // cell at y = 0 sees it from below, whether or not either can see the
    // actual sky. Transcribed from LightEngine::seedSky.
    if (at.y == kHeight - 1 || at.y == 0) {
        const u8 opacity = clampedOpacity(at.section->block(at.index));
        return opacity >= 15 ? u8(0) : u8(15 - opacity);
    }
    return 0;
}

void LightUpdater::push(Queue* queue, i32 x, int y, i32 z, u8 level)
{
    if (y < 0 || y >= kHeight) return;
    if (!queue->push(Cell{x, z, i16(y), level})) {
        ++stats_.dropped;
    }
}

void LightUpdater::noteSectionLit(i32 x, int y, i32 z)
{
    const auto isAt = [&](usize i, i32 chunkX, i32 chunkZ, int sectionY) {
        const LitSection& s = litSections_[i];
        return s.chunkX == chunkX && s.chunkZ == chunkZ && s.sectionY == sectionY;
    };
    // Returns where the section sits in the list; the count for one outside the
    // world, which is nowhere.
    const auto note = [&](i32 chunkX, i32 chunkZ, int sectionY) -> usize {
        if (sectionY < 0 || sectionY * Section::kSize >= kHeight) return litSectionCount_;
        for (usize i = 0; i < litSectionCount_; ++i) {
            if (isAt(i, chunkX, chunkZ, sectionY)) return i;
        }
        if (litSectionCount_ == kLitSectionCapacity) {
            // Full: report what is held and start again. Reporting twice is a
            // wasted remesh, which is far cheaper than not reporting at all.
            flushLitSections();
        }
        litSections_[litSectionCount_] = LitSection{chunkX, chunkZ, i16(sectionY)};
        return litSectionCount_++;
    };

    const i32 chunkX = x >> 4;
    const i32 chunkZ = z >> 4;
    const int sectionY = y >> 4;
    // Only the cell's own section is remembered. The neighbours noted below
    // would take its place at every section edge, and the next cell is far more
    // likely to be on this side of it.
    if (lastLit_ >= litSectionCount_ || !isAt(lastLit_, chunkX, chunkZ, sectionY)) {
        lastLit_ = note(chunkX, chunkZ, sectionY);
    }

    // **A cell on a section's edge is also read by the neighbour's faces.** The
    // mesher lights a face from the cell it looks into, which for the outermost
    // faces lives in the next section over. Remeshing only the owner left those
    // strips of faces at their old light after a torch reached across the
    // border: dark lines along section and chunk edges.
    const int lx = localOf(x);
    const int lz = localOf(z);
    const int ly = y & kLocal;
    if (lx == 0) note(chunkX - 1, chunkZ, sectionY);
    if (lx == 15) note(chunkX + 1, chunkZ, sectionY);
    if (lz == 0) note(chunkX, chunkZ - 1, sectionY);
    if (lz == 15) note(chunkX, chunkZ + 1, sectionY);
    if (ly == 0) note(chunkX, chunkZ, sectionY - 1);
    if (ly == Section::kSize - 1) note(chunkX, chunkZ, sectionY + 1);
}

void LightUpdater::flushLitSections()
{
    if (access_.sectionLit != nullptr) {
        for (usize i = 0; i < litSectionCount_; ++i) {
            const LitSection& s = litSections_[i];
            access_.sectionLit(access_.ctx, s.chunkX, int(s.sectionY), s.chunkZ);
        }
    }
    litSectionCount_ = 0;
}

void LightUpdater::blockChanged(i32 x, int y, i32 z)
{
    if (y < 0 || y >= kHeight) return;
    ++stats_.edits;

    // The grid may have moved since the last call; nothing here holds a column
    // pointer across a frame, but the cache does across a call.
    invalidateColumnCache();
    const Spot at = spotAt(x, y, z);
    if (at.column == nullptr) return;

    for (int k = 0; k < 2; ++k) {
        const Kind kind = k == 0 ? Kind::Sky : Kind::Block;

        const u8 held = lightAt(kind, at);
        // What the cell holds up by itself: the block's own emission, or 15
        // where the height map says it sees the sky.
        const u8 source = sourceAt(kind, at);

        if (source >= held) {
            // **Nothing to take back**, and checking this first is not an
            // optimisation so much as the difference between working and not.
            // Placing any block in open air leaves it a sky source at 15, which
            // is what it already held -- and seeding a removal at 15 anyway
            // would zero the entire sky-lit region around it and then refill it
            // from the same value. The commonest edit in the game would have
            // been the most expensive one.
            if (source > held) {
                setLightAt(kind, at, source);
            }
            // Still worth propagating: the block's opacity may have changed
            // even where its own light did not, so what passes *through* here
            // is different.
            if (source > 0) {
                push(&add_[k], at, source);
            }
        } else {
            // **Take the cell's light away and let it be rebuilt.** Seeding the
            // removal with what it held is what makes the addition afterwards
            // correct: the removal walk finds exactly the cells that were lit
            // *through* here, and every cell it meets that is bright enough to
            // have been lit from somewhere else becomes an addition source.
            push(&remove_[k], at, held);
            setLightAt(kind, at, 0);

            // The block that replaced it may still be a source in its own right,
            // just a dimmer one.
            if (source > 0) {
                setLightAt(kind, at, source);
                push(&add_[k], at, source);
            }
        }

        // And its neighbours may light it: the block that was here may have
        // been opaque and may not be now.
        for (int d = 0; d < 6; ++d) {
            const Spot next = beside(at, d);
            const u8 neighbour = lightAt(kind, next);
            if (neighbour > 0) {
                push(&add_[k], next, neighbour);
            }
        }
    }

    // **Sky exposure is a column, not a cell.** Placing a block under open sky
    // darkens everything below it and removing one lets the sky all the way
    // down, and either can move the height map by many cells at once. Comparing
    // the stored value against what the height map now says, over the whole
    // column, catches every one of those in 128 cheap reads and needs no record
    // of what the height map used to be.
    //
    // **Most of those reads are a section at a time.** A section with one sky
    // value throughout has nothing to find when it lies wholly on one side of
    // the height map and holds what that side expects: 15 above, anything but
    // 15 below. That is the open sky over the terrain and the rock under it.
    // One that holds many is read as the eight bytes its sixteen cells are.
    ChunkColumn* const column = at.column;
    const int lx = localOf(x);
    const int lz = localOf(z);
    const int height = int(column->heightMap[usize(lz * 16 + lx)]);

    for (int base = 0; base < kHeight; base += Section::kSize) {
        const NibbleArray& sky = column->section(base >> 4).skyLight();
        const bool allAbove = base >= height;
        const bool allBelow = base + Section::kSize <= height;
        if (sky.isUniform()) {
            if (sky.uniformValue() == 15 ? allAbove : allBelow) continue;
        } else if (allAbove || allBelow) {
            const u8* const cells = sky.bytes() + (Section::index(lx, 0, lz) >> 1);
            bool settled = true;
            for (int i = 0; i < Section::kSize / 2; ++i) {
                const u8 pair = cells[i];
                settled = settled
                          && (allAbove ? pair == 0xFF
                                       : (pair & 0x0F) != 0x0F && (pair & 0xF0) != 0xF0);
            }
            if (settled) continue;
        }

        for (int cy = base; cy < base + Section::kSize; ++cy) {
            const u8 stored = column->skyLight(lx, cy, lz);
            if (cy >= height) {
                // Sees the sky and is not 15: newly exposed.
                if (stored != 15) {
                    column->setSkyLight(lx, cy, lz, 15);
                    ++stats_.cellsSettled;
                    noteSectionLit(x, cy, z);
                    push(&add_[int(Kind::Sky)], x, cy, z, 15);
                }
            } else if (stored == 15) {
                // Was exposed and is not any more. Whatever it was feeding has to
                // be taken back before it can be refilled from a real source.
                column->setSkyLight(lx, cy, lz, 0);
                ++stats_.cellsSettled;
                noteSectionLit(x, cy, z);
                push(&remove_[int(Kind::Sky)], x, cy, z, 15);
            }
        }
    }
}

bool LightUpdater::stepRemoval(Kind kind)
{
    Queue& queue = remove_[int(kind)];
    if (queue.empty()) return false;

    const Cell cell = queue.pop();
    ++stats_.cellsVisited;

    const Spot at = spotAt(cell.x, int(cell.y), cell.z);
    for (int d = 0; d < 6; ++d) {
        // From a cell whose own column has gone there is no section to step in,
        // and its neighbours are looked up from nothing.
        const Spot next = at.column != nullptr
                              ? beside(at, d)
                              : spotAt(at.x + kDx[d], at.y + kDy[d], at.z + kDz[d]);
        const u8 neighbour = lightAt(kind, next);
        if (neighbour == 0) continue;

        if (neighbour < cell.level) {
            // Dimmer than what was here, so it was lit through this cell -- but
            // only if it is not holding that value of its own accord. A lava
            // block beside a lava block is not lit by its neighbour.
            const u8 source = sourceAt(kind, next);
            if (source >= neighbour) {
                push(&add_[int(kind)], next, neighbour);
                continue;
            }
            setLightAt(kind, next, 0);
            push(&remove_[int(kind)], next, neighbour);
        } else {
            // As bright or brighter, so it has another supply and will refill
            // whatever the removal empties.
            push(&add_[int(kind)], next, neighbour);
        }
    }
    return true;
}

bool LightUpdater::stepAddition(Kind kind)
{
    Queue& queue = add_[int(kind)];
    if (queue.empty()) return false;

    const Cell cell = queue.pop();
    ++stats_.cellsVisited;

    // The queued level is what the cell held when it was queued; it may have
    // been raised or emptied since, so the current value is what propagates.
    const Spot at = spotAt(cell.x, int(cell.y), cell.z);
    const int level = int(lightAt(kind, at));
    if (level <= 1) return true;

    for (int d = 0; d < 6; ++d) {
        const Spot next = beside(at, d);
        if (next.column == nullptr) continue;

        // **The light before the opacity**: a block takes at least one level off,
        // so a neighbour this bright already is one nothing here can raise, and
        // in a lit room most of them are.
        const int held = int(lightAt(kind, next));
        if (held >= level - 1) continue;
        const int value = level - int(clampedOpacity(next.section->block(next.index)));
        if (value <= held) continue;

        setLightAt(kind, next, u8(value));
        push(&add_[int(kind)], next, u8(value));
    }
    return true;
}

u32 LightUpdater::drain(u32 budget)
{
    if (budget == 0) return 0;

    // The grid can have moved between frames, so no column pointer survives
    // into a drain.
    invalidateColumnCache();

    u32 done = 0;
    while (done < budget) {
        // **Removals before additions, and sky before block, but only within a
        // type.** A cell zeroed by a removal must not be refilled from a
        // neighbour that is itself about to be zeroed, so a type's removal
        // queue has to empty before its addition queue is touched. The two
        // types are independent and their order between each other does not
        // matter.
        bool worked = false;
        for (int k = 0; k < 2 && done < budget; ++k) {
            const Kind kind = k == 0 ? Kind::Sky : Kind::Block;
            if (!remove_[k].empty()) {
                while (done < budget && stepRemoval(kind)) {
                    ++done;
                }
                worked = true;
                continue;
            }
            if (!add_[k].empty()) {
                while (done < budget && stepAddition(kind)) {
                    ++done;
                }
                worked = true;
            }
        }
        if (!worked) break;
    }

    flushLitSections();
    return done;
}

bool LightUpdater::idle() const
{
    for (int k = 0; k < 2; ++k) {
        if (!remove_[k].empty() || !add_[k].empty()) return false;
    }
    return true;
}

usize LightUpdater::pending() const
{
    usize total = 0;
    for (int k = 0; k < 2; ++k) {
        total += remove_[k].size() + add_[k].size();
    }
    return total;
}

void LightUpdater::reset()
{
    for (int k = 0; k < 2; ++k) {
        remove_[k].clear();
        add_[k].clear();
    }
    litSectionCount_ = 0;
    lastLit_ = 0;
    invalidateColumnCache();
}

}  // namespace mc::world
