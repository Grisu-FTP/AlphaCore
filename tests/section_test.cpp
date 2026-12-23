#include "framework.hpp"

#include "core/block/registry.hpp"
#include "core/world/chunk.hpp"
#include "core/world/nibble_array.hpp"
#include "core/world/section.hpp"

#include <vector>

using namespace mc;
using world::BlockId;
using world::ChunkColumn;
using world::NibbleArray;
using world::Section;
using world::SectionEncoding;

namespace {

// A fixed LCG, so a failure is reproducible and a passing run means something.
struct Lcg {
    u32 state;
    u32 next()
    {
        state = state * 1103515245u + 12345u;
        return state >> 8;
    }
};

}  // namespace

TEST(section_index_is_y_fastest)
{
    // The order is not arbitrary: it matches the Alpha column arrays, which is
    // what makes a section's slice of a column 256 contiguous runs.
    CHECK_EQ(Section::index(0, 0, 0), 0);
    CHECK_EQ(Section::index(0, 1, 0), 1);
    CHECK_EQ(Section::index(0, 0, 1), Section::kSize);
    CHECK_EQ(Section::index(1, 0, 0), Section::kSize * Section::kSize);
    CHECK_EQ(Section::index(15, 15, 15), Section::kVolume - 1);
}

TEST(default_section_is_uniform_air_and_costs_nothing)
{
    Section s;
    CHECK(s.isUniformAir());
    CHECK(s.encoding() == SectionEncoding::Uniform);
    CHECK_EQ(s.memoryUsage(), usize(0));
    CHECK_EQ(s.block(0, 0, 0), BlockId(0));
    CHECK_EQ(s.block(Section::kVolume - 1), BlockId(0));

    // Writing the value it already holds must not allocate: relighting and
    // worldgen both rewrite whole sections with values already in place.
    s.setBlock(5, 0);
    s.data().set(5, 0);
    s.skyLight().set(5, 0);
    CHECK(s.isUniform());
    CHECK_EQ(s.memoryUsage(), usize(0));
}

TEST(set_block_promotes_through_every_encoding)
{
    Section s;

    s.setBlock(0, 1);
    CHECK(s.encoding() == SectionEncoding::Palette4);
    CHECK_EQ(s.block(0), BlockId(1));
    CHECK_EQ(s.block(1), BlockId(0));

    // The palette already holds air, so 15 more ids fill it. 16 entries fit in
    // nibbles; the 17th must widen the index array.
    for (int i = 0; i < 15; ++i) {
        s.setBlock(i, BlockId(i + 1));
    }
    CHECK(s.encoding() == SectionEncoding::Palette4);
    s.setBlock(15, 100);
    CHECK(s.encoding() == SectionEncoding::Palette8);

    for (int i = 0; i < 15; ++i) {
        CHECK_EQ(s.block(i), BlockId(i + 1));
    }
    CHECK_EQ(s.block(15), BlockId(100));
    CHECK_EQ(s.block(16), BlockId(0));
}

TEST(palette_overflow_escapes_to_direct_storage)
{
    // 16-bit ids are the reason this path exists: no palette can hold more than
    // 256 entries, and correctness must not depend on the palette fitting.
    Section s;
    for (int i = 0; i < 300; ++i) {
        s.setBlock(i, BlockId(i + 1));
    }
    CHECK(s.encoding() == SectionEncoding::Direct16);
    for (int i = 0; i < 300; ++i) {
        CHECK_EQ(s.block(i), BlockId(i + 1));
    }
    CHECK_EQ(s.block(300), BlockId(0));
    CHECK_EQ(s.maxBlockId(), BlockId(300));
}

TEST(assign_blocks_picks_the_tightest_encoding)
{
    std::vector<u8> flat(Section::kVolume, 0);

    Section s;
    CHECK(s.assignBlocks(flat));
    CHECK(s.encoding() == SectionEncoding::Uniform);
    CHECK_EQ(s.memoryUsage(), usize(0));

    // A stone section with a few ores: still nibble-indexed.
    for (int i = 0; i < Section::kVolume; ++i) {
        flat[i] = u8(1 + (i % 4));
    }
    CHECK(s.assignBlocks(flat));
    CHECK(s.encoding() == SectionEncoding::Palette4);

    for (int i = 0; i < Section::kVolume; ++i) {
        flat[i] = u8(i % 40);
    }
    CHECK(s.assignBlocks(flat));
    CHECK(s.encoding() == SectionEncoding::Palette8);

    // Wrong length is a caller error the loader must catch, not clamp.
    std::vector<u8> shortFlat(Section::kVolume - 1, 0);
    CHECK(!s.assignBlocks(shortFlat));
}

TEST(assign_and_write_blocks_round_trip)
{
    Lcg rng{12345};
    std::vector<u8> flat(Section::kVolume);
    for (int i = 0; i < Section::kVolume; ++i) {
        flat[i] = u8(rng.next() % 50);
    }

    Section s;
    CHECK(s.assignBlocks(flat));
    for (int i = 0; i < Section::kVolume; ++i) {
        CHECK_EQ(s.block(i), BlockId(flat[i]));
    }

    std::vector<u8> back(Section::kVolume, 0xFF);
    s.writeBlocks(back.data());
    CHECK(back == flat);
}

TEST(compact_drops_an_encoding_that_is_no_longer_needed)
{
    Section s;
    for (int i = 0; i < 300; ++i) {
        s.setBlock(i, BlockId(i + 1));
    }
    CHECK(s.encoding() == SectionEncoding::Direct16);

    // Mining a section out leaves it in the widest encoding it ever reached;
    // compact is what gives the memory back.
    for (int i = 0; i < Section::kVolume; ++i) {
        s.setBlock(i, 0);
    }
    CHECK(s.encoding() == SectionEncoding::Direct16);
    s.compact();
    CHECK(s.encoding() == SectionEncoding::Uniform);
    CHECK(s.isUniformAir());
    CHECK_EQ(s.memoryUsage(), usize(0));

    // And it preserves contents on the way down.
    for (int i = 0; i < Section::kVolume; ++i) {
        s.setBlock(i, BlockId(1 + (i % 3)));
    }
    s.compact();
    CHECK(s.encoding() == SectionEncoding::Palette4);
    for (int i = 0; i < Section::kVolume; ++i) {
        CHECK_EQ(s.block(i), BlockId(1 + (i % 3)));
    }
}

TEST(clone_is_a_deep_copy)
{
    Section s;
    s.setBlock(7, 42);
    s.data().set(7, 9);
    s.skyLight().set(7, 15);

    Section copy = s.clone();
    s.setBlock(7, 1);
    s.data().set(7, 0);

    CHECK_EQ(copy.block(7), BlockId(42));
    CHECK_EQ(copy.data().get(7), u8(9));
    CHECK_EQ(copy.skyLight().get(7), u8(15));
}

TEST(nibble_array_stays_uniform_until_a_value_differs)
{
    NibbleArray plane(15);
    CHECK(plane.isUniform());
    CHECK_EQ(plane.get(0), u8(15));
    CHECK_EQ(plane.get(NibbleArray::kCount - 1), u8(15));
    CHECK_EQ(plane.memoryUsage(), usize(0));

    plane.set(100, 15);
    CHECK(plane.isUniform());

    plane.set(100, 4);
    CHECK(!plane.isUniform());
    CHECK_EQ(plane.get(100), u8(4));
    CHECK_EQ(plane.get(99), u8(15));
    CHECK_EQ(plane.get(101), u8(15));
    CHECK_EQ(plane.memoryUsage(), usize(NibbleArray::kBytes));

    plane.fill(0);
    CHECK(plane.isUniform());
    CHECK_EQ(plane.memoryUsage(), usize(0));
}

TEST(nibble_array_compacts_a_plane_filled_one_value_at_a_time)
{
    // How the lighting engine fills sky light above the terrain: 4096 separate
    // writes of 15 into a plane that started at 0. Nothing notices it has
    // become uniform again until compact() looks.
    NibbleArray plane(0);
    for (int i = 0; i < NibbleArray::kCount; ++i) {
        plane.set(i, 15);
    }
    CHECK(!plane.isUniform());

    plane.compact();
    CHECK(plane.isUniform());
    CHECK_EQ(plane.uniformValue(), u8(15));
    CHECK_EQ(plane.memoryUsage(), usize(0));
    CHECK_EQ(plane.get(4095), u8(15));

    // One dissenting nibble keeps the array.
    plane.set(0, 3);
    plane.compact();
    CHECK(!plane.isUniform());
    CHECK_EQ(plane.get(0), u8(3));
    CHECK_EQ(plane.get(1), u8(15));
}

TEST(nibble_array_packs_even_indices_low)
{
    // Minecraft's packing, and the reason our arrays go to disk with memcpy.
    NibbleArray plane(0);
    plane.set(0, 0x3);
    plane.set(1, 0xA);

    std::vector<u8> out(NibbleArray::kBytes);
    plane.writeTo(out.data());
    CHECK_EQ(out[0], u8(0xA3));
    CHECK_EQ(out[1], u8(0x00));
}

TEST(nibble_array_assign_collapses_a_uniform_plane)
{
    std::vector<u8> packed(NibbleArray::kBytes, 0xFF);

    NibbleArray plane;
    CHECK(plane.assign(packed));
    CHECK(plane.isUniform());
    CHECK_EQ(plane.uniformValue(), u8(15));
    CHECK_EQ(plane.memoryUsage(), usize(0));

    // A single differing nibble is enough to keep the array.
    packed[7] = 0xF0;
    CHECK(plane.assign(packed));
    CHECK(!plane.isUniform());
    CHECK_EQ(plane.get(14), u8(0));
    CHECK_EQ(plane.get(15), u8(15));

    std::vector<u8> tooShort(NibbleArray::kBytes - 1, 0);
    CHECK(!plane.assign(tooShort));
}

TEST(chunk_column_maps_y_to_the_right_section)
{
    ChunkColumn column(3, -7);
    CHECK_EQ(column.x, 3);
    CHECK_EQ(column.z, -7);

    for (int y = 0; y < ChunkColumn::kHeight; ++y) {
        column.setBlock(2, y, 5, BlockId(1 + (y % 200)));
    }
    for (int y = 0; y < ChunkColumn::kHeight; ++y) {
        CHECK_EQ(column.block(2, y, 5), BlockId(1 + (y % 200)));
    }

    // The section the block landed in must agree with the column view.
    const int y = 100;
    CHECK_EQ(column.section(y / Section::kSize).block(2, y % Section::kSize, 5),
             BlockId(1 + (y % 200)));

    // Out-of-range y is air, not a crash: physics and meshing both probe past
    // the world's top and bottom.
    CHECK_EQ(column.block(2, -1, 5), BlockId(0));
    CHECK_EQ(column.block(2, ChunkColumn::kHeight, 5), BlockId(0));
    column.setBlock(2, -1, 5, 1);
    column.setBlock(2, ChunkColumn::kHeight, 5, 1);
}

TEST(chunk_column_nibble_planes_are_addressed_independently)
{
    ChunkColumn column;
    column.setBlockData(1, 70, 2, 12);
    column.setBlockLight(1, 70, 2, 7);
    column.setSkyLight(1, 70, 2, 15);

    CHECK_EQ(column.blockData(1, 70, 2), u8(12));
    CHECK_EQ(column.blockLight(1, 70, 2), u8(7));
    CHECK_EQ(column.skyLight(1, 70, 2), u8(15));
    CHECK_EQ(column.blockData(1, 71, 2), u8(0));
    CHECK_EQ(column.skyLight(1, 69, 2), u8(0));
}

TEST(an_empty_column_costs_almost_nothing)
{
    // The whole point of the section split: at render distance 8 there are 289
    // of these, and most of their sections are air.
    ChunkColumn column;
    const usize empty = column.memoryUsage();
    CHECK(empty < 2048);

    for (int y = 0; y < 64; ++y) {
        column.setBlock(0, y, 0, 1);
    }
    CHECK(column.memoryUsage() > empty);
}

// The four encodings each have their own loop, so each is asked.
TEST(read_opaque_agrees_with_the_block_table_in_every_encoding)
{
    static u8 opaque[Section::kVolume];
    const auto check = [](const Section& section) {
        section.readOpaque(opaque);
        for (int i = 0; i < Section::kVolume; ++i) {
            CHECK_EQ(opaque[i] != 0, block::isOpaque(section.block(i)));
        }
    };

    check(Section{BlockId(0)});
    check(Section{BlockId(1)});

    Lcg random{5};
    for (const int distinct : {12, 70, 400}) {
        Section section;
        for (int i = 0; i < Section::kVolume; ++i) {
            section.setBlock(i, BlockId(random.next() % u32(distinct)));
        }
        const SectionEncoding want = distinct == 12   ? SectionEncoding::Palette4
                                     : distinct == 70 ? SectionEncoding::Palette8
                                                      : SectionEncoding::Direct16;
        CHECK(section.encoding() == want);
        check(section);
    }
}

// `mayTickRandomly` is a flag kept as the palette changes, so every route by
// which a palette changes is asked whether the flag still says what a scan of
// the section would.
TEST(the_random_tick_flag_follows_the_palette_through_every_change)
{
    constexpr BlockId kStone = BlockId(mcver::Block::Stone);
    constexpr BlockId kGrass = BlockId(mcver::Block::Grass);

    CHECK(!Section{}.mayTickRandomly());
    CHECK(!Section{kStone}.mayTickRandomly());
    CHECK(Section{kGrass}.mayTickRandomly());

    // One block at a time, from uniform through both palettes.
    Section section;
    for (int i = 0; i < 40; ++i) {
        section.setBlock(i, BlockId(100 + i));
    }
    CHECK(section.encoding() == SectionEncoding::Palette8);
    bool ticks = false;
    for (int i = 0; i < 40; ++i) {
        ticks = ticks || block::ticksRandomly(BlockId(100 + i));
    }
    CHECK_EQ(section.mayTickRandomly(), ticks);

    Section ground{kStone};
    ground.setBlock(7, BlockId(0));
    CHECK(ground.encoding() == SectionEncoding::Palette4);
    CHECK(!ground.mayTickRandomly());
    ground.setBlock(8, kGrass);
    CHECK(ground.mayTickRandomly());
    CHECK(ground.clone().mayTickRandomly());

    // A uniform section of something that ticks carries it into its palette.
    Section lawn{kGrass};
    lawn.setBlock(0, kStone);
    CHECK(lawn.mayTickRandomly());

    // The palette still lists grass until something recomputes it.
    ground.setBlock(8, kStone);
    CHECK(ground.mayTickRandomly());
    ground.compact();
    CHECK(!ground.mayTickRandomly());

    // And the load path, over a section that held something else before.
    std::vector<u8> flat(Section::kVolume, u8(kStone));
    flat[1] = 0;
    CHECK(lawn.assignBlocks(ConstByteSpan(flat.data(), flat.size())));
    CHECK(!lawn.mayTickRandomly());
    flat[4095] = u8(kGrass);
    CHECK(lawn.assignBlocks(ConstByteSpan(flat.data(), flat.size())));
    CHECK(lawn.mayTickRandomly());
}

// A four-bit palette is decoded a byte at a time, so a run that starts or stops
// halfway through one is the case that can go wrong.
TEST(a_run_of_blocks_reads_the_same_from_any_start_and_length)
{
    Lcg random{9};
    Section section;
    for (int i = 0; i < Section::kVolume; ++i) {
        section.setBlock(i, BlockId(random.next() % 16u));
    }
    CHECK(section.encoding() == SectionEncoding::Palette4);

    constexpr BlockId kUntouched = 999;
    for (int start = 0; start < 5; ++start) {
        for (int count = 0; count < 20; ++count) {
            for (const int from : {start, Section::kVolume - count - start}) {
                BlockId run[24];
                for (BlockId& cell : run) {
                    cell = kUntouched;
                }
                section.readBlocks(from, count, run);
                for (int i = 0; i < 24; ++i) {
                    CHECK_EQ(run[i], i < count ? section.block(from + i) : kUntouched);
                }
            }
        }
    }

    std::vector<u8> flat(Section::kVolume);
    section.writeBlocks(flat.data());
    for (int i = 0; i < Section::kVolume; ++i) {
        CHECK_EQ(BlockId(flat[usize(i)]), section.block(i));
    }
}

// The comparison goes several bytes at a time; one nibble out of place has to be
// found wherever in them it is.
TEST(a_plane_with_one_odd_nibble_is_never_taken_for_uniform)
{
    for (const int cell : {0, 1, 2, 3, 5, 6, 7, 8, 9, 2048, 4087, 4088, 4093, 4094, 4095}) {
        std::vector<u8> packed(usize(NibbleArray::kBytes), u8(0x77));
        nibbleSet(packed.data(), cell, 6);

        NibbleArray loaded;
        CHECK(loaded.assign(ConstByteSpan(packed.data(), packed.size())));
        CHECK(!loaded.isUniform());
        CHECK_EQ(loaded.get(cell), u8(6));
        loaded.compact();
        CHECK(!loaded.isUniform());
        loaded.set(cell, 7);
        loaded.compact();
        CHECK(loaded.isUniform());
        CHECK_EQ(loaded.uniformValue(), u8(7));
    }

    // Bytes that repeat, but hold two values each; and words that repeat, but
    // hold four.
    std::vector<u8> striped(usize(NibbleArray::kBytes), u8(0x21));
    NibbleArray plane;
    CHECK(plane.assign(ConstByteSpan(striped.data(), striped.size())));
    CHECK(!plane.isUniform());
    for (usize i = 0; i < striped.size(); ++i) {
        striped[i] = u8(0x11 * (i & 3));
    }
    CHECK(plane.assign(ConstByteSpan(striped.data(), striped.size())));
    CHECK(!plane.isUniform());
}

// The layers a random tick may land in: never one too few, whatever was done to
// the section, and exactly right after anything that counts them again.
TEST(the_tick_layers_never_miss_a_block_that_ticks)
{
    const auto scan = [](const std::vector<BlockId>& blocks) {
        unsigned layers = 0;
        for (int i = 0; i < Section::kVolume; ++i) {
            if (block::ticksRandomly(blocks[usize(i)])) {
                layers |= 1u << (i & 15);
            }
        }
        return layers;
    };

    Lcg rng{11};
    int seen[4] = {};
    int ticking = 0;
    for (int round = 0; round < 60; ++round) {
        // Few enough ids for a nibble, for a byte, and for neither.
        const u32 ids = round % 3 == 0 ? 12u : (round % 3 == 1 ? 90u : 700u);
        const BlockId first = round % 4 == 0 ? BlockId(mcver::Block::Grass)
                                             : BlockId(mcver::Block::Stone);
        Section section{first};
        std::vector<BlockId> model(usize(Section::kVolume), first);
        CHECK_EQ(unsigned(section.tickLayers()), scan(model));

        for (int step = 0; step < 1500; ++step) {
            const int i = int(rng.next() % u32(Section::kVolume));
            const BlockId id = BlockId(rng.next() % ids);
            section.setBlock(i, id);
            model[usize(i)] = id;
            if (step % 250 != 0) {
                continue;
            }
            CHECK_EQ(scan(model) & ~unsigned(section.tickLayers()), 0u);
            CHECK_EQ(section.clone().tickLayers(), section.tickLayers());
            CHECK(section.tickLayers() == 0 || section.mayTickRandomly());
        }
        ++seen[int(section.encoding())];
        CHECK_EQ(scan(model) & ~unsigned(section.tickLayers()), 0u);

        // Most of it back to stone, so that there is something to forget.
        for (int i = 0; i < Section::kVolume; ++i) {
            if ((i & 15) > int(rng.next() % 16)) {
                section.setBlock(i, BlockId(mcver::Block::Stone));
                model[usize(i)] = BlockId(mcver::Block::Stone);
            }
        }
        CHECK_EQ(scan(model) & ~unsigned(section.tickLayers()), 0u);
        section.compact();
        CHECK_EQ(unsigned(section.tickLayers()), scan(model));
        ticking += scan(model) != 0 ? 1 : 0;

        std::vector<u8> flat(usize(Section::kVolume), u8(mcver::Block::Stone));
        for (int n = int(rng.next() % 6); n > 0; --n) {
            flat[rng.next() % u32(Section::kVolume)] = u8(rng.next() % 90);
        }
        for (int i = 0; i < Section::kVolume; ++i) {
            model[usize(i)] = flat[usize(i)];
        }
        CHECK(section.assignBlocks(ConstByteSpan(flat.data(), flat.size())));
        CHECK_EQ(unsigned(section.tickLayers()), scan(model));
    }
    CHECK(seen[int(SectionEncoding::Palette4)] > 0);
    CHECK(seen[int(SectionEncoding::Palette8)] > 0);
    CHECK(seen[int(SectionEncoding::Direct16)] > 0);
    CHECK(ticking > 0);
}
