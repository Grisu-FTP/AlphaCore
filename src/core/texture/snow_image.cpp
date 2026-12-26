// See snow_image.hpp.

#include "core/texture/snow_image.hpp"

#include "core/texture/pack_files.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/texture/png.hpp"

namespace mc::texture {

bool buildSnowSheet(PackFiles& pack, std::vector<u8>* out)
{
    out->clear();
    if (pack.empty()) {
        return false;
    }
    std::vector<u8> png;
    if (pack.read(kSnowFile, &png) != PackError::Ok) {
        return false;
    }
    Image image;
    if (decodePng(png, &image, kMaxSnowPixels) != PngError::Ok) {
        return false;
    }
    if (image.width <= 0 || image.height <= 0
        || image.rgba.size() != usize(image.width) * usize(image.height) * 4) {
        return false;
    }
    // Nearest-neighbour: the flakes are hard-edged pixel art and the sheet is
    // sampled with repeat, so a filter would only bleed the wrap seam.
    out->resize(kSnowSheetBytes);
    for (int y = 0; y < kSnowSheetHeight; ++y) {
        const int sy = int(i64(y) * image.height / kSnowSheetHeight);
        for (int x = 0; x < kSnowSheetWidth; ++x) {
            const int sx = int(i64(x) * image.width / kSnowSheetWidth);
            const u8* src = &image.rgba[(usize(sy) * usize(image.width) + usize(sx)) * 4];
            u8* dst = &(*out)[(usize(y) * kSnowSheetWidth + usize(x)) * 4];
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = src[3];
        }
    }
    return true;
}

void buildSnowLevel(const u8* rgba, int width, int height, int level, std::vector<u8>* out)
{
    const int step = 1 << level;
    const auto alphaAt = [&](int x, int y) {
        return i64(rgba[(usize(y) * usize(width) + usize(x)) * 4 + 3]);
    };

    i64 whole = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) whole += alphaAt(x, y);
    }

    int bestX = 0;
    int bestY = 0;
    i64 bestMiss = -1;
    for (int startY = 0; startY < step; ++startY) {
        for (int startX = 0; startX < step; ++startX) {
            i64 picked = 0;
            for (int y = startY; y < height; y += step) {
                for (int x = startX; x < width; x += step) picked += alphaAt(x, y);
            }
            const i64 off = picked * step * step - whole;
            const i64 miss = off < 0 ? -off : off;
            if (bestMiss < 0 || miss < bestMiss) {
                bestMiss = miss;
                bestX = startX;
                bestY = startY;
            }
        }
    }

    out->clear();
    out->reserve(usize(width / step) * usize(height / step) * 4);
    for (int y = bestY; y < height; y += step) {
        for (int x = bestX; x < width; x += step) {
            const u8* texel = rgba + (usize(y) * usize(width) + usize(x)) * 4;
            out->insert(out->end(), texel, texel + 4);
        }
    }
}

void listSnowFlakes(const u8* rgba, std::vector<SnowFlake>* out)
{
    out->clear();
    for (int y = 0; y < kSnowSheetHeight; ++y) {
        for (int x = 0; x < kSnowSheetWidth; ++x) {
            if (rgba[(usize(y) * kSnowSheetWidth + usize(x)) * 4 + 3] == 0) {
                continue;
            }
            if (out->size() == kMaxSnowFlakes) {
                out->clear();
                return;
            }
            out->push_back({u8(x), u8(y)});
        }
    }
}

bool snowSheetFitsFourBits(const u8* rgba, int width, int height)
{
    const usize count = usize(width) * usize(height);
    for (usize i = 0; i < count; ++i) {
        const u8* texel = rgba + i * 4;
        if (texel[3] == 0) {
            continue;  // never drawn, whatever its colour
        }
        if (texel[0] != texel[1] || texel[1] != texel[2] || texel[0] % 17 != 0
            || texel[3] % 17 != 0) {
            return false;
        }
    }
    return true;
}

bool buildSnowSheet(io::FileSystem& fs, std::string_view packPath,
                    std::vector<u8>* out)
{
    PackFiles pack(fs, packPath);
    return buildSnowSheet(pack, out);
}

}  // namespace mc::texture
