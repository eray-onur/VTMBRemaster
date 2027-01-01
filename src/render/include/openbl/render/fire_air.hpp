#pragma once

// The air of a burning forest (OpenBL's; docs/RENDERING.md#fire-air), in
// place of the pictures Griffith Park's fire hangs about the player: smoke
// drawn once over the view, lit by the fires, and embers and flakes of ash
// (shaders/fire_air.hlsl). What the effect's pictures stand for:
// fire_sparks.hpp. render::ParticleRenderer draws it.

#include "openbl/render/fire_sparks.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <memory>
#include <vector>

namespace openbl::render {

struct Blaze {
    particles::Vec3 origin{};
    float size = 0.0f;
    float strength = 1.0f;
};

struct FireAirFrame {
    float amount = 0.0f; // 0 to 1.
    float time = 0.0f;
    float begins = 0.0f; // No smoke nearer than this: the player is indoors.
    std::array<float, 3> colour{1.0f, 0.4f, 0.1f};
    std::vector<Blaze> blazes; // At most kMaxBlazes.
    std::vector<Spark> sparks; // At most kMaxFireSparks.
};

class FireAir {
public:
    static constexpr std::size_t kMaxBlazes = 8;
    static constexpr float kIndoors = 900.0f; // Where the smoke begins for one indoors.

    explicit FireAir(rhi::Device& device);
    ~FireAir();
    // Over the view, after what is seen through in it. `depth`: of what is opaque.
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::array<float, 3>& eye,
              const Fog& fog, const rhi::Texture& depth, const FireAirFrame& frame);

private:
    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> smoke_, sparks_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::BindGroup> smoke_group_, sparks_group_;
    const rhi::Texture* depth_ = nullptr; // What smoke_group_ was made for.
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::vector<float> data_;
};

} // namespace openbl::render
