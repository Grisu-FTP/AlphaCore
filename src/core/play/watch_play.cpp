// Watching another console's world. See watch_play.hpp.

#include "core/play/watch_play.hpp"

#include "core/entity/mob.hpp"

#include <cmath>

namespace mc::play {

namespace {

// Particles roll their own dice; nothing else here rolls any.
constexpr i64 kSeed = 0x5EE;

}  // namespace

WatchPlay::WatchPlay(render::WorldStreamer& streamer, render::ChunkRenderer& chunks)
    : streamer_(streamer), chunks_(chunks), net_(channel_), entities_(kSeed)
{
}

WatchPlay::~WatchPlay()
{
    channel_.stop();
    entities_.end(streamer_);
    streamer_.bindEntities(entity::EntityPools{});
}

bool WatchPlay::begin()
{
    net_.allowExtensions(true);
    entities_.begin(streamer_);
    entities_.setSession(&net_.entities(), true);
    // **Nothing here makes or breaks anything**: the sand that falls and the
    // fuse that burns are the host's, and come from it.
    entities_.setGuest(true);
    // Always: a body of its own takes its place when the camera is outside it.
    net_.entities().hide(selfId_);
    return channel_.start();
}

void WatchPlay::watch(i32 entityId)
{
    if (entityId != selfId_) {
        selfId_ = entityId;
        net_.entities().hide(entityId);
    }
}

void WatchPlay::feed(std::vector<u8>* bytes)
{
    if (!bytes->empty()) {
        channel_.feed(bytes->data(), bytes->size());
        bytes->clear();
    }
}

void WatchPlay::pump(const u8* fontWidths)
{
    net_.pump(streamer_, chunks_, *this, chat_, fontWidths);
    // `NetPlay` answers a placement, as a player does. Nobody is listening.
    unsaid_.clear();
    channel_.takeOutbound(&unsaid_);
}

void WatchPlay::teleportTo(double x, double feetY, double z)
{
    body_.setFeet(x, feetY, z);
    body_.snapRenderPosition();
}

void WatchPlay::tick(const net::ViewState& view, int ticks)
{
    tick::TickWorld* world = streamer_.worldTick();
    if (world == nullptr || ticks <= 0) {
        return;
    }
    watch(view.self);
    // Where the player is, for whatever asks how near somebody is.
    body_.setFeet(view.feetX, view.feetY, view.feetZ);
    streamer_.stepTicks(chunks_, ticks);

    Entities::Player nobody;
    nobody.hasBody = false;
    nobody.alive = true;
    nobody.targetable = false;
    nobody.x = view.camera.x;
    nobody.y = view.camera.y;
    nobody.z = view.camera.z;
    const world::LevelData& level = streamer_.level();
    Entities::Rules rules;
    rules.spawnsLocally = false;
    rules.spawnX = level.spawnX;
    rules.spawnY = level.spawnY;
    rules.spawnZ = level.spawnZ;
    rules.worldSeed = level.randomSeed;

    render::WorldStreamer::RenderBracket draws(streamer_, chunks_);
    for (int i = 0; i < ticks; ++i) {
        net_.entities().tick(world);
        entities_.tick(*world, nobody, rules);
    }
    // A blow or a blast is the host's player's business.
    net::IncomingHit hit;
    net::IncomingBlast blast;
    (void)net_.takeHit(&hit);
    (void)net_.takeBlast(&blast);
}

const net::RemotePlayer* WatchPlay::watched() const
{
    const net::RemoteEntities& all = net_.entities();
    for (int i = 0; i < all.playerCount(); ++i) {
        if (all.player(i).used && all.player(i).id == selfId_) {
            return &all.player(i);
        }
    }
    return nullptr;
}

// What `render::buildRemotePlayer` makes of `self` at `partial`, worked out here.
void describeBody(const net::RemotePlayer& self, float partial, net::ViewState* out)
{
    out->bodyYaw =
        self.prevRenderYaw + std::remainder(self.renderYaw - self.prevRenderYaw, 360.0f) * partial;
    out->headYaw = self.prevYaw + std::remainder(self.yaw - self.prevYaw, 360.0f) * partial;
    out->headPitch = self.prevPitch + (self.pitch - self.prevPitch) * partial;
    out->limbAmount = self.prevLimbAmount + (self.limbAmount - self.prevLimbAmount) * partial;
    out->limbSwing = self.limbSwing - self.limbAmount * (1.0f - partial);
    out->armSwing = self.swingProgress(partial);
}

EntityScene WatchPlay::scene(const net::ViewState& view, float partial)
{
    watch(view.self);
    EntityScene out = entities_.scene(streamer_.worldTick());
    const net::RemotePlayer* body = watched();
    if (view.thirdPerson && body != nullptr) {
        // **Where and how the view has it**, and not where the walk toward the last
        // reported position is: the camera comes with every frame, and that walk
        // would trail behind it. Nothing is left between two ticks.
        self_ = *body;
        self_.hidden = false;
        self_.x = self_.prevX = view.feetX;
        self_.y = self_.prevY = view.feetY;
        self_.z = self_.prevZ = view.feetZ;
        self_.renderYaw = self_.prevRenderYaw = view.bodyYaw;
        self_.yaw = self_.prevYaw = view.headYaw;
        self_.pitch = self_.prevPitch = view.headPitch;
        self_.limbAmount = self_.prevLimbAmount = view.limbAmount;
        self_.swing = self_.prevSwing = view.armSwing;
        // The mesh walks the phase back by what is left of the tick.
        self_.limbSwing = view.limbSwing + view.limbAmount * (1.0f - partial);
        self_.burning = view.burning;
        out.self = &self_;
    }
    return out;
}

const u8* WatchPlay::skin() const
{
    const net::PlayerSkins& skins = net_.entities().skins();
    return skins.page(skins.slotOf(selfId_));
}

u32 WatchPlay::skinRevision() const
{
    const net::PlayerSkins& skins = net_.entities().skins();
    return skins.revision(skins.slotOf(selfId_));
}

}  // namespace mc::play
