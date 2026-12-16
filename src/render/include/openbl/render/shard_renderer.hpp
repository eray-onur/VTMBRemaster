#pragma once

// The shards a func_breakable_surf throws as it breaks
// (game::GlassShards; docs/scripting/props.md#func_breakable_surf): small
// squares of effects/fleck_glass1 and 2, UnlitGeneric, translucent and
// two-sided, their colour and fade the vertices', fogged, as the original's
// CSimple3DEmitter draws them (client.dll 0x10115670).

#include "openbl/render/fog.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace openbl::render {

struct ShardDraw {
    // A square from `corner` along `right` and `up` (their lengths its
    // size); texture coordinates (0, 1), (0, 0), (1, 0), (1, 1) at
    // corner, + right, + right + up, + up.
    std::array<float, 3> corner{}, right{}, up{};
    std::array<float, 4> color{1, 1, 1, 1}; // rgb (encoded 0-1), and its opacity.
    std::string_view material;              // A name that outlives the draw (game::glass_shard_material's).
};

class ShardRenderer {
public:
    ShardRenderer(rhi::Device& device, MaterialSystem& materials);
    ~ShardRenderer();

    // Before the translucent pass, after the opaque ones: depth-tested, not
    // written, each material's back to front from `eye`.
    void draw(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const std::array<float, 3>& eye,
              const Fog& fog, const std::vector<ShardDraw>& shards);

private:
    const rhi::BindGroup* bind_group(std::string_view material);

    rhi::Device& device_;
    MaterialSystem& materials_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unordered_map<std::string, std::unique_ptr<rhi::BindGroup>> bind_groups_; // By material; null: missing.
    std::vector<float> data_;
};

} // namespace openbl::render
