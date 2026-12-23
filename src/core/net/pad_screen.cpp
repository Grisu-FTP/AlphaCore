// A gamepad's screen. See pad_screen.hpp.

#include "core/net/pad_screen.hpp"

#include "core/net/wire.hpp"
#include "core/texture/pack_share.hpp"

#include <algorithm>
#include <cstring>

namespace mc::net::pad {

namespace {

enum Channel : u8 { kView = 1, kUi = 2, kTextures = 3, kWorld = 4, kMap = 5 };

constexpr link::Msg kTextureStart = link::Msg(50);
constexpr link::Msg kTextureData = link::Msg(51);
constexpr link::Msg kHeard = link::Msg(52);  // empty; what matters is the header
constexpr link::Msg kTileStart = link::Msg(53);
constexpr link::Msg kTileData = link::Msg(54);
constexpr link::Msg kPackStart = link::Msg(55);
constexpr link::Msg kPackData = link::Msg(56);

constexpr usize kTextureStartBytes = 2 + 2 + 1 + 2 + 2 + 4;
constexpr usize kTextureChunk = 1300;
constexpr usize kTileStartBytes = 2 + 1 + 4;
constexpr usize kPackStartBytes = 4 + 4;
// Packed, one is some ten kilobytes; this is more than it is unpacked.
constexpr usize kMaxTileBytes = 256u << 10;
// Compressed. A 4096 square of noise would be more, and no GUI sheet is one.
constexpr usize kMaxTextureBytes = 24u << 20;
constexpr usize kMaxTextures = 256;

// Its textures and its chunks share `kBulkPerPump`; this many of it go to the
// textures first, which the GUI is waiting for.
constexpr int kTexturesPerPump = 8;

// Where it is, whether there is anything, and then the three planes.
constexpr usize kMapHead = 4 + 4 + 1;
constexpr usize kMapPlanes = usize(map::kChunkSamples) * 4;
static_assert(kMapHead + kMapPlanes <= link::kMaxDatagram);
static_assert(sizeof(block::BlockId) == 2);
// Answers kept for a console that does not take them: some seconds' worth.
constexpr usize kMaxMapWaiting = 512;

usize putMapChunk(const MapChunk& chunk, u8* out)
{
    const u32 x = u32(chunk.at.x), z = u32(chunk.at.z);
    for (int i = 0; i < 4; ++i) {
        out[i] = u8(x >> (24 - 8 * i));
        out[4 + i] = u8(z >> (24 - 8 * i));
    }
    out[8] = chunk.found ? 1 : 0;
    if (!chunk.found) {
        return kMapHead;
    }
    u8* plane = out + kMapHead;
    for (int i = 0; i < map::kChunkSamples; ++i) {
        plane[i * 2] = u8(chunk.sample.surface[i] >> 8);
        plane[i * 2 + 1] = u8(chunk.sample.surface[i]);
    }
    plane += usize(map::kChunkSamples) * 2;
    std::memcpy(plane, chunk.sample.height, sizeof(chunk.sample.height));
    std::memcpy(plane + sizeof(chunk.sample.height), chunk.sample.depth,
                sizeof(chunk.sample.depth));
    return kMapHead + kMapPlanes;
}

bool getMapChunk(const u8* data, usize size, MapChunk* out)
{
    ByteReader in(data, size);
    u8 found = 0;
    if (!in.getI32(&out->at.x) || !in.getI32(&out->at.z) || !in.getU8(&found) || found > 1
        || in.remaining() != (found != 0 ? kMapPlanes : 0)) {
        return false;
    }
    out->found = found != 0;
    if (!out->found) {
        return true;
    }
    const u8* plane = data + kMapHead;
    for (int i = 0; i < map::kChunkSamples; ++i) {
        out->sample.surface[i] = block::BlockId(u16(plane[i * 2]) << 8 | plane[i * 2 + 1]);
    }
    plane += usize(map::kChunkSamples) * 2;
    std::memcpy(out->sample.height, plane, sizeof(out->sample.height));
    std::memcpy(out->sample.depth, plane + sizeof(out->sample.height),
                sizeof(out->sample.depth));
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// ScreenHost

ScreenHost::ScreenHost()
{
    frame_.resize(kMaxScreenDatagram);
}

u16 ScreenHost::begin(int index, u16 node)
{
    if (!valid(index)) {
        return 0;
    }
    if (++nextScreen_ == 0) {
        nextScreen_ = 1;
    }
    pads_[index] = std::make_unique<Pad>();
    Pad& pad = *pads_[index];
    pad.node = node;
    pad.screen = nextScreen_;
    return pad.screen;
}

void ScreenHost::end(int index)
{
    if (valid(index)) {
        pads_[index].reset();
    }
}

u8 ScreenHost::beginWorld(int index)
{
    if (!active(index)) {
        return 0;
    }
    if (++nextWorld_ == 0) {
        nextWorld_ = 1;
    }
    Pad& pad = *pads_[index];
    pad.worldNumber = nextWorld_;
    pad.world.reset(0);
    pad.mapAsked.clear();
    pad.mapOut.clear();
    return pad.worldNumber;
}

bool ScreenHost::sendWorld(int index, const u8* data, usize size)
{
    return active(index) && pads_[index]->worldNumber != 0
           && pads_[index]->world.queue(link::Msg::GamePacket, data, size, true);
}

const map::ChunkAt* ScreenHost::mapAsk(int index) const
{
    if (!active(index) || pads_[index]->mapAsked.empty()
        || pads_[index]->mapOut.size() >= usize(kMaxMapAsk)) {
        return nullptr;
    }
    return &pads_[index]->mapAsked.front();
}

void ScreenHost::dropMapAsk(int index)
{
    if (active(index) && !pads_[index]->mapAsked.empty()) {
        pads_[index]->mapAsked.erase(pads_[index]->mapAsked.begin());
    }
}

void ScreenHost::sendMap(int index, map::ChunkAt at, const map::MapChunkSample* sample)
{
    if (!active(index) || pads_[index]->worldNumber == 0
        || pads_[index]->mapOut.size() >= usize(kMaxMapAsk) * 2) {
        return;
    }
    pads_[index]->mapOut.emplace_back();
    MapChunk& chunk = pads_[index]->mapOut.back();
    chunk.at = at;
    chunk.found = sample != nullptr;
    if (sample != nullptr) {
        chunk.sample = *sample;
    }
}

void ScreenHost::hearMapAsk(Pad& pad, const u8* body, usize size)
{
    ByteReader in(body, size);
    u8 count = 0;
    if (!in.getU8(&count) || count > kMaxMapAsk || in.remaining() != usize(count) * 8) {
        return;
    }
    for (int i = 0; i < int(count); ++i) {
        map::ChunkAt at;
        in.getI32(&at.x);
        in.getI32(&at.z);
        const bool known = std::any_of(pad.mapAsked.begin(), pad.mapAsked.end(),
                                       [&](const map::ChunkAt& c) {
                                           return c.x == at.x && c.z == at.z;
                                       });
        if (!known && pad.mapAsked.size() < usize(kMaxMapAsk)) {
            pad.mapAsked.push_back(at);
        }
    }
}

void ScreenHost::setView(int index, const ViewState& view)
{
    if (active(index)) {
        encode(view, &pads_[index]->view);
        pads_[index]->viewFresh = true;
    }
}

void ScreenHost::clearView()
{
    for (auto& pad : pads_) {
        if (pad != nullptr) {
            pad->viewFresh = false;
        }
    }
}

void ScreenHost::setPicture(int index, int picture)
{
    if (active(index) && picture >= 0 && picture < kPictures
        && pads_[index]->picture != picture) {
        pads_[index]->picture = picture;
        pads_[index]->uiSent = false;
    }
}

void ScreenHost::setUi(int picture, FrameBytes packed, u32 nowMs)
{
    if (picture < 0 || picture >= kPictures) {
        return;
    }
    FrameBytes& ui = ui_[picture];
    ui = std::move(packed);
    for (auto& pad : pads_) {
        if (pad != nullptr && pad->picture == picture && ui != nullptr) {
            pad->ui.send(0, ui, nowMs);
            pad->uiSent = true;
        }
    }
}

void ScreenHost::setTexture(u16 id, u16 serial, int width, int height, FrameBytes whole, u16 from,
                            FrameBytes change)
{
    auto it = std::find_if(textures_.begin(), textures_.end(),
                           [&](const Texture& t) { return t.id == id; });
    if (it == textures_.end()) {
        textures_.emplace_back();
        it = textures_.end() - 1;
    }
    *it = Texture{id, serial, from, width, height, std::move(whole), std::move(change)};
}

void ScreenHost::clearTextures()
{
    textures_.clear();
    for (FrameBytes& ui : ui_) {
        ui.reset();
    }
}

void ScreenHost::setPanorama(int picture, u16 id, const FrameBytes* tiles)
{
    panoramaPicture_ = id != 0 && tiles != nullptr ? picture : -1;
    panorama_.id = panoramaPicture_ >= 0 ? id : u16(0);
    for (int i = 0; i < kPanoramaTiles; ++i) {
        panorama_.tiles[i] = panorama_.id != 0 ? tiles[i] : nullptr;
    }
}

// A tile that has begun goes on to its end, whatever is under the cursor by then.
bool ScreenHost::feedPanorama(Pad& pad)
{
    for (;;) {
        if (pad.tile == nullptr) {
            if (panorama_.id == 0 || pad.picture != panoramaPicture_) {
                return true;
            }
            auto had = std::find_if(pad.tables.begin(), pad.tables.end(),
                                    [&](const HasTiles& h) { return h.id == panorama_.id; });
            // The middle one first, as they are read.
            constexpr int kOrder[kPanoramaTiles] = {4, 1, 3, 5, 7, 0, 2, 6, 8};
            for (const int tile : kOrder) {
                const bool has = had != pad.tables.end() && (had->tiles >> tile & 1) != 0;
                if (!has && panorama_.tiles[tile] != nullptr
                    && !panorama_.tiles[tile]->empty()
                    && panorama_.tiles[tile]->size() <= kMaxTileBytes) {
                    pad.tile = panorama_.tiles[tile];
                    pad.tileOf = panorama_.id;
                    pad.tileAt = u8(tile);
                    pad.tileSent = 0;
                    pad.tileAnnounced = false;
                    break;
                }
            }
            if (pad.tile == nullptr) {
                return true;
            }
        }
        if (!pad.tileAnnounced) {
            body_.clear();
            ByteWriter w(&body_);
            w.putI16(i16(pad.tileOf));
            w.putU8(pad.tileAt);
            w.putI32(i32(pad.tile->size()));
            if (!pad.textures.queue(kTileStart, body_, true)) {
                return false;
            }
            pad.tileAnnounced = true;
        }
        while (pad.tileSent < pad.tile->size()) {
            const usize take = std::min(kTextureChunk, pad.tile->size() - pad.tileSent);
            if (!pad.textures.queue(kTileData, pad.tile->data() + pad.tileSent, take, true)) {
                return false;
            }
            pad.tileSent += take;
        }
        auto had = std::find_if(pad.tables.begin(), pad.tables.end(),
                                [&](const HasTiles& h) { return h.id == pad.tileOf; });
        if (had == pad.tables.end()) {
            if (pad.tables.size() == usize(kPanoramasKept)) {
                pad.tables.erase(pad.tables.begin());
            }
            pad.tables.push_back({pad.tileOf, 0});
            had = pad.tables.end() - 1;
        }
        had->tiles = u16(had->tiles | 1u << pad.tileAt);
        pad.tile.reset();
    }
}

void ScreenHost::setPack(u32 id, FrameBytes blob)
{
    packId_ = blob != nullptr && !blob->empty() ? id : 0;
    pack_ = packId_ != 0 ? std::move(blob) : nullptr;
}

// **Last of all**: the world is drawn in the gamepad's own pack until it is there.
void ScreenHost::feedPack(Pad& pad)
{
    if (pack_ == nullptr || pad.packHas == packId_) {
        return;
    }
    if (pad.packOutId != packId_) {
        pad.packOut = pack_;
        pad.packOutId = packId_;
        pad.packSent = 0;
        pad.packAnnounced = false;
    }
    if (!pad.packAnnounced) {
        body_.clear();
        ByteWriter w(&body_);
        w.putI32(i32(pad.packOutId));
        w.putI32(i32(pad.packOut->size()));
        if (!pad.textures.queue(kPackStart, body_, true)) {
            return;
        }
        pad.packAnnounced = true;
    }
    while (pad.packSent < pad.packOut->size()) {
        const usize take = std::min(kTextureChunk, pad.packOut->size() - pad.packSent);
        if (!pad.textures.queue(kPackData, pad.packOut->data() + pad.packSent, take, true)) {
            return;
        }
        pad.packSent += take;
    }
    pad.packHas = pad.packOutId;
    pad.packOut.reset();
}

// The next of what this one lacks, until its window is full.
bool ScreenHost::feedTextures(Pad& pad)
{
    for (;;) {
        if (pad.sending == nullptr) {
            for (const Texture& t : textures_) {
                auto had = std::find_if(pad.has.begin(), pad.has.end(),
                                        [&](const Has& h) { return h.id == t.id; });
                if (had != pad.has.end() && had->serial == t.serial) {
                    continue;
                }
                const bool change =
                    t.change != nullptr && had != pad.has.end() && had->serial == t.from;
                pad.sending = change ? t.change : t.whole;
                if (pad.sending == nullptr) {
                    continue;
                }
                pad.sendingWhole = !change;
                pad.sendingWhat = t;
                pad.sendingWhat.whole.reset();
                pad.sendingWhat.change.reset();
                pad.sent = 0;
                pad.announced = false;
                break;
            }
            if (pad.sending == nullptr) {
                return true;
            }
        }
        if (!pad.announced) {
            body_.clear();
            ByteWriter w(&body_);
            w.putI16(i16(pad.sendingWhat.id));
            w.putI16(i16(pad.sendingWhat.serial));
            w.putU8(pad.sendingWhole ? 1 : 0);
            w.putI16(i16(pad.sendingWhat.width));
            w.putI16(i16(pad.sendingWhat.height));
            w.putI32(i32(pad.sending->size()));
            if (!pad.textures.queue(kTextureStart, body_, true)) {
                return false;
            }
            pad.announced = true;
        }
        while (pad.sent < pad.sending->size()) {
            const usize take = std::min(kTextureChunk, pad.sending->size() - pad.sent);
            if (!pad.textures.queue(kTextureData, pad.sending->data() + pad.sent, take, true)) {
                return false;
            }
            pad.sent += take;
        }
        auto had = std::find_if(pad.has.begin(), pad.has.end(),
                                [&](const Has& h) { return h.id == pad.sendingWhat.id; });
        if (had == pad.has.end()) {
            pad.has.push_back({pad.sendingWhat.id, pad.sendingWhat.serial});
        } else {
            had->serial = pad.sendingWhat.serial;
        }
        pad.sending.reset();
    }
}

bool ScreenHost::put(Pad& pad, u8 channel, u8 world, usize size, link::Datagrams& datagrams)
{
    frame_[0] = channel;
    frame_[1] = u8(pad.screen >> 8);
    frame_[2] = u8(pad.screen);
    frame_[3] = world;
    return datagrams.send(pad.node, frame_.data(), kScreenHeader + size);
}

void ScreenHost::pump(u32 nowMs, link::Datagrams& datagrams, int bulk)
{
    usize size = 0;
    u16 node = 0;
    while (datagrams.receive(frame_.data(), frame_.size(), &size, &node)) {
        if (size <= kScreenHeader) {
            continue;
        }
        const u16 screen = u16(u16(frame_[1]) << 8 | frame_[2]);
        const u8* body = frame_.data() + kScreenHeader;
        const usize length = size - kScreenHeader;
        for (auto& held : pads_) {
            if (held == nullptr || held->node != node || held->screen != screen) {
                continue;
            }
            const auto nothing = [](void*, link::Msg, const u8*, usize) {};
            switch (frame_[0]) {
            case kUi:
                held->ui.receive(body, length, nowMs);
                break;
            case kTextures:
                held->textures.receive(body, length, nowMs, nothing, nullptr);
                break;
            case kWorld:
                if (frame_[3] == held->worldNumber) {
                    held->world.receive(body, length, nowMs, nothing, nullptr);
                }
                break;
            case kMap:
                if (frame_[3] == held->worldNumber && frame_[3] != 0) {
                    hearMapAsk(*held, body, length);
                }
                break;
            default:
                break;
            }
        }
    }

    u8* body = frame_.data() + kScreenHeader;
    const usize room = frame_.size() - kScreenHeader;
    // What is looked at first, for everybody; then the bulk in turns.
    for (auto& pad : pads_) {
        if (pad == nullptr) {
            continue;
        }
        if (pad->viewFresh && pad->view.size() <= room) {
            std::memcpy(body, pad->view.data(), pad->view.size());
            put(*pad, kView, 0, pad->view.size(), datagrams);
        }
        pad->viewFresh = false;
        if (!pad->uiSent && ui_[pad->picture] != nullptr) {
            pad->ui.send(0, ui_[pad->picture], nowMs);  // it came after the last change
            pad->uiSent = true;
        }
        while (pad->ui.next(nowMs, body, room, &size)) {
            if (!put(*pad, kUi, 0, size, datagrams)) {
                pad->ui.putBack();
                break;
            }
        }
        if (feedTextures(*pad) && feedPanorama(*pad)) {
            feedPack(*pad);
        }
    }

    int left = bulk;
    turn_ = (turn_ + 1) % kMax;
    int maps = std::min(left, kMapPerPump);
    for (int round = 0; round < kMapPerPump && maps > 0; ++round) {
        for (int i = 0; i < kMax && maps > 0; ++i) {
            Pad* pad = pads_[(turn_ + i) % kMax].get();
            if (pad == nullptr || pad->mapOut.empty()) {
                continue;
            }
            const usize length = putMapChunk(pad->mapOut.front(), body);
            --maps;
            if (put(*pad, kMap, pad->worldNumber, length, datagrams)) {
                pad->mapOut.erase(pad->mapOut.begin());
                --left;
            }
        }
    }
    for (const bool textures : {true, false}) {
        int share = textures ? std::min(left, kTexturesPerPump) : left;
        left -= share;
        bool more = true;
        while (more && share > 0) {
            more = false;
            for (int i = 0; i < kMax && share > 0; ++i) {
                Pad* pad = pads_[(turn_ + i) % kMax].get();
                if (pad == nullptr || (!textures && pad->worldNumber == 0)) {
                    continue;
                }
                link::Peer& peer = textures ? pad->textures : pad->world;
                if (!peer.nextDatagram(nowMs, body, std::min(room, link::kMaxDatagram), &size)) {
                    continue;
                }
                // One the radio refuses is one it lost: the peer sends it again.
                put(*pad, textures ? kTextures : kWorld, textures ? u8(0) : pad->worldNumber,
                    size, datagrams);
                --share;
                more = true;
            }
        }
        left += share;
    }
}

// ---------------------------------------------------------------------------
// ScreenClient

ScreenClient::ScreenClient()
{
    frame_.resize(kMaxScreenDatagram);
}

void ScreenClient::follow(u16 screen, u8 world, u32 nowMs)
{
    if (screen != screen_) {
        screen_ = screen;
        texturePeer_.reset(nowMs);
        uiParts_.reset();
        view_.reset();
        ui_.clear();
        next_.clear();
        later_.clear();
        nextWaits_ = laterWaits_ = false;
        textures_.clear();
        in_.clear();
        inSize_ = 0;
        panoramas_.clear();
        tileIn_.clear();
        tileSize_ = 0;
        packId_ = packInId_ = 0;
        packSize_ = 0;
        packIn_ = std::vector<u8>();
        pack_.reset();
        ++uiSerial_;
        world_ = 0;
    }
    if (world != world_) {
        world_ = world;
        worldPeer_.reset(nowMs);
        worldBytes_.clear();
        mapWanted_.clear();
        mapChunks_.clear();
        view_.reset();
    }
}

void ScreenClient::askMap(const map::ChunkAt* chunks, int count)
{
    mapWanted_.assign(chunks, chunks + std::clamp(count, 0, kMaxMapAsk));
}

void ScreenClient::receive(const u8* data, usize size, u32 nowMs, u32 nowUs)
{
    if (size <= kScreenHeader || screen_ == 0
        || u16(u16(data[1]) << 8 | data[2]) != screen_) {
        return;
    }
    const u8* body = data + kScreenHeader;
    const usize length = size - kScreenHeader;
    switch (data[0]) {
    case kView: {
        ViewState state;
        if (decode(body, length, &state)) {
            view_.add(state, nowUs);
        }
        break;
    }
    case kUi:
        if (uiParts_.receive(body, length, nowMs)) {
            const bool behind = nextWaits_;
            (behind ? laterWaits_ : nextWaits_) =
                unpackUi(uiParts_.bytes().data(), uiParts_.bytes().size(), &scratch_,
                         behind ? &later_ : &next_);
            tryUi();
        }
        break;
    case kTextures:
        texturePeer_.receive(body, length, nowMs, &ScreenClient::onTexture, this);
        texturesHeard_ = true;
        break;
    case kWorld:
        if (data[3] == world_ && world_ != 0) {
            worldPeer_.receive(body, length, nowMs, &ScreenClient::onWorld, this);
            worldHeard_ = true;
        }
        break;
    case kMap:
        if (data[3] == world_ && world_ != 0 && mapChunks_.size() < kMaxMapWaiting) {
            mapChunks_.emplace_back();
            if (!getMapChunk(body, length, &mapChunks_.back())) {
                mapChunks_.pop_back();
            }
        }
        break;
    default:
        break;
    }
}

void ScreenClient::onWorld(void* ctx, link::Msg kind, const u8* body, usize size)
{
    if (kind == link::Msg::GamePacket) {
        std::vector<u8>& bytes = static_cast<ScreenClient*>(ctx)->worldBytes_;
        bytes.insert(bytes.end(), body, body + size);
    }
}

void ScreenClient::onTexture(void* ctx, link::Msg kind, const u8* body, usize size)
{
    ScreenClient& self = *static_cast<ScreenClient*>(ctx);
    if (kind == kTileStart || kind == kTileData) {
        self.onTile(kind, body, size);
        return;
    }
    if (kind == kPackStart || kind == kPackData) {
        self.onPack(kind, body, size);
        return;
    }
    if (kind == kTextureStart) {
        ByteReader in(body, size);
        i16 id = 0, serial = 0, width = 0, height = 0;
        u8 whole = 0;
        i32 total = 0;
        self.inSize_ = 0;
        self.in_.clear();
        if (size < kTextureStartBytes || !in.getI16(&id) || !in.getI16(&serial)
            || !in.getU8(&whole) || !in.getI16(&width) || !in.getI16(&height)
            || !in.getI32(&total) || total <= 0 || usize(total) > kMaxTextureBytes) {
            return;
        }
        self.inId_ = u16(id);
        self.inSerial_ = u16(serial);
        self.inWhole_ = whole != 0;
        self.inWidth_ = width;
        self.inHeight_ = height;
        self.inSize_ = usize(total);
        return;
    }
    if (kind != kTextureData || self.inSize_ == 0
        || self.in_.size() + size > self.inSize_) {
        return;
    }
    self.in_.insert(self.in_.end(), body, body + size);
    if (self.in_.size() == self.inSize_) {
        self.finishTexture();
        self.inSize_ = 0;
        self.in_.clear();
    }
}

void ScreenClient::onPack(link::Msg kind, const u8* body, usize size)
{
    if (kind == kPackStart) {
        ByteReader in(body, size);
        i32 id = 0, total = 0;
        packSize_ = 0;
        packIn_ = std::vector<u8>();
        if (size < kPackStartBytes || !in.getI32(&id) || !in.getI32(&total) || id == 0
            || total <= 0 || usize(total) > texture::maxSharedPackBytes()) {
            return;
        }
        packInId_ = u32(id);
        packSize_ = usize(total);
        packIn_.reserve(packSize_);
        return;
    }
    if (packSize_ == 0 || packIn_.size() + size > packSize_) {
        return;
    }
    packIn_.insert(packIn_.end(), body, body + size);
    if (packIn_.size() < packSize_) {
        return;
    }
    pack_ = std::make_shared<const std::vector<u8>>(std::move(packIn_));
    packId_ = packInId_;
    packIn_ = std::vector<u8>();
    packSize_ = 0;
}

void ScreenClient::onTile(link::Msg kind, const u8* body, usize size)
{
    if (kind == kTileStart) {
        ByteReader in(body, size);
        i16 id = 0;
        u8 tile = 0;
        i32 total = 0;
        tileSize_ = 0;
        tileIn_.clear();
        if (size < kTileStartBytes || !in.getI16(&id) || !in.getU8(&tile) || !in.getI32(&total)
            || tile >= kPanoramaTiles || total <= 0 || usize(total) > kMaxTileBytes) {
            return;
        }
        tileOf_ = u16(id);
        tileAt_ = tile;
        tileSize_ = usize(total);
        return;
    }
    if (tileSize_ == 0 || tileIn_.size() + size > tileSize_) {
        return;
    }
    tileIn_.insert(tileIn_.end(), body, body + size);
    if (tileIn_.size() < tileSize_) {
        return;
    }
    auto at = std::find_if(panoramas_.begin(), panoramas_.end(),
                           [&](const PanoramaWorld& p) { return p.id == tileOf_; });
    if (at == panoramas_.end()) {
        if (panoramas_.size() == usize(kPanoramasKept)) {
            panoramas_.erase(panoramas_.begin());
        }
        panoramas_.emplace_back();
        at = panoramas_.end() - 1;
        at->id = tileOf_;
    }
    at->tiles[tileAt_] = std::make_shared<std::vector<u8>>(std::move(tileIn_));
    tileIn_ = std::vector<u8>();
    tileSize_ = 0;
}

const PanoramaWorld* ScreenClient::panorama(u16 id) const
{
    for (const PanoramaWorld& world : panoramas_) {
        if (world.id == id) {
            return &world;
        }
    }
    return nullptr;
}

ScreenClient::Texture* ScreenClient::find(u16 id)
{
    for (auto& texture : textures_) {
        if (texture->id == id) {
            return texture.get();
        }
    }
    return nullptr;
}

void ScreenClient::finishTexture()
{
    Texture* texture = find(inId_);
    if (texture == nullptr) {
        if (textures_.size() >= kMaxTextures) {
            return;
        }
        textures_.push_back(std::make_unique<Texture>());
        texture = textures_.back().get();
        texture->id = inId_;
    }
    if (!unpackImage(in_.data(), in_.size(), inWidth_, inHeight_, inWhole_, &scratch_,
                     &texture->image)) {
        return;
    }
    texture->serial = inSerial_;
    texture->ready = true;
    texture->fresh = true;
    tryUi();
}

bool ScreenClient::complete(const UiFrame& frame)
{
    for (const UiTexture& wanted : frame.textures) {
        const Texture* have = find(wanted.id);
        if (have == nullptr || !have->ready || i16(u16(have->serial - wanted.serial)) < 0) {
            return false;
        }
    }
    return true;
}

void ScreenClient::tryUi()
{
    if (laterWaits_ && complete(later_)) {
        std::swap(ui_, later_);
        nextWaits_ = laterWaits_ = false;
        ++uiSerial_;
    } else if (nextWaits_ && complete(next_)) {
        std::swap(ui_, next_);
        std::swap(next_, later_);
        nextWaits_ = laterWaits_;
        laterWaits_ = false;
        ++uiSerial_;
    }
}

bool ScreenClient::takeTexture(u16* id, const UiImage** image)
{
    for (auto& texture : textures_) {
        if (texture->fresh) {
            texture->fresh = false;
            *id = texture->id;
            *image = &texture->image;
            return true;
        }
    }
    return false;
}

void ScreenClient::pump(u32 nowMs, link::Datagrams& datagrams, u16 node)
{
    if (screen_ == 0) {
        return;
    }
    u8* body = frame_.data() + kScreenHeader;
    const usize room = frame_.size() - kScreenHeader;
    usize size = 0;
    const auto put = [&](u8 channel, u8 world) {
        frame_[0] = channel;
        frame_[1] = u8(screen_ >> 8);
        frame_[2] = u8(screen_);
        frame_[3] = world;
        datagrams.send(node, frame_.data(), kScreenHeader + size);
    };
    while (uiParts_.next(nowMs, body, room, &size)) {
        put(kUi, 0);
    }
    if (!mapWanted_.empty()) {
        u8* out = body;
        *out++ = u8(mapWanted_.size());
        for (const map::ChunkAt& at : mapWanted_) {
            for (const u32 v : {u32(at.x), u32(at.z)}) {
                for (int shift = 24; shift >= 0; shift -= 8) {
                    *out++ = u8(v >> shift);
                }
            }
        }
        size = usize(out - body);
        mapWanted_.clear();
        put(kMap, world_);
    }
    if (texturesHeard_) {
        texturesHeard_ = false;
        texturePeer_.queue(kHeard, nullptr, 0, false);
    }
    if (worldHeard_) {
        worldHeard_ = false;
        worldPeer_.queue(kHeard, nullptr, 0, false);
    }
    const usize limit = std::min(room, link::kMaxDatagram);
    while (texturePeer_.nextDatagram(nowMs, body, limit, &size)) {
        put(kTextures, 0);
    }
    while (world_ != 0 && worldPeer_.nextDatagram(nowMs, body, limit, &size)) {
        put(kWorld, world_);
    }
}

}  // namespace mc::net::pad
