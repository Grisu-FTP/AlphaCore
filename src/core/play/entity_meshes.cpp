// See entity_meshes.hpp.

#include "core/play/entity_meshes.hpp"

#include "core/entity/player_body.hpp"
#include "core/render/arrow_mesh.hpp"
#include "core/render/boat_mesh.hpp"
#include "core/render/entity_fire_mesh.hpp"
#include "core/render/entity_view.hpp"
#include "core/render/falling_block_mesh.hpp"
#include "core/render/item_entity_mesh.hpp"
#include "core/render/minecart_mesh.hpp"
#include "core/render/mob_mesh.hpp"
#include "core/render/painting_mesh.hpp"
#include "core/render/particle_mesh.hpp"
#include "core/render/primed_tnt_mesh.hpp"
#include "core/render/remote_player_mesh.hpp"
#include "core/render/shadow_mesh.hpp"
#include "core/render/sign_mesh.hpp"
#include "core/render/snow_mesh.hpp"
#include "core/render/spawner_mesh.hpp"

#include <cmath>

namespace mc::play {

void buildEntityMeshes(const EntityScene& scene, const EntityMeshView& v,
                       const texture::FontImage& font, EntityMeshes* out)
{
    using M = EntityMeshes;
    out->clear();
    if (scene.world == nullptr) {
        return;  // no world open; nothing here exists
    }

    const double ox = std::floor(v.eyeX), oy = std::floor(v.eyeY), oz = std::floor(v.eyeZ);

    // **What the camera can see**, in the builders' own origin. Asked before
    // each pass's budget -- see core/render/entity_view.hpp.
    render::EntityView view(v.frustum, ox - double(v.originChunkX) * 16.0, oy,
                            oz - double(v.originChunkZ) * 16.0);
    // **And where a1.1.2 measures its draw distances from**: the player's
    // interpolated position (`dm.e(F)`, whose `posY` is the eye). In first
    // person that is the camera. In the third-person views the camera is up to
    // four blocks back along the boom and the player is the body drawn in front
    // of it, whose feet plus 1.62 are that same `posY`.
    if (scene.self != nullptr) {
        view.setEye(scene.self->renderX(v.partial) - ox,
                    scene.self->renderY(v.partial) + double(entity::kEyeHeight) - oy,
                    scene.self->renderZ(v.partial) - oz);
    } else {
        view.setEye(v.eyeX - ox, v.eyeY - oy, v.eyeZ - oz);
    }

    // **The camera basis a billboard is spanned by**, which the particles and
    // the name tags both want. 3DAlpha builds the horizontal half from the same
    // yaw, in radians there and degrees here; the vertical half is the view
    // matrix's own second row, which *is* the camera's up -- the projection
    // scales that row and nothing else, so normalising recovers it, lean and
    // all.
    render::Billboard basis{};
    {
        constexpr float kDeg = 3.14159265358979f / 180.0f;
        basis.rightX = std::cos(v.yaw * kDeg);
        basis.rightY = 0.0f;
        basis.rightZ = std::sin(v.yaw * kDeg);
        const float upX = v.viewProjection.m[1][0], upY = v.viewProjection.m[1][1],
                    upZ = v.viewProjection.m[1][2];
        const float len = std::sqrt(upX * upX + upY * upY + upZ * upZ);
        const float k = len > 0.0f ? 1.0f / len : 0.0f;
        basis.upX = upX * k;
        basis.upY = upY * k;
        basis.upZ = upZ * k;
    }

    // **The particles, off three sheets.** Ten of a1.1.2's twelve kinds are
    // sprites on `particles.png`, a digging fleck is a quarter of a terrain
    // tile and the two breaking ones are a quarter of an item icon -- see
    // core/entity/particle.hpp. The three share one `DrawCutoff`, settled by the
    // first, which is the one handed the whole buffer as draw_budget.hpp asks.
    if (scene.particles != nullptr && out->target[M::Particles].valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(out->target[M::Particles].verts);
        const entity::ParticleSheet order[3] = {entity::ParticleSheet::Particles,
                                                entity::ParticleSheet::Terrain,
                                                entity::ParticleSheet::Items};
        render::DrawCutoff cutoff;
        int built = 0;
        for (int i = 0; i < 3; ++i) {
            // A pack with no `gui/items.png`, or a console with no memory for
            // `particles.png`, cannot draw those kinds. A missing sprite rather
            // than a lie, which is the call the dropped items already make.
            const bool have = order[i] == entity::ParticleSheet::Items    ? v.itemSheet
                              : order[i] == entity::ParticleSheet::Particles
                                  ? v.particleSheet
                                  : true;
            if (!have) {
                continue;
            }
            out->particleSpan[i] =
                render::buildParticles(*scene.particles, basis, ox, oy, oz, v.partial, order[i],
                                       verts + built, out->target[M::Particles].max - built,
                                       &cutoff, &view);
            built += out->particleSpan[i];
        }
        out->target[M::Particles].wrote(built);
    }

    // **The dropped items, off two.** A quarter-size spinning block out of the
    // terrain atlas, or a half-block sprite off `gui/items.png` turned to face
    // the camera. One cutoff for both: every entity belongs to exactly one
    // sheet, the first pass settles the distance against the whole buffer and
    // the second charges what is left, so the nearest items are the ones drawn.
    if (scene.items != nullptr && out->target[M::Items].valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(out->target[M::Items].verts);
        render::DrawCutoff cutoff;
        out->itemTerrain =
            render::buildItemEntities(*scene.items, v.yaw, ox, oy, oz, v.partial,
                                      item::IconSheet::Terrain, verts, out->target[M::Items].max,
                                      &cutoff, &view);
        out->itemSheet =
            v.itemSheet ? render::buildItemEntities(*scene.items, v.yaw, ox, oy, oz,
                                                      v.partial, item::IconSheet::Items,
                                                      verts + out->itemTerrain,
                                                      out->target[M::Items].max - out->itemTerrain,
                                                      &cutoff, &view)
                          : 0;
        // **Thrown snowballs ride the same sheet pass**, appended after the
        // dropped sprites: they are `gui/items.png` quads like those.
        if (v.itemSheet && scene.snowballs != nullptr) {
            const int used = out->itemTerrain + out->itemSheet;
            out->itemSheet += render::buildSnowballs(*scene.snowballs, v.yaw, v.pitch, ox, oy, oz,
                                                      v.partial, verts + used,
                                                      out->target[M::Items].max - used, &view);
        }
        out->target[M::Items].wrote(out->itemTerrain + out->itemSheet);
    }

    // Full-size terrain cubes, not turned to face anybody.
    if (scene.fallingBlocks != nullptr && out->target[M::FallingBlocks].valid()) {
        out->target[M::FallingBlocks].wrote(
            render::buildFallingBlocks(
                *scene.fallingBlocks, ox, oy, oz, v.partial,
                static_cast<mesh::DetailVertex*>(out->target[M::FallingBlocks].verts),
                out->target[M::FallingBlocks].max, &view));
    }

    // **TNT is two draws, because `hw` is two draws.** The cube is a falling
    // block that swells with the fuse; the white flash cannot be a colour on it,
    // because the detail pipeline modulates the atlas by the vertex colour and
    // modulation only darkens. The flash goes through the outline pipeline --
    // texture-free, blended, uniform-tinted -- which is a faithful reading of
    // disabling texturing and setting a white colour with the given alpha.
    //
    // **The tint is a uniform, so the flash is one draw per entity.** Each one's
    // geometry is built into its own slice of the buffer here and the alpha goes
    // beside it, because a draw cannot rebuild what an earlier draw is pointing
    // at.
    if (scene.primedTnt != nullptr && out->target[M::Tnt].valid()) {
        out->target[M::Tnt].wrote(
                      render::buildPrimedTnt(
                          *scene.primedTnt, ox, oy, oz, v.partial,
                          static_cast<mesh::DetailVertex*>(out->target[M::Tnt].verts),
                          out->target[M::Tnt].max, &view));
        int flashVertices = 0;
        out->flashes = 0;
        if (out->target[M::TntFlash].valid()) {
            auto* verts = static_cast<render::OutlineVertex*>(out->target[M::TntFlash].verts);
            const int live = scene.primedTnt->count();
            for (int i = 0; i < live && out->flashes < render::kPrimedTntFlashBudget; ++i) {
                const entity::PrimedTnt& e = (*scene.primedTnt)[i];
                const int written = render::buildPrimedTntFlash(
                    e, ox, oy, oz, v.partial, verts + flashVertices,
                    out->target[M::TntFlash].max - flashVertices, &view);
                if (written == 0) {
                    continue;
                }
                out->flashAlpha[out->flashes] = render::primedTntFlashAlpha(e.fuse, v.partial);
                out->flashFirst[out->flashes] = flashVertices;
                out->flashCount[out->flashes] = written;
                ++out->flashes;
                flashVertices += written;
            }
            out->target[M::TntFlash].wrote(flashVertices);
        }
    }

    // Paintings do not move and do not interpolate, so this is the pool and an
    // origin and nothing else.
    if (scene.paintings != nullptr && v.paintingSheet && out->target[M::Paintings].valid()) {
        out->target[M::Paintings].wrote(
            render::buildPaintings(
                *scene.paintings, ox, oy, oz,
                static_cast<mesh::DetailVertex*>(out->target[M::Paintings].verts),
                out->target[M::Paintings].max, &view));
    }

    // The three box models off the entity sheet. All of them are invisible
    // without it, every UV in them naming one of its pages.
    if (v.entitySheet) {
        if (scene.arrows != nullptr && out->target[M::Arrows].valid()) {
            out->target[M::Arrows].wrote(
                render::buildArrows(*scene.arrows, ox, oy, oz, v.partial,
                                    static_cast<mesh::DetailVertex*>(
                                        out->target[M::Arrows].verts),
                                    out->target[M::Arrows].max, &view));
        }
        if (scene.boats != nullptr && out->target[M::Boats].valid()) {
            out->target[M::Boats].wrote(
                           render::buildBoats(*scene.boats, ox, oy, oz, v.partial,
                                              static_cast<mesh::DetailVertex*>(
                                                  out->target[M::Boats].verts),
                                              out->target[M::Boats].max, &view));
        }
        if (scene.minecarts != nullptr && out->target[M::Carts].valid()) {
            out->target[M::Carts].wrote(
                           render::buildMinecarts(*scene.minecarts, *scene.world, ox, oy, oz,
                                                  v.partial,
                                                  static_cast<mesh::DetailVertex*>(
                                                      out->target[M::Carts].verts),
                                                  out->target[M::Carts].max, &view));
        }
    }
    // **A chest or furnace cart's cargo is a terrain cube**, not a page of the
    // entity sheet, so it is a pass of its own and needs no sheet.
    if (scene.minecarts != nullptr && out->target[M::CartBlocks].valid()) {
        out->target[M::CartBlocks].wrote(
            render::buildMinecartBlocks(
                *scene.minecarts, *scene.world, ox, oy, oz, v.partial,
                static_cast<mesh::DetailVertex*>(out->target[M::CartBlocks].verts),
                out->target[M::CartBlocks].max, &view));
    }

    // **The animals, the cages' miniatures and the other people, in one
    // buffer.** All three are box models off the entity sheet, so they cost one
    // bind and one draw call between them; each is given room of its own rather
    // than the remainder, so a field of sheep cannot hide a visitor.
    //
    // **Which animals were drawn is kept**, so the two blended passes below draw
    // the shell and the eyes of exactly those -- see `buildMobShells`.
    render::DrawCutoff mobsDrawn;
    if (v.entitySheet && out->target[M::Mobs].valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(out->target[M::Mobs].verts);
        int written = 0;
        if (scene.mobs != nullptr) {
            written = render::buildMobs(*scene.mobs, ox, oy, oz, v.partial, verts, v.mobVertices,
                                        &view, &mobsDrawn);
        }
        if (scene.spawners != nullptr) {
            written += render::buildSpawnerMobs(*scene.spawners, ox, oy, oz, v.partial,
                                                verts + written, render::kSpawnerMaxVertices,
                                                &view);
        }
        render::PlayerPasses bodies;
        bodies.body = verts + written;
        bodies.bodyMax = out->target[M::Mobs].max - written;
        if (out->target[M::BodyArmour].valid() && v.armourSheet) {
            bodies.armour = static_cast<mesh::DetailVertex*>(out->target[M::BodyArmour].verts);
            bodies.armourMax = out->target[M::BodyArmour].max;
        }
        for (int sheet = 0; sheet < 2; ++sheet) {
            if (out->target[M::BodyHeld + sheet].valid() && (sheet == 0 || v.itemSheet)) {
                bodies.held[sheet] =
                    static_cast<mesh::DetailVertex*>(out->target[M::BodyHeld + sheet].verts);
                bodies.heldMax[sheet] = out->target[M::BodyHeld + sheet].max;
            }
        }
        if (scene.players != nullptr) {
            render::buildRemotePlayers(*scene.players, ox, oy, oz, v.partial, &bodies, &view);
        }
        if (scene.self != nullptr) {
            render::buildSelfPlayer(*scene.self, ox, oy, oz, v.partial, &bodies);
        }
        written += bodies.bodyCount;
        out->target[M::BodyArmour].wrote(bodies.armourCount);
        out->target[M::BodyHeld].wrote(bodies.heldCount[0]);
        out->target[M::BodyHeld + 1].wrote(bodies.heldCount[1]);
        out->target[M::Mobs].wrote(written);

        // **`gq`'s render pass 0**: the slime's outer jelly, the one thing in
        // the game that is neither opaque nor cut out -- its texels are alpha
        // 199 and the world's 0.1 alpha reference would pass all of them at full
        // opacity. Its own buffer, so the blended pass can run after everything
        // solid has gone down. And **`ok`'s render pass 0**: the spider's head
        // redrawn from the eye page, blended at `(1 - brightness) * 0.5`, whose
        // alpha the combiner computes out of the lightmap.
        if (scene.mobs != nullptr) {
            out->target[M::MobShells].wrote(
                render::buildMobShells(
                    *scene.mobs, ox, oy, oz, v.partial,
                    static_cast<mesh::DetailVertex*>(out->target[M::MobShells].verts),
                    out->target[M::MobShells].max, &view, &mobsDrawn));
            out->target[M::MobEyes].wrote(
                render::buildMobEyes(
                    *scene.mobs, ox, oy, oz, v.partial,
                    static_cast<mesh::DetailVertex*>(out->target[M::MobEyes].verts),
                    out->target[M::MobEyes].max, &view, &mobsDrawn));
        }
    }

    // **Everything alight, in one buffer and one draw.** Every sheet is the same
    // tile of the same atlas, so a world with four things burning in it costs
    // one draw call rather than four -- see core/render/entity_fire_mesh.hpp.
    if (out->target[M::Fire].valid()) {
        render::FireScene fire;
        fire.mobs = scene.mobs;
        fire.items = scene.items;
        fire.boats = scene.boats;
        fire.minecarts = scene.minecarts;
        fire.fallingBlocks = scene.fallingBlocks;
        fire.primedTnt = scene.primedTnt;
        fire.self = scene.self;
        out->target[M::Fire].wrote(
                       render::buildEntityFires(
                           fire, v.yaw, ox, oy, oz, v.partial,
                           static_cast<mesh::DetailVertex*>(out->target[M::Fire].verts),
                           out->target[M::Fire].max, &view));
    }

    // **The signs, boards then text, in one buffer and two draws.** The board is
    // a page of the entity sheet and a glyph is a cell of the pack's font, so
    // the two cannot share a bind; they do share a cutoff, so a sign near enough
    // for a board is near enough for its words.
    if (scene.signs != nullptr && v.entitySheet && out->target[M::Signs].valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(out->target[M::Signs].verts);
        render::DrawCutoff cutoff;
        out->signBoards = render::buildSignBoards(*scene.signs, ox, oy, oz, verts,
                                                  out->target[M::Signs].max, &cutoff, &view);
        out->signText =
            font.empty()
                ? 0
                : render::buildSignText(*scene.signs, font, ox, oy, oz,
                                        verts + out->signBoards,
                                        out->target[M::Signs].max - out->signBoards, &cutoff,
                                        &view);
        // **The name over each head rides the sign's text span**, which is what
        // core/render/remote_player_mesh.hpp asks for: the font is already
        // bound, so a nametag costs no bind and no draw call of its own.
        if (scene.players != nullptr && !font.empty()) {
            out->signText += render::buildNameTags(
                *scene.players, font, basis, ox, oy, oz, v.partial,
                verts + out->signBoards + out->signText,
                out->target[M::Signs].max - out->signBoards - out->signText);
        }
        out->target[M::Signs].wrote(out->signBoards + out->signText);
    }

    // **Shadows**, `Render.renderShadow` for every entity that casts one. Switchable.
    if (v.shadows && scene.world != nullptr && out->target[M::Shadows].valid()) {
        auto* verts = static_cast<mesh::DetailVertex*>(out->target[M::Shadows].verts);
        out->target[M::Shadows].wrote(
                         render::buildShadows(*scene.world, shadowCasters(scene), v.eyeX,
                                              v.eyeY, v.eyeZ, ox, oy, oz, v.partial, verts,
                                              out->target[M::Shadows].max, &view));
    }

    // **Falling snow**, `EntityRenderer.renderSnow`: only in a world that rolled `SnowCovered`.
    // The jar picks the columns from the camera entity's current position and
    // places them from its interpolated one; this has only the interpolated one,
    // so the cell choice and the fade lag by at most one tick of movement.
    if (scene.world != nullptr && v.snowSheet && out->target[M::Snow].valid()) {
        render::SnowView snow;
        snow.posX = snow.camX = v.eyeX;
        snow.posY = snow.camY = v.eyeY;
        snow.posZ = snow.camZ = v.eyeZ;
        snow.originX = ox;
        snow.originY = oy;
        snow.originZ = oz;
        snow.ticks = v.ticks;
        snow.partial = v.partial;
        snow.radius = v.snowRadius;
        snow.alphaRef = v.snowAlphaRef;
        snow.flakes = v.snowFlakes;
        if (v.snowInView) {
            snow.frustum = &v.frustum;
            snow.frustumChunkX = v.originChunkX;
            snow.frustumChunkZ = v.originChunkZ;
        }
        auto* verts = static_cast<mesh::DetailVertex*>(out->target[M::Snow].verts);
        out->target[M::Snow].wrote(
            render::buildSnow(*scene.world, snow, verts, out->target[M::Snow].max));
    }
}

int EntityMeshes::vertices() const
{
    int total = 0;
    for (int i = 0; i < Count; ++i) {
        // The flash, the shadows and the snow are not entities' own geometry.
        total += i == TntFlash || i == Shadows || i == Snow ? 0 : target[i].count;
    }
    return total;
}

}  // namespace mc::play
