// See cloud_image.hpp.

#include "core/texture/cloud_image.hpp"

#include "core/texture/pack_files.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/png.hpp"

namespace mc::texture {

bool buildCloudSheet(PackFiles& pack, std::vector<u8>* out)
{
    out->clear();
    if (pack.empty()) {
        return false;
    }
    std::vector<u8> png;
    if (pack.read(kCloudFile, &png) != PackError::Ok) {
        return false;
    }
    Image image;
    if (decodePng(png, &image, kMaxCloudPixels) != PngError::Ok) {
        return false;
    }
    if (image.width != image.height || image.width <= 0) {
        return false;
    }
    scaleSquare(image, kCloudSheetEdge, out);
    if (out->size() != kCloudSheetBytes) {
        out->clear();
        return false;
    }
    return true;
}

bool buildCloudSheet(io::FileSystem& fs, std::string_view packPath,
                     std::vector<u8>* out)
{
    PackFiles pack(fs, packPath);
    return buildCloudSheet(pack, out);
}

}  // namespace mc::texture
