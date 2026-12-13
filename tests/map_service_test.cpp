// The map a gamepad draws of ground it is not sent: what it asks for, what the
// host finds on its card, and how the two get to each other.

#include "framework.hpp"

#include "core/map/map_fetch.hpp"
#include "core/net/pad_screen.hpp"
#include "core/play/map_service.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/frustum.hpp"
#include "core/world/chunk.hpp"
#include "version_slots.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <set>
#include <string>
#include <vector>

using namespace mc;
using namespace mc::net::pad;

namespace {

constexpr i64 kNow = 1284768000000LL;
constexpr u16 kHostNode = 1, kPadNode = 5;

map::MapWindow windowAround(i32 blockX, i32 blockZ, int width, int height)
{
    map::MapWindow w;
    w.width = width;
    w.height = height;
    w.originBlockX = blockX - width / 2;
    w.originBlockZ = blockZ - height / 2;
    return w;
}

bool noneComing(void*, i32, i32)
{
    return false;
}

struct Wire : net::link::Datagrams {
    std::deque<std::vector<u8>>* to = nullptr;
    std::deque<std::vector<u8>> inbox;
    u16 other = 0;
    int dropEvery = 0, sent = 0;

    bool send(u16, const u8* data, usize size) override
    {
        if (dropEvery == 0 || ++sent % dropEvery != 0) {
            to->emplace_back(data, data + size);
        }
        return true;
    }
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
    {
        if (inbox.empty() || inbox.front().size() > capacity) {
            return false;
        }
        std::copy(inbox.front().begin(), inbox.front().end(), buffer);
        *size = inbox.front().size();
        *node = other;
        inbox.pop_front();
        return true;
    }
};

struct Link {
    Wire host, pad;
    ScreenHost screens;
    ScreenClient client;
    u32 now = 1000;

    Link()
    {
        host.to = &pad.inbox;
        host.other = kPadNode;
        pad.to = &host.inbox;
        pad.other = kHostNode;
        const u16 screen = screens.begin(0, kPadNode);
        client.follow(screen, screens.beginWorld(0), now);
    }
    void step()
    {
        now += 16;
        client.pump(now, pad, kHostNode);
        screens.pump(now, host);
        u8 bytes[kMaxScreenDatagram];
        usize size = 0;
        u16 node = 0;
        while (pad.receive(bytes, sizeof(bytes), &size, &node)) {
            client.receive(bytes, size, now, now * 1000);
        }
    }
};

class VboHeap : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, render::VboTier) override { std::free(pointer); }
};

struct TempDir {
    char path[64] = {};
    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_mapserve_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }
    ~TempDir()
    {
        if (path[0] != '\0') {
            const std::string command = std::string("rm -rf '") + path + "'";
            if (std::system(command.c_str()) != 0) {
                std::fprintf(stderr, "warning: could not clean up %s\n", path);
            }
        }
    }
};

}  // namespace

TEST(a_map_asks_for_the_nearest_first_and_each_only_once)
{
    map::MapStore store;
    store.setCapacity(512);
    map::MapFetch fetch;
    map::ChunkAt out[map::MapFetch::kOutstanding];
    // 16 by 16 chunks, with (0, 0) in the middle.
    const map::MapWindow window = windowAround(8, 8, 256, 256);
    int count = fetch.pick(window, store, &noneComing, nullptr, 1000, out);
    CHECK_EQ(count, map::MapFetch::kOutstanding);
    CHECK_EQ(out[0].x, 0);
    CHECK_EQ(out[0].z, 0);
    for (int i = 1; i < 9; ++i) {
        CHECK(std::abs(out[i].x) <= 1 && std::abs(out[i].z) <= 1);
    }
    CHECK_EQ(fetch.pick(window, store, &noneComing, nullptr, 1016, out), 0);

    // All of the window, once each, when each is answered.
    std::set<std::pair<i32, i32>> seen;
    u32 now = 1016;
    map::MapChunkSample sample;
    for (int turn = 0; turn < 40 && count > 0; ++turn) {
        for (int i = 0; i < count; ++i) {
            CHECK(seen.insert({out[i].x, out[i].z}).second);
            store.store(out[i].x, out[i].z, sample);
            fetch.answered(out[i], true);
        }
        now += 16;
        count = fetch.pick(window, store, &noneComing, nullptr, now, out);
    }
    CHECK_EQ(int(seen.size()), 17 * 17);
}

TEST(a_map_asks_again_for_what_was_lost_and_not_for_what_is_not_there)
{
    map::MapStore store;
    store.setCapacity(64);
    map::MapFetch fetch;
    map::ChunkAt out[map::MapFetch::kOutstanding];
    const map::MapWindow window = windowAround(8, 8, 32, 32);  // 3 by 3
    CHECK_EQ(fetch.pick(window, store, &noneComing, nullptr, 0, out), 9);
    for (int i = 0; i < 8; ++i) {
        fetch.answered(out[i], false);
    }
    const map::ChunkAt lost = out[8];
    CHECK_EQ(fetch.pick(window, store, &noneComing, nullptr, 100, out), 0);
    CHECK_EQ(fetch.pick(window, store, &noneComing, nullptr, map::MapFetch::kAnswerMs, out), 1);
    CHECK_EQ(out[0].x, lost.x);
    CHECK_EQ(out[0].z, lost.z);
    fetch.answered(out[0], false);
    CHECK_EQ(fetch.pick(window, store, &noneComing, nullptr, 20000, out), 0);
    // The world may have grown since.
    CHECK_EQ(fetch.pick(window, store, &noneComing, nullptr, map::MapFetch::kNothingMs, out), 9);

    // What is on its way anyhow is not asked for, and neither is a window the
    // store has no room for.
    fetch.reset();
    const auto coming = [](void*, i32 x, i32) { return x <= 0; };
    CHECK_EQ(fetch.pick(window, store, coming, nullptr, 40000, out), 3);
    fetch.reset();
    CHECK_EQ(fetch.pick(windowAround(8, 8, 256, 256), store, &noneComing, nullptr, 50000, out), 0);
}

TEST(the_map_of_ground_nobody_has_been_to_comes_off_the_hosts_card)
{
    TempDir temp;
    CHECK(temp.path[0] != '\0');
    const std::string dir = std::string(temp.path) + "/World";
    io::PosixFileSystem fs;
    {
        mcver::Storage storage(fs);
        CHECK(storage.create(dir.c_str(), 1337LL, kNow) == world::OpenResult::Ok);
        for (i32 x = 40; x < 44; ++x) {
            for (i32 z = -19; z < -15; ++z) {
                world::ChunkColumn column(x, z);
                for (int i = 0; i < 256; ++i) {
                    for (int y = 0; y < 30; ++y) {
                        column.setBlock(i & 15, y, i >> 4, block::BlockId(1));
                    }
                    column.heightMap[usize(i)] = 30;
                }
                CHECK(storage.saveChunk(column));
            }
        }
        CHECK(storage.close(kNow));
    }

    VboHeap heap;
    render::ChunkRenderer renderer;
    render::ChunkRendererConfig config;
    config.meshDistance = 2;
    config.budget = {0, 8 * 1024 * 1024};
    renderer.reset(&heap, config);
    Frustum everything;
    everything.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
    play::MapService service;
    render::WorldStreamer streamer;
    streamer.setGenerateMissing(false);
    streamer.setAutosaveSeconds(0);
    CHECK(streamer.open(dir.c_str(), 2, kNow));

    Link link;
    link.host.dropEvery = 5;
    link.pad.dropEvery = 4;
    map::MapStore store;
    store.setCapacity(256);
    map::MapFetch fetch;
    map::ChunkAt out[map::MapFetch::kOutstanding];
    // 8 by 8 chunks, and a quarter of them are there.
    const map::MapWindow window = windowAround(42 * 16, -17 * 16, 127, 127);
    int missing = 0;
    for (int i = 0; i < 4000 && (store.stats().chunks < 16 || missing < 48); ++i) {
        const int count = fetch.pick(window, store, &noneComing, nullptr, link.now, out);
        if (count > 0) {
            link.client.askMap(out, count);
        }
        // The reads are made in here, behind those of the ground around (0, 0).
        renderer.beginFrame(u32(i + 1), everything, 0, 4, 0);
        streamer.update(renderer, 0, 0, render::WorldStreamer::Budget{});
        service.pump(streamer, link.screens);
        link.step();
        for (const MapChunk& chunk : link.client.mapChunks()) {
            fetch.answered(chunk.at, chunk.found);
            if (chunk.found) {
                store.store(chunk.at.x, chunk.at.z, chunk.sample);
            } else {
                ++missing;
            }
        }
        link.client.mapChunks().clear();
    }
    const int chunks = store.stats().chunks;
    const map::MapChunkSample* sample = store.find(41, -18);
    const int surface = sample != nullptr ? int(sample->surface[17]) : -1;
    const int height = sample != nullptr ? int(sample->height[17]) : -1;
    const bool beside = store.find(39, -18) != nullptr;
    streamer.close(kNow);
    service.worldClosed();
    CHECK_EQ(chunks, 16);
    CHECK(missing >= 48);
    CHECK_EQ(surface, 1);
    CHECK_EQ(height, 29);
    CHECK(!beside);
}

TEST(a_map_chunk_crosses_whole_and_nonsense_does_not)
{
    Link link;
    MapChunk sent;
    for (int i = 0; i < map::kChunkSamples; ++i) {
        sent.sample.surface[i] = block::BlockId(i * 3);
        sent.sample.height[i] = u8(i);
        sent.sample.depth[i] = u8(255 - i);
    }
    link.screens.sendMap(0, {-70000, 70001}, &sent.sample);
    link.screens.sendMap(0, {3, -4}, nullptr);
    link.step();
    CHECK_EQ(int(link.client.mapChunks().size()), 2);
    const MapChunk& got = link.client.mapChunks()[0];
    CHECK(got.found);
    CHECK_EQ(got.at.x, -70000);
    CHECK_EQ(got.at.z, 70001);
    CHECK(std::memcmp(&got.sample, &sent.sample, sizeof(sent.sample)) == 0);
    CHECK(!link.client.mapChunks()[1].found);

    // Too short, and from another world.
    const u16 screen = link.client.screen();
    u8 bad[40] = {5, u8(screen >> 8), u8(screen), link.client.world(), 0, 0, 0, 1, 0, 0, 0, 1, 1};
    link.client.receive(bad, sizeof(bad), link.now, 0);
    bad[12] = 0;
    link.client.receive(bad, 13, link.now, 0);
    CHECK_EQ(int(link.client.mapChunks().size()), 3);
    bad[3] = u8(bad[3] + 1);
    link.client.receive(bad, 13, link.now, 0);
    CHECK_EQ(int(link.client.mapChunks().size()), 3);

    // What was asked of the last world is not answered in the next.
    const map::ChunkAt ask{1, 2};
    link.client.askMap(&ask, 1);
    link.step();
    CHECK(link.screens.mapAsk(0) != nullptr);
    link.client.follow(screen, link.screens.beginWorld(0), link.now);
    CHECK(link.screens.mapAsk(0) == nullptr);
    CHECK(link.client.mapChunks().empty());
}
