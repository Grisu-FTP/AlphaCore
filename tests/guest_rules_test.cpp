// **The rules of the world are the same for a guest as for the host.** Every
// player after the first -- a split screen's, a linked console's, an online
// one's -- plays a copy of the host's world, and each of these was a place
// where the copy and the world disagreed: a bucket that changed only the copy,
// a pickup into a full pack, a dead player picking their pack back up, two
// people at one chest, a boat left out of the save, a saddle on a pig nobody
// else saw, monsters hunting a Creative guest, a Creative break that dropped,
// and a cage that spawned animals only one console could see.
//
// Both ends run the real `play::Game`, frames in the order the app runs them.

#include "framework.hpp"
#include "scene_world.hpp"

#include "core/gui/chat_log.hpp"
#include "core/io/posix_file_system.hpp"
#include "core/item/use.hpp"
#include "core/entity/boat.hpp"
#include "core/entity/chunk_entities.hpp"
#include "core/entity/mob.hpp"
#include "core/net/local_channel.hpp"
#include "core/net/tile_sync.hpp"
#include "core/play/game.hpp"
#include "core/play/guest_play.hpp"
#include "core/play/entities.hpp"
#include "core/play/host_play.hpp"
#include "core/play/local_player.hpp"
#include "core/play/net_play.hpp"
#include "core/play/remote_container.hpp"
#include "core/play/session_pump.hpp"
#include "core/play/view_state.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/world/any_storage.hpp"

#include "items.hpp"
#include "version_slots.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace mc;
using namespace mc::net;

namespace {

constexpr int kDistance = 2;
constexpr int kGround = 64;
constexpr i32 kEdge = 5;  // chunks of stone each way
constexpr u8 kWidths[256] = {};
constexpr i16 kDiamond = i16(mcver::Item::Diamond);

class VboHeap : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, render::VboTier) override { std::free(pointer); }
};

struct WorldDir {
    char path[64] = {};
    WorldDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_guest_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
        io::PosixFileSystem fs;
        world::AnyStorage storage(fs);
        CHECK(storage.create(path, 123, 1000, world::WorldFormat::Folder)
              == world::OpenResult::Ok);
        storage.level().spawnX = 8;
        storage.level().spawnY = kGround;
        storage.level().spawnZ = 8;
        for (i32 x = -kEdge; x <= kEdge; ++x) {
            for (i32 z = -kEdge; z <= kEdge; ++z) {
                world::ChunkColumn column(x, z);
                column.terrainPopulated = true;
                for (int i = 0; i < 256; ++i) {
                    for (int y = 0; y < kGround; ++y) {
                        column.setBlock(i & 15, y, i >> 4, block::BlockId(1));
                    }
                    for (int y = kGround; y < world::ChunkColumn::kHeight; ++y) {
                        column.setSkyLight(i & 15, y, i >> 4, 15);
                    }
                    column.heightMap[i] = u8(kGround);
                }
                CHECK(storage.saveChunk(column));
            }
        }
        CHECK(storage.close(1000));
    }
    ~WorldDir()
    {
        char command[128];
        std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
        if (path[0] != '\0' && std::system(command) != 0) {
            std::fprintf(stderr, "warning: could not clean up %s\n", path);
        }
    }
};

// A world and what draws it.
struct View {
    View()
    {
        render::ChunkRendererConfig config;
        config.meshDistance = kDistance;
        config.budget = {0, 4 * 1024 * 1024};
        config.meshBudgetPerFrame = 8;
        chunks.reset(&heap, config);
    }
    void update(double x, double z)
    {
        Frustum open;
        open.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
        const i32 cx = i32(std::floor(x)) >> 4, cz = i32(std::floor(z)) >> 4;
        chunks.beginFrame(frames++, open, cx, 4, cz);
        streamer.update(chunks, cx, cz, budget);
    }
    VboHeap heap;
    render::ChunkRenderer chunks;
    render::WorldStreamer streamer;
    render::WorldStreamer::Budget budget;
    u32 frames = 0;
};

// Frames until `done`, with the milliseconds the threads need. False when it never was.
template <typename Frame, typename Done>
bool runUntil(Frame&& frame, Done&& done, int limit = 6000)
{
    for (int i = 0; i < limit; ++i) {
        frame(i);
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}


constexpr int I(mcver::Item i) { return int(i); }
constexpr int B(mcver::Block i) { return int(i); }

struct HostG {
    explicit HostG(const char* dir, settings::Gamemode mode = settings::Gamemode::Survival)
    {
        CHECK(view.streamer.open(dir, kDistance, 1000));
        game = std::make_unique<play::Game>(view.streamer, view.chunks, 1);
        game->setRules(mode, settings::Difficulty::Peaceful);
        game->begin();
        play.bindWorld(&view.streamer);
        play.openLocal("Host");
        play.setWorldRules(mode, settings::Difficulty::Peaceful);
        view.streamer.setBlockWatcher(&play::HostPlay::blockWatcher, &play);
        game->setHost(&play);
        game->placeAt(24.5, double(kGround) + 1.63, 24.5, 0.0f, 0.0f);
    }
    ~HostG()
    {
        play.close("bye");
        game->setHost(nullptr);
        game->end();
        view.streamer.close(5000);
        game.reset();
    }
    u8 seat(const char* name, int n)
    {
        play::UserRef who; who.kind = play::UserRef::Kind::Guest; who.number = u8(n);
        std::string why;
        return play.addSeat(view.streamer, name, who, &why);
    }
    void frame(bool tick)
    {
        play::pumpHost(play, *game, view.streamer, view.chunks, chat, kWidths);
        if (tick) game->tick(play::GameInput{}, 1);
        view.update(game->body().x, game->body().z);
    }
    tick::TickWorld& w() { return *view.streamer.worldTick(); }
    int blockAt(i32 x, int y, i32 z) { return int(w().blockAt(x, y, z)); }
    int lying(int item) {
        int n = 0; auto& d = game->editableDrops();
        for (int i = 0; i < d.count(); ++i) if (int(d[i].item) == item && !d[i].collecting()) n += d[i].count;
        return n;
    }
    View view; gui::ChatLog chat; play::HostPlay play; std::unique_ptr<play::Game> game;
};
struct GuestG {
    GuestG(PacketChannel& ch, settings::Gamemode mode = settings::Gamemode::Survival) : net(ch)
    {
        CHECK(view.streamer.openRemote(kDistance));
        net.allowExtensions(true);
        game = std::make_unique<play::Game>(view.streamer, view.chunks, 2);
        game->setNet(&net);
        game->begin();
        game->setRules(mode, settings::Difficulty::Peaceful);
    }
    ~GuestG() { game->end(); game.reset(); view.streamer.close(0); }
    void frame(bool tick, play::GameInput in = {})
    {
        net.pump(view.streamer, view.chunks, *game, chat, kWidths);
        game->frame(in, 0.05f, ticks, 1.0f);
        if (tick && net.placed() && !net.closed()) { game->tick(in, 1); ++ticks; }
        view.update(game->body().x, game->body().z);
    }
    int blockAt(i32 x, int y, i32 z)
    {
        const world::ChunkColumn* c = view.streamer.residentColumn(x >> 4, z >> 4);
        return c ? int(c->block(x & 15, y, z & 15)) : -1;
    }
    item::Inventory& inv() { return game->editableInventory(); }
    int has(int item) {
        int n = 0; for (auto& s : inv().main) if (s.id == item && s.count > 0) n += s.count; return n;
    }
    View view; gui::ChatLog chat; play::NetPlay net; std::unique_ptr<play::Game> game; i64 ticks = 100;
};
struct Pair {
    explicit Pair(settings::Gamemode m = settings::Gamemode::Survival) : host(dir.path, m)
    {
        id = host.seat("Guest 2", 2);
        guest = std::make_unique<GuestG>(*host.play.seatChannel(id), m);
        CHECK(runUntil([&](int i) { both(i % 4 == 0); },
              [&] { return guest->net.placed() && guest->blockAt(8, 0, 8) > 0 && guest->net.vehiclesShared(); }));
        run(40);
    }
    ~Pair() { guest.reset(); host.play.removeSeat(id); }
    void both(bool t, play::GameInput in = {}) { host.frame(t); guest->frame(t, in); }
    void run(int ticks) { for (int i = 0; i < ticks; ++i) { both(true); std::this_thread::sleep_for(std::chrono::milliseconds(5)); } }
    void click(bool use) { play::GameInput in; (use ? in.usePressed : in.attackPressed) = true; both(true, in); }
    void hold(int item, int count = 1) { auto& s = guest->inv().main[guest->inv().selected]; s = item::ItemStack{}; s.id = i16(item); s.count = i8(count); }
    void at(double x, double z, float yaw, float pitch) { guest->game->placeAt(x, double(kGround) + 1.6201, z, yaw, pitch); }
    WorldDir dir; HostG host; u8 id = 0; std::unique_ptr<GuestG> guest;
};


// Fills every slot of a guest's pack with dirt, and waits for them to say so.
void fillPack(Pair& p)
{
    for (item::ItemStack& s : p.guest->inv().main) {
        s = item::ItemStack{};
        s.id = i16(B(mcver::Block::Dirt));
        s.count = 64;
    }
}

// A stack on the host's ground at the guest's feet.
void dropAtFeet(Pair& p, int item, int count)
{
    const entity::PlayerBody& b = p.guest->game->body();
    p.host.game->editableDrops().spawnMoving(p.host.w(), b.x, b.box.minY + 0.3, b.z,
                                             item::ItemId(item), count, 0, 0, 0, 0, 10);
}

}  // namespace

// ---- buckets ------------------------------------------------------------------

TEST(a_guests_bucket_fills_and_pours_in_the_hosts_world)
{
    Pair p;
    p.host.w().setBlockWithNotify(8, 63, 10, block::BlockId(B(mcver::Block::Lava)));
    p.run(60);
    CHECK_EQ(p.guest->blockAt(8, 63, 10), B(mcver::Block::Lava));

    // The scoop takes the lava out of the host's world, and it stays out.
    p.hold(I(mcver::Item::Bucket));
    p.at(8.5, 8.5, 0, 42);
    p.click(true);
    CHECK_EQ(p.guest->has(I(mcver::Item::LavaBucket)), 1);
    p.run(120);
    CHECK_EQ(p.host.blockAt(8, 63, 10), 0);
    CHECK_EQ(p.guest->blockAt(8, 63, 10), 0);

    // ...so a second empty bucket finds nothing there to fill.
    p.hold(I(mcver::Item::Bucket));
    p.at(8.5, 8.5, 0, 42);
    p.click(true);
    p.run(20);
    CHECK_EQ(p.guest->has(I(mcver::Item::LavaBucket)), 0);
    CHECK_EQ(p.guest->has(I(mcver::Item::Bucket)), 1);

    // A poured bucket's water is the host's, and spreads there.
    p.hold(I(mcver::Item::WaterBucket));
    p.at(4.5, 4.5, 0, 42);
    p.click(true);
    p.run(120);
    int wetHost = 0;
    int wetGuest = 0;
    for (int x = 0; x < 9; ++x) {
        for (int z = 0; z < 12; ++z) {
            const int h = p.host.blockAt(x, 64, z);
            const int g = p.guest->blockAt(x, 64, z);
            wetHost += h == B(mcver::Block::FlowingWater) || h == B(mcver::Block::Water);
            wetGuest += g == B(mcver::Block::FlowingWater) || g == B(mcver::Block::Water);
        }
    }
    CHECK(wetHost > 0);
    CHECK_EQ(wetGuest, wetHost);
    CHECK_EQ(p.guest->has(I(mcver::Item::Bucket)), 1);
}

TEST(the_host_fills_a_bucket_only_where_a_bucket_could)
{
    mc::test::SceneWorld scene{0, 0};
    scene.place(2, 64, 2, B(mcver::Block::Water), 0);
    scene.place(3, 64, 2, B(mcver::Block::Water), 3);  // flowing, not a source
    scene.place(4, 64, 2, B(mcver::Block::Stone), 0);
    const item::ItemId empty = item::ItemId(I(mcver::Item::Bucket));
    const item::ItemId lava = item::ItemId(I(mcver::Item::LavaBucket));
    CHECK(!item::bucketAt(scene.w(), empty, 3, 64, 2));
    CHECK(!item::bucketAt(scene.w(), empty, 4, 64, 2));
    CHECK(item::bucketAt(scene.w(), empty, 2, 64, 2));
    CHECK_EQ(int(scene.w().blockAt(2, 64, 2)), 0);
    CHECK(!item::bucketAt(scene.w(), lava, 4, 64, 2));
    // Away from the water, which would harden it.
    CHECK(item::bucketAt(scene.w(), lava, 8, 64, 8));
    CHECK_EQ(int(scene.w().blockAt(8, 64, 8)), B(mcver::Block::FlowingLava));
    CHECK(!item::bucketAt(scene.w(), item::ItemId(I(mcver::Item::MilkBucket)), 5, 64, 2));
}

// ---- pickups ------------------------------------------------------------------

TEST(a_dead_guest_does_not_pick_their_pack_back_up)
{
    Pair p;
    p.at(8.5, 8.5, 0, 0);
    p.run(10);
    p.hold(kDiamond, 5);
    p.run(30);
    // A fall from twelve blocks on one heart.
    const_cast<entity::PlayerVitals&>(p.guest->game->vitals()).health = 1;
    p.guest->game->placeAt(8.5, double(kGround) + 13.62, 8.5, 0, 0);
    p.run(80);
    CHECK(p.guest->game->dead());
    CHECK_EQ(p.guest->has(kDiamond), 0);
    CHECK_EQ(p.host.lying(kDiamond), 5);
    // Back on their feet, they can walk over it again like anybody.
    p.guest->game->respawn();
    p.run(20);
    CHECK(!p.guest->game->dead());
}

TEST(a_full_pack_leaves_the_stack_on_the_ground)
{
    Pair p;
    p.at(8.5, 8.5, 0, 0);
    p.run(10);
    fillPack(p);
    p.run(40);
    dropAtFeet(p, kDiamond, 5);
    p.run(60);
    CHECK_EQ(p.host.lying(kDiamond), 5);
    CHECK_EQ(p.guest->has(kDiamond), 0);

    // Room for two takes two, and three are left lying.
    item::ItemStack& last = p.guest->inv().main[item::kMainSlots - 1];
    last.id = kDiamond;
    last.count = 62;
    p.run(60);
    CHECK_EQ(p.guest->has(kDiamond), 64);
    CHECK_EQ(p.host.lying(kDiamond), 3);
}

TEST(a_pickup_the_host_thought_would_fit_is_thrown_back_not_lost)
{
    Pair p;
    p.at(8.5, 8.5, 0, 0);
    p.run(10);
    // Filled and at once offered a stack, before the guest has said so: the
    // host's copy of the pack is still the empty one.
    fillPack(p);
    dropAtFeet(p, kDiamond, 5);
    p.run(120);
    CHECK_EQ(p.guest->has(kDiamond) + p.host.lying(kDiamond), 5);
    CHECK_EQ(p.guest->has(kDiamond), 0);
}

TEST(a_full_creative_pack_takes_the_stack_and_lets_it_go)
{
    // Every later Creative's rule, and the one thing a full pack does
    // differently there.
    Pair p(settings::Gamemode::Creative);
    p.at(8.5, 8.5, 0, 0);
    p.run(10);
    fillPack(p);
    p.run(40);
    dropAtFeet(p, kDiamond, 5);
    p.run(60);
    CHECK_EQ(p.host.lying(kDiamond), 0);
    CHECK_EQ(p.guest->has(kDiamond), 0);
}

// ---- one chest, two people -----------------------------------------------------

TEST(two_guests_taking_from_one_chest_take_what_each_took)
{
    WorldDir dir;
    HostG host(dir.path);
    const u8 a = host.seat("A", 2);
    const u8 b = host.seat("B", 3);
    GuestG one(*host.play.seatChannel(a));
    GuestG two(*host.play.seatChannel(b));
    auto all = [&](int) {
        host.frame(true);
        one.frame(true);
        two.frame(true);
    };
    CHECK(runUntil(all, [&] {
        return one.net.placed() && two.net.placed() && one.blockAt(8, 0, 8) > 0
               && two.blockAt(8, 0, 8) > 0;
    }));
    CHECK(host.w().setBlockWithNotify(10, 64, 10, block::BlockId(B(mcver::Block::Chest))));
    TileSnapshot c;
    CHECK(readTile(host.w(), 10, 64, 10, &c));
    c.slots[0].id = kDiamond;
    c.slots[0].count = 10;
    c.slots[1].id = i16(I(mcver::Item::IronIngot));
    c.slots[1].count = 7;
    CHECK(writeTile(host.w(), c, true));
    CHECK(runUntil(all, [&] {
        return one.blockAt(10, 64, 10) == B(mcver::Block::Chest)
               && two.blockAt(10, 64, 10) == B(mcver::Block::Chest);
    }));
    one.net.openTile(10, 64, 10);
    two.net.openTile(10, 64, 10);
    CHECK(runUntil(all, [&] { return one.net.tileArrived(10, 64, 10) && two.net.tileArrived(10, 64, 10); }));
    for (int i = 0; i < 40; ++i) {
        all(i);
    }

    // A takes the diamonds; one frame later, on a screen that still shows
    // them, B takes the iron.
    auto take = [](GuestG& g, int slot) {
        tick::TickWorld& w = *g.view.streamer.worldTick();
        TileSnapshot s;
        CHECK(readTile(w, 10, 64, 10, &s));
        g.inv().main[20 + slot] = s.slots[slot];
        s.slots[slot] = item::ItemStack{};
        CHECK(writeTile(w, s, false));
        g.net.sendTileEdits(w, 10, 64, 10);
    };
    take(one, 0);
    all(0);
    take(two, 1);
    for (int i = 0; i < 150; ++i) {
        all(i);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(readTile(host.w(), 10, 64, 10, &c));
    CHECK(c.slots[0].empty());
    CHECK(c.slots[1].empty());
    CHECK_EQ(one.has(kDiamond), 10);
    CHECK_EQ(two.has(I(mcver::Item::IronIngot)), 7);
    // And both screens agree with the host's.
    TileSnapshot seen;
    CHECK(readTile(*one.view.streamer.worldTick(), 10, 64, 10, &seen));
    CHECK(sameTile(seen, c, false));
    CHECK(readTile(*two.view.streamer.worldTick(), 10, 64, 10, &seen));
    CHECK(sameTile(seen, c, false));
}

TEST(a_click_on_a_slot_that_moved_underneath_is_laid_on_top_of_it)
{
    const auto stack = [](int id, int count) {
        item::ItemStack s;
        s.id = i16(id);
        s.count = i8(count);
        return s;
    };
    const int coal = I(mcver::Item::Coal);
    const int iron = I(mcver::Item::IronIngot);
    TileSnapshot seen;  // what the guest's screen showed
    seen.kind = TileKind::Furnace;
    seen.slotCount = 3;
    seen.slots[1] = stack(coal, 5);
    seen.slots[2] = stack(iron, 3);

    // Meanwhile the furnace burned a coal and finished an ingot.
    TileSnapshot now = seen;
    now.slots[1] = stack(coal, 4);
    now.slots[2] = stack(iron, 4);

    // The guest took the three ingots it saw and put two more coal in.
    TileSnapshot theirs = seen;
    theirs.slots[1] = stack(coal, 7);
    theirs.slots[2] = item::ItemStack{};

    mergeTile(&seen, 1, theirs, &now);
    CHECK_EQ(int(now.slots[1].count), 6);
    CHECK_EQ(int(now.slots[2].count), 1);
    CHECK_EQ(int(now.slots[2].id), iron);

    // An older screen than the newest is found by what the click changed.
    TileSnapshot bases[2];
    bases[0] = seen;
    bases[0].slots[0] = stack(I(mcver::Item::Stick), 9);  // newer: somebody added sticks
    bases[1] = seen;
    TileSnapshot here = bases[0];
    TileSnapshot click = seen;  // made on the older screen: it took the coal
    click.slots[1] = item::ItemStack{};
    mergeTile(bases, 2, click, &here);
    CHECK_EQ(int(here.slots[0].count), 9);
    CHECK(here.slots[1].empty());
}

// ---- vehicles -----------------------------------------------------------------

TEST(a_boat_a_guest_is_steering_is_saved_with_the_hosts_world)
{
    mc::test::SceneWorld scene{0, 0};
    entity::BoatSystem boats{1};
    CHECK(boats.place(scene.w(), 8, 64, 8));
    boats.at(0).entityId = 77;
    CHECK(boats.driveElsewhere(77, 1002));
    entity::EntityPools pools;
    pools.boats = &boats;
    std::vector<entity::ChunkEntityRef> refs;
    entity::ChunkEntities::index(pools, &refs);
    CHECK_EQ(int(refs.size()), 1);
    // Not let go with a column while it is being driven, though.
    CHECK_EQ(entity::ChunkEntities::release(pools, 0, 0, &refs), 0);
    CHECK_EQ(boats.count(), 1);
    // A guest's copy of the host's boat is the host's to save.
    boats.setGuest(true);
    entity::ChunkEntities::index(pools, &refs);
    CHECK_EQ(int(refs.size()), 0);
}

// ---- animals and monsters -------------------------------------------------------

TEST(a_guests_saddle_goes_on_the_hosts_pig)
{
    Pair p;
    entity::MobSystem& mobs = *p.host.game->effects().entities.mobs;
    CHECK(mobs.spawn(p.host.w(), entity::MobType::Pig, 8.5, 64, 10.5, 0));
    const entity::MobSystem& seen = *p.guest->game->effects().entities.mobs;
    CHECK(runUntil([&](int) { p.run(1); }, [&] { return seen.count() == 1; }, 400));
    // Aimed at where the guest sees it, which walks a few ticks behind.
    p.hold(I(mcver::Item::Saddle));
    for (int t = 0; t < 20 && p.guest->has(I(mcver::Item::Saddle)) > 0; ++t) {
        const auto& pig = seen[0].body;
        p.guest->game->placeAt(pig.x, 65.6201, pig.z - 1.4, 0, 40);
        p.click(true);
        p.run(4);
    }
    CHECK_EQ(p.guest->has(I(mcver::Item::Saddle)), 0);
    CHECK(runUntil([&](int) { p.run(1); }, [&] { return mobs[0].flag; }, 400));
}

TEST(monsters_do_not_hunt_the_guests_of_a_creative_world)
{
    for (int creative = 0; creative < 2; ++creative) {
        mc::test::SceneWorld scene{0, 0};
        play::Entities all{1234};
        for (i32 x = -8; x <= 15; ++x) {
            for (i32 z = -8; z <= 15; ++z) {
                scene.place(x, 63, z, B(mcver::Block::Stone), 0);
            }
        }
        play::Entities::Rules rules;
        rules.difficulty = 2;
        rules.spawnsLocally = false;
        play::Entities::Player host;  // a Creative host, far off
        host.hasBody = false;
        host.targetable = false;
        host.x = 12.5;
        host.y = 65.6;
        host.z = 12.5;
        entity::RemoteTarget guest;
        guest.entityId = 5;
        guest.box = AABB{4.2, 64, 4.2, 4.8, 65.8, 4.8};
        static int blows;
        blows = 0;
        play::Entities::Guests guests;
        guests.bodies = &guest;
        guests.count = 1;
        guests.targetable = creative == 0;
        guests.mobStruck = [](void*, i32, i32) { ++blows; };
        all.setGuests(guests);
        CHECK(all.mobs().spawn(scene.w(), entity::MobType::Zombie, 2.5, 64, 2.5, 0));
        all.mobs().at(0).entityId = 9;
        for (int i = 0; i < 200; ++i) {
            all.tick(scene.w(), host, rules);
        }
        if (creative) {
            CHECK_EQ(blows, 0);
        } else {
            CHECK(blows > 0);
        }
    }
}

// ---- Creative breaks, and cages --------------------------------------------------

TEST(a_creative_guest_breaking_a_block_drops_nothing)
{
    Pair p(settings::Gamemode::Creative);
    p.at(8.5, 8.5, 0, 60);
    p.run(10);
    p.at(8.5, 8.5, 0, 60);
    p.hold(I(mcver::Item::DiamondPickaxe));
    p.run(10);
    p.guest->frame(false);
    const entity::RayHit aim = p.guest->game->aim();
    CHECK(aim.hit);
    // A Creative pack starts as a catalogue, cobblestone in it.
    const int had = p.guest->has(B(mcver::Block::Cobblestone));
    p.click(false);
    p.run(20);
    CHECK_EQ(p.host.blockAt(aim.x, aim.y, aim.z), 0);
    CHECK_EQ(p.host.lying(B(mcver::Block::Cobblestone)), 0);
    CHECK_EQ(p.guest->has(B(mcver::Block::Cobblestone)), had);
}

TEST(a_guests_copy_of_a_cage_spawns_nothing)
{
    WorldDir dir;
    HostG host(dir.path);
    for (int x = 2; x < 15; ++x) {
        for (int z = 2; z < 15; ++z) {
            host.w().setBlockWithNotify(x, 63, z, block::BlockId(B(mcver::Block::Grass)));
        }
    }
    const u8 id = host.seat("Guest 2", 2);
    auto guest = std::make_unique<GuestG>(*host.play.seatChannel(id));
    CHECK(runUntil([&](int) { host.frame(true); guest->frame(true); },
                   [&] { return guest->net.placed() && guest->blockAt(8, 0, 8) > 0; }));
    // Put down while the guest is there, so its copy of the world grows a cage
    // of its own from the Block Change.
    host.w().setBlockWithNotify(8, 64, 10, block::BlockId(B(mcver::Block::MobSpawner)));
    for (int i = 0; i < 300; ++i) {
        host.frame(true);
        guest->frame(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK_EQ(guest->game->entityStats().cages, 1);
    const entity::MobSystem& mobs = *guest->game->effects().entities.mobs;
    int ownOnly = 0;
    for (int i = 0; i < mobs.count(); ++i) {
        ownOnly += mobs[i].remote ? 0 : 1;
    }
    CHECK_EQ(ownOnly, 0);
    guest.reset();
    host.play.removeSeat(id);
}

// ---- the screens a click opens ---------------------------------------------------

TEST(a_guests_chest_opens_once_the_host_has_answered)
{
    using Action = play::RemoteContainer::Action;
    Pair p;
    p.host.w().setBlockWithNotify(8, kGround, 10, block::BlockId(B(mcver::Block::Chest)));
    p.run(40);
    p.at(8.5, 8.5, 0, 35);
    p.click(true);
    play::RemoteContainer waiter;
    play::RemoteContainer::Step step = waiter.step(*p.guest->game, &p.guest->net, 0);
    CHECK(step.action == Action::None);
    CHECK(waiter.waiting());
    CHECK(runUntil([&](int i) {
              p.both(i % 4 == 0);
              step = waiter.step(*p.guest->game, &p.guest->net, 100);
          },
          [&] { return step.action != Action::None; }));
    CHECK(step.action == Action::OpenBlock);
    CHECK_EQ(step.block.x, 8);
    CHECK_EQ(step.block.z, 10);

    // Nothing there on the host: it says so, long before the five seconds are over.
    play::ContainerRequest gone;
    gone.open = true;
    gone.kind = tick::TickWorld::ContainerKind::Chest;
    gone.x = 2;
    gone.y = kGround + 5;
    gone.z = 2;
    step = waiter.ask(gone, &p.guest->net, 200);
    CHECK(step.action == Action::None);
    CHECK(runUntil([&](int i) {
              p.both(i % 4 == 0);
              step = waiter.wait(&p.guest->net, 300);
          },
          [&] { return step.action != Action::None; }));
    CHECK(step.action == Action::Say);
}

// ---- what a frame draws -----------------------------------------------------------

TEST(a_frame_describes_the_hand_only_in_first_person_and_lights_it_at_the_eye)
{
    WorldDir dir;
    HostG host(dir.path);
    for (int i = 0; i < 20; ++i) {
        host.frame(true);
    }
    net::ViewState v;
    play::describeView(*host.game, host.view.streamer, nullptr, 1.0f, true, false, &v);
    CHECK(v.handShown);
    CHECK(!v.thirdPerson);
    CHECK_EQ(v.self, 1);
    CHECK_EQ(v.crack, -1);
    CHECK(!v.burning && !v.underwater);
    CHECK_EQ(v.insideTile, -1);
    CHECK(std::fabs(v.feetY - host.game->body().y) < 1e-6);

    // The feet in the dark and the eye in the light: the eye's cell is what counts.
    const i32 x = i32(std::floor(v.feetX));
    const i32 z = i32(std::floor(v.feetZ));
    const int feet = int(std::floor(v.feetY + 0.01));
    const int eye = int(std::floor(v.feetY + 1.62));
    CHECK(eye != feet);
    const auto lightAt = [&](int y) {
        return int(u8((host.w().skyLightAt(x, y, z) << 4) | host.w().blockLightAt(x, y, z)));
    };
    host.w().setBlockWithNotify(x, feet, z, block::BlockId(B(mcver::Block::Stone)));
    CHECK(lightAt(eye) != lightAt(feet));
    CHECK_EQ(int(play::heldItemLight(&host.w(), v)), lightAt(eye));
    CHECK_EQ(int(play::heldItemLight(nullptr, v)), 0);

    // Behind a menu nothing is aimed at.
    play::describeView(*host.game, host.view.streamer, nullptr, 1.0f, false, true, &v);
    CHECK(!v.selected);
    CHECK(v.paused);

    host.game->setRules(settings::Gamemode::Spectator, settings::Difficulty::Peaceful);
    play::describeView(*host.game, host.view.streamer, nullptr, 1.0f, true, false, &v);
    CHECK(!v.handShown);
    CHECK(!v.burning);
    CHECK_EQ(v.crack, -1);

    host.game->setRules(settings::Gamemode::Survival, settings::Difficulty::Peaceful);
    play::GameInput in;
    in.viewPressed = true;
    host.game->frame(in, 0.05f, 1, 1.0f);
    play::describeView(*host.game, host.view.streamer, nullptr, 1.0f, true, false, &v);
    CHECK_EQ(v.thirdPerson, host.game->thirdPerson());
    CHECK(v.thirdPerson);
    CHECK(!v.handShown);
}
