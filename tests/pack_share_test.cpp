// A texture pack as one blob and back: core/texture/pack_share.hpp.

#include "framework.hpp"

#include "core/texture/atlas_image.hpp"
#include "core/texture/pack_share.hpp"

#include <map>
#include <string>
#include <vector>

using namespace mc;
using namespace mc::texture;

namespace {

// Files by path; a directory is any prefix of one.
class Card : public io::FileSystem {
public:
    std::map<std::string, std::vector<u8>> files;

    bool readFile(const char* path, std::vector<u8>* out, usize maxSize) override
    {
        const auto at = files.find(path);
        if (at == files.end() || at->second.size() > maxSize) {
            return false;
        }
        out->insert(out->end(), at->second.begin(), at->second.end());
        return true;
    }
    bool writeFileAtomic(const char*, ConstByteSpan) override { return false; }
    bool exists(const char* path) override { return files.count(path) > 0 || isDirectory(path); }
    bool isDirectory(const char* path) override
    {
        const std::string prefix = std::string(path) + "/";
        for (const auto& f : files) {
            if (f.first.compare(0, prefix.size(), prefix) == 0) {
                return true;
            }
        }
        return false;
    }
    bool fileSize(const char* path, usize* out) override
    {
        const auto at = files.find(path);
        if (at == files.end()) {
            return false;
        }
        *out = at->second.size();
        return true;
    }
    bool makeDirectories(const char*) override { return true; }
    bool removeFile(const char*) override { return false; }
    bool removeDirectory(const char*) override { return false; }
    bool listDirectory(const char* path, void* context, io::DirVisitor visit) override
    {
        const std::string prefix = std::string(path) + "/";
        std::map<std::string, bool> seen;
        for (const auto& f : files) {
            if (f.first.compare(0, prefix.size(), prefix) != 0) {
                continue;
            }
            const std::string rest = f.first.substr(prefix.size());
            const usize slash = rest.find('/');
            seen[rest.substr(0, slash)] = slash != std::string::npos;
        }
        for (const auto& s : seen) {
            io::DirEntry entry{};
            std::copy(s.first.begin(), s.first.end(), entry.name);
            entry.isDirectory = s.second;
            visit(context, entry);
        }
        return !seen.empty();
    }
    std::unique_ptr<io::RandomAccessFile> openRandomAccess(const char*, bool) override
    {
        return nullptr;
    }
    bool rename(const char*, const char*) override { return false; }
};

std::vector<u8> bytes(const char* text)
{
    return std::vector<u8>(text, text + std::char_traits<char>::length(text));
}

std::shared_ptr<const std::vector<u8>> blobOf(Card& card, const std::string& path)
{
    std::vector<u8> out;
    if (!sharePack(card, path, &out)) {
        return nullptr;
    }
    return std::make_shared<const std::vector<u8>>(std::move(out));
}

}  // namespace

TEST(a_zip_pack_is_the_one_file_at_the_root)
{
    Card card;
    card.files["packs/Faithful.zip"] = bytes("PK\x03\x04 pretend zip");
    SharedPack pack;
    CHECK(pack.open(blobOf(card, "packs/Faithful.zip")));
    CHECK(!pack.isDirectory(pack.root()));
    CHECK(pack.exists(pack.root()));
    std::vector<u8> got;
    CHECK(pack.readFile(pack.root(), &got, kMaxPackBytes));
    CHECK(got == card.files["packs/Faithful.zip"]);
    usize size = 0;
    CHECK(pack.fileSize(pack.root(), &size));
    CHECK_EQ(int(size), int(got.size()));
    CHECK(!pack.readFile(pack.root(), &got, 3));  // over the limit asked for
}

TEST(a_folder_pack_keeps_its_tree)
{
    Card card;
    card.files["packs/Loose/terrain.png"] = bytes("terrain");
    card.files["packs/Loose/gui/gui.png"] = bytes("gui");
    card.files["packs/Loose/armor/cloth_1.png"] = bytes("cloth");
    card.files["packs/Other/terrain.png"] = bytes("not this one");
    SharedPack pack;
    CHECK(pack.open(blobOf(card, "packs/Loose")));
    CHECK(pack.isDirectory(pack.root()));
    const std::string root = pack.root();
    std::vector<u8> got;
    CHECK(pack.readFile((root + "/gui/gui.png").c_str(), &got, kMaxPackBytes));
    CHECK(got == bytes("gui"));
    got.clear();
    CHECK(pack.readFile((root + "/terrain.png").c_str(), &got, kMaxPackBytes));
    CHECK(got == bytes("terrain"));
    CHECK(!pack.exists((root + "/../Other/terrain.png").c_str()));
    CHECK(pack.isDirectory((root + "/armor").c_str()));

    struct Seen {
        int files = 0, dirs = 0;
    } seen;
    CHECK(pack.listDirectory(root.c_str(), &seen, [](void* c, const io::DirEntry& e) {
        Seen& s = *static_cast<Seen*>(c);
        (e.isDirectory ? s.dirs : s.files)++;
        return true;
    }));
    CHECK_EQ(seen.files, 1);
    CHECK_EQ(seen.dirs, 2);
    // Nothing is written.
    CHECK(!pack.writeFileAtomic((root + "/x").c_str(), ConstByteSpan()));
}

TEST(a_blob_that_is_not_a_pack_is_refused)
{
    Card card;
    card.files["packs/Loose/terrain.png"] = bytes("terrain");
    const auto good = blobOf(card, "packs/Loose");
    CHECK(good != nullptr);
    SharedPack pack;
    for (usize cut = 0; cut < good->size(); ++cut) {
        CHECK(!pack.open(std::make_shared<const std::vector<u8>>(good->begin(),
                                                                 good->begin() + long(cut))));
    }
    // A name that climbs out of the pack.
    std::vector<u8> bad = {'A', 'P', 'K', '1', 0, 1, 0, 5, '.', '.', '/', 'x', 'y', 0, 0, 0, 0};
    CHECK(!pack.open(std::make_shared<const std::vector<u8>>(bad)));
    // Two files, one of them the whole pack.
    bad = {'A', 'P', 'K', '1', 0, 2, 0, 0, 0, 0, 0, 0, 0, 1, 'a', 0, 0, 0, 0};
    CHECK(!pack.open(std::make_shared<const std::vector<u8>>(bad)));
    CHECK(!pack.exists(pack.root()));
    // Not there at all.
    std::vector<u8> out;
    CHECK(!sharePack(card, "packs/Missing.zip", &out));
}
