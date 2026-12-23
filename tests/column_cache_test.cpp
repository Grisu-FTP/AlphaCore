// The few columns the tick and the relighter remember: that a wrong one is never
// answered, and that an absent one is asked for again.

#include "framework.hpp"

#include "core/tick/tick_world.hpp"
#include "core/world/column_cache.hpp"

#include <memory>

using namespace mc;
using world::ChunkColumn;
using world::ColumnCache;

TEST(a_column_cache_answers_only_for_the_chunk_it_was_given)
{
    ColumnCache cache;
    CHECK(cache.find(0, 0) == nullptr);

    ChunkColumn a(0, 0), b(-1, 0), c(0, -1), d(-1, -1), e(2, 0);
    cache.keep(0, 0, &a);
    cache.keep(-1, 0, &b);
    cache.keep(0, -1, &c);
    cache.keep(-1, -1, &d);
    CHECK(cache.find(0, 0) == &a);
    CHECK(cache.find(-1, 0) == &b);
    CHECK(cache.find(0, -1) == &c);
    CHECK(cache.find(-1, -1) == &d);

    // The same slot, another chunk.
    CHECK(cache.find(2, 0) == nullptr);
    cache.keep(2, 0, &e);
    CHECK(cache.find(2, 0) == &e);
    CHECK(cache.find(0, 0) == nullptr);

    // An absent one is not remembered and puts nothing out.
    cache.keep(0, 0, nullptr);
    CHECK(cache.find(2, 0) == &e);

    cache.clear();
    CHECK(cache.find(2, 0) == nullptr);
    CHECK(cache.find(-1, -1) == nullptr);
}

TEST(a_column_that_arrives_is_seen_by_the_tick_at_once)
{
    std::unique_ptr<ChunkColumn> held;
    tick::TickAccess access;
    access.ctx = &held;
    access.column = [](void* ctx, i32 x, i32 z) {
        return x == 0 && z == 0 ? static_cast<std::unique_ptr<ChunkColumn>*>(ctx)->get() : nullptr;
    };
    tick::TickWorld world(access, 1);
    CHECK_EQ(world.blockAt(3, 3, 3), block::kAir);
    CHECK(world.columnInWorld(3, 3) == nullptr);

    held = std::make_unique<ChunkColumn>(0, 0);
    held->setBlock(3, 3, 3, 1);
    CHECK_EQ(world.blockAt(3, 3, 3), block::BlockId(1));
    CHECK(world.columnInWorld(3, 3) == held.get());
}
