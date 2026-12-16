#pragma once

// A single-player session: the player's body, health, inventory and hands, and
// the order they are ticked in -- step 3 of docs/wiiu-port.md.
//
// This is the Wii U half of what 3DAlpha's `runGame` does for a local world,
// with its tick order kept exactly: every due tick moves the body (inside a
// render bracket, so a trampled furrow re-meshes), then the world steps, then
// the dropped items. Everything that decides an outcome -- physics, damage,
// digging, placing, pickup -- is core; this class only feeds it the GamePad
// and decides when.
//
// **Everything else alive in the world is `Entities`**, which owns the pools and
// ticks them in the jar's order -- see core/play/entities.hpp. This class
// holds one, hands it the player at the top of every tick and hands it to the
// renderer and to `item::use` in between; it decides nothing about any of them.
// Two things about them are this class's, because both need the body: the
// vehicle the player is riding, which is ticked inside the body loop so that it
// sees the same tick's motion, and the click that hits or interacts with an
// entity instead of the block behind it.

#include "core/gui/record_message.hpp"
#include "core/audio/sound_engine.hpp"
#include "core/entity/item_entity.hpp"
#include "core/entity/player_body.hpp"
#include "core/entity/player_vitals.hpp"
#include "core/entity/remote_walk.hpp"
#include "core/entity/ray_trace.hpp"
#include "core/entity/sprint_gesture.hpp"
#include "core/item/block_breaking.hpp"
#include "core/item/inventory.hpp"
#include "core/render/chunk_renderer.hpp"
#include "core/render/held_item.hpp"
#include "core/render/world_streamer.hpp"
#include "core/settings/world_settings.hpp"
#include "core/util/java_random.hpp"
#include "core/world/view_fog.hpp"
#include "core/play/entities.hpp"
#include "core/play/local_player.hpp"
#include "core/play/camera.hpp"

namespace mc::play {

class NetPlay;
class HostPlay;

// One frame of GamePad, already mapped to what the game means by it.
struct GameInput {
    float moveX = 0.0f;      // stick right is +1
    float moveY = 0.0f;      // stick forward is +1
    float lookX = 0.0f;
    float lookY = 0.0f;
    // **A mouse's movement this frame, in its counts**, +X right and +Y up.
    // Unlike `lookX`/`lookY`, a rate the frame's time scales, this is a
    // distance: it turns the view by `settings::mouseTurnDegrees` (at
    // `setMouseLook`'s gain) once,
    // whatever the frame took. Zero without a mouse.
    float mouseTurnX = 0.0f;
    float mouseTurnY = 0.0f;
    bool jump = false;           // held
    // **The same button, on the frame it went down.** Creative's flight is
    // toggled by a double-tapped jump -- the gesture the game this is modelled
    // on uses, and the only one going spare on a pad where every face button
    // and both shoulders are spoken for. A gesture needs the edge, not the
    // hold; see `Game::frame`.
    bool jumpPressed = false;
    bool sneakPressed = false;   // toggles sneaking
    // F5: first person, then the view from behind, then from the front.
    bool viewPressed = false;
    bool attackHeld = false;
    bool attackPressed = false;
    bool useHeld = false;
    bool usePressed = false;
    int hotbarStep = 0;          // -1, 0 or +1 this frame
    int hotbarSelect = -1;       // a touch on the hotbar: the slot, or -1
    bool dropPressed = false;    // throw one of what is in the hand
    bool ascend = false;         // spectator flight: up and down
    bool descend = false;
    bool fast = false;           // spectator flight: faster while held
    // **A double tap of the stick forward sprints**, in Creative on foot and nowhere
    // else: a1.1.2 has no sprint at all, so Survival keeps its one walk. Off unless
    // the platform asks for it, and a frame with it off ends a sprint (a screen that
    // has taken the stick). See core/entity/sprint_gesture.hpp.
    bool sprintGesture = false;
};

// **A screen a block asked for**, held rather than opened. The right click
// reaches `TickWorld::openContainer` from inside the edit path, halfway through
// a frame, and the screen it wants is not this class's -- the window, the icon
// sheet and the GamePad's focus all belong to the App. So the request is parked
// here and taken the moment `frame` returns, which is 3DAlpha's
// `PendingContainer` and for the same reason.
struct ContainerRequest {
    bool open = false;
    tick::TickWorld::ContainerKind kind = tick::TickWorld::ContainerKind::Chest;
    i32 x = 0;
    int y = 0;
    i32 z = 0;
};

class Game final : public LocalPlayer {
public:
    // `seed` feeds the session's own random sources (drop scatter, damage
    // rolls); 3DAlpha seeds them from the clock the same way.
    Game(render::WorldStreamer& streamer, render::ChunkRenderer& chunks, i64 seed);
    ~Game();

    // Places the player from the level: the saved player if there is one,
    // the spawn point otherwise, and binds the drop pool to the world.
    void begin();
    // Hands the player back to the level before the world is closed. **This object
    // has to outlive that close**, which writes the entities out of the pools here.
    void end();
    // Hands the level where the player is and what they carry, for whatever saves
    // next. `tick` and `end` do it themselves; a platform that saves between two
    // ticks (a pause menu) calls it first.
    void saveToLevel();

    // Puts the player's eye at (x, y, z) facing yaw/pitch, as-is -- no lift out
    // of the ground. For the capture tool's repeatable views.
    void placeAt(double x, double eyeY, double z, float yaw, float pitch);

    // The world's rules, from its settings file. All three are played.
    // Spectator is a free camera with no body, which is what 3DAlpha gives a
    // world without a settings file; Creative is the ordinary body with
    // a1.1.2's costs taken off it -- see `creative_`.
    //
    // **Callable inside a world**, because the pause menu can change the mode
    // without leaving one: switching out of Creative puts a flying player back
    // on the ground rather than leaving them hanging with no way to come down.
    void setRules(settings::Gamemode gamemode, settings::Difficulty difficulty);
    // Where blocks, footsteps and hands make their noise. Null is silence,
    // which is what a card with no `resources/` folder gets.
    //
    // **`Own` is for a second player on this console** (split screen), whose world is
    // a copy of one that the first player's `Game` already gives a voice: only what
    // this player does themselves is heard, their steps, their splashes, their
    // blows and their hands, and the world around them is the other one's to play.
    enum class SoundScope : u8 { World, Own };
    void setSound(audio::SoundEngine* sound, SoundScope scope = SoundScope::World);

    // Look speed as core/settings/sensitivity's gain, and a1.1.2's invert.
    void setLook(float gain, bool invert);
    // The mouse's own gain (`GameInput::mouseTurnX/Y`), the same curve's.
    // Invert is `setLook`'s, shared by both.
    void setMouseLook(float gain) { mouseGain_ = gain; }
    // Spectator's speed in blocks a second, and the one while `GameInput::fast` is
    // held.
    void setFlySpeed(float normal, float fast)
    {
        flySpeed_ = normal;
        flyFastSpeed_ = fast;
    }
    // The Graphics screen's View bobbing toggle.
    void setViewBobbing(bool on) { viewBobbing_ = on; }

    // a1.1.2's respawn: back to the spawn, full health, lifted out of the
    // ground once the column arrives. The game-over screen's Respawn.
    void respawn();
    // The player is standing somewhere real: the spawn column has arrived and
    // the lift out of the ground is done. What the loading screen waits for.
    bool ready() const { return spectator_ || !respawnPending_; }
    int score() const;

    // Once a frame, before the ticks: looking, the hotbar, and the button
    // presses that act immediately (a dig starting, a block placed). `partial`
    // is how far into the next tick this frame is drawn, for the aim ray.
    void frame(const GameInput& input, float dt, i64 nowTick, float partial);
    // The due 20 Hz ticks: body, then world, then drops.
    void tick(const GameInput& input, int ticks);

    // Where to draw from, interpolated `partial` of the way into the next tick.
    Camera camera(float partial) const;
    // Where the player is standing, for a tool that needs a block coordinate
    // near them. Spectator answers where the camera is.
    void feet(double* x, double* y, double* z) const;
    // What the crosshair is on, for the outline; recomputed every frame().
    const entity::RayHit& aim() const { return aim_; }
    // What the outline is drawn on: the crosshair's block, or -- with Bedrock-Style
    // Bridging and a block in hand over nothing -- the block the placement will
    // go against, so the player can see where it lands. Placement only: digging
    // reads `aim()`.
    const entity::RayHit& outlineAim() const
    {
        return !aim_.hit && bridgeUsable() ? bridgeAim_ : aim_;
    }
    // **An entity nearer than that block and within three** is what the
    // crosshair is on instead, and then the block behind it is neither outlined,
    // broken nor clicked -- `getMouseOver`'s own precedence. The App reads this
    // to leave the selection box off; see core/item/use.hpp.
    bool entityAimed() const { return aimEntity_.found(); }
    // **Which pool turned a click down**, so the player can be told, cleared by
    // the read. `item::limitMessage` has the sentence.
    item::LimitedEntity takeRefusal();
    // The dropped items on the ground, for the HUD and the network path.
    const entity::ItemEntitySystem& drops() const { return entities_.drops(); }
    // **Everything the renderer draws**, this frame. See `EntityScene`.
    EntityScene scene() const
    {
        EntityScene out = entities_.scene(world());
        if (thirdPerson()) {
            out.self = &selfBody_;
        }
        return out;
    }

    // **F5's three views.** `FirstPerson` is the eye; `ThirdBack` hangs the
    // camera behind the head looking where the player looks; `ThirdFront` hangs
    // it in front, looking back at the player's face. The rest of the game
    // -- aim, sound, the network -- keeps reading `camera`, the eye.
    enum class ViewMode : u8 { FirstPerson, ThirdBack, ThirdFront };
    ViewMode viewMode() const { return view_; }
    bool thirdPerson() const { return view_ != ViewMode::FirstPerson && !spectator_; }
    // Where the picture is drawn from: `camera`, pulled out of the head along
    // the look vector (and stopped by terrain) in the third-person views.
    Camera viewCamera(float partial) const;
    // Refreshes the third-person body for this frame. After `tick`, before `scene`.
    void syncSelfBody(float partial);
    // The Info page's entity lines.
    EntityStats entityStats()
    {
        EntityStats out = entities_.stats();
        out.hitsTaken = hitsTaken_;
        out.damageTaken = damageTaken_;
        return out;
    }

    // **A sign was just placed and wants a keyboard.** The store hands the index
    // back once and clears it, so this answers on the placement's frame and
    // never again -- `ItemSign.onItemUse` ends with `displayGUIEditSign`, and a
    // sign with no way to type into it can never say anything. -1 for none.
    int takeJustPlacedSign() { return entities_.signs().takeJustPlaced(); }
    world::SignStore& signs() { return entities_.signs(); }
    // **The cart whose chest a click opened**, or zero. A chest minecart cannot
    // come through `TickWorld::openContainer`, which names a cell; it hands its
    // own id back instead and this parks it, exactly as `ContainerRequest` parks
    // a block's. Cleared by the read.
    u32 takeMinecartChestRequest();
    entity::MinecartSystem& minecarts() { return entities_.minecarts(); }

    // ---------------------------------------------------------------------
    // Multiplayer. See core/play/net_play.hpp.

    // **The session this world is played through**, or null for a local one.
    // Set before `begin`, which reads it: a remote world has no level.dat to
    // take a player out of, no drop sink of its own, and no save.
    void setNet(NetPlay* net) { net_ = net; }
    NetPlay* net() const { return net_; }
    bool remote() const { return net_ != nullptr; }

    // **The session this world is *served* over**, or null when nobody is
    // being served. Before `begin` for a world that is hosted from the start, or in
    // the middle of a game when somebody joins one that nobody else was in: from
    // then on the others' bodies are in the scene and under the crosshair.
    //
    // **A host is not a client of its own server**, so this is not the other
    // half of `setNet` -- the world is still this console's, the player still
    // owns their own position, and nothing here is remote. What it is for is
    // the handful of moments where the rest of the session has to be told
    // something only the player's own tick knows: where this console is
    // standing, how it stands, when its arm swings, and when it swung at
    // somebody. Without them the guests saw a host frozen at the world origin
    // and this console saw no guests at all. See core/play/host_play.hpp.
    void setHost(HostPlay* host);
    HostPlay* host() const { return host_; }

    // **The server put the player here** (a method of another original class): straight to the spot,
    // dead stop, and the render position snapped so the frame between this and
    // the next tick does not draw the walk there.
    void teleportTo(double x, double feetY, double z) override;
    void faceTowards(float yawDegrees, float pitchDegrees) override;

    // ---------------------------------------------------------------------
    // The debug menu's commands. All three refuse (false) in a world played
    // through a server, where the mobs, the clock and the player's position
    // are the server's to decide; a host's world is its own, and its guests
    // hear about each the ordinary way.

    // One `type` at the player's feet, facing where the player faces. False
    // also when the pool would not hold another.
    bool debugSpawnMob(entity::MobType type);
    // **The feet to (x, feetY, z)**, off any vehicle, with the fall forgotten.
    // A column that has not streamed in yet holds the player where they are
    // put until it has -- `respawn`'s wait, without its lift to the surface,
    // because the height was asked for -- and then lifts them only out of
    // ground they would otherwise be buried in. Spectator moves the camera.
    bool debugTeleport(double x, double feetY, double z);
    // The clock forward to the next `timeOfDay` -- see core/play/debug_commands.hpp.
    bool debugSetTimeOfDay(i64 timeOfDay);

    const entity::PlayerBody& body() const override { return body_; }
    float yaw() const override { return yaw_; }
    float pitch() const override { return pitch_; }
    bool sneaking() const { return sneaking_; }
    // Whether the double-tapped jump has the player off the ground. Read by
    // `App::gameInput`, which is what decides that the sneak button is the dive
    // while it is true and the crouch while it is not.
    bool flying() const { return flying_; }
    // The pool a session spawns the server's items into and takes this
    // console's thrown ones out of.
    entity::ItemEntitySystem& editableDrops() { return entities_.drops(); }
    // What a host announces as it is made: see `HostPlay::pump`.
    entity::FallingBlockSystem& editableFallingBlocks() { return entities_.fallingBlocks(); }
    entity::PrimedTntSystem& editablePrimedTnt() { return entities_.primedTnt(); }

    // What `item::Effects` looks like for this session: the mixer, the particle
    // pool and every pool a click can add to. One place, because a click that
    // reached some of them and not others is how a bow that does nothing and a
    // boat that cannot be placed both happen.
    //
    // **Public because a guest's click needs the same pools this console's
    // does.** `WorldServer` reads the mob pool through `ServerWorld::mobs` to
    // decide what to tell the guests about, and `HostPlay` applies a guest's
    // break and place through these effects -- so a bare `item::Effects` handed
    // to `HostPlay::pump` is a host that sends no mob spawns, drops no
    // particles for a guest's dig, and cannot find the animal a guest punched.
    item::Effects effects();

    // **What the hand is showing**, which is not always what the hotbar
    // selects: `updateEquippedItem` drops the raise to zero before it adopts the
    // new stack, which is what makes changing slots lower one item and raise the
    // next instead of swapping them in place. See core/render/held_item.hpp.
    const render::HeldItemState& hand() const { return hand_; }
    // Spectator is a camera with no body, and **no hand at all** -- which is not
    // the same as an empty one, an empty hand being the player's own arm.
    bool spectating() const { return spectator_; }

    const item::BlockBreaker& breaker() const { return breaker_; }
    const entity::PlayerVitals& vitals() const { return vitals_; }
    const item::Inventory& inventory() const { return inventory_; }
    // **The container screen edits this same inventory**, because there is only
    // one: `item::ContainerSession` moves stacks in place and has no copy of
    // its own. It says so through `noteInventoryEdited`, which is what makes
    // the hotbar redraw.
    item::Inventory& editableInventory() override { return inventory_; }
    void noteInventoryEdited() override { inventoryEdited(); }
    // The tick world a screen with a tile entity behind it reads through. Null
    // until a world is open.
    tick::TickWorld* screenWorld() { return world(); }
    // **The workbench, furnace or chest a right click asked for**, cleared by
    // the read. One request outlives a frame at most, and a second click in the
    // same frame replaces the first rather than queueing behind it -- there is
    // one player and one screen, and the older of two clicks is the stale one.
    ContainerRequest takeContainerRequest();
    // What an open screen was holding when it closed -- the stack on the cursor
    // and whatever was left in the crafting grid. a1.1.2 throws both on the
    // ground (a method of another original class and `et`'s own override), so this does.
    void spill(const item::ItemStack* stacks, int count);
    // Throws a whole stack the way the player faces. False when the pool would not
    // hold another item -- `takeRefusal` then says so -- and the stack is still the
    // caller's to keep: nothing here takes it out of anywhere.
    bool throwStack(const item::ItemStack& stack);
    bool eyeInWater() const;
    // The same question with lava, which only the view asks -- see
    // core/world/view_fog.hpp.
    bool eyeInLava() const;
    // What the camera is inside, for the fog: water first, then lava, air
    // otherwise. Spectator has no head to put under either one.
    world::FogMedium fogMedium() const;
    // `EntityRenderer`'s field/`EntityRenderer`'s field's eased light at the player's cell, ticked once a game
    // tick below; see core/world/view_fog.hpp's FogBrightness.
    float fogBrightness(float partialTicks) const { return fogBrightness_.at(partialTicks); }
    // The render distance in chunks, which is also what the fog brightness's
    // easing rate depends on. Set once from `App::meshDistance` -- see
    // `Renderer::setMeshDistance`, which this mirrors.
    void setMeshDistance(int chunks) { meshDistance_ = chunks; }
    // The light at the eye's cell, two thirds of the way up the body --
    // `getEntityBrightness`'s own probe -- for the water overlay's tint.
    u8 waterOverlayLight() const;
    // `getEntityBrightness` at the same probe, 0..1, for the vignette.
    float eyeBrightness() const;
    // The terrain-atlas tile `ItemRenderer` lays over the view while the eye is
    // inside an opaque block (that block's side-2 texture), or -1 when it is not.
    int insideBlockTile() const;
    // `GuiIngame.recordPlayingMessage`: "Now playing: C418 - <track>" for 60
    // ticks after a jukebox starts a record. See core/gui/record_message.hpp.
    const gui::RecordMessage& recordMessage() const { return recordMessage_; }
    // Bumped whenever the inventory changes, so the HUD knows to redraw it.
    u32 inventorySerial() const { return inventorySerial_; }
    bool dead() const { return !vitals_.alive(); }

private:
    tick::TickWorld* world() const { return streamer_.worldTick(); }
    // Tells the pools who the others are: `net_`'s, `host_`'s or nobody.
    void bindSession();
    entity::PlayerContext context();
    void recordHarm(const entity::Harm& harm);
    void liftIntoTheWorld();
    void flySpectator(const GameInput& input, float dt);
    void inventoryEdited() { ++inventorySerial_; }
    void dropHeldItem();
    void spendHeld(int count);
    void wearHeld(int amount);
    void eye(double* x, double* y, double* z, float partial) const;
    void look(double* dx, double* dy, double* dz) const;
    void editBlocks(const GameInput& input, i64 nowTick);
    // The three halves of a click that lands on an entity rather than a block.
    // `attackAimedEntity` is the left button's, `interactWithAimedEntity` the
    // right button's first entry point (true when the entity took the click),
    // and `useHeldItem` its second -- which runs on *no* target at all, because
    // `Item.onItemRightClick` casts its own ray.
    void attackAimedEntity(item::ItemId held, double fromX, double fromZ);
    bool interactWithAimedEntity(item::ItemId held);
    void useHeldItem(item::ItemId held, double eyeX, double eyeY, double eyeZ, double dirX,
                     double dirY, double dirZ, const item::Effects& fx);
    void replaceHeld(item::ItemId becomes);
    // **The vehicle, inside the body loop.** True when the rider was placed by
    // one, which means the body neither walks nor flies this tick. See
    // core/entity/rider.hpp and core/play/entities.hpp.
    bool tickVehicle(const entity::PlayerInput& bodyInput);
    // **The third-person body's animation tick**, walking or riding.
    void tickSelfBody();
    // **The end of the player's tick, however they moved** -- walked, flew or
    // rode: what they pick up, the blows and blasts the link brought, and the
    // link's own tick (the move report, a driven vehicle's report, a host's
    // walk of its guests). One function so that no way of moving can skip it:
    // riding once returned early past all of it, and a guest in a boat stopped
    // reporting anything at all.
    void finishPlayerTick(tick::TickWorld* tick);
    // **A host's guests, refreshed once a frame**: the bodies its world asks
    // about -- see `Entities::Guests` -- and the block contact of each, which
    // is what presses a plate a guest steps on.
    void refreshGuests();
    void touchGuestBlocks(tick::TickWorld& tick);
    // Every pool for every due tick, under one render bracket. See the
    // implementation for what the player half of it carries and why.
    void tickEntities(tick::TickWorld& tick, int ticks);

    static void spawnDrop(void* ctx, double x, double y, double z, u16 item, int count);
    static void spawnStack(void* ctx, double x, double y, double z, u16 item, int count,
                           i16 damage, double motionX, double motionY, double motionZ);
    // **Where every hit on the player lands**, and the other end of the seam
    // `entity::PlayerHurt` and `entity::ArrowTargets` both reach through: the
    // pools deal damage and must not know what a player is, so they call this
    // with what a hit needs that they do not have. See core/entity/mob.hpp.
    static void hurtPlayer(void* ctx, int amount, entity::DamageSource source, double fromX,
                           double fromZ);
    // The world's own two seams into the mixer -- see the notes on them in
    // game.cpp. Without these every sound core plays through `TickWorld` is
    // silent, `random.hurt` included.
    static void playTickSound(void* ctx, const char* key, double x, double y, double z,
                              float volume, float pitch);
    static void playRecordSound(void* ctx, const char* track, i32 x, int y, i32 z);
    gui::RecordMessage recordMessage_;
    // `EntityPlayer`'s method, `EntityPlayer`'s method and `EntityPlayer`'s method arriving here: a container
    // block took a click and wants its screen. See `ContainerRequest`.
    static void requestContainer(void* ctx, tick::TickWorld::ContainerKind kind, i32 x, int y,
                                 i32 z);
    // a method of another original class -- onInventoryChanged, which is how a furnace's or a chest's
    // contents reach the card: nothing about the column is a block write, so
    // without this seam a chest filled and left behind saves empty.
    static void markTileEntityColumn(void* ctx, i32 x, i32 z);
    // `World`'s method -- the one non-block question a pressure
    // plate asks. Without this installed, `TickWorld::anyEntityIn` has no
    // query and answers false unconditionally, so a plate never arms no
    // matter what stands on it. See core/tick/redstone.cpp's
    // `pressurePlateSense`.
    static bool anyEntityIn(void* ctx, const AABB& box, tick::EntityFilter filter);

    render::WorldStreamer& streamer_;
    render::ChunkRenderer& chunks_;

    entity::PlayerBody body_;
    // A host's guests, where each last said they stand. See `refreshGuests`.
    static constexpr int kMaxGuests = 8;
    entity::RemoteTarget guests_[kMaxGuests];
    int guestCount_ = 0;
    // Each guest's footsteps on this world, by entity id. See `touchGuestBlocks`.
    entity::RemoteWalk guestWalks_[kMaxGuests];
    entity::PlayerVitals vitals_;
    item::Inventory inventory_;
    item::BlockBreaker breaker_;
    render::HeldItemState hand_;
    // The world's entities, dropped items among them. Held by value: it is a
    // few hundred kilobytes of pools and `Game` is already on the heap.
    Entities entities_;
    // `random.pop`'s pitch, drawn from its own generator so that a pickup
    // cannot shift the scatter on the next thing thrown.
    JavaRandom pickupRand_;
    audio::SoundEngine* sound_ = nullptr;
    SoundScope soundScope_ = SoundScope::World;
    bool handsBusy_ = false;  // inside `editBlocks`, for `SoundScope::Own`
    entity::RayHit aim_;
    // Placement-only target from `entity::bridgeTarget`; see Game::update.
    entity::RayHit bridgeAim_;
    // A bridge target stands in for a click only for a block in the hand.
    bool bridgeUsable() const
    {
        const item::ItemId held = inventory_.selectedItem();
        return bridgeAim_.hit && held > 0 && held < 256;
    }
    // The crosshair's block reach: `kCreativeBlockReach` in Creative.
    double blockReach() const;
    // Creative's tower: a block in hand, aimed at the top of a block in the
    // player's own column wholly below their feet. See `editBlocks`.
    bool towerTarget() const;
    item::EntityTarget aimEntity_;
    item::LimitedEntity refused_ = item::LimitedEntity::None;

    ContainerRequest containerRequest_;
    u32 minecartChestRequest_ = 0;
    NetPlay* net_ = nullptr;
    HostPlay* host_ = nullptr;
    bool spectator_ = false;
    // The fog's eased brightness, ticked once a game tick in the loop below,
    // and the render distance it eases against. See `setMeshDistance`.
    world::FogBrightness fogBrightness_;
    int meshDistance_ = 8;
    // **Creative, and its flight.** a1.1.2 has no gamemode at all, so every
    // difference `creative_` makes is ours, and each one is spelled out where
    // it acts: `vitals_.invulnerable` (nothing hurts), `editBlocks` (a break is
    // instant and drops nothing, and costs the hand nothing), and `flying_`.
    //
    // `flying_` is off at world entry every time
    // -- a save has nowhere to put it, and a player dropped into a world in
    // mid-air with no memory of having taken off would read as the world being
    // broken. It is also cleared the moment the mode stops being Creative.
    bool creative_ = false;
    bool flying_ = false;
    // The double-tap, timed in seconds rather than ticks because it is a
    // gesture and not physics: a fifth of a second is a double click everywhere
    // else here, and it must mean the same thing at 30 fps as at 60.
    // `lastJumpTap_` is -1 for "no gesture in progress", which no elapsed time
    // is. 3DAlpha times it the same way.
    float sinceStart_ = 0.0f;
    float lastJumpTap_ = -1.0f;
    // The sprint's double tap, read once a frame and applied to every tick the frame
    // owes: the gesture is a clock's, the acceleration is a tick's.
    entity::SprintGesture sprint_;
    bool sprinting_ = false;
    int difficulty_ = 2;
    float lookGain_ = 1.0f;
    float mouseGain_ = 1.0f;
    float flySpeed_ = 10.0f;
    float flyFastSpeed_ = 30.0f;

    // **`EntityPlayer.cameraYaw`/`cameraPitch` and the previous tick's
    // `distanceWalkedModified`**, the three numbers `setupViewBobbing` reads.
    bool viewBobbing_ = true;
    float bobPrevWalked_ = 0.0f;
    float bobAmp_ = 0.0f, bobPrevAmp_ = 0.0f;
    float bobTilt_ = 0.0f, bobPrevTilt_ = 0.0f;
    bool invertLook_ = false;
    double flyX_ = 0.0, flyY_ = 0.0, flyZ_ = 0.0;  // the spectator's eye

    float yaw_ = 0.0f;     // degrees, a1.1.2's convention -- see view_matrix.hpp
    float pitch_ = 0.0f;
    bool sneaking_ = false;
    ViewMode view_ = ViewMode::FirstPerson;
    // A stand-in for the body the third-person views draw: the biped is posed
    // from the same fields a visitor's is. Refreshed in `frame` and `tick`.
    net::RemotePlayer selfBody_;
    bool selfBodyReady_ = false;
    bool respawnPending_ = false;
    // Whether that wait ends with the climb out of the ground: a new player's and a
    // respawned one's does, a saved one's does not. See `begin`.
    bool spawnLiftOwed_ = false;
    // `debugTeleport`'s hold: the same wait on `spawnWaitTicks_`, ended with a
    // lift out of the ground rather than to the top of the world.
    bool teleportPending_ = false;
    int spawnWaitTicks_ = 0;
    i64 lastEditTick_ = -1000;
    // The Info page's running totals, and the health a hit started from: every one
    // asks `context()` for its ground just before it lands.
    int healthBefore_ = 0;
    int hitsTaken_ = 0;
    int damageTaken_ = 0;
    // **A hit on an entity ends the held attack.** Set when the attack button
    // lands on an entity, cleared when the button comes up: until then a held
    // button neither digs the block that was behind the target nor swings or
    // hits again. See `editBlocks`.
    bool attackLatched_ = false;
    u32 inventorySerial_ = 1;
    // The inventory the level last took. See `saveToLevel`.
    u32 savedInventorySerial_ = 0;
    i64 seed_ = 0;
};

}  // namespace mc::play
