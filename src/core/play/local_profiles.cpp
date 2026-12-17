// The local profiles and the file they are kept in. See local_profiles.hpp.

#include "core/play/local_profiles.hpp"

#include "core/net/wire.hpp"
#include "core/play/player_profile.hpp"
#include "core/settings/ini.hpp"
#include "core/texture/font.hpp"

#include <algorithm>

namespace mc::play {

namespace {

constexpr usize kMaxFileBytes = 64u << 10;
constexpr int kMaxNumber = 0xFFFF;  // `UserRef::number`

}  // namespace

void LocalProfiles::reset()
{
    list_.clear();
    for (int number = 1; number <= kPremade; ++number) {
        list_.push_back(LocalProfile{number, guestName(number)});
    }
    next_ = kPremade + 1;
}

bool LocalProfiles::load(io::FileSystem& fs, const std::string& path)
{
    reset();
    if (!fs.exists(path.c_str())) {
        return false;
    }
    // There is a file, so the premade ones are only what it says is left of them.
    list_.clear();
    std::vector<u8> bytes;
    if (!fs.readFile(path.c_str(), &bytes, kMaxFileBytes)) {
        return true;
    }
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::string_view key, value;
    int number = 0;
    while (settings::nextEntry(&text, &key, &value)) {
        int parsed = 0;
        if (key == "next") {
            if (settings::parseInt(value, &parsed)) {
                next_ = std::max(next_, std::min(parsed, kMaxNumber + 1));
            }
        } else if (key == "profile") {
            const bool ok = settings::parseInt(value, &parsed) && parsed >= 1
                            && parsed <= kMaxNumber && find(parsed) == nullptr;
            number = ok ? parsed : 0;
        } else if (key == "name" && number != 0) {
            const std::string name = cleanName(value);
            if (!name.empty() && !full()) {
                list_.push_back(LocalProfile{number, name});
            }
            next_ = std::max(next_, number + 1);
            number = 0;
        }
    }
    return true;
}

bool LocalProfiles::save(io::FileSystem& fs, const std::string& path) const
{
    std::string text = "# Local profiles: who can play beside the first player without an\n"
                       "# account. A profile= number and the name= under it. Worlds know a\n"
                       "# profile by its number, and next= is the one a new profile gets.\n"
                       "# Delete this file to have Guest 1 to 4 again.\n"
                       "next=";
    text += std::to_string(next_);
    text += '\n';
    for (const LocalProfile& profile : list_) {
        text += "\nprofile=";
        text += std::to_string(profile.number);
        text += "\nname=";
        text += profile.name;
        text += '\n';
    }
    return fs.writeFileAtomic(
        path.c_str(), ConstByteSpan(reinterpret_cast<const u8*>(text.data()), text.size()));
}

const LocalProfile* LocalProfiles::find(int number) const
{
    for (const LocalProfile& profile : list_) {
        if (profile.number == number) {
            return &profile;
        }
    }
    return nullptr;
}

bool LocalProfiles::used(std::string_view name, int except) const
{
    for (const LocalProfile& profile : list_) {
        if (profile.number != except && profile.name == name) {
            return true;
        }
    }
    return false;
}

LocalProfiles::Refusal LocalProfiles::add(std::string_view typed, int* number)
{
    const std::string name = cleanName(typed);
    if (name.empty()) {
        return Refusal::Empty;
    }
    if (full() || next_ > kMaxNumber) {
        return Refusal::Full;
    }
    if (used(name, 0)) {
        return Refusal::Taken;
    }
    if (number != nullptr) {
        *number = next_;
    }
    list_.push_back(LocalProfile{next_, name});
    ++next_;
    return Refusal::None;
}

LocalProfiles::Refusal LocalProfiles::rename(int number, std::string_view typed)
{
    const std::string name = cleanName(typed);
    if (name.empty()) {
        return Refusal::Empty;
    }
    if (used(name, number)) {
        return Refusal::Taken;
    }
    for (LocalProfile& profile : list_) {
        if (profile.number == number) {
            profile.name = name;
            return Refusal::None;
        }
    }
    return Refusal::Unknown;
}

bool LocalProfiles::remove(int number)
{
    for (usize i = 0; i < list_.size(); ++i) {
        if (list_[i].number == number) {
            list_.erase(list_.begin() + std::ptrdiff_t(i));
            return true;
        }
    }
    return false;
}

std::string LocalProfiles::freeName() const
{
    for (int number = 1;; ++number) {
        std::string name = guestName(number);
        if (!used(name, 0)) {
            return name;
        }
    }
}

std::string LocalProfiles::cleanName(std::string_view text)
{
    text = settings::trim(text);
    std::string out;
    int chars = 0;
    usize pos = 0;
    while (pos < text.size() && chars < kMaxNameChars) {
        const u32 cp = net::nextUtf8(text, &pos);
        // A section sign would colour the rest of the line it is drawn in.
        if (cp < 0x20 || cp == 0x7F || cp == 0xA7 || (cp != ' ' && texture::fontGlyph(cp) < 0)) {
            continue;
        }
        net::appendUtf8(cp, &out);
        ++chars;
    }
    return std::string(settings::trim(out));
}

}  // namespace mc::play
