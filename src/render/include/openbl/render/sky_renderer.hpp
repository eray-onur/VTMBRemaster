#pragma once

// 2D skybox: six textures (materials/skybox/<name>{rt,lf,bk,ft,up,dn}) on a
// cube centred on the camera, drawn behind everything else.

#include "openbl/render/material_system.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <memory>
#include <string>

namespace openbl::render {

class SkyRenderer {
public:
    // Throws std::runtime_error if none of the six faces can be found.
    // `repaired`: OpenBL's repaired pictures are made too
    // (render/sky_repair.hpp, docs/RENDERING.md#the-sky), for draw's `smooth`.
    SkyRenderer(rhi::Device& device, MaterialSystem& materials, const std::string& sky_name, bool repaired = false);
    ~SkyRenderer();

    // `rotation_projection` is projection * view with the translation removed (column-major).
    // `smooth`: from the repaired pictures through a cubic filter, where they
    // were made; else the stored ones, as the original draws them. `flash`,
    // 0 to 1: lightning, the sky lit by its own brightness (lights_itself()).
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& rotation_projection, bool smooth = false,
              float flash = 0.0f);
    // Whether draw() with `smooth` adds a flash's light itself; where it
    // does not, the caller's flat flash stands (RainRenderer::draw_flash).
    bool lights_itself(bool smooth) const { return smooth && repair_.made; }

    // What the repair came to, for a map's summary.
    struct Repair {
        bool made = false;
        std::uint32_t size = 0;                  // Texels a side.
        float mean_move = 0.0f, max_move = 0.0f; // How far the texels' channels moved, in levels of 255.
        float mean_light = 0.0f;                 // The brightness of the sky above the horizon, 0 to 1.
        double seconds = 0.0;
    };
    const Repair& repair() const { return repair_; }

private:
    void make_repaired(rhi::Device& device, MaterialSystem& materials, const std::string& sky_name);

    std::unique_ptr<rhi::Buffer> vertices_;
    std::unique_ptr<rhi::Buffer> indices_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::array<std::unique_ptr<rhi::BindGroup>, 6> faces_;
    // The repaired pictures, each with its ring, and what draws them.
    std::unique_ptr<rhi::Pipeline> smooth_pipeline_;
    std::unique_ptr<rhi::Sampler> smooth_sampler_;
    std::array<std::unique_ptr<rhi::Texture>, 6> smooth_textures_;
    std::array<std::unique_ptr<rhi::BindGroup>, 6> smooth_faces_;
    Repair repair_;
};

} // namespace openbl::render
