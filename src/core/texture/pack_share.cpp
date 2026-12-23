// A pack as one blob, and the blob as a file system. See pack_share.hpp.

#include "core/texture/pack_share.hpp"

#include "core/texture/atlas_image.hpp"

#include <algorithm>
#include <cstring>

namespace mc::texture {

namespace {

constexpr char kMagic[4] = {'A', 'P', 'K', '1'};
// A folder pack's tree is a few levels deep (`gui/`, `armor/`, `mob/`); more is
// somebody's backup folder, not a pack.
constexpr int kMaxDepth = 4;

void putU16(std::vector<u8>* out, usize v)
{
    out->push_back(u8(v >> 8));
    out->push_back(u8(v));
}

void putU32(std::vector<u8>* out, usize v)
{
    out->push_back(u8(v >> 24));
    out->push_back(u8(v >> 16));
    out->push_back(u8(v >> 8));
    out->push_back(u8(v));
}

bool safeName(const std::string& name)
{
    if (name.empty() || name.size() >= io::kMaxNameLength || name.front() == '/'
        || name.back() == '/' || name.find('\\') != std::string::npos
        || name.find(':') != std::string::npos || name.find("//") != std::string::npos) {
        return false;
    }
    usize start = 0;
    while (start <= name.size()) {
        const usize end = std::min(name.find('/', start), name.size());
        const std::string part = name.substr(start, end - start);
        if (part == "." || part == "..") {
            return false;
        }
        start = end + 1;
    }
    return true;
}

struct Listing {
    std::vector<std::string> files;
    std::vector<std::string> dirs;
};

bool collect(void* context, const io::DirEntry& entry)
{
    Listing& list = *static_cast<Listing*>(context);
    (entry.isDirectory ? list.dirs : list.files).emplace_back(entry.name);
    return true;
}

// Every file under `dir`, by its path from the pack's root. No file is touched
// inside a visitor (pack_list.hpp's rule).
bool walk(io::FileSystem& fs, const std::string& dir, const std::string& prefix, int depth,
          std::vector<std::string>* out)
{
    Listing list;
    if (!fs.listDirectory(dir.c_str(), &list, collect)) {
        return false;
    }
    for (const std::string& name : list.files) {
        if (out->size() >= kMaxSharedPackFiles) {
            return false;
        }
        out->push_back(prefix + name);
    }
    if (depth + 1 >= kMaxDepth) {
        return true;
    }
    for (const std::string& name : list.dirs) {
        if (!walk(fs, dir + "/" + name, prefix + name + "/", depth + 1, out)) {
            return false;
        }
    }
    return true;
}

}  // namespace

usize maxSharedPackBytes()
{
    return kMaxPackBytes + 6 + kMaxSharedPackFiles * (2 + io::kMaxNameLength + 4);
}

bool sharePack(io::FileSystem& fs, const std::string& path, std::vector<u8>* out)
{
    out->clear();
    out->insert(out->end(), kMagic, kMagic + 4);
    if (!fs.isDirectory(path.c_str())) {
        std::vector<u8> zip;
        if (!fs.readFile(path.c_str(), &zip, kMaxPackBytes) || zip.empty()) {
            return false;
        }
        putU16(out, 1);
        putU16(out, 0);
        putU32(out, zip.size());
        out->insert(out->end(), zip.begin(), zip.end());
        return true;
    }
    std::vector<std::string> names;
    if (!walk(fs, path, "", 0, &names)) {
        return false;
    }
    putU16(out, 0);  // filled in below: some may be left out
    usize files = 0, total = 0;
    std::vector<u8> bytes;
    for (const std::string& name : names) {
        if (!safeName(name)) {
            continue;
        }
        bytes.clear();
        const std::string file = path + "/" + name;
        if (!fs.readFile(file.c_str(), &bytes, kMaxPackBytes - total)) {
            return false;
        }
        total += bytes.size();
        putU16(out, name.size());
        out->insert(out->end(), name.begin(), name.end());
        putU32(out, bytes.size());
        out->insert(out->end(), bytes.begin(), bytes.end());
        ++files;
    }
    (*out)[4] = u8(files >> 8);
    (*out)[5] = u8(files);
    return true;
}

bool SharedPack::open(std::shared_ptr<const std::vector<u8>> blob)
{
    blob_.reset();
    files_.clear();
    if (blob == nullptr || blob->size() < 6 || blob->size() > maxSharedPackBytes()
        || std::memcmp(blob->data(), kMagic, 4) != 0) {
        return false;
    }
    const std::vector<u8>& b = *blob;
    const usize count = usize(b[4]) << 8 | b[5];
    if (count == 0 || count > kMaxSharedPackFiles) {
        return false;
    }
    usize at = 6;
    std::vector<File> files;
    for (usize i = 0; i < count; ++i) {
        if (b.size() - at < 2) {
            return false;
        }
        const usize nameLength = usize(b[at]) << 8 | b[at + 1];
        at += 2;
        if (b.size() - at < nameLength + 4) {
            return false;
        }
        const std::string name(reinterpret_cast<const char*>(b.data() + at), nameLength);
        at += nameLength;
        const usize size = usize(b[at]) << 24 | usize(b[at + 1]) << 16 | usize(b[at + 2]) << 8
                           | b[at + 3];
        at += 4;
        if (b.size() - at < size) {
            return false;
        }
        // The pack itself is a zip and the only file; anything else is a path in a folder.
        if (name.empty() ? count != 1 : !safeName(name)) {
            return false;
        }
        File file;
        file.path = name.empty() ? std::string(kRoot) : std::string(kRoot) + "/" + name;
        file.offset = at;
        file.size = size;
        files.push_back(std::move(file));
        at += size;
    }
    if (at != b.size()) {
        return false;
    }
    blob_ = std::move(blob);
    files_ = std::move(files);
    return true;
}

const SharedPack::File* SharedPack::find(const char* path) const
{
    for (const File& file : files_) {
        if (file.path == path) {
            return &file;
        }
    }
    return nullptr;
}

bool SharedPack::readFile(const char* path, std::vector<u8>* out, usize maxSize)
{
    const File* file = find(path);
    if (file == nullptr || file->size > maxSize) {
        return false;
    }
    const u8* data = blob_->data() + file->offset;
    out->insert(out->end(), data, data + file->size);
    return true;
}

bool SharedPack::exists(const char* path)
{
    return find(path) != nullptr || isDirectory(path);
}

bool SharedPack::isDirectory(const char* path)
{
    const usize length = std::strlen(path);
    for (const File& file : files_) {
        if (file.path.size() > length + 1 && file.path.compare(0, length, path) == 0
            && file.path[length] == '/') {
            return true;
        }
    }
    return false;
}

bool SharedPack::fileSize(const char* path, usize* out)
{
    const File* file = find(path);
    if (file == nullptr) {
        return false;
    }
    *out = file->size;
    return true;
}

bool SharedPack::listDirectory(const char* path, void* context, io::DirVisitor visit)
{
    if (!isDirectory(path)) {
        return false;
    }
    const usize length = std::strlen(path);
    std::vector<std::string> seen;
    for (const File& file : files_) {
        if (file.path.size() <= length + 1 || file.path.compare(0, length, path) != 0
            || file.path[length] != '/') {
            continue;
        }
        const std::string rest = file.path.substr(length + 1);
        const usize slash = rest.find('/');
        const std::string name = rest.substr(0, slash);
        bool known = false;
        for (const std::string& s : seen) {
            known = known || s == name;
        }
        if (known) {
            continue;
        }
        seen.push_back(name);
        io::DirEntry entry{};
        std::memcpy(entry.name, name.data(), std::min(name.size(), io::kMaxNameLength - 1));
        entry.isDirectory = slash != std::string::npos;
        if (!visit(context, entry)) {
            break;
        }
    }
    return true;
}

}  // namespace mc::texture
