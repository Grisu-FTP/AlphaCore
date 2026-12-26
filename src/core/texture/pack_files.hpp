#pragma once

// A texture pack, opened once and read many times.
//
// Loading a pack asks it for more than forty files -- every mob's page, every
// armour layer, the sheets -- and each used to open the pack for itself. For a
// `.zip` that is the whole archive off the card and its directory parsed again
// per file: 43 reads and 10.7 MB for the pack made from the a1.1.2 jar, which is
// 249 KB, and most of what a 3DS spent between its splash and the first menu.
//
// So a load makes one of these and hands it to every builder. The builders that
// take a file system and a path are the same ones with a `PackFiles` of their
// own, for a caller that wants one sheet.
//
// **Nothing is read until the first `read`**, and the archive is given back when
// this goes out of scope. A big archive on a console short of heap is given back
// after every read instead, which is what always used to happen: decoding a
// 1024 x 1024 terrain.png needs 8 MB beside it. See `roomToHold`.

#include "core/io/file_system.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/zip_archive.hpp"
#include "core/util/types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mc::texture {

class PackFiles {
public:
    // `fs` is borrowed. An empty path is Dev Art, which has no files.
    PackFiles(io::FileSystem& fs, std::string_view path) : fs_(fs), path_(path) {}

    // `zip_` points into `archive_`.
    PackFiles(const PackFiles&) = delete;
    PackFiles& operator=(const PackFiles&) = delete;

    bool empty() const { return path_.empty(); }

    // Whether there is anything at the path at all.
    bool exists() const { return !path_.empty() && fs_.exists(path_.c_str()); }

    // One file of the pack, whether that is a `.zip` or a directory holding the
    // tree loose. The errors are `readPackFile`'s.
    PackError read(std::string_view name, std::vector<u8>* out);

private:
    enum class State : u8 { Closed, Directory, Archive };

    PackError open();
    bool roomToHold() const;

    io::FileSystem& fs_;
    std::string path_;
    State state_ = State::Closed;
    std::vector<u8> archive_;
    ZipArchive zip_;
};

}  // namespace mc::texture
