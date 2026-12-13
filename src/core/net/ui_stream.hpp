#pragma once

// **A GUI as its quads and the textures they are cut from**, packed for another
// console to draw. Whatever the host's screen says -- the hearts, a chest, a
// menu -- is in there, and the console that gets it need not know what any of it
// is.
//
// A frame is complete in itself, so the newest is always enough. A texture is
// sent once and then as what changed in it: the two ends hold the same version
// because what carries it is reliable and in order (core/net/pad_screen.hpp).

#include "core/mesh/vertex.hpp"
#include "core/util/types.hpp"

#include <vector>

namespace mc::net {

struct UiTexture {
    u16 id = 0;
    u16 serial = 0;  // goes up with each change
};

struct UiBatch {
    u8 texture = 0;  // into `UiFrame::textures`
    u8 blend = 0;    // the port's own
    u16 quads = 0;
};

// What a frame is of, and what else the console that draws it has to put there.
enum class UiKind : u8 {
    Overlay,     // it lies over the world, or over nothing
    Page,        // a second screen's page, which covers everything
    Map,         // ...with room for the map, which the console draws itself
    MapFocused,  // ...and its sticks and d-pad move it
    // A page with a world's diorama on it, which the console draws itself: after
    // the first `UiFrame::dollBefore` batches, and which one is
    // `UiFrame::panorama`.
    Panorama,
};

struct UiFrame {
    UiKind kind = UiKind::Overlay;
    // As the GUI was laid out: its size in GUI pixels, what one of them is worth,
    // and where it lies on a screen of `deviceWidth` by `deviceHeight`.
    i16 width = 0, height = 0, scale = 1;
    i16 originX = 0, originY = 0;
    i16 deviceWidth = 0, deviceHeight = 0;
    // The batch before which the figure of `ViewState::doll` is drawn; the number
    // of batches when nothing follows it, and 0 when this GUI has no place for one.
    u16 dollBefore = 0;
    u16 panorama = 0;  // `pad::PanoramaWorld::id`, 0 for a table with no world on it
    std::vector<UiTexture> textures;
    std::vector<UiBatch> batches;
    std::vector<mesh::DetailVertex> vertices;  // four a quad, batch after batch

    void clear();
};

inline constexpr int kMaxUiTextures = 64;
inline constexpr int kMaxUiBatches = 1024;
inline constexpr int kMaxUiQuads = 12000;

// `scratch` is kept between calls so that nothing is allocated. False when it is
// beyond the limits above.
bool packUi(const UiFrame& frame, std::vector<u8>* scratch, std::vector<u8>* out);
// False when the bytes are not such a frame, and `*out` is then not to be used.
bool unpackUi(const u8* data, usize size, std::vector<u8>* scratch, UiFrame* out);

inline constexpr int kMaxUiTextureSide = 4096;

struct UiImage {
    int width = 0, height = 0;
    std::vector<u8> rgba;
};

// `before` is what the other end has, or null to send all of it. One of another
// size counts as null.
bool packImage(const UiImage& now, const UiImage* before, std::vector<u8>* scratch,
               std::vector<u8>* out);
// `*image` is what this end has and then what it should have. `width` and
// `height` are those it was announced with; `whole` says it was not packed
// against a version before.
bool unpackImage(const u8* data, usize size, int width, int height, bool whole,
                 std::vector<u8>* scratch, UiImage* image);

}  // namespace mc::net
