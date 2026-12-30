#pragma once

// OpenBL's lamp shadows (docs/RENDERING.md#lamp-shadows; the Visual page's
// Lamp Shadows): the map's lamps near the eye cast the shadows of props
// (railings, benches, bins, cars, poles) onto the world. The lightmaps hold
// what the world's own brushes shadow, not what many of the props do
// (render/baked_props.hpp tells which), nor what a
// brush drawn through its texture's holes does (a fence, a railing, a
// grate), nor a door. Each lamp's depth map holds them as it sees them (a
// spot along its cone, a bulb to all sides); the world's shader takes the light they
// keep from a
// surface out of its lightmap's light, in the lightmaps' own terms (the
// lamp's intensity over its attenuation), so a shadow is as dark as that
// lamp's share of the light there, and none falls where the lightmap shows
// the lamp does not reach (behind a wall, under a roof).

#include "openbl/formats/bsp.hpp"
#include "openbl/render/dynamic_light.hpp"
#include "openbl/render/flash_shadow.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace openbl::render {

class LampShadows {
public:
    static constexpr std::size_t kMaps = 4;      // Lamps casting at once.
    static constexpr std::uint32_t kSize = 1024; // A spot's picture's side.
    // Each map's target holds two layers: all that casts, and, drawn only
    // where it differs, what the lightmaps lack (Layer). A spot's two
    // pictures lie side by side, a bulb's twelve four in a row (bulb_corner).
    static constexpr std::uint32_t kLayers = 2;
    static constexpr std::uint32_t kOwnHeight = 3 * kBulbFace;
    // The first of them have a row below, for a flash each (render/flash_shadow.hpp).
    static constexpr std::uint32_t target_width() { return kSize * kLayers; }
    static constexpr std::uint32_t target_height(std::size_t map) {
        return map < kFlashMaps ? kOwnHeight + kFlashFace : kOwnHeight;
    }
    static constexpr std::size_t kRows = 9;      // shaders/world.hlsl's float4 rows a lamp.
    static constexpr float kMaxSpotFov = 150.0f;

    struct Lamp {
        const formats::BspWorldLight* light = nullptr;
        float style = 1.0f;  // Its style's brightness now.
        float weight = 1.0f; // How far it has faded in, 0..1.
    };
    // Draws what casts shadows (PropRenderer::draw_shadow_casters,
    // WorldRenderer::draw_shadow_casters) into each of a lamp's pictures
    // (begin_view), from `lamp`, within `reach`.
    // The layer Unbaked is drawn only if All had some of those it leaves
    // out (Drawn::baked).
    using Layer = LampLayer;
    using Casters = std::function<void(rhi::CommandList&, std::span<const LampView> views,
                                       const formats::BspWorldLight& lamp, float reach, Layer layer)>;

    // Draws what stops a flash's light in one of the six views from it
    // (flash_view), `view_projection` that view laid where its picture is in
    // the target. It begins with bind_solid's pipeline.
    using FlashCasters = std::function<void(rhi::CommandList&, const std::array<float, 16>& view_projection,
                                            const DynamicLight& flash, std::size_t face)>;

    using Constants = LampCasterConstants; // The casters' push constants.
    // Whose vertices a cut-out caster has. Both hold the position first and
    // the texture coordinate at 12 bytes; their sizes differ.
    enum class Vertices : std::uint8_t { Prop, World };
    // Those sizes, in bytes; each renderer checks its own vertex against it
    // where the vertex is declared. (The world's grew by its faces' fifth to
    // eighth styles on 2026-12-27 and the size written here did not, so
    // for a day the world's cut-outs were drawn from the wrong bytes and
    // cast nothing.)
    static constexpr std::uint32_t kPropVertexSize = 48;
    static constexpr std::uint32_t kWorldVertexSize = 84;
    // From inside Casters. begin_view: what is drawn next goes into this
    // picture, with bind_solid's pipeline. bind_solid: the vertices drawn whole, no texture
    // read. bind_cutout: a caster drawn where `base`'s alpha
    // covers it, a share of the map's texels for a share of cover (the
    // shader's ps_cutout), so a fence casts its bars and a mesh too fine for
    // the map a shade of its own share.
    void begin_view(rhi::CommandList& cmd, const LampView& view);
    void bind_solid(rhi::CommandList& cmd, Vertices vertices = Vertices::Prop);
    void bind_cutout(rhi::CommandList& cmd, Vertices vertices, const rhi::Texture& base);
    // A cut-out's texture without holes, for a solid caster drawn with their push.
    const rhi::Texture& no_holes() const { return *white_; }
    // Constants::cover for a material (lamp_cutout_cover).
    static float cover(bool alpha_test, float alpha_ref, float alpha) {
        return lamp_cutout_cover(alpha_test, alpha_ref, alpha);
    }
    // What the maps of the last draw() with a lamp held, for a capture's report: the
    // lamps that cast, and over them all the props drawn, their cut-out
    // meshes, and the world's cut-out and door batches (these three in each
    // picture they are in). The casters add theirs.
    struct Drawn {
        std::uint32_t lamps = 0, props = 0, cut_meshes = 0, world_batches = 0, doors = 0;
        std::uint32_t held = 0; // Props left out as in the hands of a scene's actors.
        std::uint32_t baked = 0; // Of the props, those whose shadow the lightmaps hold already.
    };
    Drawn& drawn() { return drawn_; }
    const Drawn& drawn() const { return drawn_; }

    // `maps`: the depth maps' targets (WorldRenderer::lamp_shadow_targets),
    // made with sampled depth.
    LampShadows(rhi::Device& device, std::array<rhi::RenderTarget*, kMaps> maps);
    ~LampShadows();

    // Before anything is drawn to the window: each of `lamps` (at most
    // kMaps) draws its casters into its map; the rows the world's shader
    // reads (kRows a lamp, kMaps lamps; a lamp of weight 0 casts none). And
    // each of `flashes` (cast_flashes: at most kFlashMaps, DynamicLight::shadow
    // its map) what stops it, into its map's lowest row.
    void draw(rhi::CommandList& cmd, std::span<const Lamp> lamps, const Casters& casters,
              std::span<const DynamicLight> flashes = {}, const FlashCasters& flash_casters = {});
    const std::array<float, kMaps * kRows * 4>& rows() const { return rows_; }

    // How far a lamp's shadows reach.
    static float reach(const formats::BspWorldLight& light);

private:
    rhi::Device& device_;
    std::array<rhi::RenderTarget*, kMaps> maps_;
    std::array<std::unique_ptr<rhi::Pipeline>, 2> solid_; // By Vertices.
    std::array<std::unique_ptr<rhi::Pipeline>, 2> cutout_; // By Vertices.
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Texture> white_;
    std::unique_ptr<rhi::BindGroup> group_;
    // A cut-out's bind group, by its texture (the map's, which outlive this).
    std::unordered_map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> cutout_groups_;
    Drawn drawn_;
    const rhi::Pipeline* bound_ = nullptr; // In the map being drawn.
    const rhi::BindGroup* bound_group_ = nullptr;
    std::array<float, kMaps * kRows * 4> rows_{};
    bool cleared_ = false; // Every map drawn once, so each holds a depth to read.
};

} // namespace openbl::render
