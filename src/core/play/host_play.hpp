#pragma once

// Hosting, as the game loop sees it: the world is the player's own, open the
// way it always is, with a session running beside it and a server inside it.
//
// **The host is not a server process.** `runGame` does not change shape for
// this the way it does for a Join -- there is no `NetPlay`, no waiting on a
// download, no remote authority over the player's own position. The world is
// this console's, and the session is something that happens next to it: the
// radio is read once a frame, guests are let in and answered, and what they
// say reaches the same chat log the player's own lines do.
//
// **What crosses the link, both ways.**
//
//   * *Out*: the world, in protocol-2 packets -- the columns, the block
//     changes, the time and where everybody is. See core/net/world_server.hpp
//     for why it is protocol 2 and not something of our own. This object is
//     the `ServerWorld` that server reads and writes through, because reading
//     a column needs the streamer and writing a block needs the renderer.
//   * *In*: terrain, which is the one thing that goes the other way. A guest
//     generates columns *for* the host -- the expensive half of making a
//     chunk, and the half that is a pure function of the seed, so it can be
//     made anywhere and arrive in any order. See core/net/terrain_share.hpp.
//
// **What a guest can play is what this console has loaded.** The grid has one
// centre (core/render/world_streamer.hpp), so a guest who walks past its edge
// runs out of ground until they come back. `starvedGuest` is how the screen
// says so.
//
// **Which radio the session runs over is the platform's business.** This class
// never brings a link up: `openOnline` and `openLobby` take a `SessionLink` that
// is already there -- the one `Online` holds after the rendezvous server
// introduced two consoles, or a platform's local-wireless link (the 3DS's UDS)
// once its beacon is on the air. Scanning, beacons and the radio itself stay in
// the platform layer; `advertise` is how this class keeps a beacon's player
// count true.

#include "core/entity/item_entity.hpp"
#include "core/entity/player_body.hpp"
#include "core/gui/chat_log.hpp"
#include "core/item/use.hpp"
#include "core/net/entities.hpp"
#include "core/net/local_channel.hpp"
#include "core/net/session.hpp"
#include "core/net/terrain_share.hpp"
#include "core/net/world_server.hpp"
#include "core/settings/world_settings.hpp"
#include "core/render/world_streamer.hpp"
#include "core/play/player_profile.hpp"
#include "core/play/session_link.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::play {

struct Camera;

class HostPlay : public net::link::SessionListener, public net::ServerWorld {
public:
    HostPlay();
    ~HostPlay() override;

    HostPlay(const HostPlay&) = delete;
    HostPlay& operator=(const HostPlay&) = delete;

    // **Serves the world to the lobby `openLobby` opened**, now that it is open
    // and its seed is known (`world` is what a guest needs in order to generate
    // terrain for it, and what its own build is checked against). False with
    // `*error` when no lobby was opened: a platform with another road -- a
    // beacon on the air -- overrides this, brings its link up and calls `openOnline`.
    // Virtual because `serveWorld` calls it and knows only this class.
    virtual bool open(const std::string& worldName, const std::string& hostName,
                      const net::link::GeneratorId& world, std::string* error);

    // **The session and the world at once, over a link that is already up**:
    // a connection the rendezvous server has introduced this console through
    // (see core/play/online.hpp), whose directory is what a joiner finds this
    // world in, or a platform's local-wireless link with its beacon on the air.
    // Either way the same handshake, the same world server, the same terrain
    // coming back from the guests.
    void openOnline(SessionLink& link, const std::string& worldName,
                    const std::string& hostName, const net::link::GeneratorId& world);

    // **The session before the world, which is what an internet host's lobby
    // is.** The handshake, the player list and the chat run over the link the
    // rendezvous server introduced; the world server does not exist yet,
    // because the world has not been opened and there is nothing to serve.
    //
    // A guest that arrives here is welcomed and listed, and sits on its own
    // lobby screen waiting for the Login the world server sends. `open` below
    // is what sends it: called once the world is up, it adopts this session
    // rather than replacing it, so nobody who joined while the code was on
    // screen has to join again. See `Menu::handleOnlineHost`.
    void openLobby(SessionLink& link, const std::string& worldName,
                   const std::string& hostName, const net::link::GeneratorId& world);

    // Once a frame while the lobby is up. **The link is not serviced here**:
    // the menu is pumping the login on the same socket, and a second service
    // in the same frame would take the events before it saw them. In game it
    // is the other way round -- there is no menu, and `pump` does both.
    void pumpLobby();

    // **No session at all: a world served only to this console's own**, the gamepads
    // that watch it (`net::WorldServer::kMaxViewers`) and the extra players beside
    // the first. May be called in the middle of a game. There is no link and nobody
    // can join over one. `bindWorld` first if there may be extra players, whose
    // saves it reads; without it none are kept.
    void openLocal(const std::string& hostName);
    // A world is being served, to whoever may be there.
    bool isOpen() const { return server_.isOpen(); }

    // ---- The extra players on this console ---------------------------------
    //
    // **A guest without a radio**: to the world everything a guest is, with a body, a
    // pack and a save, and on this side a stream for a `NetPlay` like any other
    // guest's. With a session or without one; see `openLocal`.

    // **What this console calls itself for its guests' saves** (`userTag`), the same
    // however the world is opened: `hostName` changes with the login. Before the first
    // `addSeat`; without it that name is used.
    void setConsoleName(const std::string& name) { consoleName_ = name; }
    // Lets one in, in the middle of a game. The player's id, or 0 with `*why` in
    // words when there is no room. Their save is the one this world has of `who`.
    u8 addSeat(render::WorldStreamer& world, const std::string& name, const UserRef& who,
               std::string* why);
    // Their stream, for as long as they are here. Closed, and not gone, when the host
    // sends them away or the world ends: `removeSeat` is the caller's either way.
    net::PacketChannel* seatChannel(u8 playerId);
    void removeSeat(u8 playerId);
    // Everybody who is here beside the first player of each console.
    int seatCount() const;

    // **One of those consoles**, with or without a session beside it. `send` has
    // the meaning `net::WorldServer::SendFn` gives it and is called inside
    // `pump`. Adding one that is there starts it over.
    using ViewerSend = bool (*)(void* ctx, int viewer, const u8* data, usize size);
    void setViewerSend(ViewerSend send, void* ctx)
    {
        viewerSend_ = send;
        viewerCtx_ = ctx;
    }
    // `follows` is the extra player it watches, or 0 for this console's first.
    void addViewer(int viewer, int distance, u8 follows = 0)
    {
        server_.addViewer(viewer, distance, follows);
    }
    void setViewerFollows(int viewer, u8 follows) { server_.setViewerFollows(viewer, follows); }
    void removeViewer(int viewer) { server_.removeViewer(viewer); }
    void setViewerDistance(int viewer, int distance)
    {
        server_.setViewerDistance(viewer, distance);
    }
    int viewerCount() const { return server_.viewerCount(); }

    // Whether `openLobby` ran and `open` has not yet: a session with guests in
    // it and no world behind it.
    bool inLobby() const { return lobby_; }

    // **Nobody is going to answer for about this long.** The same warning an
    // applet gets -- see `net::link::Msg::Away` -- for the other gap in which
    // this console stops pumping: opening the world, between the lobby's last
    // frame and the game loop's first. Without it a guest who joined the lobby
    // would be counting a card read against `kTimeoutMs`.
    void announceAway(u32 expectedMs);

    // The names in the session, host first and extra players last, for a screen that
    // lists them, and which of those are somebody's guests (`Player::guestOf`).
    void players(std::vector<net::link::Player>* out) const;
    // Only the names, into a list that is kept (`net::RemoteEntities::sessionNames`).
    void names(net::NameList* out) const;

    // **Sends a guest away**, in the lobby or in the world, on the next pump.
    // `playerId` is one of `players`'; the host's own does nothing. It is not a
    // ban: a guest who still has the code can join again.
    void kick(u8 playerId);

    // What the streamer installs so the generator can find terrain a guest
    // made. Valid for the life of this object.
    render::WorldStreamer::TerrainSource terrainSource();

    // **The world, before `open` rather than inside `pump`.** `open` welcomes
    // everybody who was already in the lobby, and placing them reads this
    // world's spawn point -- so without it every guest who joined before
    // `Start World` was stood at 0, 1, 0, which is inside the bedrock. `pump`
    // sets the same pointer every frame afterwards; this only moves the first
    // one earlier. Cleared by `close`.
    //
    // **And the guests' saves are read here**, for the same reason: whoever was
    // in the lobby is placed by `open`, out of them. From here to `close` the
    // world asks this object for them whenever it saves.
    void bindWorld(render::WorldStreamer* world);

    // **The skin this console is wearing**, for the guests -- see
    // core/net/player_skin.hpp. After `open`.
    void setSkin(const u8* page, usize size) { server_.setHostSkin(page, size); }

    // See `net::WorldServer::setMaxGuestDistance`.
    void setMaxGuestDistance(int chunks) { server_.setMaxGuestDistance(chunks); }

    // The other direction: every block this world writes, so the guests can be
    // told. Installed on the streamer straight after it opens.
    static void blockWatcher(void* context, i32 x, int y, i32 z);

    // Tells whoever is still connected why, then takes the network down.
    void close(const std::string& reason);

    bool active() const { return link_ != nullptr && link_->active(); }

    // Whether the session ever came up. Distinguishes "the world was hosted
    // and is now closed" from "it never started", which are the same state
    // afterwards and want different things said about them.
    bool everOpened() const { return everOpened_; }
    int guests() const { return session_.guestCount(); }

    // The worst round trip to any guest, for the debug page.
    u32 rttMs() const { return session_.worstRttMs(); }

    // Once a frame, before the streamer looks at the grid -- the same place
    // `NetPlay::pump` sits, and for the same reason: what the other consoles
    // said should be in before anything reads the world.
    //
    // **The streamer, the renderer and the effects are borrowed for the length
    // of the call**, which is the whole of the window in which a guest's dig
    // or place is applied. Nothing here holds them afterwards.
    //
    // `falling` and `tnt` are announced to the guests as they are made; they
    // are not click targets, so `effects` does not carry them.
    void pump(render::WorldStreamer& world, render::ChunkRenderer& chunks,
              const item::Effects& effects, entity::ItemEntitySystem& drops,
              entity::FallingBlockSystem& falling, entity::PrimedTntSystem& tnt,
              gui::ChatLog& chat, const u8* fontWidths);

    // Terrain columns guests have made for this world, and the ones that
    // arrived after the generator had already made them. For the debug page.
    u32 terrainUsed() const { return pool_.used(); }
    u32 terrainLate() const { return pool_.late(); }

    // Columns served to guests, how many they are still owed, and stacks on
    // the ground the guests have been told about.
    u32 columnsSent() const { return server_.columnsSent(); }
    u32 columnsOwed() const { return server_.columnsQueued(); }
    u32 itemsSpawned() const { return server_.itemsSpawned(); }
    u32 mobsSpawned() const { return server_.mobsSpawned(); }

    // True when somebody in the session is standing where this console has no
    // world loaded, so nothing more can be sent to them.
    bool starvedGuest() const;

    // The ground under everybody who is not this console's camera, held for them.
    void serveAreas(render::WorldStreamer& world);

    // How this world is played, for the guests. Called when the world opens and
    // again whenever the pause menu changes it; guests already in the session
    // are told, not just the ones who join later.
    void setWorldRules(settings::Gamemode gamemode, settings::Difficulty difficulty);

    // **The other players, as this console sees them.** A host is not a client
    // of its own server, so the bodies and names of the guests are put here by
    // `WorldServer`'s local sink rather than by a stream -- see
    // `WorldServer::setLocalSink`. The renderer, the map and the crosshair all
    // read it exactly as they read a guest's.
    const net::RemoteEntities& entities() const { return entities_; }
    net::RemoteEntities& entities() { return entities_; }

    // **This console swinging at a guest.** The host is not a client of its own
    // server, so a blow it lands goes out through the server rather than
    // through a stream. False when that entity id is not somebody here.
    bool attackPlayer(i32 targetEntityId, int heldItem)
    {
        return server_.hostAttack(targetEntityId, heldItem);
    }

    // **Somebody hit this console's player.** Once per blow. The host owns its
    // own health exactly as every player does at protocol 2, so what a blow
    // costs is worked out by the frame loop here rather than by the server.
    bool takeHit(net::IncomingHit* out);

    // One 20 Hz tick of those bodies: the walk toward wherever each guest last
    // said they were, and the light they are standing in.
    void tickEntities(const tick::TickWorld* world) { entities_.tick(world); }

    // **The guests, as bodies in this world** -- for its arrows, mobs,
    // plates, carts and spawners -- and where a strike on one goes:
    // `arrowStruck` is an `ArrowTargets::hurtRemote` and `mobStruck` a
    // `MobSurroundings::guestStruck`, both with this HostPlay as context. See
    // `net::WorldServer::arrowTargets`.
    int guestBodies(entity::RemoteTarget* out, int max) const
    {
        return server_.arrowTargets(out, max);
    }
    static void arrowStruck(void* context, i32 victimEntityId, entity::Arrow& arrow)
    {
        static_cast<HostPlay*>(context)->server_.arrowStruck(victimEntityId, arrow);
    }
    static void mobStruck(void* context, i32 victimEntityId, i32 mobEntityId)
    {
        static_cast<HostPlay*>(context)->server_.mobStruck(victimEntityId, mobEntityId);
    }

    // The end of the player's own tick, where a method of another original class reports a position.
    void reportPose(const entity::PlayerBody& body, const Camera& camera);

    // **How this console's player stands** -- crouched, dead, or back -- for
    // every guest to draw. Once a tick; see `WorldServer::setHostStance`.
    void reportStance(bool sneaking, bool alive) { server_.setHostStance(sneaking, alive); }
    // ...and what is in its hand. See `net::WorldServer::setHostHeld`.
    void reportHeld(int heldItem) { server_.setHostHeld(heldItem); }
    // ...and what it has on. See `net::WorldServer::setHostArmour`.
    void reportArmour(const item::Inventory& inventory) { server_.setHostArmour(inventory); }

    // The host's arm swinging, for the guests to draw. See
    // `net::WorldServer::hostSwing`.
    void swing();

    // A line the host typed, to everyone. The host's own chat log is written
    // by the caller, which is where a1.1.2 writes it too.
    void say(const std::string& text);

private:
    // The session over a link that is already up: the handshake, the player
    // list and the chat, and nothing that needs a world.
    void beginSession(SessionLink& link, const std::string& worldName,
                      const std::string& hostName, const net::link::GeneratorId& world);

    // The world server, once there is a world: opened, and handed everybody
    // the lobby already let in. Both roads through `open` end here.
    void startWorld(const net::link::GeneratorId& world);

    // One guest into the world, on the save that is theirs.
    void admit(u8 playerId, const std::string& name);

    // `WorldStreamer::GuestSavesSource`.
    static std::shared_ptr<const std::vector<u8>> guestSaves(void* context);

    void onPlayerJoined(u8 playerId, const std::string& name) override;
    void onPlayerLeft(u8 playerId, const std::string& reason) override;
    void onPose(const net::link::Pose& pose) override;
    void onChat(u8 playerId, const std::string& text) override;
    void onTerrainPart(u8 playerId, const u8* body, usize size) override;
    void onGamePacket(u8 playerId, const u8* data, usize size) override;
    std::string chatName(const std::string& name) const override;
    void onSeatJoin(u8 playerId, const net::link::SeatJoin& join) override;
    void onSeatLeave(u8 playerId, const net::link::SeatLeave& leave) override;
    void onSeatPacket(u8 playerId, u8 seat, u8 serial, const u8* data, usize size) override;

    // An extra player, here or on a guest's console.
    struct Seat {
        u8 playerId = 0;  // 0 is a free one
        u8 console = 0;   // whose console, as its first player's id; 0 is this one
        u8 seat = 0;      // that console's number for them, and which stay it is
        u8 serial = 0;
        bool dismissed = false;
        bool guest = false;  // plays under the identity of that console's first player
        std::string name;
        std::unique_ptr<net::LocalChannel> channel;  // for one who is here
    };
    Seat* seatOf(u8 playerId);
    Seat* freeSeat();
    Seat* remoteSeat(u8 console, u8 seat);
    void dropSeat(Seat& seat, const std::string& reason);
    void pumpSeats();
    const net::BesideList& beside();  // who plays here beside the host

    // ---- net::ServerWorld ------------------------------------------------
    const world::ChunkColumn* column(i32 chunkX, i32 chunkZ) const override;
    i64 timeTicks() const override;
    void spawnPoint(i32* x, i32* y, i32* z) const override;
    double settleFeet(double x, double feetY, double z) const override;
    void breakBlock(i32 x, int y, i32 z, int heldItem) override;
    void placeBlock(const PlaceRequest& request) override;
    void attackEntity(const AttackRequest& request) override;
    void attackHost(const AttackRequest& request) override;
    void showChat(const std::string& line) override;
    entity::ItemEntitySystem* items() override { return drops_; }
    entity::MobSystem* mobs() override
    {
        // The same pool a click reaches through, so the session never has to
        // be handed one of its own.
        return effects_ != nullptr ? effects_->entities.mobs : nullptr;
    }
    entity::PaintingSystem* paintings() override
    {
        return effects_ != nullptr ? effects_->entities.paintings : nullptr;
    }
    entity::BoatSystem* boats() override
    {
        return effects_ != nullptr ? effects_->entities.boats : nullptr;
    }
    entity::MinecartSystem* minecarts() override
    {
        return effects_ != nullptr ? effects_->entities.minecarts : nullptr;
    }
    entity::FallingBlockSystem* fallingBlocks() override { return falling_; }
    entity::PrimedTntSystem* primedTnt() override { return tnt_; }
    entity::ArrowSystem* arrows() override
    {
        return effects_ != nullptr ? effects_->entities.arrows : nullptr;
    }
    entity::SnowballSystem* snowballs() override
    {
        return effects_ != nullptr ? effects_->entities.snowballs : nullptr;
    }
    void useItem(const UseRequest& request) override;
    tick::TickWorld* tickWorld() override
    {
        return streamer_ != nullptr ? streamer_->worldTick() : nullptr;
    }
    void spawnItem(double x, double y, double z, item::ItemId id, int count, double mx,
                   double my, double mz) override;
    // A guest's boat, and a guest's bucket; see `net::kPlaceOnCell`.
    void placeBoat(const PlaceRequest& request);
    void placeBucket(const PlaceRequest& request);
    // The world's gamemode is everybody's, the guests' included.
    bool creative() const override { return gamemode_ == settings::Gamemode::Creative; }

    // The server's way back onto the link. One player at a time; false is the
    // window being full, which is back-pressure rather than a failure.
    static bool sendToGuest(void* context, u8 playerId, const u8* data, usize size);

    // The other half of the split `sendToGuest` makes: a packet about a player
    // that this console has to apply to itself rather than send.
    static void applyLocally(void* context, const net::Packet& packet);

    // Asks for the ground around a guest that has just told us where it is.
    // **Nothing waits on the answer**: a column that does not arrive in time
    // is generated here as it always was, so a guest that walks out of range
    // costs the host nothing but a few unanswered requests.
    void wantAround(const net::link::Pose& pose);

    // Set for the length of one `pump`, so what the session reports can be
    // written straight into the log the player is looking at, and so a guest's
    // edit can reach the world it is an edit of.
    gui::ChatLog* chat_ = nullptr;
    const u8* fontWidths_ = nullptr;
    render::WorldStreamer* streamer_ = nullptr;
    // The same world, for as long as the guests' saves are owed to it --
    // `streamer_` is only there for the length of a `pump`.
    render::WorldStreamer* savesWorld_ = nullptr;
    render::ChunkRenderer* chunks_ = nullptr;
    const item::Effects* effects_ = nullptr;
    entity::ItemEntitySystem* drops_ = nullptr;
    entity::FallingBlockSystem* falling_ = nullptr;
    entity::PrimedTntSystem* tnt_ = nullptr;

    net::RemoteEntities entities_;
    net::IncomingHit hit_;

    // The link every line below talks through. Borrowed: `Online` or the
    // platform's local link owns it.
    SessionLink* link_ = nullptr;
    // The player count the link last advertised, so a beacon is rewritten only
    // when it changes. -1 is "never".
    int advertised_ = -1;
    net::link::HostSession session_;
    net::link::TerrainPool pool_;
    net::WorldServer server_;
    ViewerSend viewerSend_ = nullptr;
    void* viewerCtx_ = nullptr;
    bool localOnly_ = false;  // see `openLocal`
    Seat seats_[net::link::kMaxSeatPlayers];
    net::BesideList beside_;  // `beside`'s, reused
    std::vector<u8> seatBytes_;  // what one of them says in a frame, reused
    std::string hostName_;
    std::string consoleName_;  // see `setConsoleName`
    bool everOpened_ = false;
    // A session with a player list and no world behind it yet. See `openLobby`.
    bool lobby_ = false;
    u16 tick_ = 0;
    u32 posedAtMs_ = 0;
    // Whether somebody was standing outside the loaded world last frame, so
    // the chat line is written when it changes rather than every frame.
    bool wasStarved_ = false;
    bool wasDisplaced_ = false;
    // How this world is played, kept because a hit needs it: a Creative fist
    // lands in full and leaves the monster with nobody to chase.
    settings::Gamemode gamemode_ = settings::Gamemode::Survival;
};

}  // namespace mc::play
