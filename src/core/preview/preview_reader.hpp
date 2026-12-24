#pragma once

// **What the menu's previews are read by**, on `PreviewWorker`'s thread: a skin's page, a
// pack's terrain, and a world's chunks as the tiles of its diorama, each posted back as
// bytes for the GPU. The drawing thread's half is list_preview.hpp.
//
// A world may also come from another console, as packed tiles (`setRemote`), and is then
// meshed here just the same.

#include "core/io/posix_file_system.hpp"
#include "core/preview/diorama.hpp"
#include "core/preview/panorama_share.hpp"
#include "core/preview/preview_worker.hpp"
#include "core/util/types.hpp"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mc::preview {

enum PreviewKind : u8 { kPreviewSkin, kPreviewPack, kPreviewWorld };

// `PreviewResult::value[0]` of a world, when it is no tile's number.
inline constexpr i32 kWorldDone = -1;     // the whole table is meshed
inline constexpr i32 kWorldPartly = -2;   // a remote one that still lacks tiles

class PreviewReader {
public:
    // How many 1.8 MB diorama grids to keep, asked with how many are held. On the
    // worker's thread.
    using GridLimit = usize (*)(usize held);

    void start(GridLimit limit);
    void stop();
    PreviewWorker& worker() { return worker_; }

    // What the dioramas are painted with. Results carry the revision they were made for.
    void setColours(std::shared_ptr<const DioramaColours> colours);
    u32 coloursRevision() const;

    // Every read of this world is over, and nothing of it is remembered.
    void forget(const std::string& key);

    // **The tiles there are of another console's world** (`kPanoramaTiles` of them, null
    // where there is none yet), for jobs with this key and no path. True when that is not
    // as many as before. Only the last few worlds are kept: whoever received them keeps
    // them too.
    bool setRemote(const std::string& key, const PackedTile* tiles, int have);
    int remoteTiles(const std::string& key) const;
    void clearRemotes();

private:
    struct Remote {
        std::string key;
        int have = 0;
        PackedTile tiles[kPanoramaTiles];
    };
    static constexpr usize kRemotes = 4;
    // A world job under way.
    struct Pass;

    static void handleJob(void* context, PreviewWorker& worker, const PreviewJob& job);
    void runSkinJob(const PreviewJob& job);
    void runPackJob(const PreviewJob& job);
    void runWorldJob(const PreviewJob& job);
    void runRemoteJob(Pass& pass);
    void finishWorld(Pass& pass);
    void postTile(const Pass& pass, int tile);
    void postState(const Pass& pass, i32 state, int have);
    static void postReadyTile(void* context, int tileX, int tileZ);
    static bool stillWanted(void* context);
    // The world's grid, kept; made by whoever finds it null.
    std::unique_ptr<DioramaGrid>& keepGrid(const std::string& key);

    PreviewWorker worker_;
    GridLimit gridLimit_ = nullptr;

    mutable std::mutex coloursLock_;
    std::shared_ptr<const DioramaColours> colours_;
    u32 coloursRevision_ = 0;

    mutable std::mutex remoteLock_;
    std::vector<Remote> remotes_;

    // The worker's alone: the worlds read most recently, whole or in part, oldest first
    // in `gridOrder_`.
    std::map<std::string, std::unique_ptr<DioramaGrid>> grids_;
    std::vector<std::string> gridOrder_;
    std::vector<u8> unpackScratch_;
    io::PosixFileSystem fs_;
};

}  // namespace mc::preview
