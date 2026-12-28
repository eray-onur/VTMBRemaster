#include "openbl/render/lamp_shadows.hpp"

#include "openbl/render/lamp_receiver.hpp"
#include "openbl/render/projection.hpp"
#include "openbl_lamp_shadow_cut_ps.h"
#include "openbl_lamp_shadow_cut_vs.h"
#include "openbl_lamp_shadow_ps.h"
#include "openbl_lamp_shadow_vs.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openbl::render {

LampShadows::LampShadows(rhi::Device& device, std::array<rhi::RenderTarget*, kMaps> maps)
    : device_(device), maps_(maps) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_lamp_shadow_vs;
    pd.pixel.spirv = openbl_lamp_shadow_ps;
    pd.vertex_stride = kPropVertexSize; // PropRenderer's vertices: the position first.
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = sizeof(Constants); // One size for the three, so a bind group serves any of them.
    pd.cull = rhi::CullMode::None; // Both sides cast.
    pd.depth_test = true;
    pd.depth_write = true;
    pipeline_ = device_.create_pipeline(pd);
    // The cut-outs: the same but for the texture coordinate, read at 12
    // bytes of PropRenderer's vertices and of WorldRenderer's.
    pd.vertex.spirv = openbl_lamp_shadow_cut_vs;
    pd.pixel.spirv = openbl_lamp_shadow_cut_ps;
    pd.vertex_entry = "vs_cutout";
    pd.pixel_entry = "ps_cutout";
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RG32_Float, 12}};
    cutout_[static_cast<std::size_t>(Vertices::Prop)] = device_.create_pipeline(pd);
    pd.vertex_stride = kWorldVertexSize;
    cutout_[static_cast<std::size_t>(Vertices::World)] = device_.create_pipeline(pd);
    sampler_ = device_.create_sampler({});
    const std::uint8_t white[4] = {255, 255, 255, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(white));
    white_ = device_.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    const rhi::Texture* textures[] = {white_.get()};
    group_ = device_.create_bind_group(*pipeline_, *sampler_, textures);
}

LampShadows::~LampShadows() = default;

void LampShadows::bind_solid(rhi::CommandList& cmd) {
    if (bound_ != pipeline_.get()) {
        cmd.set_pipeline(*pipeline_);
        cmd.set_bind_group(*group_);
        bound_ = pipeline_.get();
        bound_group_ = group_.get();
    }
}

void LampShadows::bind_cutout(rhi::CommandList& cmd, Vertices vertices, const rhi::Texture& base) {
    const rhi::Pipeline* pipeline = cutout_[static_cast<std::size_t>(vertices)].get();
    if (bound_ != pipeline) {
        cmd.set_pipeline(*pipeline);
        bound_ = pipeline;
        bound_group_ = nullptr;
    }
    std::unique_ptr<rhi::BindGroup>& group = cutout_groups_[&base];
    if (!group) {
        const rhi::Texture* textures[] = {&base};
        group = device_.create_bind_group(*pipeline, *sampler_, textures);
    }
    if (bound_group_ != group.get()) {
        cmd.set_bind_group(*group);
        bound_group_ = group.get();
    }
}

// render/lamp_receiver.hpp reads the rows by these.
static_assert(kLampMaps == LampShadows::kMaps && kLampRows == LampShadows::kRows);

float LampShadows::reach(const formats::BspWorldLight& light) {
    if (light.radius > 0.0f) {
        return std::clamp(light.radius, kMinReach, kMaxReach);
    }
    // Where its brightest channel over its attenuation falls to kReachCutoff.
    const float bright = std::max({light.intensity[0], light.intensity[1], light.intensity[2]}) / kReachCutoff;
    const float c = light.constant_attn, l = light.linear_attn, q = light.quadratic_attn;
    float d = kMaxReach;
    if (q > 0.0f) {
        const float disc = l * l - 4.0f * q * (c - bright);
        d = disc > 0.0f ? (std::sqrt(disc) - l) / (2.0f * q) : 0.0f;
    } else if (l > 0.0f) {
        d = (bright - c) / l;
    }
    return std::clamp(d, kMinReach, kMaxReach);
}

void LampShadows::draw(rhi::CommandList& cmd, std::span<const Lamp> lamps, const Casters& casters) {
    rows_.fill(0.0f);
    const Drawn before = drawn_;
    drawn_ = {};
    const float clear[4] = {1, 1, 1, 1};
    for (std::size_t i = 0; i < kMaps; ++i) {
        const Lamp* lamp = i < lamps.size() ? &lamps[i] : nullptr;
        if (!lamp || !lamp->light || lamp->weight <= 0.0f) {
            if (!cleared_) {
                cmd.begin_render_target(*maps_[i], clear);
                cmd.end_render_target();
            }
            continue;
        }
        const formats::BspWorldLight& l = *lamp->light;
        const bool spot = l.type == formats::BspLightType::Spot;
        const glm::vec3 from(l.origin[0], l.origin[1], l.origin[2]);
        glm::vec3 along = spot ? glm::vec3(l.normal[0], l.normal[1], l.normal[2]) : glm::vec3(0.0f, 0.0f, -1.0f);
        along = glm::length(along) > 1e-3f ? glm::normalize(along) : glm::vec3(0.0f, 0.0f, -1.0f);
        const float far = reach(l);
        float fov = kPointFov;
        if (spot) {
            fov = std::clamp(2.0f * glm::degrees(std::acos(std::clamp(l.stopdot2, -1.0f, 1.0f))) + 10.0f, 30.0f,
                             kMaxSpotFov);
        }
        const glm::vec3 up = std::abs(along.z) < 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
        const glm::mat4 view = glm::lookAt(from, from + along, up);
        glm::mat4 projection = perspective(glm::radians(fov), 1.0f, 4.0f, far);
        projection[1][1] *= -1.0f; // As the other views (Vulkan clip space has +Y down).
        const glm::mat4 vp = projection * view;
        std::array<float, 16> m{};
        std::memcpy(m.data(), glm::value_ptr(vp), sizeof(m));

        ++drawn_.lamps;
        cmd.begin_render_target(*maps_[i], clear);
        bound_ = nullptr;
        bind_solid(cmd);
        casters(cmd, m, l.origin, far);
        cmd.end_render_target();

        float* r = rows_.data() + i * kRows * 4;
        for (int row = 0; row < 4; ++row) {
            for (int k = 0; k < 4; ++k) {
                r[row * 4 + k] = vp[k][row]; // Row-major, for mul(matrix, point).
            }
        }
        r[16] = l.origin[0];
        r[17] = l.origin[1];
        r[18] = l.origin[2];
        r[19] = far;
        for (std::size_t k = 0; k < 3; ++k) {
            r[20 + k] = l.intensity[k] * lamp->style;
        }
        r[23] = std::clamp(lamp->weight, 0.0f, 1.0f);
        r[24] = l.constant_attn;
        r[25] = l.linear_attn;
        r[26] = l.quadratic_attn;
        // A spot's inner cone (2: a bulb, no cone).
        r[27] = spot ? std::max(std::min(l.stopdot, 1.0f), l.stopdot2 + 0.001f) : 2.0f;
        r[28] = along.x;
        r[29] = along.y;
        r[30] = along.z;
        r[31] = spot ? l.stopdot2 : -2.0f;
        r[32] = projection[2][2];
        r[33] = projection[3][2];
    }
    if (drawn_.lamps == 0) {
        drawn_ = before; // The report is of the last frame that had lamps.
    }
    cleared_ = true;
}

} // namespace openbl::render
