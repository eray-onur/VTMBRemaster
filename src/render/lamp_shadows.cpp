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
    solid_[static_cast<std::size_t>(Vertices::Prop)] = device_.create_pipeline(pd);
    pd.vertex_stride = kWorldVertexSize;
    solid_[static_cast<std::size_t>(Vertices::World)] = device_.create_pipeline(pd);
    pd.vertex_stride = kPropVertexSize;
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
    group_ = device_.create_bind_group(*solid_[0], *sampler_, textures);
}

LampShadows::~LampShadows() = default;

void LampShadows::begin_view(rhi::CommandList& cmd, const LampView& view) {
    cmd.set_scissor(static_cast<std::int32_t>(view.corner[0]), static_cast<std::int32_t>(view.corner[1]), view.size,
                    view.size);
    bind_solid(cmd);
}

void LampShadows::bind_solid(rhi::CommandList& cmd, Vertices vertices) {
    const rhi::Pipeline* pipeline = solid_[static_cast<std::size_t>(vertices)].get();
    if (bound_ != pipeline) {
        cmd.set_pipeline(*pipeline);
        cmd.set_bind_group(*group_);
        bound_ = pipeline;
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
static_assert(kFlashTop == LampShadows::kOwnHeight && 6 * kFlashFace <= LampShadows::target_width() &&
              kFlashTop + kFlashFace <= LampShadows::target_height(0) && kFlashMaps <= LampShadows::kMaps);
static_assert(kBulbAcross * kBulbFace <= LampShadows::target_width() && LampShadows::kSize <= LampShadows::kOwnHeight &&
              bulb_corner(1, 5)[1] + kBulbFace <= LampShadows::kOwnHeight);
static_assert(kLampMaps == LampShadows::kMaps && kLampRows == LampShadows::kRows);

float LampShadows::reach(const formats::BspWorldLight& light) {
    return light_reach(light);
}

// A view's picture over the whole of clip space, squeezed into the rectangle
// of a target: its first texel, its size and the target's.
static std::array<float, 16> laid_at(const glm::mat4& view_projection, std::array<std::uint32_t, 2> corner,
                                     std::uint32_t size, std::array<std::uint32_t, 2> target) {
    glm::mat4 squeeze(1.0f);
    for (int k = 0; k < 2; ++k) {
        const float across = static_cast<float>(target[static_cast<std::size_t>(k)]);
        squeeze[k][k] = static_cast<float>(size) / across;
        squeeze[3][k] = (2.0f * static_cast<float>(corner[static_cast<std::size_t>(k)]) + static_cast<float>(size)) / across - 1.0f;
    }
    const glm::mat4 m = squeeze * view_projection;
    std::array<float, 16> out{};
    std::memcpy(out.data(), glm::value_ptr(m), sizeof(out));
    return out;
}

void LampShadows::draw(rhi::CommandList& cmd, std::span<const Lamp> lamps, const Casters& casters,
                       std::span<const DynamicLight> flashes, const FlashCasters& flash_casters) {
    rows_.fill(0.0f);
    const Drawn before = drawn_;
    drawn_ = {};
    const float clear[4] = {1, 1, 1, 1};
    for (std::size_t i = 0; i < kMaps; ++i) {
        const Lamp* lamp = i < lamps.size() ? &lamps[i] : nullptr;
        const std::array<std::uint32_t, 2> target{target_width(), target_height(i)};
        const auto flash = std::find_if(flashes.begin(), flashes.end(),
                                        [&](const DynamicLight& f) { return f.shadow == static_cast<int>(i) + 1; });
        const auto draw_flash = [&] {
            if (i >= kFlashMaps || flash == flashes.end() || !flash_casters) {
                return;
            }
            const Drawn counted = drawn_; // The report is of the lamps.
            for (std::size_t face = 0; face < 6; ++face) {
                const std::array<std::uint32_t, 2> corner = flash_corner(face);
                cmd.set_scissor(static_cast<std::int32_t>(corner[0]), static_cast<std::int32_t>(corner[1]), kFlashFace,
                                kFlashFace);
                bound_ = nullptr; // (The characters are drawn with their own.)
                bind_solid(cmd);
                flash_casters(cmd, laid_at(glm::make_mat4(flash_view(face, flash->origin).data()), corner, kFlashFace, target),
                              *flash, face);
            }
            drawn_ = counted;
        };
        if (!lamp || !lamp->light || lamp->weight <= 0.0f) {
            if (!cleared_ || flash != flashes.end()) {
                cmd.begin_render_target(*maps_[i], clear);
                draw_flash();
                cmd.end_render_target();
            }
            continue;
        }
        const formats::BspWorldLight& l = *lamp->light;
        const bool spot = l.type == formats::BspLightType::Spot;
        const glm::vec3 from(l.origin[0], l.origin[1], l.origin[2]);
        const glm::vec3 along = lamp_along(l);
        const float far = reach(l);
        const float fov = std::clamp(2.0f * glm::degrees(std::acos(std::clamp(l.stopdot2, -1.0f, 1.0f))) + 10.0f, 30.0f,
                                     kMaxSpotFov);
        const glm::vec3 up = std::abs(along.z) < 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
        const glm::mat4 view = glm::lookAt(from, from + along, up);
        glm::mat4 projection = perspective(glm::radians(fov), 1.0f, 4.0f, far);
        projection[1][1] *= -1.0f; // As the other views (Vulkan clip space has +Y down).
        const glm::mat4 vp = projection * view;
        // Each layer's pictures in their squares of the target: the view
        // squeezed into the square, and what would run over cut off.
        const auto layer = [&](Layer which) {
            const auto k = static_cast<std::uint32_t>(which);
            std::vector<LampView> views;
            if (spot) {
                views.push_back({laid_at(vp, {k * kSize, 0}, kSize, target), {k * kSize, 0}, kSize, -1});
            } else {
                for (std::size_t face = 0; face < 6; ++face) {
                    const std::array<std::uint32_t, 2> corner = bulb_corner(k, face);
                    const glm::mat4 m = glm::make_mat4(six_view(bulb_views(far), face, l.origin).data());
                    views.push_back({laid_at(m, corner, kBulbFace, target), corner, kBulbFace, static_cast<int>(face)});
                }
            }
            casters(cmd, views, l, far, which);
        };
        ++drawn_.lamps;
        const std::uint32_t baked = drawn_.baked;
        cmd.begin_render_target(*maps_[i], clear);
        bound_ = nullptr;
        layer(Layer::All);
        const bool two = drawn_.baked > baked;
        if (two) {
            const Drawn counted = drawn_; // Each caster once.
            layer(Layer::Unbaked);
            drawn_ = counted;
        }
        draw_flash();
        cmd.end_render_target();

        float* r = rows_.data() + i * kRows * 4;
        if (spot) {
            for (int row = 0; row < 4; ++row) {
                for (int k = 0; k < 4; ++k) {
                    r[row * 4 + k] = vp[k][row]; // Row-major, for mul(matrix, point).
                }
            }
        } else {
            // A bulb's: the point from the lamp along the world's axes, in
            // the rows a spot has clip x, y and w in.
            for (std::size_t k = 0; k < 3; ++k) {
                float* row = r + (k == 2 ? 3 : k) * 4;
                row[k] = 1.0f;
                row[3] = -l.origin[k];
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
        const float near = bulb_views(far).near;
        r[32] = spot ? projection[2][2] : near / (far - near);
        r[33] = spot ? projection[3][2] : near * far / (far - near);
        // Where the world's layer begins: a spot's texel, a bulb's picture.
        r[34] = !two ? 0.0f : spot ? static_cast<float>(kSize) : 6.0f;
    }
    if (drawn_.lamps == 0) {
        drawn_ = before; // The report is of the last frame that had lamps.
    }
    cleared_ = true;
}

} // namespace openbl::render
