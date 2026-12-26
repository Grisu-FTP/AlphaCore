// See pack_sheets.hpp.

#include "core/texture/pack_sheets.hpp"

#include "core/texture/background.hpp"
#include "core/texture/cloud_image.hpp"
#include "core/texture/dev_art.hpp"
#include "core/texture/entity_skins.hpp"
#include "core/texture/pack_files.hpp"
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
void readSquare(PackFiles& pack, bool wanted, const char* entry, int edge, std::vector<u8>* out)
{
    out->clear();
    if (!wanted || pack.empty()) {
        return;
    }
    std::vector<u8> raw;
    Image image;
    if (pack.read(entry, &raw) == PackError::Ok
        && decodePng(ConstByteSpan(raw.data(), raw.size()), &image) == PngError::Ok
        && image.width == image.height && image.width > 0) {
        scaleSquare(image, edge, out);
    }
}

}  // namespace

void loadPackArt(io::FileSystem& fs, std::string_view path, const AtlasImage& atlas,
                 const PackWants& wants, PackArt* out)
{
    PackFiles pack(fs, path);
    loadPackArt(pack, atlas, wants, out);
}

void loadPackArt(PackFiles& pack, const AtlasImage& atlas, const PackWants& wants, PackArt* out)
{
    // A pack with no default.png is not broken: the platform has a font of its own.
    if (buildFont(pack, &out->font) != PackError::Ok) {
        out->font = FontImage{};
    }
    buildParticleSheet(pack, &out->particles);
    buildWaterOverlay(pack, &out->waterOverlay);
    buildShadowSheet(pack, &out->shadow);
    buildCloudSheet(pack, &out->clouds);
    buildSnowSheet(pack, &out->snow);
    buildBackground(pack, atlas, &out->background);
    if (wants.vignetteEdge == kVignetteEdge) {
        buildVignette(pack, &out->vignette);
    } else {
        readSquare(pack, true, kVignetteFile, wants.vignetteEdge, &out->vignette);
    }
    readSquare(pack, wants.gui, "gui/gui.png", kGuiSheetEdge, &out->gui);
    for (int i = 0; i < kWindowSheetCount; ++i) {
        readSquare(pack, wants.windows, kWindowSheetPaths[i], kGuiSheetEdge, &out->windows[i]);
    }
    loadPackSplashes(pack, &out->splashes);
}

void loadPack(io::FileSystem& fs, std::string_view path, const PackWants& wants,
              PackSheets* out)
{
    out->error = PackError::Ok;
    PackFiles chosen(fs, path);
    PackFiles devArt(fs, std::string_view());
    PackFiles* pack = &chosen;
    if (!chosen.empty()) {
        out->error = buildAtlas(chosen, &out->atlas);
        if (out->error == PackError::Ok && out->atlas.empty()) {
            out->error = PackError::NoTerrain;
        }
        if (out->error != PackError::Ok) {
            pack = &devArt;
        }
    }
    if (pack->empty()) {
        out->atlas = AtlasImage{};
        buildDevArt(&out->atlas.rgba);
    }
    if (!out->atlas.hasItems()) {
        buildDevArtItems(&out->atlas.itemsRgba);
    }
    loadPackArt(*pack, out->atlas, wants, &out->art);
    buildEntitySkins(*pack, &out->entities);
    buildArtSheet(*pack, &out->paintings);
    buildArmourSheet(*pack, &out->armour);
}

}  // namespace mc::texture
