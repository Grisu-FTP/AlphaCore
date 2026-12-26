// See vignette_image.hpp.

#include "core/texture/vignette_image.hpp"

#include "core/texture/pack_files.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/png.hpp"

namespace mc::texture {

bool buildVignette(PackFiles& pack, std::vector<u8>* out)
{
    out->clear();
    if (pack.empty()) {
        return false;
    }
    std::vector<u8> png;
    if (pack.read(kVignetteFile, &png) != PackError::Ok) {
        return false;
    }
    Image image;
    if (decodePng(png, &image, kMaxVignettePixels) != PngError::Ok) {
        return false;
    }
    if (image.width != image.height || image.width <= 0) {
        return false;
    }
    scaleSquare(image, kVignetteEdge, out);
    if (out->size() != kVignetteBytes) {
        out->clear();
        return false;
    }
    return true;
}

bool buildVignette(io::FileSystem& fs, std::string_view packPath,
                   std::vector<u8>* out)
{
    PackFiles pack(fs, packPath);
    return buildVignette(pack, out);
}

}  // namespace mc::texture
