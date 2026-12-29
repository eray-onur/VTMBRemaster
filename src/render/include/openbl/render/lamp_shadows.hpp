#pragma once

// OpenBL's lamp shadows (docs/RENDERING.md#lamp-shadows; the Visual page's
// Lamp Shadows): the map's lamps near the eye cast the shadows of props
// (railings, benches, bins, cars, poles) onto the world. The lightmaps hold
// what the world's own brushes shadow, not what many of the props do
// (render/baked_props.hpp tells which), nor what a
// brush drawn through its texture's holes does (a fence, a railing, a
// grate). Each lamp's depth map holds both as it sees them (a spot along
// its cone, a bulb looking down); the world's shader takes the light they
// keep from a
// surface out of its lightmap's light, in the lightmaps' own terms (the
// lamp's intensity over its attenuation), so a shadow is as dark as that
// lamp's share of the light there, and none falls where the lightmap shows
// the lamp does not reach (behind a wall, under a roof).

#include "openbl/formats/bsp.hpp"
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
    static constexpr std::uint32_t kSize = 1024; // Each depth map's side.
    // Each map's target is two of them side by side: all that casts, and,
    // drawn only where it differs, what the lightmaps lack (Layer).
    static constexpr std::uint32_t kLayers = 2;
    static constexpr std::size_t kRows = 9;      // shaders/world.hlsl's float4 rows a lamp.
    static constexpr float kPointFov = 150.0f;   // Degrees: a bulb's view, straight down.
    static constexpr float kMaxSpotFov = 150.0f;

    struct Lamp {
        const formats::BspWorldLight* light = nullptr;
        float style = 1.0f;  // Its style's brightness now.
        float weight = 1.0f; // How far it has faded in, 0..1.
    };
    // Draws what casts shadows (PropRenderer::draw_shadow_casters,
    // WorldRenderer::draw_shadow_casters) for a lamp's view and projection,
    // from `lamp`, within `reach`. It begins with bind_solid's pipeline.
    // The layer Unbaked is drawn only if All had some of those it leaves
    // out (Drawn::baked).
    using Layer = LampLayer;
    using Casters = std::function<void(rhi::CommandList&, const std::array<float, 16>& view_projection,
                                       const formats::BspWorldLight& lamp, float reach, Layer layer)>;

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
    // From inside Casters. bind_solid: PropRenderer's vertices drawn whole,
    // no texture read. bind_cutout: a caster drawn where `base`'s alpha
    // covers it, a share of the map's texels for a share of cover (the
    // shader's ps_cutout), so a fence casts its bars and a mesh too fine for
    // the map a shade of its own share.
    void bind_solid(rhi::CommandList& cmd);
    void bind_cutout(rhi::CommandList& cmd, Vertices vertices, const rhi::Texture& base);
    // Constants::cover for a material (lamp_cutout_cover).
    static float cover(bool alpha_test, float alpha_ref, float alpha) {
        return lamp_cutout_cover(alpha_test, alpha_ref, alpha);
    }
    // What the maps of the last draw() with a lamp held, for a capture's report: the
    // lamps that cast, and over them all the props drawn, their cut-out
    // meshes, and the world's cut-out batches. The casters add theirs.
    struct Drawn {
        std::uint32_t lamps = 0, props = 0, cut_meshes = 0, world_batches = 0;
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
    // reads (kRows a lamp, kMaps lamps; a lamp of weight 0 casts none).
    void draw(rhi::CommandList& cmd, std::span<const Lamp> lamps, const Casters& casters);
    const std::array<float, kMaps * kRows * 4>& rows() const { return rows_; }

    // How far a lamp's shadows reach.
    static float reach(const formats::BspWorldLight& light);

private:
    rhi::Device& device_;
    std::array<rhi::RenderTarget*, kMaps> maps_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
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
