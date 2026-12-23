#pragma once

// **A texture pack as one blob, for another console**, and that blob as a
// read-only file system the pack builders can open as they open the card.
//
// A paired Switch draws the host's world in the host's pack (core/net/pad_screen.hpp
// carries it). It is not written to the other console's card: the builders turn it
// into textures once, and after that nothing reads it, so it lives as long as it is
// being applied. A pack is a zip or a folder of loose files; a zip goes as the one
// file it is, a folder as each file under it, by its path inside the pack.
//
// Layout, all integers big-endian:
//
//   "APK1"  u16 files  { u16 nameLength  name  u32 size  bytes } * files
//
// An empty name is the pack itself, which is then a zip; any other is a path inside
// a folder pack. Names are relative, with `/` between parts and no `..`.

#include "core/io/file_system.hpp"
#include "core/util/types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace mc::texture {

// What the files of a pack may add up to (`kMaxPackBytes`, atlas_image.hpp), and
// the blob with its names and sizes besides.
inline constexpr usize kMaxSharedPackFiles = 512;
usize maxSharedPackBytes();

// The pack at `path` (a zip or a folder, as `packPath` gives it), into `*out`.
// False when it is not there, cannot be read, or is larger than the limits.
bool sharePack(io::FileSystem& fs, const std::string& path, std::vector<u8>* out);

// **A blob as the pack at `root()`**: `isDirectory(root())` for a folder pack, a
// file there for a zip. Reads only; every write fails. The bytes are kept, not
// copied, and must not change while it is open.
class SharedPack : public io::FileSystem {
public:
    static constexpr const char* kRoot = "shared:/pack";

    // False when the bytes are not such a blob; the pack is then empty.
    bool open(std::shared_ptr<const std::vector<u8>> blob);
    const char* root() const { return kRoot; }

    bool readFile(const char* path, std::vector<u8>* out, usize maxSize) override;
    bool writeFileAtomic(const char*, ConstByteSpan) override { return false; }
    bool exists(const char* path) override;
    bool isDirectory(const char* path) override;
    bool fileSize(const char* path, usize* out) override;
    bool makeDirectories(const char*) override { return false; }
    bool removeFile(const char*) override { return false; }
    bool removeDirectory(const char*) override { return false; }
    bool listDirectory(const char* path, void* context, io::DirVisitor visit) override;
    std::unique_ptr<io::RandomAccessFile> openRandomAccess(const char*, bool) override
    {
        return nullptr;
    }
    bool rename(const char*, const char*) override { return false; }

private:
    struct File {
        std::string path;  // as asked for: `kRoot`, or `kRoot` / name
        usize offset = 0;
        usize size = 0;
    };
    const File* find(const char* path) const;

    std::shared_ptr<const std::vector<u8>> blob_;
    std::vector<File> files_;
};

}  // namespace mc::texture
