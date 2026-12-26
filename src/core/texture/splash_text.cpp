#include "core/texture/splash_text.hpp"

#include "core/texture/pack_files.hpp"
#include "core/texture/atlas_image.hpp"
#include "core/util/java_random.hpp"

#include <cmath>

namespace mc::texture {

void parseSplashes(std::string_view text, std::vector<std::string>* out)
{
    out->clear();
    usize pos = 0;
    while (pos <= text.size()) {
        usize end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(pos, end - pos);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
            line.remove_prefix(1);
        }
        if (!line.empty()) {
            out->emplace_back(line);
        }
        pos = end + 1;
    }
}

void loadPackSplashes(PackFiles& pack, std::vector<std::string>* out)
{
    out->clear();
    if (pack.empty()) {
        return;
    }
    std::vector<u8> bytes;
    if (pack.read(kSplashFile, &bytes) != PackError::Ok) {
        return;
    }
    parseSplashes(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                  out);
}

const std::string* pickSplash(const std::vector<std::string>& splashes, i64 seed)
{
    if (splashes.empty()) {
        return nullptr;
    }
    JavaRandom random(seed);
    return &splashes[usize(random.nextInt(i32(splashes.size())))];
}

float splashScale(i64 milliseconds, int textWidth)
{
    const float turn = float(milliseconds % 1000) / 1000.0f * 6.2831853f;
    const float pulse = 1.8f - std::fabs(std::sin(turn) * 0.1f);
    return pulse * 100.0f / float(textWidth + 32);
}

void loadPackSplashes(io::FileSystem& fs, std::string_view packPath,
                      std::vector<std::string>* out)
{
    PackFiles pack(fs, packPath);
    loadPackSplashes(pack, out);
}

}  // namespace mc::texture
