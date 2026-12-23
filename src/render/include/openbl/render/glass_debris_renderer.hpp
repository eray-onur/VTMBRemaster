#pragma once

// Draws the pieces broken out of realistic glass (game::GlassDebris;
// shaders/glass_debris.hlsl; docs/RENDERING.md#breaking-glass).

#include "openbl/render/fog.hpp"
#include "openbl/render/glass_scene.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace openbl::render {

// The pieces thrown at once: one mesh (8 floats a vertex, three vertices a
// triangle: place, normal, distance from its side, which piece), and where
// each piece is (3 rows of 4) and how much of it shows.
struct GlassDebrisDraw {
    std::uint32_t id = 0; // The mesh's: the same id, the same mesh.
    std::shared_ptr<const std::vector<float>> mesh;
    struct Pose {
        std::array<float, 12> rows{};
        float fade = 1.0f;
    };
    std::vector<Pose> poses;
    std::array<float, 3> origin{}; // Whose nearest cubemap they reflect.
};

// Whether any of its pieces is in a view, near enough to be seen: without
// one the view need not be copied for them.
bool glass_debris_in_view(const GlassDebrisDraw& debris, const std::array<float, 16>& view_projection);

class GlassDebrisRenderer {
public:
    GlassDebrisRenderer(rhi::Device& device, MaterialSystem& materials);
    ~GlassDebrisRenderer();

    // Once the view behind them is copied (`glass`).
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::array<float, 3>& eye,
              const Fog& fog, const GlassView& glass, const std::vector<GlassDebrisDraw>& debris);

private:
    struct Mesh {
        std::unique_ptr<rhi::Buffer> vertices, indices;
        std::uint32_t count = 0;
        const rhi::Texture* envmap = nullptr;
        std::uint64_t seen = 0; // The draw it was last in.
    };
    rhi::Device& device_;
    MaterialSystem& materials_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::map<std::uint32_t, Mesh> meshes_;
    std::map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> groups_; // By cubemap.
    std::uint64_t version_ = 0; // GlassView's, of the groups.
    std::uint64_t draws_ = 0;
    std::vector<float> data_;
};

} // namespace openbl::render
