#pragma once

// The last few columns somebody looked up, by chunk coordinate.
//
// Four of them, one for each parity of x and z, so the two-by-two of chunks
// around any corner fits: a light flood or a fluid on a chunk border goes back
// and forth across it, and one remembered column was replaced on every step.
//
// **Raw pointers into whatever owns the columns.** Anything that frees, moves
// or replaces one has to `clear()` this first. A column that is not there is
// never remembered, so one that arrives is seen at once.

#include "core/util/types.hpp"
#include "core/world/chunk.hpp"

namespace mc::world {

class ColumnCache {
public:
    // Null when it is not remembered, which says nothing about whether it exists.
    ChunkColumn* find(i32 chunkX, i32 chunkZ) const
    {
        const Entry& e = entries_[slotOf(chunkX, chunkZ)];
        return e.chunkX == chunkX && e.chunkZ == chunkZ ? e.column : nullptr;
    }

    void keep(i32 chunkX, i32 chunkZ, ChunkColumn* column)
    {
        if (column != nullptr) {
            entries_[slotOf(chunkX, chunkZ)] = Entry{column, chunkX, chunkZ};
        }
    }

    void clear()
    {
        for (Entry& e : entries_) {
            e.column = nullptr;
        }
    }

private:
    struct Entry {
        ChunkColumn* column = nullptr;
        i32 chunkX = 0;
        i32 chunkZ = 0;
    };

    static unsigned slotOf(i32 chunkX, i32 chunkZ)
    {
        return (unsigned(chunkX) & 1u) | ((unsigned(chunkZ) & 1u) << 1);
    }

    Entry entries_[4];
};

}  // namespace mc::world
