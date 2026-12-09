// The seams core/play talks to a console through: the log sink, and the
// `OnlinePlatform` a login is built on. What is checked is that every failure a
// player can see is said in the platform's words, that nothing is asked of the
// platform that the step does not need, and that a key made during a login is
// handed back to the platform to make durable.

#include "core/diag/log.hpp"
#include "core/play/online.hpp"
#include "core/util/clock.hpp"
#include "framework.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace mc;

namespace {

std::vector<std::string> gLines;

void collect(const char* line)
{
    gLines.push_back(line);
}

struct TempDir {
    char path[64] = {};

    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_play_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }

    ~TempDir()
    {
        if (path[0] != '\0') {
            char command[128];
            std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
            if (std::system(command) != 0) {
                std::fprintf(stderr, "warning: could not clean up %s\n", path);
            }
        }
    }

    std::string at(const char* name) const { return std::string(path) + "/" + name; }
};

// A console whose every answer a test can set, and which counts what it was
// asked.
struct FakePlatform final : play::OnlinePlatform {
    bool networkUp = true;
    std::string networkError = "the radio is off";
    u32 address = 0;
    std::string name = "test:fake";
    std::string keyPath;

    int networkStarts = 0;
    int keysCommitted = 0;
    int randomCalls = 0;

    bool startNetwork(std::string* error) override
    {
        ++networkStarts;
        if (!networkUp) {
            *error = networkError;
        }
        return networkUp;
    }
    u32 localAddress() override { return address; }
    std::string identityName() override { return name; }
    std::string identityKeyPath() override { return keyPath; }
    void identityCreated() override { ++keysCommitted; }
    std::string accountName() override { return "Tester"; }
    const char* portTag() override { return "test"; }
    bool randomBytes(u8* out, usize size) override
    {
        ++randomCalls;
        for (usize i = 0; i < size; ++i) {
            out[i] = u8(i * 7 + 1);
        }
        return true;
    }
    const char* noAddressMessage() override { return "no address, in this console's words"; }
    const char* noAccountMessage() override { return "no account, in this console's words"; }
};

}  // namespace

TEST(log_lines_reach_the_sink_formatted)
{
    gLines.clear();
    diag::setLogSink(&collect);
    diag::logPrintf("game: player at %.1f, health %d", 1.5, 20);
    diag::setLogSink(nullptr);
    CHECK_EQ(gLines.size(), usize(1));
    CHECK(gLines[0] == "game: player at 1.5, health 20");
}

TEST(log_lines_without_a_sink_go_nowhere)
{
    gLines.clear();
    diag::setLogSink(nullptr);
    diag::logPrintf("dropped %d", 1);
    CHECK(gLines.empty());
}

TEST(log_lines_longer_than_the_limit_are_cut_not_split)
{
    gLines.clear();
    diag::setLogSink(&collect);
    const std::string longText(diag::kMaxLogLine * 2, 'x');
    diag::logPrintf("%s", longText.c_str());
    diag::setLogSink(nullptr);
    CHECK_EQ(gLines.size(), usize(1));
    CHECK_EQ(gLines[0].size(), diag::kMaxLogLine - 1);
}

TEST(the_clock_does_not_run_backwards)
{
    const i64 first = monotonicMillis();
    const i64 second = monotonicMillis();
    CHECK(second >= first);
}

TEST(online_refuses_an_unreadable_url_before_touching_the_network)
{
    FakePlatform platform;
    play::Online online(platform);
    online.start("", false);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "That server address cannot be read.");
    CHECK_EQ(platform.networkStarts, 0);
}

TEST(online_says_why_the_network_did_not_start_in_the_platforms_words)
{
    FakePlatform platform;
    platform.networkUp = false;
    play::Online online(platform);
    online.start("ac.example.invalid:4000", false);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "the radio is off");
    CHECK_EQ(platform.networkStarts, 1);
}

TEST(online_without_an_account_says_so_in_the_platforms_words)
{
    FakePlatform platform;
    platform.name.clear();
    play::Online online(platform);
    online.start("ac.example.invalid:4000", false);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "no account, in this console's words");
    CHECK_EQ(platform.randomCalls, 0);
}

// The key is made with the platform's entropy and handed back to be committed,
// once; then, with no address ever arriving, the login gives up in the
// platform's words rather than waiting for ever.
TEST(online_makes_a_key_hands_it_back_and_gives_up_without_an_address)
{
    TempDir dir;
    CHECK(dir.path[0] != '\0');
    FakePlatform platform;
    platform.keyPath = dir.at("identity.key");
    play::Online online(platform);
    online.start("ac.example.invalid:4000", false);
    CHECK(online.stage() == play::Online::Stage::WaitingForAddress);
    CHECK(online.keyIsNew());
    CHECK(online.identity() == "test:fake");
    CHECK(platform.randomCalls > 0);
    CHECK_EQ(platform.keysCommitted, 1);

    online.pump(monotonicMillis32() + 60000);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "no address, in this console's words");

    // The same key the second time, so nothing new to commit.
    play::Online again(platform);
    again.start("ac.example.invalid:4000", false);
    CHECK(!again.keyIsNew());
    CHECK_EQ(platform.keysCommitted, 1);
}

// ---- pressure plates under everything that moves ----------------------
//
// `Entity.moveEntity` ends in the block-collision scan for every entity that
// runs it, so a mob arms a stone plate and a boat a wooden one. `Entities::tick`
// used to run it for dropped items alone.

#include "core/entity/boat.hpp"
#include "core/entity/mob.hpp"
#include "core/play/entities.hpp"
#include "core/tick/tick_world.hpp"
#include "scene_world.hpp"

namespace {

// What `Game::anyEntityIn` answers, cut down to the two pools asked here.
bool plateQuery(void* ctx, const AABB& box, tick::EntityFilter filter)
{
    const play::Entities& all = *static_cast<const play::Entities*>(ctx);
    if (filter == tick::EntityFilter::Players) return false;
    const entity::MobSystem& mobs = const_cast<play::Entities&>(all).mobs();
    for (int i = 0; i < mobs.count(); ++i) {
        if (mobs[i].alive && mobs[i].body.box.intersects(box)) return true;
    }
    if (filter != tick::EntityFilter::Everything) return false;
    const entity::BoatSystem& boats = all.boats();
    for (int i = 0; i < boats.count(); ++i) {
        if (boats[i].alive && boats[i].box.intersects(box)) return true;
    }
    return false;
}

struct PlateYard {
    mc::test::SceneWorld scene{0, 0};
    play::Entities entities{1234};
    play::Entities::Player player;
    play::Entities::Rules rules;

    PlateYard()
    {
        for (i32 x = -6; x <= 6; ++x) {
            for (i32 z = -6; z <= 6; ++z) {
                scene.place(x, 63, z, block::BlockId(mcver::Block::Stone), 0);
            }
        }
        scene.w().setEntityQuery(&plateQuery, &entities);
        // Close enough that nothing despawns, bodiless so it presses nothing,
        // and Peaceful on bare stone so the spawners add nobody.
        player.hasBody = false;
        player.x = 6.5;
        player.y = 65.62;
        player.z = 6.5;
        rules.difficulty = 0;
    }

    void run(int ticks)
    {
        for (int i = 0; i < ticks; ++i) entities.tick(scene.w(), player, rules);
    }
};

}  // namespace

TEST(a_pig_standing_on_a_stone_plate_presses_it)
{
    PlateYard y;
    y.scene.place(0, 64, 0, block::BlockId(mcver::Block::StonePressurePlate), 0);
    CHECK(y.entities.mobs().spawn(y.scene.w(), entity::MobType::Pig, 0.5, 64.0, 0.5, 0.0f));
    y.run(1);
    CHECK_EQ(int(y.scene.w().dataAt(0, 64, 0)), 1);
}

TEST(a_boat_on_a_wooden_plate_presses_it)
{
    PlateYard y;
    y.scene.place(0, 64, 0, block::BlockId(mcver::Block::WoodenPressurePlate), 0);
    CHECK(y.entities.boats().place(y.scene.w(), 0, 63, 0));
    y.run(40);
    CHECK_EQ(int(y.scene.w().dataAt(0, 64, 0)), 1);
}

// ---- mobs and vehicles -------------------------------------------------
//
// `EntityLiving`'s tail calls `applyEntityCollision` on every boat and cart
// beside a mob, as it does for a player.

#include "core/entity/minecart.hpp"

TEST(a_rolling_cart_picks_up_a_pig_and_carries_it_in_its_seat)
{
    PlateYard y;
    for (i32 z = -6; z <= 6; ++z) {
        y.scene.place(0, 64, z, block::BlockId(mcver::Block::Rail), 0);
    }
    CHECK(y.entities.minecarts().place(y.scene.w(), 0, 64, -5,
                                       entity::MinecartType::Rideable));
    CHECK(y.entities.mobs().spawn(y.scene.w(), entity::MobType::Pig, 0.5, 64.0, 0.5, 0.0f));
    const u32 pig = y.entities.mobs().handleAt(0);
    bool aboard = false;
    for (int i = 0; i < 40 && !aboard; ++i) {
        // Keep it rolling: the pig is only taken by a cart going faster than
        // 0.1 a tick.
        y.entities.minecarts().at(0).motionZ = 0.3;
        y.run(1);
        aboard = y.entities.minecarts().carrying(pig);
    }
    CHECK(aboard);
    y.run(2);
    const entity::Minecart& cart = y.entities.minecarts()[0];
    const entity::Mob& rider = y.entities.mobs()[0];
    CHECK(std::fabs(rider.body.x - cart.x) < 1e-9);
    CHECK(std::fabs(rider.body.z - cart.z) < 1e-9);
}

TEST(a_pig_walking_into_a_boat_shoves_it)
{
    PlateYard y;
    CHECK(y.entities.boats().place(y.scene.w(), 0, 63, 0));
    const entity::Boat& boat = y.entities.boats()[0];
    // Beside the boat on +x, inside the 0.2 the mob's box is grown by.
    CHECK(y.entities.mobs().spawn(y.scene.w(), entity::MobType::Pig, boat.x + 1.0, 64.0,
                                  boat.z, 0.0f));
    y.run(1);
    CHECK(y.entities.boats()[0].x < 0.5 || y.entities.boats()[0].motionX < 0.0);
}

TEST(a_boat_pushes_a_pig_off_it_even_when_another_console_steers_it)
{
    // `EntityLiving`'s tail is the only place a vehicle pushes a mob in
    // a1.1.2 (a boat's own loop shoves only boats, a cart's only carts), and
    // `Entity.applyEntityCollision` gives the mob the full 0.05. A boat a
    // guest steers is the guest's to move, but the host's mob is still pushed.
    for (int remote = 0; remote < 2; ++remote) {
        PlateYard y;
        CHECK(y.entities.boats().place(y.scene.w(), 0, 63, 0));
        if (remote != 0) {
            // How `driveElsewhere` hands it over: somebody else steers it.
            CHECK(y.entities.boats().at(0).entityId == 0);
            y.entities.boats().at(0).entityId = 42;
            CHECK(y.entities.boats().driveElsewhere(42, 7));
        }
        CHECK(y.entities.mobs().spawn(y.scene.w(), entity::MobType::Pig, 0.5 + 1.3, 64.0, 0.5,
                                      0.0f));
        y.run(1);
        CHECK(std::fabs(y.entities.mobs()[0].body.motionX - 0.05) < 1e-9);
        CHECK_EQ(y.entities.boats()[0].motionX < 0.0, remote == 0);
    }
}
