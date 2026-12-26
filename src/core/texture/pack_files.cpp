// See pack_files.hpp.

#include "core/texture/pack_files.hpp"

#include "core/util/memory.hpp"

namespace mc::texture {

namespace {

// An archive this small is held whatever the heap says.
constexpr usize kAlwaysHeld = 1u << 20;

// What has to stay free beside a held archive: the largest terrain.png there is,
// decoded and filtered (4 MB each), its own compressed bytes, and the sheets.
constexpr usize kDecodeRoom = 12u << 20;

}  // namespace

bool PackFiles::roomToHold() const
{
    if (archive_.size() <= kAlwaysHeld) {
        return true;
    }
    const usize free = heapFreeBytes();
    return free == 0 || free >= kDecodeRoom;  // 0 is a platform with no answer
}

PackError PackFiles::open()
{
    if (fs_.isDirectory(path_.c_str())) {
        state_ = State::Directory;
        return PackError::Ok;
    }
    if (!fs_.exists(path_.c_str())) {
        return PackError::NotFound;
    }
    archive_.clear();
    if (!fs_.readFile(path_.c_str(), &archive_, kMaxPackBytes)) {
        return PackError::ReadFailed;
    }
    if (zip_.open(archive_) != ZipError::Ok) {
        archive_ = std::vector<u8>();
        return PackError::NotAPack;
    }
    state_ = State::Archive;
    return PackError::Ok;
}

PackError PackFiles::read(std::string_view name, std::vector<u8>* out)
{
    out->clear();
    if (path_.empty()) {
        return PackError::NotFound;
    }
    if (state_ == State::Closed) {
        const PackError opened = open();
        if (opened != PackError::Ok) {
            return opened;
        }
    }

    if (state_ == State::Directory) {
        std::string file = path_;
        if (file.back() != '/') {
            file += '/';
        }
        file.append(name);
        if (!fs_.readFile(file.c_str(), out, kMaxPackBytes)) {
            return fs_.exists(file.c_str()) ? PackError::ReadFailed : PackError::NotFound;
        }
        return PackError::Ok;
    }

    PackError result = PackError::Ok;
    const ZipEntry* entry = zip_.find(name);
    if (entry == nullptr) {
        result = PackError::NotFound;
    } else if (zip_.read(*entry, out) != ZipError::Ok) {
        result = PackError::ReadFailed;
    }
    if (!roomToHold()) {
        zip_ = ZipArchive();
        archive_ = std::vector<u8>();
        state_ = State::Closed;
    }
    return result;
}

}  // namespace mc::texture
