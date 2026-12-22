#pragma once

// OpenBL's light shafts (docs/RENDERING.md#light-shafts; the Visual page's
// Light Shafts): the air round a few of the map's lights near the view
// (game::ShaftLights picks them) lit, as if hazy, and shadowed by the
// world's brushes in the way: a lamp's cone stands out in the night, cut
// where a wall or a beam stands in it. Each light's shadow is a cube map of
// the distance to the brushes round it, drawn once and kept (the world
// stays put); the air along each pixel's ray, through each light's reach,
// is summed at half the view's size after its opaque pass, blurred across
// and down by depth, and added over the view, blurred up by depth, after
// its translucent pass.

#include "openbl/render/fog.hpp"
#include "openbl/rhi/rhi.hpp"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <list>
#include <map>
#include <memory>
#include <span>
#include <utility>

namespace openbl::render {

class WorldRenderer;

class LightShafts {
public:
    struct Light {
        std::size_t key = 0; // Which light (its shadow is kept by this).
        glm::vec3 origin{0.0f};
        glm::vec3 color{0.0f}; // Linear.
        float weight = 1.0f;   // How far it has faded in.
        glm::vec3 direction{0.0f, 0.0f, -1.0f};
        bool spot = false;
        float cos_outer = -1.0f, cos_inner = -1.0f, exponent = 1.0f;
        glm::vec3 attenuation{0.0f, 0.0f, 1.0f};
        float reach = 0.0f;
    };
    static constexpr std::size_t kMaxLights = 4;

    explicit LightShafts(rhi::Device& device);
    ~LightShafts();

    // Outside any pass, after the opaque pass into a target made with
    // sampled depth (`depth`, its depth_texture()), drawn with
    // `view_projection` from `eye`: the shadows of lights that have none yet
    // drawn from `world` (one a call, so a frame takes no more than six
    // views of it), then the air summed for the lights that have them.
    void prepare(rhi::CommandList& cmd, const WorldRenderer& world, const rhi::Texture& depth,
                 const glm::mat4& view_projection, const glm::vec3& eye, std::span<const Light> lights,
                 const Fog& fog);
    // Into the resumed target: what prepare summed, added over it (nothing
    // if it had no light).
    void apply(rhi::CommandList& cmd);
    // A map's own: the kept shadows go.
    void clear();

    static constexpr std::uint32_t kShadowSize = 256; // Texels a side of each shadow's faces.
    static constexpr std::size_t kKeptShadows = 16;
    static constexpr float kClearance = 12.0f; // Brushes nearer a light than this cast no shadow (its fixture).
    static constexpr float kDensity = 0.00015f; // How much of the light the air sends on, per unit.
    static constexpr float kNear = 48.0f;      // Nearer a light, the air is lit as at this distance.
    static constexpr float kFadeStart = 1500.0f; // View distances where it fades out, unless fog comes sooner.
    static constexpr float kFadeEnd = 3000.0f;

private:
    struct PushConstants {
        float matrix[16] = {};
        float eye[4] = {};    // Depth: the light and kClearance. Else the eye and the lights.
        float params[4] = {}; // One pixel of the target drawn (uv), the density, the mode.
    };
    struct Shadow {
        std::size_t key = 0;
        std::unique_ptr<rhi::Texture> cube;
    };
    const rhi::Texture* shadow(std::size_t key);
    void draw_shadow(rhi::CommandList& cmd, const WorldRenderer& world, const Light& light, const rhi::Texture& cube);
    const rhi::BindGroup& group(const rhi::Pipeline& pipeline, const std::array<const rhi::Texture*, 6>& textures);
    void fullscreen(rhi::CommandList& cmd, const rhi::Pipeline& pipeline, const rhi::BindGroup& group,
                    const PushConstants& pc, std::span<const float> data = {});

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> depth_, march_, blur_, composite_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::Texture> white_, far_cube_, black_;
    std::unique_ptr<rhi::BindGroup> depth_group_;
    std::unique_ptr<rhi::RenderTarget> face_, shafts_, across_;
    std::list<Shadow> shadows_; // Most recently used first.
    std::map<std::pair<const rhi::Pipeline*, std::array<const rhi::Texture*, 6>>, std::unique_ptr<rhi::BindGroup>>
        groups_;
    const rhi::Texture* depth_texture_ = nullptr;
    std::uint32_t samples_ = 0;
    bool lit_ = false; // prepare summed some light.
    PushConstants composite_constants_;
};

} // namespace openbl::render
