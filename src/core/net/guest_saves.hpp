#pragma once

// What a host remembers about everybody who has played in its world: where they
// were and what they were carrying.
//
// A guest has no `level.dat` here -- their world is on the other console -- so
// this is the whole of their save. It is one file in the world folder
// (`world::kGuestSavesName`), read when a world is hosted and written with
// level.dat.
//
// **Three kinds of save, and a guest plays exactly one.**
//
//   * *Account*: the consoles linked to one AlphaComputer account share it, so
//     the same person comes back to the same pack from any of them.
//   * *Console*: a console on no account, by the id the server gives it.
//   * *Name*: somebody nobody vouched for, which is everyone on local wireless.
//     Its own namespace, so a name can never reach either of the other two.
//
// **The first time an account is seen here it has no save, and its consoles may
// have several.** The newest of them *becomes* the account's. It is moved, not
// copied: a copy would hand the same pack out twice once that console left the
// account. The others are not touched, and neither is a console linked later,
// so each is still there to go back to after an unlink.
//
// Everything is one file because the move is then one atomic write. It is NBT,
// uncompressed: a guest is about 1.5 KB.

#include "core/nbt/preserved.hpp"
#include "core/net/guest_identity.hpp"
#include "core/net/packets.hpp"
#include "core/util/span.hpp"
#include "core/util/types.hpp"

#include <string>
#include <vector>

namespace mc::net {

// Which save. `None` is a guest that cannot be remembered: no name, and nobody
// to say who they are.
struct GuestKey {
    enum class Kind : u8 {
        None = 0,
        Name = 1,
        Console = 2,
        Account = 3,
    };

    Kind kind = Kind::None;
    SaveId id;         // Console and Account
    std::string name;  // Name
};

bool operator==(const GuestKey& a, const GuestKey& b);

struct GuestSave {
    GuestKey key;
    // The name they last played under. For a person reading the file; nothing
    // looks anybody up by it unless it is the key.
    std::string name;

    // **When, as an order and not a time.** "The newest" is all anybody asks,
    // and a console's clock can be wrong or be set back.
    i64 serial = 0;

    // False until they have stood somewhere of their own accord, and then the
    // numbers below are nobody's position.
    bool placed = false;
    double x = 0.0, feetY = 0.0, z = 0.0;
    float yaw = 0.0f, pitch = 0.0f;

    bool haveInventory = false;
    std::vector<WireStack> main;
    std::vector<WireStack> armour;
    // The 2 x 2 grid, which keeps what is left in it. Empty in a file from
    // before 2026-12-16, and an older build carries it through `preserved`.
    std::vector<WireStack> crafting;

    nbt::PreservedTags preserved;
};

class GuestSaves {
public:
    // **The most guests one world remembers.** A bound on a file that otherwise
    // only grows; past it, whoever has been away longest is forgotten.
    static constexpr usize kMaxGuests = 512;

    // Which save this guest plays, without changing anything.
    static GuestKey keyFor(const std::string& name, const GuestIdentity& who);

    // **The same, and the account's save is made if this is its first visit**:
    // see the note at the top.
    GuestKey enter(const std::string& name, const GuestIdentity& who);

    // Null when there is nothing under that key. Valid until the next call that
    // is not const.
    const GuestSave* find(const GuestKey& key) const;

    void rememberPlace(const GuestKey& key, const std::string& name, double x, double feetY,
                       double z, float yaw, float pitch);
    void rememberMain(const GuestKey& key, const std::string& name,
                      const std::vector<WireStack>& stacks);
    void rememberArmour(const GuestKey& key, const std::string& name,
                        const std::vector<WireStack>& stacks);
    void rememberCrafting(const GuestKey& key, const std::string& name,
                          const std::vector<WireStack>& stacks);

    // Something here is not in what `encode` last wrote or `decode` last read.
    bool changed() const { return changed_; }

    bool encode(std::vector<u8>* out);

    // False for anything that is not a whole file of ours, and then this is
    // left as it was.
    bool decode(ConstByteSpan bytes);

    usize size() const { return saves_.size(); }

private:
    GuestSave* findMutable(const GuestKey& key);
    GuestSave* touch(const GuestKey& key, const std::string& name);

    std::vector<GuestSave> saves_;
    i64 serial_ = 0;
    bool changed_ = false;
    nbt::PreservedTags preserved_;
};

}  // namespace mc::net
