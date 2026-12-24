// See pack_sheets.hpp.

#include "core/texture/pack_sheets.hpp"

#include "core/texture/background.hpp"
#include "core/texture/cloud_image.hpp"
#include "core/texture/dev_art.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/texture/particle_sheet.hpp"
#include "core/texture/png.hpp"
#include "core/texture/shadow_image.hpp"
#include "core/texture/snow_image.hpp"
#include "core/texture/splash_text.hpp"
#include "core/texture/vignette_image.hpp"
#include "core/texture/water_overlay_image.hpp"

namespace mc::texture {

const char* const kWindowSheetPaths[kWindowSheetCount] = {
    "gui/inventory.png",
    "gui/crafting.png",
    "gui/container.png",
    "gui/furnace.png",
};

namespace {

// One square picture of the pack, scaled. Empty when it is missing, broken or not square.
void readSquare(io::FileSystem& fs, std::string_view path, const char* entry, int edge,
                std::vector<u8>* out)
{
    out->clear();
    if (path.empty()) {
        return;
    }
    std::vector<u8> raw;
    Image image;
    if (readPackFile(fs, path, entry, &raw) == PackError::Ok
        && decodePng(ConstByteSpan(raw.data(), raw.size()), &image) == PngError::Ok
        && image.width == image.height && image.width > 0) {
        scaleSquare(image, edge, out);
    }
}

}  // namespace

void loadPackArt(io::FileSystem& fs, std::string_view path, const AtlasImage& atlas,
                 const PackWants& wants, PackArt* out)
{
    // A pack with no default.png is not broken: the platform has a font of its own.
    if (buildFont(fs, path, &out->font) != PackError::Ok) {
        out->font = FontImage{};
    }
    buildParticleSheet(fs, path, &out->particles);
    buildWaterOverlay(fs, path, &out->waterOverlay);
    buildShadowSheet(fs, path, &out->shadow);
    buildCloudSheet(fs, path, &out->clouds);
    buildSnowSheet(fs, path, &out->snow);
    buildBackground(fs, path, atlas, &out->background);
    if (wants.vignetteEdge == kVignetteEdge) {
        buildVignette(fs, path, &out->vignette);
    } else {
        readSquare(fs, path, kVignetteFile, wants.vignetteEdge, &out->vignette);
    }
    const std::string_view none;
    readSquare(fs, wants.gui ? path : none, "gui/gui.png", kGuiSheetEdge, &out->gui);
    for (int i = 0; i < kWindowSheetCount; ++i) {
        readSquare(fs, wants.windows ? path : none, kWindowSheetPaths[i], kGuiSheetEdge,
                   &out->windows[i]);
    }
    loadPackSplashes(fs, path, &out->splashes);
}

void loadPack(io::FileSystem& fs, std::string_view path, const PackWants& wants,
              PackSheets* out)
{
    out->error = PackError::Ok;
    if (!path.empty()) {
        out->error = buildAtlas(fs, path, &out->atlas);
        if (out->error == PackError::Ok && out->atlas.empty()) {
            out->error = PackError::NoTerrain;
        }
        if (out->error != PackError::Ok) {
            path = std::string_view();
        }
    }
    if (path.empty()) {
        out->atlas = AtlasImage{};
        buildDevArt(&out->atlas.rgba);
    }
    if (!out->atlas.hasItems()) {
        buildDevArtItems(&out->atlas.itemsRgba);
    }
    loadPackArt(fs, path, out->atlas, wants, &out->art);
    buildEntitySkins(fs, path, &out->entities);
    buildArtSheet(fs, path, &out->paintings);
    buildArmourSheet(fs, path, &out->armour);
}

}  // namespace mc::texture
