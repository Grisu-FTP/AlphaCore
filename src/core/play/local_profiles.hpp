#pragma once

// **The local profiles**: the names a console keeps for the people who play beside
// its first player without an account of their own on it.
//
// Each is a guest to everything else (`UserRef::guest`): it plays under the first
// player's identity and is told apart from them by its number. The number is also
// what a world's save of them hangs on (`userTag`), so a profile keeps it through a
// new name, and nobody is given one that was used before: they would find the pack
// of whoever had it.
//
// A console that has never kept any starts with Guest 1 to 4, which are profiles
// like the others. **The file is what says it has**: once there is one, what is in it
// is all there is, and a list somebody emptied stays empty.

#include "core/io/file_system.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::play {

struct LocalProfile {
    int number = 0;  // from 1; see `UserRef::number`
    std::string name;
};

class LocalProfiles {
public:
    // The guests there are before anybody has made a profile.
    static constexpr int kPremade = 4;
    static constexpr int kMax = 32;
    static constexpr int kMaxNameChars = 16;

    // What can be said against a name.
    enum class Refusal : u8 { None, Empty, Taken, Full, Unknown };

    // A console that has never been used, until `load` says otherwise.
    LocalProfiles() { reset(); }

    // False when there is no file, which leaves the premade ones.
    bool load(io::FileSystem& fs, const std::string& path);
    bool save(io::FileSystem& fs, const std::string& path) const;

    const std::vector<LocalProfile>& list() const { return list_; }
    const LocalProfile* find(int number) const;
    bool full() const { return int(list_.size()) >= kMax; }

    // All three change the list only when they say `None`, and write nothing.
    Refusal add(std::string_view name, int* number = nullptr);
    Refusal rename(int number, std::string_view name);
    bool remove(int number);

    // A name nobody has yet, for the keyboard to open with.
    std::string freeName() const;

    // What a typed name becomes: one line, without what the font has no picture for,
    // at most `kMaxNameChars` characters of it. Empty when nothing is left.
    static std::string cleanName(std::string_view text);

private:
    void reset();
    bool used(std::string_view name, int except) const;

    std::vector<LocalProfile> list_;
    int next_ = 1;  // the next new one's number
};

}  // namespace mc::play
