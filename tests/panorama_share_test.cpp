// A diorama on its way to another console: what comes out is what went in, how big
// it is, and which worlds are read. See core/preview/panorama_share.hpp.

#include "framework.hpp"

#include "core/io/posix_file_system.hpp"
#include "core/preview/panorama_share.hpp"
#include "core/world/any_storage.hpp"
#include "core/world/level_data.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

using namespace mc;
using namespace mc::preview;

namespace {

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_pano_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~TempDir()
    {
        if (path[0] != '\0') {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    }
    std::string at(const char* name) const { return std::string(path) + "/" + name; }
};

bool sameTile(const DioramaGrid& a, const DioramaGrid& b, int tile)
{
    for (int cz = 0; cz < kDioramaCellsPerTile; ++cz) {
        for (int cx = 0; cx < kDioramaCellsPerTile; ++cx) {
            for (int y = 0; y < kDioramaHeight; ++y) {
                const int x = tile % kDioramaTiles * kDioramaCellsPerTile + cx;
                const int z = tile / kDioramaTiles * kDioramaCellsPerTile + cz;
                if (a.cell(x, y, z) != b.cell(x, y, z)
                    || (a.cell(x, y, z) == 0 && a.lightAt(x, y, z) != b.lightAt(x, y, z))) {
                    return false;
                }
            }
        }
    }
    return true;
}

// Hills with some ore and caves in them, lit from above.
void landscape(DioramaGrid* grid)
{
    grid->reset(0, 0);
    u32 noise = 12345;
    for (int cz = 0; cz < kDioramaCells; ++cz) {
        for (int cx = 0; cx < kDioramaCells; ++cx) {
            const int top = 60 + (cx * 7 + cz * 3) % 23 / 2;
            for (int y = 0; y < kDioramaHeight; ++y) {
                noise = noise * 1664525u + 1013904223u;
                const bool cave = y < 40 && (cx / 3 + cz / 4 + y / 4) % 11 == 0;
                const bool ore = (noise >> 20) % 60 == 0;
                const usize cell = usize(DioramaGrid::cellIndex(cx, y, cz));
                grid->cells[cell] = u8(y >= top || cave ? 0 : y == top - 1 ? 2 : ore ? 16 : 1);
                const u8 light = y >= top ? 15 : 0;
                u8& pair = grid->light[cell >> 1];
                const int shift = int(cell & 1) * 4;
                pair = u8((pair & ~(0xF << shift)) | light << shift);
            }
        }
    }
    for (DioramaChunk& chunk : grid->chunks) {
        chunk = DioramaChunk::Present;
    }
}

void finish(PanoramaSource& source)
{
    for (int i = 0; i < 40; ++i) {
        source.update();
        source.runOne();
    }
    source.update();
}

}  // namespace

TEST(a_tile_of_the_table_survives_the_way_to_another_console)
{
    auto grid = std::make_unique<DioramaGrid>();
    landscape(grid.get());
    grid->chunks[0] = DioramaChunk::Absent;
    auto other = std::make_unique<DioramaGrid>();
    other->reset(0, 0);
    std::vector<u8> scratch, bytes;
    usize total = 0;
    for (int tile = 0; tile < kPanoramaTiles; ++tile) {
        CHECK(!other->tileRead(tile % 3, tile / 3));
        CHECK(packDioramaTile(*grid, tile, &scratch, &bytes));
        total += bytes.size();
        CHECK(unpackDioramaTile(bytes.data(), bytes.size(), tile, &scratch, other.get()));
        CHECK(other->tileRead(tile % 3, tile / 3));
        CHECK(sameTile(*grid, *other, tile));
    }
    CHECK(other->chunks == grid->chunks);
    // A quarter of a second of what a gamepad is sent at most, and not seconds.
    std::printf("a panorama is %zu bytes\n", total);
    CHECK(total < 400u << 10);
}

TEST(a_tile_that_is_not_one_changes_nothing)
{
    auto grid = std::make_unique<DioramaGrid>();
    landscape(grid.get());
    std::vector<u8> scratch, bytes;
    CHECK(packDioramaTile(*grid, 4, &scratch, &bytes));
    auto other = std::make_unique<DioramaGrid>();
    CHECK(!unpackDioramaTile(bytes.data(), bytes.size(), 4, &scratch, other.get()));
    other->reset(0, 0);
    const DioramaGrid before = *other;
    for (usize size = 0; size < bytes.size(); size += 97) {
        CHECK(!unpackDioramaTile(bytes.data(), size, 4, &scratch, other.get()));
    }
    CHECK(!unpackDioramaTile(bytes.data(), bytes.size(), 9, &scratch, other.get()));
    CHECK(other->cells == before.cells && other->chunks == before.chunks);

    // Nor is one that has not been read yet.
    CHECK(!packDioramaTile(*other, 4, &scratch, &bytes));
}

TEST(the_worlds_round_the_cursor_are_read_and_numbered)
{
    TempDir dir;
    io::PosixFileSystem fs;
    std::vector<PanoramaRow> rows(1);  // "Create New World"
    for (int i = 0; i < 4; ++i) {
        const std::string path = dir.at(("w" + std::to_string(i)).c_str());
        std::filesystem::create_directories(path);
        // A level.dat and no chunks: a table, read to its end.
        world::AnyStorage storage(fs);
        CHECK(storage.create(path, 1, 1000, world::WorldFormat::Folder)
              == world::OpenResult::Ok);
        CHECK(storage.close(1000));
        rows.push_back({path, 1});
    }
    PanoramaSource source;
    source.start(fs, WorkerRole::Io, false);
    source.setRows(rows);
    source.setCursor(0);
    finish(source);
    CHECK_EQ(int(source.id()), 0);
    CHECK(source.tiles() == nullptr);

    source.setCursor(1);
    source.update();
    const u16 first = source.id();
    CHECK(first != 0);
    finish(source);
    CHECK_EQ(int(source.id()), int(first));
    for (int t = 0; t < kPanoramaTiles; ++t) {
        CHECK(source.tiles()[t] != nullptr);
    }
    // The next one was read ahead.
    source.setCursor(2);
    CHECK(source.id() != first && source.id() != 0);
    CHECK(source.tiles()[8] != nullptr);
    source.setCursor(4);
    CHECK_EQ(int(source.id()), 0);  // not heard of yet
    source.update();
    CHECK(source.id() != 0);

    // Played in the meantime, and so another one.
    rows[1].stamp = 2;
    source.setRows(rows);
    source.setCursor(1);
    source.update();
    CHECK(source.id() != first);
    CHECK(source.tiles()[4] == nullptr);
    finish(source);
    CHECK(source.tiles()[4] != nullptr);

    source.pause();
    CHECK_EQ(int(source.id()), 0);
    source.update();
    CHECK(!source.runOne());
}
