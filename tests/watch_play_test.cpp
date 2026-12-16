// Watching another console play, end to end: the host's world server, the
// screen's channels over a radio that loses things, and the world that comes out
// of them on the console that draws it.

#include "framework.hpp"

#include "core/entity/mob.hpp"
#include "core/net/pad_screen.hpp"
#include "core/net/player_skin.hpp"
#include "core/net/world_server.hpp"
#include "core/play/watch_play.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/world_streamer.hpp"
#include "core/util/frustum.hpp"
#include "core/world/chunk.hpp"
#include "core/tick/tick_world.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <thread>

using namespace mc;
using namespace mc::net;

namespace {

constexpr int kGround = 60;
constexpr int kDistance = 2;

class VboHeap : public render::VboAllocator {
public:
    void* allocate(usize bytes, render::VboTier) override { return std::malloc(bytes); }
    void release(void* pointer, usize, render::VboTier) override { std::free(pointer); }
};

// Flat stone with the host standing on it, and animals.
class HostWorld : public ServerWorld {
public:
    HostWorld()
    {
        for (i32 x = -kEdge; x <= kEdge; ++x) {
            for (i32 z = -kEdge; z <= kEdge; ++z) {
                auto column = std::make_unique<world::ChunkColumn>(x, z);
                for (int i = 0; i < 256; ++i) {
                    for (int y = 0; y < kGround; ++y) {
                        column->setBlock(i & 15, y, i >> 4, block::BlockId(1));
                    }
                    for (int y = kGround; y < world::ChunkColumn::kHeight; ++y) {
                        column->setSkyLight(i & 15, y, i >> 4, 15);
                    }
                }
                columns_[{x, z}] = std::move(column);
            }
        }
        tick::TickAccess access;
        access.ctx = this;
        access.column = &HostWorld::at;
        ticks = std::make_unique<tick::TickWorld>(access, 12345LL);
    }
    const world::ChunkColumn* column(i32 x, i32 z) const override
    {
        return at(const_cast<HostWorld*>(this), x, z);
    }
    i64 timeTicks() const override { return 4000; }
    void spawnPoint(i32* x, i32* y, i32* z) const override
    {
        *x = 8;
        *y = kGround;
        *z = 8;
    }
    void breakBlock(i32, int, i32, int) override { ++asked; }
    void placeBlock(const PlaceRequest&) override { ++asked; }
    void showChat(const std::string&) override { ++asked; }
    entity::MobSystem* mobs() override { return &herd; }

    std::unique_ptr<tick::TickWorld> ticks;
    entity::MobSystem herd{3};
    int asked = 0;

private:
    static constexpr i32 kEdge = 5;
    static world::ChunkColumn* at(void* ctx, i32 x, i32 z)
    {
        auto& all = static_cast<HostWorld*>(ctx)->columns_;
        const auto it = all.find({x, z});
        return it == all.end() ? nullptr : it->second.get();
    }
    std::map<std::pair<i32, i32>, std::unique_ptr<world::ChunkColumn>> columns_;
};

// One end of the air; every `lose`th datagram it sends goes missing.
class Ear : public link::Datagrams {
public:
    Ear(Ear* other, u16 self) : other_(other), self_(self) {}
    bool send(u16, const u8* data, usize size) override
    {
        if (lose == 0 || ++count_ % lose != 0) {
            other_->in_.emplace_back(data, data + size);
        }
        return true;
    }
    bool receive(u8* buffer, usize capacity, usize* size, u16* node) override
    {
        if (in_.empty() || in_.front().size() > capacity) {
            return false;
        }
        std::copy(in_.front().begin(), in_.front().end(), buffer);
        *size = in_.front().size();
        *node = other_->self_;
        in_.pop_front();
        return true;
    }
    int lose = 0;

private:
    Ear* other_;
    u16 self_;
    int count_ = 0;
    std::deque<std::vector<u8>> in_;
};

constexpr int kPad = 1;

struct Room {
    HostWorld world;
    WorldServer server;
    pad::ScreenHost host;
    Ear hostEar{&padEar, 1}, padEar{&hostEar, 5};

    VboHeap heap;
    render::ChunkRenderer chunks;
    render::WorldStreamer streamer;
    render::WorldStreamer::Budget budget;
    pad::ScreenClient client;
    std::unique_ptr<play::WatchPlay> watch;
    ViewState view;
    u32 now = 1000;
    u32 frames = 0;

    static bool send(void* ctx, u8 id, const u8* data, usize size)
    {
        return static_cast<Room*>(ctx)->host.sendWorld(id - WorldServer::kFirstViewerId, data,
                                                       size);
    }

    Room()
    {
        render::ChunkRendererConfig config;
        config.meshDistance = kDistance;
        config.budget = {0, 8 * 1024 * 1024};
        config.meshBudgetPerFrame = 64;
        chunks.reset(&heap, config);
        budget.meshesPerFrame = 64;
        server.open(&world, &Room::send, this, "Host");
        stand(8.5, 8.5);
        const u16 screen = host.begin(kPad, 5);
        client.follow(screen, host.beginWorld(kPad), now);
        server.addViewer(kPad, kDistance);
        openWorld();
    }
    ~Room()
    {
        closeWorld();
        server.close();
    }

    void openWorld()
    {
        CHECK(streamer.openRemote(kDistance));
        streamer.setServerViewRadius(kDistance);
        watch = std::make_unique<play::WatchPlay>(streamer, chunks);
        CHECK(watch->begin());
    }
    void closeWorld()
    {
        watch.reset();
        streamer.close(0);
    }

    void stand(double x, double z)
    {
        server.setHostPose(x, kGround, z, 30.0f, 10.0f);
        view.feetX = x;
        view.feetY = kGround;
        view.feetZ = z;
        view.camera.x = x;
        view.camera.y = kGround + 1.62;
        view.camera.z = z;
    }

    // Frames on both consoles. The millisecond lets the deflating and the
    // inflating thread run.
    void run(int count)
    {
        static const u8 widths[256] = {};
        for (int i = 0; i < count; ++i) {
            now += 16;
            server.pump(i64(now));
            host.setView(kPad, view);
            host.pump(now, hostEar);
            u8 bytes[pad::kMaxScreenDatagram];
            usize size = 0;
            u16 node = 0;
            while (padEar.receive(bytes, sizeof(bytes), &size, &node)) {
                client.receive(bytes, size, now, now * 1000);
            }
            client.pump(now, padEar, 1);
            watch->feed(&client.worldBytes());
            watch->pump(widths);
            if (client.view().any()) {
                watch->tick(client.view().newest(), int(frames % 3 == 0));
            }
            Frustum open;
            open.setFromViewProjection(Mat4{}, ClipRange::NegativeOneToOne);
            const i32 cx = i32(std::floor(view.camera.x)) >> 4;
            const i32 cz = i32(std::floor(view.camera.z)) >> 4;
            chunks.beginFrame(frames++, open, cx, 4, cz);
            streamer.update(chunks, cx, cz, budget);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
};

}  // namespace

TEST(a_watched_world_has_the_ground_the_blocks_and_the_animals_of_the_host)
{
    Room room;
    room.hostEar.lose = 7;
    room.padEar.lose = 6;
    CHECK(!room.watch->placed());
    room.run(400);
    CHECK(room.watch->placed());
    CHECK(room.streamer.completeRadius(kDistance) >= 1);
    const world::ChunkColumn* ground = room.streamer.residentColumn(0, 0);
    CHECK(ground != nullptr);
    CHECK_EQ(int(ground->block(8, kGround - 1, 8)), 1);
    CHECK_EQ(int(ground->skyLight(8, kGround, 8)), 15);

    // Something is dug and something is spawned.
    room.world.ticks->setBlockAndDataRaw(5, kGround - 1, 6, 0, 0);
    room.server.blockChanged(5, kGround - 1, 6);
    CHECK(room.world.herd.spawn(*room.world.ticks, entity::MobType::Sheep, 10.5, kGround, 8.5,
                                0.0f));
    room.run(60);
    ground = room.streamer.residentColumn(0, 0);
    CHECK_EQ(int(ground->block(5, kGround - 1, 6)), 0);
    play::EntityScene scene = room.watch->scene(room.view, 0.0f);
    CHECK(scene.mobs != nullptr);
    CHECK_EQ(scene.mobs->count(), 1);

    // The host walks off, and the ground comes along.
    CHECK(room.streamer.residentColumn(3, 0) == nullptr);
    room.stand(24.5, 8.5);
    room.run(200);
    CHECK(room.streamer.residentColumn(3, 0) != nullptr);

    CHECK(!room.watch->closed());
    CHECK_EQ(room.world.asked, 0);
}

TEST(the_one_who_is_watched_is_drawn_only_from_outside)
{
    Room room;
    std::vector<u8> page(kSkinPageBytes, 120);
    room.server.setHostSkin(page.data(), page.size());
    room.run(200);

    play::EntityScene scene = room.watch->scene(room.view, 0.0f);
    CHECK(scene.self == nullptr);
    CHECK(scene.players != nullptr);
    CHECK_EQ(scene.players->playerCount(), 1);
    CHECK(scene.players->player(0).hidden);

    // Behind the shoulder: the body, where and how the view has it and not where
    // the steps between two reports are.
    room.view.thirdPerson = true;
    room.view.feetX += 0.25;
    net::RemotePlayer self;
    self.prevRenderYaw = 350.0f;
    self.renderYaw = 370.0f;
    self.yaw = self.prevYaw = 30.0f;
    self.limbSwing = 5.0f;
    self.limbAmount = 1.0f;
    play::describeBody(self, 0.5f, &room.view);
    scene = room.watch->scene(room.view, 0.3f);
    CHECK(scene.self != nullptr);
    CHECK(!scene.self->hidden);
    CHECK_EQ(scene.self->renderX(0.3f), room.view.feetX);
    CHECK_EQ(scene.self->renderYaw, 360.0f);
    CHECK_EQ(scene.self->prevYaw, 30.0f);
    CHECK_EQ(scene.self->prevLimbAmount, 0.5f);
    // Whatever this console's own tick is at, the phase is the host's.
    CHECK(std::fabs(scene.self->limbSwing - scene.self->limbAmount * 0.7f - 4.5f) < 1e-4f);
    CHECK_EQ(scene.self->renderY(0.9f), double(kGround));
    CHECK(scene.players->player(0).hidden);

    const u8* skin = room.watch->skin();
    CHECK(skin != nullptr);
    CHECK_EQ(int(skin[0]), 120);
}

// A gamepad that belongs to another player on the host: their ground, their body
// hidden and their skin, and the host somebody to look at.
TEST(whoever_is_watched_is_the_one_whose_eyes_these_are)
{
    constexpr u8 kOther = 5;
    Room room;
    std::vector<u8> page(kSkinPageBytes, 120);
    room.server.setHostSkin(page.data(), page.size());
    room.server.addPlayer(kOther, "Ada");
    room.run(60);
    // They walk off, and the gamepad is theirs from here on.
    std::vector<u8> bytes;
    Packet walk;
    walk.reset(packet::PlayerPositionLook);
    for (const double v : {40.5, double(kGround), kGround + 1.62, 8.5, 0.0, 0.0}) {
        walk.pushReal(v);
    }
    walk.pushInt(1);
    encodePacket(walk, &bytes);
    room.server.feed(kOther, bytes.data(), bytes.size());
    room.server.setViewerFollows(kPad, kOther);
    room.view.self = kOther;
    room.view.camera.x = room.view.feetX = 40.5;
    room.run(250);
    CHECK(room.streamer.residentColumn(4, 0) != nullptr);

    const play::EntityScene scene = room.watch->scene(room.view, 0.0f);
    CHECK_EQ(scene.players->playerCount(), 2);
    for (int i = 0; i < 2; ++i) {
        const net::RemotePlayer& player = scene.players->player(i);
        CHECK_EQ(player.hidden, player.id == kOther);
    }
    CHECK(room.watch->skin() == nullptr);  // they sent none, and the host's is not theirs
}

TEST(a_watched_world_can_be_left_and_another_one_entered)
{
    Room room;
    room.run(150);
    CHECK(room.watch->columns() > 0);
    room.closeWorld();

    room.server.removeViewer(kPad);
    const u8 next = room.host.beginWorld(kPad);
    room.server.addViewer(kPad, kDistance);
    room.client.follow(room.client.screen(), next, room.now);
    room.openWorld();
    CHECK_EQ(room.watch->columns(), 0);
    room.run(200);
    CHECK(room.watch->placed());
    CHECK(room.streamer.residentColumn(0, 0) != nullptr);
}
