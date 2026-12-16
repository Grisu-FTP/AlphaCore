#include "core/net/guest_saves.hpp"

#include "core/nbt/nbt.hpp"
#include "core/nbt/writer.hpp"
#include "core/net/player_sync.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mc::net {

namespace {

constexpr i32 kVersion = 1;

bool sameStacks(const std::vector<WireStack>& a, const std::vector<WireStack>& b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (usize i = 0; i < a.size(); ++i) {
        if (a[i].id != b[i].id || a[i].count != b[i].count || a[i].damage != b[i].damage) {
            return false;
        }
    }
    return true;
}

// **The length is the guest's to say, so it is not kept.** One array longer than
// the game has slots would make the whole file, everybody's saves, unreadable.
std::vector<WireStack> sized(const std::vector<WireStack>& stacks, int slots)
{
    std::vector<WireStack> out(stacks);
    out.resize(usize(slots));
    return out;
}

void writeStacks(nbt::Writer& w, std::string_view name, const std::vector<WireStack>& stacks)
{
    w.beginList(name, nbt::TagType::Compound);
    for (usize i = 0; i < stacks.size(); ++i) {
        if (stacks[i].empty()) {
            continue;
        }
        w.beginListElementCompound();
        w.writeByte("Slot", i8(i));
        w.writeShort("id", stacks[i].id);
        w.writeByte("Count", stacks[i].count);
        w.writeShort("Damage", stacks[i].damage);
        w.endCompound();
    }
    w.endList();
}

// Back into an array of `slots`, which is how the wire carries it and why an
// empty slot need not be written.
bool readStacks(nbt::Reader& r, int slots, std::vector<WireStack>* out)
{
    nbt::TagType element;
    i32 count = 0;
    if (!r.enterList(&element, &count)
        || (count != 0 && element != nbt::TagType::Compound)) {
        return false;
    }
    out->assign(usize(slots), WireStack{});
    for (i32 i = 0; i < count; ++i) {
        WireStack stack;
        int slot = -1;
        nbt::TagType type;
        std::string_view name;
        while (r.nextField(&type, &name)) {
            if (name == "Slot") {
                if (!nbt::expectType(r, type, nbt::TagType::Byte)) return false;
                slot = r.byteValue();
            } else if (name == "id") {
                if (!nbt::expectType(r, type, nbt::TagType::Short)) return false;
                stack.id = r.shortValue();
            } else if (name == "Count") {
                if (!nbt::expectType(r, type, nbt::TagType::Byte)) return false;
                stack.count = r.byteValue();
            } else if (name == "Damage") {
                if (!nbt::expectType(r, type, nbt::TagType::Short)) return false;
                stack.damage = r.shortValue();
            } else if (!r.skipValue(type)) {
                return false;
            }
        }
        if (!r.ok() || slot < 0 || slot >= slots) {
            return false;
        }
        (*out)[usize(slot)] = stack;
    }
    return r.ok();
}

bool enterNumbers(nbt::Reader& r, nbt::TagType type, nbt::TagType want, i32 expected)
{
    nbt::TagType element;
    i32 count = 0;
    return nbt::expectType(r, type, nbt::TagType::List) && r.enterList(&element, &count)
           && element == want && count == expected;
}

void writeSave(nbt::Writer& w, const GuestSave& save)
{
    w.writeByte("Kind", i8(save.key.kind));
    if (save.key.kind == GuestKey::Kind::Name) {
        w.writeString("Key", save.key.name);
    } else {
        w.writeByteArray("Id", ConstByteSpan(save.key.id.bytes, kSaveIdSize));
    }
    w.writeString("Name", save.name);
    w.writeLong("Serial", save.serial);
    if (save.placed) {
        w.beginList("Pos", nbt::TagType::Double);
        w.listDouble(save.x);
        w.listDouble(save.feetY);
        w.listDouble(save.z);
        w.endList();
        w.beginList("Rotation", nbt::TagType::Float);
        w.listFloat(save.yaw);
        w.listFloat(save.pitch);
        w.endList();
    }
    if (save.haveInventory) {
        writeStacks(w, "Inventory", save.main);
        writeStacks(w, "Armour", save.armour);
        writeStacks(w, "Crafting", save.crafting);
    }
    save.preserved.writeTo(w);
}

bool readSave(nbt::Reader& r, GuestSave* save)
{
    nbt::TagType type;
    std::string_view name;
    bool haveId = false;
    while (r.nextField(&type, &name)) {
        if (name == "Kind") {
            if (!nbt::expectType(r, type, nbt::TagType::Byte)) return false;
            const i8 kind = r.byteValue();
            if (kind < i8(GuestKey::Kind::Name) || kind > i8(GuestKey::Kind::Account)) {
                return false;
            }
            save->key.kind = GuestKey::Kind(kind);
        } else if (name == "Id") {
            if (!nbt::expectType(r, type, nbt::TagType::ByteArray)) return false;
            const ConstByteSpan id = r.byteArray();
            if (id.size() != kSaveIdSize) return false;
            std::copy(id.data(), id.data() + kSaveIdSize, save->key.id.bytes);
            haveId = true;
        } else if (name == "Key") {
            if (!nbt::expectType(r, type, nbt::TagType::String)) return false;
            save->key.name = std::string(r.string());
        } else if (name == "Name") {
            if (!nbt::expectType(r, type, nbt::TagType::String)) return false;
            save->name = std::string(r.string());
        } else if (name == "Serial") {
            if (!nbt::expectType(r, type, nbt::TagType::Long)) return false;
            save->serial = r.longValue();
        } else if (name == "Pos") {
            if (!enterNumbers(r, type, nbt::TagType::Double, 3)) return false;
            save->x = r.doubleValue();
            save->feetY = r.doubleValue();
            save->z = r.doubleValue();
            // A place that is not one sends them to the spawn point and keeps
            // the pack, as `repairPlayer` does for level.dat's.
            save->placed = std::isfinite(save->x) && std::isfinite(save->feetY)
                           && std::isfinite(save->z);
        } else if (name == "Rotation") {
            if (!enterNumbers(r, type, nbt::TagType::Float, 2)) return false;
            save->yaw = r.floatValue();
            save->pitch = r.floatValue();
            if (!std::isfinite(save->yaw)) save->yaw = 0.0f;
            if (!std::isfinite(save->pitch)) save->pitch = 0.0f;
        } else if (name == "Inventory") {
            if (!nbt::expectType(r, type, nbt::TagType::List)
                || !readStacks(r, kWireMainSlots, &save->main)) return false;
            save->haveInventory = true;
        } else if (name == "Armour") {
            if (!nbt::expectType(r, type, nbt::TagType::List)
                || !readStacks(r, kWireArmourSlots, &save->armour)) return false;
            save->haveInventory = true;
        } else if (name == "Crafting") {
            if (!nbt::expectType(r, type, nbt::TagType::List)
                || !readStacks(r, kWireCraftingSlots, &save->crafting)) return false;
        } else if (!save->preserved.capture(r, name, type)) {
            return false;
        }
    }
    if (!r.ok()) {
        return false;
    }
    return save->key.kind == GuestKey::Kind::Name
               ? !save->key.name.empty()
               : save->key.kind != GuestKey::Kind::None && haveId;
}

}  // namespace

bool operator==(const GuestKey& a, const GuestKey& b)
{
    if (a.kind != b.kind) {
        return false;
    }
    switch (a.kind) {
    case GuestKey::Kind::None:
        return true;
    case GuestKey::Kind::Name:
        return a.name == b.name;
    case GuestKey::Kind::Console:
    case GuestKey::Kind::Account:
        break;
    }
    return a.id == b.id;
}

GuestKey GuestSaves::keyFor(const std::string& name, const GuestIdentity& who)
{
    GuestKey key;
    if (who.known) {
        key.kind = who.linked ? GuestKey::Kind::Account : GuestKey::Kind::Console;
        key.id = who.linked ? who.account : who.console;
    } else if (!name.empty()) {
        key.kind = GuestKey::Kind::Name;
        key.name = name;
    }
    return key;
}

GuestKey GuestSaves::enter(const std::string& name, const GuestIdentity& who)
{
    const GuestKey key = keyFor(name, who);
    if (key.kind != GuestKey::Kind::Account || find(key) != nullptr) {
        return key;
    }
    GuestSave* newest = nullptr;
    for (int i = 0; i < who.consoleCount; ++i) {
        GuestKey console;
        console.kind = GuestKey::Kind::Console;
        console.id = who.consoles[i];
        GuestSave* save = findMutable(console);
        if (save != nullptr && (newest == nullptr || save->serial > newest->serial)) {
            newest = save;
        }
    }
    if (newest != nullptr) {
        newest->key = key;
        changed_ = true;
    }
    return key;
}

const GuestSave* GuestSaves::find(const GuestKey& key) const
{
    return const_cast<GuestSaves*>(this)->findMutable(key);
}

GuestSave* GuestSaves::findMutable(const GuestKey& key)
{
    if (key.kind == GuestKey::Kind::None) {
        return nullptr;
    }
    for (GuestSave& save : saves_) {
        if (save.key == key) {
            return &save;
        }
    }
    return nullptr;
}

// The record for `key`, made if there is none, and now the newest of them all.
GuestSave* GuestSaves::touch(const GuestKey& key, const std::string& name)
{
    if (key.kind == GuestKey::Kind::None) {
        return nullptr;
    }
    GuestSave* save = findMutable(key);
    if (save == nullptr) {
        if (saves_.size() >= kMaxGuests) {
            saves_.erase(std::min_element(saves_.begin(), saves_.end(),
                                          [](const GuestSave& a, const GuestSave& b) {
                                              return a.serial < b.serial;
                                          }));
        }
        saves_.push_back(GuestSave{});
        save = &saves_.back();
        save->key = key;
    }
    save->name = name;
    save->serial = ++serial_;
    changed_ = true;
    return save;
}

void GuestSaves::rememberPlace(const GuestKey& key, const std::string& name, double x,
                               double feetY, double z, float yaw, float pitch)
{
    if (!std::isfinite(x) || !std::isfinite(feetY) || !std::isfinite(z)) {
        return;
    }
    const GuestSave* known = find(key);
    if (known != nullptr && known->placed && known->x == x && known->feetY == feetY
        && known->z == z && known->yaw == yaw && known->pitch == pitch) {
        return;
    }
    if (GuestSave* save = touch(key, name)) {
        save->x = x;
        save->feetY = feetY;
        save->z = z;
        save->yaw = yaw;
        save->pitch = pitch;
        save->placed = true;
    }
}

void GuestSaves::rememberMain(const GuestKey& key, const std::string& name,
                              const std::vector<WireStack>& reported)
{
    const std::vector<WireStack> stacks = sized(reported, kWireMainSlots);
    const GuestSave* known = find(key);
    if (known != nullptr && known->haveInventory && sameStacks(known->main, stacks)) {
        return;
    }
    if (GuestSave* save = touch(key, name)) {
        save->main = stacks;
        save->haveInventory = true;
    }
}

void GuestSaves::rememberArmour(const GuestKey& key, const std::string& name,
                                const std::vector<WireStack>& reported)
{
    const std::vector<WireStack> stacks = sized(reported, kWireArmourSlots);
    const GuestSave* known = find(key);
    if (known != nullptr && known->haveInventory && sameStacks(known->armour, stacks)) {
        return;
    }
    if (GuestSave* save = touch(key, name)) {
        save->armour = stacks;
        save->haveInventory = true;
    }
}

// **It does not make a save have an inventory**: the client sends the main array in
// front of this one, and a grid alone would hand back an empty pack at the next login.
void GuestSaves::rememberCrafting(const GuestKey& key, const std::string& name,
                                  const std::vector<WireStack>& reported)
{
    const std::vector<WireStack> stacks = sized(reported, kWireCraftingSlots);
    const GuestSave* known = find(key);
    if (known != nullptr
        && sameStacks(sized(known->crafting, kWireCraftingSlots), stacks)) {
        return;
    }
    if (GuestSave* save = touch(key, name)) {
        save->crafting = stacks;
    }
}

bool GuestSaves::encode(std::vector<u8>* out)
{
    out->clear();
    nbt::Writer w(*out);
    w.beginRoot();
    w.writeInt("Version", kVersion);
    w.beginList("Guests", nbt::TagType::Compound);
    for (const GuestSave& save : saves_) {
        w.beginListElementCompound();
        writeSave(w, save);
        w.endCompound();
    }
    w.endList();
    preserved_.writeTo(w);
    w.endRoot();
    if (!w.ok()) {
        return false;
    }
    changed_ = false;
    return true;
}

bool GuestSaves::decode(ConstByteSpan bytes)
{
    nbt::Reader r(bytes);
    if (!r.enterRoot()) {
        return false;
    }
    GuestSaves read;
    bool sawGuests = false;
    nbt::TagType type;
    std::string_view name;
    while (r.nextField(&type, &name)) {
        if (name == "Version") {
            // A later layout is not this one with extra tags, or it would not
            // have needed a number.
            if (!nbt::expectType(r, type, nbt::TagType::Int) || r.intValue() != kVersion) {
                return false;
            }
        } else if (name == "Guests") {
            nbt::TagType element;
            i32 count = 0;
            if (sawGuests || !nbt::expectType(r, type, nbt::TagType::List)
                || !r.enterList(&element, &count)
                || (count != 0 && element != nbt::TagType::Compound)) {
                return false;
            }
            sawGuests = true;
            for (i32 i = 0; i < count; ++i) {
                GuestSave save;
                if (!readSave(r, &save)) {
                    return false;
                }
                read.serial_ = std::max(read.serial_, save.serial);
                read.saves_.push_back(std::move(save));
            }
        } else if (!read.preserved_.capture(r, name, type)) {
            return false;
        }
    }
    if (!r.ok() || !sawGuests) {
        return false;
    }
    *this = std::move(read);
    return true;
}

}  // namespace mc::net
