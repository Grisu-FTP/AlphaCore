// See open_world.hpp.

#include "core/play/open_world.hpp"

#include "core/net/terrain_share.hpp"
#include "core/net/world_server.hpp"
#include "core/tick/tick_world.hpp"
#include "version_slots.hpp"

#include <algorithm>
#include <cstdio>

namespace mc::play {

world::ChunkCache::Config chunkCacheConfig(const MemoryPlan& plan)
{
    world::ChunkCache::Config config;
    config.cleanCapBytes = plan.cleanCacheBytes;
    config.dirtyCapBytes = plan.dirtyCacheBytes;
    config.dirtyCapMaxBytes = plan.dirtyCacheBytes * 4;
    config.threaded = true;
    return config;
}

bool openOwn(WorldView& view, const MemoryPlan& plan, const OwnWorld& world)
{
    render::WorldStreamer& streamer = *view.streamer;
    if (world.servedColumns > 0) {
        streamer.setServedColumnLimit(world.servedColumns);
    }
    streamer.setGenerateMissing(true);
    streamer.setAutosaveSeconds(world.autosaveSeconds);
    streamer.setCacheConfig(chunkCacheConfig(plan));
    if (world.host != nullptr) {
        streamer.setTerrainSource(world.host->terrainSource());
    }
    return streamer.open(world.dir, world.distance, world.nowMs);
}

bool openRemote(WorldView& view, int distance, int serverRadius)
{
    render::WorldStreamer& streamer = *view.streamer;
    streamer.setGenerateMissing(false);
    streamer.setAutosaveSeconds(0);
    if (serverRadius > 0) {
        streamer.setServerViewRadius(serverRadius);
    }
    return streamer.openRemote(distance);
}

bool serveWorld(HostPlay& host, render::WorldStreamer& streamer,
                const settings::WorldSettings& rules, const Serving& as, std::string* error)
{
    mcver::WorldGenOptions options;
    options.snowCovered = streamer.level().snowCovered;
    options.fixOreVeinBounds = rules.fixOreGeneration;
    options.fixBedrockHole = rules.fixBedrockHole;
    net::link::GeneratorId id;
    id.seed = streamer.level().randomSeed;
    id.options = net::link::packOptions(options);
    id.version = net::link::generatorVersion();

    // **Every block this world writes, so the guests can be told.** The one choke point
    // every edit goes through -- the player's, the tick's, a fluid's -- so a session is
    // never told about a change twice and never misses one.
    streamer.setBlockWatcher(&HostPlay::blockWatcher, &host);
    // **Before `open`**, which welcomes everybody already in the lobby and reads this
    // world's spawn point to place them.
    host.bindWorld(&streamer);
    const bool open = host.open(as.worldName, as.hostName, id, error);
    // **How this world is played, before anybody can join it.** Protocol 2 has nowhere to
    // put it, and a joining console must not simply keep its own.
    host.setWorldRules(rules.gamemode, rules.difficulty);
    if (as.skin != nullptr) {
        host.setSkin(as.skin->data(), as.skin->size());
    }
    if (as.maxGuestDistance > 0) {
        host.setMaxGuestDistance(as.maxGuestDistance);
    }
    return open;
}

std::unique_ptr<NetPlay> joinConsole(net::PacketChannel& channel, int distance,
                                     const std::vector<u8>& skin)
{
    auto net = std::make_unique<NetPlay>(channel);
    net->allowExtensions(true);
    net->wantDistance(std::min(distance, net::WorldServer::kMaxViewerDistance));
    net->setOwnSkin(skin.data(), skin.size());
    return net;
}

std::unique_ptr<Game> startGame(WorldView& view, int distance, i64 nowMs,
                                audio::SoundEngine* sound, NetPlay* net, HostPlay* host,
                                Game::SoundScope scope)
{
    auto game = std::make_unique<Game>(*view.streamer, *view.chunks, nowMs);
    game->setMeshDistance(distance);
    game->setNet(net);
    game->setSound(sound, scope);
    game->setHost(host);
    game->begin();
    return game;
}

void applyPlacementRules(render::WorldStreamer& streamer, const settings::WorldSettings& rules)
{
    if (tick::TickWorld* tick = streamer.worldTick()) {
        tick->setImprovedFencePlacement(rules.improvedFencePlacement);
        tick->setImprovedSlabPlacement(rules.improvedSlabPlacement);
        tick->setBedrockBridging(rules.bedrockBridging);
    }
}

SessionEnd sessionEnd(const NetPlay* net)
{
    SessionEnd end;
    if (net != nullptr && net->closed()) {
        end.ended = true;
        end.title = net->closeTitle();
        end.detail = net->closeDetail();
    }
    return end;
}

int progressLine(const char* stage, u32 done, u32 total, const char* unit, char* out,
                 usize size)
{
    if (total == 0) {
        std::snprintf(out, size, "%s", stage);
        return -1;
    }
    std::snprintf(out, size, "%s: %u / %u %s", stage, unsigned(done), unsigned(total), unit);
    return int(u64(done) * 100 / total);
}

std::string unsavedLine(const render::WorldStreamer& streamer)
{
    const u32 lost = streamer.saveFailures();
    if (lost == 0) {
        return std::string();
    }
    char why[48];
    streamer.lastFailureText(why, sizeof(why));
    char line[96];
    std::snprintf(line, sizeof(line), "%u chunks not written (%s)", unsigned(lost), why);
    return line;
}

}  // namespace mc::play
