#include "openbl/render/baked_props.hpp"

#include "openbl/render/lamp_receiver.hpp"

#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace openbl::render {

namespace {

float luminance(const std::array<float, 3>& c) {
    return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
}

} // namespace

float spot_share(float along, float inner, float outer) {
    return std::clamp((along - outer) / std::max(inner - outer, 1e-3f), 0.0f, 1.0f) * std::clamp(along, 0.0f, 1.0f);
}

float reached_share(const std::array<float, 3>& baked, const std::array<float, 3>& full) {
    const float most = std::max({full[0], full[1], full[2]});
    float share = 1e9f;
    for (std::size_t k = 0; k < 3; ++k) {
        if (full[k] > 0.0f && full[k] >= most * 0.25f) {
            share = std::min(share, baked[k] / full[k]);
        }
    }
    return share;
}

std::optional<float> baked_share(const formats::BspFile& bsp, const formats::BspWorldLight& light,
                                 const formats::Vec3& point, float reach) {
    const glm::vec3 through(point[0], point[1], point[2]);
    const glm::vec3 from(light.origin[0], light.origin[1], light.origin[2]);
    const float before = glm::length(through - from);
    if (before < 1.0f || before > reach) {
        return std::nullopt;
    }
    const glm::vec3 ray = (through - from) / before;
    const glm::vec3 end = from + ray * reach;
    const auto hit = bsp.trace_lightmap(light.origin, {end.x, end.y, end.z});
    if (!hit) {
        return std::nullopt;
    }
    const float d = glm::length(glm::vec3(hit->point[0], hit->point[1], hit->point[2]) - from);
    if (d < before + 4.0f) {
        return std::nullopt; // A wall before the prop.
    }
    const formats::BspFace& face = bsp.faces[hit->face];
    const formats::BspPlane& plane = bsp.planes[face.plane];
    const float facing = std::abs(glm::dot(glm::vec3(plane.normal[0], plane.normal[1], plane.normal[2]), ray));
    float cone = 1.0f;
    if (light.type == formats::BspLightType::Spot) {
        const float along = glm::dot(ray, glm::vec3(light.normal[0], light.normal[1], light.normal[2]));
        cone = spot_share(along, light.stopdot, light.stopdot2);
    }
    const float falls = facing * cone /
                        std::max(light.constant_attn + light.linear_attn * d + light.quadratic_attn * d * d, 1.0f);
    const std::array<float, 3> full{light.intensity[0] * falls, light.intensity[1] * falls, light.intensity[2] * falls};
    if (luminance(full) < 0.05f) {
        return std::nullopt; // Too faint to tell by.
    }
    const std::size_t w = static_cast<std::size_t>(face.lightmap_size[0]) + 1;
    const std::size_t h = static_cast<std::size_t>(face.lightmap_size[1]) + 1;
    const std::size_t x = static_cast<std::size_t>(std::clamp(std::lround(hit->luxel[0]), 0l, static_cast<long>(w) - 1));
    const std::size_t y = static_cast<std::size_t>(std::clamp(std::lround(hit->luxel[1]), 0l, static_cast<long>(h) - 1));
    const std::size_t maps = (bsp.texinfos[face.texinfo].flags & formats::surf_flags::BumpLight) != 0 ? 4 : 1;
    std::array<float, 3> baked{};
    for (std::size_t s = 0; s < face.style_count(); ++s) {
        const std::size_t at = static_cast<std::size_t>(face.light_offset) + ((s * maps * h + y) * w + x) * 4;
        if (at + 4 <= bsp.lighting.size()) {
            const auto light_there = formats::decode_rgbe(bsp.lighting.data() + at);
            for (std::size_t k = 0; k < 3; ++k) {
                baked[k] += light_there[k];
            }
        }
    }
    return reached_share(baked, full);
}

PropShade prop_shade(const formats::BspFile& bsp, const formats::BspWorldLight& lamp, float reach,
                     std::span<const formats::Vec3> positions, std::span<const std::uint32_t> indices,
                     const std::array<float, 16>& transform) {
    constexpr std::uint32_t kRays = 24;
    PropShade shade;
    const glm::mat4 to_world = glm::make_mat4(transform.data());
    const auto corner = [&](std::size_t i) {
        const formats::Vec3& p = positions[indices[i]];
        return glm::vec3(to_world * glm::vec4(p[0], p[1], p[2], 1.0f));
    };
    // The rays spread over its triangles by their area.
    std::vector<float> upto;
    upto.reserve(indices.size() / 3);
    float area = 0.0f;
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const glm::vec3 a = corner(i);
        area += glm::length(glm::cross(corner(i + 1) - a, corner(i + 2) - a));
        upto.push_back(area);
    }
    if (area <= 0.0f) {
        return shade;
    }
    for (std::uint32_t r = 0; r < kRays; ++r) {
        const auto t = static_cast<std::size_t>(
            std::upper_bound(upto.begin(), upto.end(), area * (static_cast<float>(r) + 0.5f) / kRays) - upto.begin());
        const std::size_t i = std::min(t, upto.size() - 1) * 3;
        // A place on it, by a sequence that spreads evenly.
        float u = std::fmod(0.5f + 0.7548777f * static_cast<float>(r), 1.0f);
        float v = std::fmod(0.5f + 0.5698403f * static_cast<float>(r), 1.0f);
        if (u + v > 1.0f) {
            u = 1.0f - u;
            v = 1.0f - v;
        }
        const glm::vec3 a = corner(i);
        const glm::vec3 p = a + (corner(i + 1) - a) * u + (corner(i + 2) - a) * v;
        if (const auto share = baked_share(bsp, lamp, {p.x, p.y, p.z}, reach)) {
            ++shade.seen;
            shade.dark += *share < 0.5f ? 1 : 0;
        }
    }
    return shade;
}

} // namespace openbl::render
