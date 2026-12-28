#include "openbl/render/rope_renderer.hpp"

#include "openbl/render/wind.hpp"

#include "openbl/anim/rope.hpp"
#include "openbl/core/jobs.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/render/prop_lighting.hpp"

#include "openbl_rope_ps.h"
#include "openbl_rope_vs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>

namespace openbl::render {

namespace {

struct PushConstants {
    float view_projection[16];
    float eye[4];
    std::uint32_t flags;
    float alpha_ref;
    float wind[2];
    float viewport[2]; // Thin ropes: the target's size in pixels; 0 for none.
};

constexpr std::uint32_t kAlphaTest = 1;
constexpr std::uint32_t kUnlit = 2;
constexpr std::uint32_t kShake = 4;
constexpr std::uint32_t kLive = 8; // Its nodes come with the fog (a rope that moves).
// A rope let go at both ends is drawn falling for this long, then no more.
constexpr float kGone = 6.0f;

struct Vertex {
    float position[3];
    float tangent[3];
    float uv[2];
    float light[3];
    float width;
    float swing; // The wind's (OpenBL's): how far this point goes in a light one.
    float node[2]; // Its place in nodes, plus kNodesPerRope for each rope before; the last node's.
};
static_assert(sizeof(Vertex) == 60);
constexpr std::size_t kNodesPerRope = 16; // Over the most a rope has (Subdiv 8: 10).

// Texels of the base texture per unit of rope at TextureScale 1; larger
// scales stretch the texture (the move_rope documentation on the Valve
// Developer Community wiki).
constexpr float kTexelsPerUnit = 4.0f;
// The original's ropes sag as if they had this fraction of their Slack as
// extra length: fitted to the telephone cables of sm_hub_1 against a capture
// (docs/RENDERING.md#ropes-and-cables). With all of it they hang 170 units
// below their poles, into views where the original shows none.
constexpr float kSlackFraction = 0.15f;
// Curve points per link: about one every 12 units, 2 to 16.
constexpr float kCurveStep = 12.0f;

using V3 = anim::Vec3;

std::string value(const formats::BspEntity& e, const char* key) {
    const auto it = e.find(key);
    return it == e.end() ? std::string() : it->second;
}

float number(const formats::BspEntity& e, const char* key, float fallback) {
    const std::string v = value(e, key);
    return v.empty() ? fallback : static_cast<float>(std::atof(v.c_str()));
}

V3 vec3(const std::string& s) {
    V3 v{};
    std::istringstream(s) >> v[0] >> v[1] >> v[2];
    return v;
}

float distance(const V3& a, const V3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

RopeRenderer::RopeRenderer(rhi::Device& device, MaterialSystem& materials, const formats::BspFile& bsp) {
    std::optional<std::uint16_t> sky_area;
    std::unordered_map<std::string, const formats::BspEntity*> by_name;
    for (const auto& e : bsp.entities) {
        const std::string cls = value(e, "classname");
        if (cls == "sky_camera") {
            const auto o = vec3(value(e, "origin"));
            sky_area = bsp.leafs[bsp.leaf_at({o[0], o[1], o[2]})].area;
        }
        if ((cls == "keyframe_rope" || cls == "move_rope") && !value(e, "targetname").empty()) {
            by_name.emplace(value(e, "targetname"), &e);
        }
    }

    const PropLighting lighting(bsp);
    constexpr std::array<std::array<float, 3>, 3> kIdentity{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    // Vertices and indices per (material, skybox), batched afterwards.
    std::map<std::pair<const RenderMaterial*, bool>, std::pair<std::vector<Vertex>, std::vector<std::uint32_t>>> groups;
    // The ropes, their shapes settled and their nodes' light traced afterwards.
    struct Built {
        const RenderMaterial* material;
        V3 a, b;
        float slack;
        int subdiv;
        float width, texture_scale;
        std::vector<V3> nodes;
        // Each node's light: the mean of its ambient cube's faces with every light folded in.
        std::vector<std::array<float, 3>> mean_light;
        std::int32_t from = -1, to = -1;
        bool resize = false;
    };
    std::vector<Built> ropes;
    for (const auto& e : bsp.entities) {
        const std::string cls = value(e, "classname");
        if (cls != "keyframe_rope" && cls != "move_rope") {
            continue;
        }
        const auto next = by_name.find(value(e, "NextKey"));
        if (next == by_name.end()) {
            continue;
        }
        const RenderMaterial& m = materials.material(formats::normalize_game_path(value(e, "RopeMaterial")));
        if (m.missing || m.skip) {
            ++stats_.missing_materials;
            continue;
        }
        ropes.push_back({&m, vec3(value(e, "origin")), vec3(value(*next->second, "origin")),
                         number(e, "Slack", 25.0f) * kSlackFraction, static_cast<int>(number(e, "Subdiv", 2.0f)),
                         number(e, "Width", 2.0f), std::max(number(e, "TextureScale", 1.0f), 1e-3f), {}, {},
                         static_cast<std::int32_t>(&e - bsp.entities.data()),
                         static_cast<std::int32_t>(next->second - bsp.entities.data()),
                         (static_cast<int>(number(e, "spawnflags", 0.0f)) & 1) != 0});
    }
    // Settled and traced on every thread: each rope is its own.
    core::JobPool::shared().parallel_for(ropes.size(), [&](std::size_t r) {
        Built& rope = ropes[r];
        rope.nodes = anim::rope_rest_nodes(rope.a, rope.b, rope.slack, rope.subdiv);
        for (const V3& p : rope.nodes) {
            const ModelLighting l = lighting.sample(p, kIdentity);
            std::array<float, 3> c{};
            for (const auto& face : l.folded.color) {
                for (std::size_t ch = 0; ch < 3; ++ch) {
                    c[ch] += face[ch] / 6.0f;
                }
            }
            rope.mean_light.push_back(c);
        }
    });

    // Each rope's indices within its group, for drawing it alone or leaving it out.
    std::vector<std::pair<std::pair<const RenderMaterial*, bool>, std::pair<std::uint32_t, std::uint32_t>>> ranges;
    for (const Built& rope : ropes) {
        const RenderMaterial& m = *rope.material;
        const V3& a = rope.a;
        const std::vector<V3>& nodes = rope.nodes;
        const float width = rope.width;
        const float texture_scale = rope.texture_scale;
        const float texture_height = static_cast<float>(m.base->desc().height);

        const float link = distance(nodes[0], nodes[1]);
        const int steps = std::clamp(static_cast<int>(std::ceil(link / kCurveStep)), 2, 16);
        const auto curve = anim::rope_curve(nodes, steps);

        // Encoded, clamped to the material's range.
        std::vector<std::array<float, 3>> node_light;
        for (std::array<float, 3> c : rope.mean_light) {
            for (float& v : c) {
                v = std::clamp(std::pow(std::max(v, 0.0f), 1.0f / 2.2f), m.min_light, m.max_light);
            }
            node_light.push_back(c);
        }

        const bool skybox = sky_area && bsp.leafs[bsp.leaf_at({a[0], a[1], a[2]})].area == *sky_area;
        auto& [vertices, indices] = groups[{&m, skybox}];
        const auto first_index = static_cast<std::uint32_t>(indices.size());
        float v = 0.0f;
        // The wind blows outdoors (leaf contents 0x800), as rain falls there.
        const V3 middle = curve[curve.size() / 2];
        const bool outdoors = (bsp.leafs[bsp.leaf_at({middle[0], middle[1], middle[2]})].contents & 0x800) != 0;
        const float swing = outdoors ? rope_swing(distance(curve.front(), curve.back())) : 0.0f;
        for (std::size_t i = 0; i < curve.size(); ++i) {
            if (i > 0) {
                v += distance(curve[i - 1], curve[i]) * kTexelsPerUnit / (texture_scale * texture_height);
            }
            const V3& before = curve[i > 0 ? i - 1 : i];
            const V3& after = curve[i + 1 < curve.size() ? i + 1 : i];
            // Interpolated between the nodes this point lies between.
            const float along = static_cast<float>(i) / static_cast<float>(steps);
            const std::size_t node = std::min(static_cast<std::size_t>(along), nodes.size() - 2);
            const float t = along - static_cast<float>(node);
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (int side = 0; side < 2; ++side) {
                Vertex vx{};
                for (int k = 0; k < 3; ++k) {
                    vx.position[k] = curve[i][static_cast<std::size_t>(k)];
                    vx.tangent[k] = after[static_cast<std::size_t>(k)] - before[static_cast<std::size_t>(k)];
                    vx.light[k] = node_light[node][static_cast<std::size_t>(k)] * (1.0f - t) +
                                  node_light[node + 1][static_cast<std::size_t>(k)] * t;
                }
                vx.uv[0] = static_cast<float>(side);
                vx.uv[1] = v;
                vx.width = width;
                vx.swing = swing * std::sin(3.14159265f * static_cast<float>(i) / static_cast<float>(curve.size() - 1));
                const auto first = static_cast<float>(stats_.ropes * kNodesPerRope);
                vx.node[0] = first + along;
                vx.node[1] = first + static_cast<float>(nodes.size() - 1);
                vertices.push_back(vx);
            }
            if (i > 0) {
                indices.insert(indices.end(), {base - 2, base - 1, base + 1, base - 2, base + 1, base});
            }
        }
        ranges.push_back({{&m, skybox}, {first_index, static_cast<std::uint32_t>(indices.size()) - first_index}});
        Rope kept;
        kept.from = rope.from;
        kept.to = rope.to;
        kept.a = rope.a;
        kept.b = rope.b;
        kept.slack = rope.slack;
        kept.resize = rope.resize;
        kept.rest = rope.nodes;
        kept.at_a = rope.a;
        kept.at_b = rope.b;
        ropes_.push_back(std::move(kept));
        ++stats_.ropes;
    }

    rhi::PipelineDesc pd;
    pd.alpha_to_coverage = true; // OpenBL's: alpha-tested edges smoothed under anti-aliasing.
    pd.vertex.spirv = openbl_rope_vs;
    pd.pixel.spirv = openbl_rope_ps;
    pd.vertex_stride = sizeof(Vertex);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0},
                     {1, rhi::Format::RGB32_Float, 12},
                     {2, rhi::Format::RG32_Float, 24},
                     {3, rhi::Format::RGB32_Float, 32},
                     {4, rhi::Format::R32_Float, 44},
                     {5, rhi::Format::R32_Float, 48},
                     {6, rhi::Format::RG32_Float, 52}};
    pd.texture_count = 2; // Base, bump map.
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pipeline_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});

    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (auto& [key, group] : groups) {
        Batch batch;
        batch.material = key.first;
        batch.skybox = key.second;
        batch.first_index = static_cast<std::uint32_t>(indices.size());
        batch.index_count = static_cast<std::uint32_t>(group.second.size());
        const auto offset = static_cast<std::uint32_t>(vertices.size());
        for (std::uint32_t index : group.second) {
            indices.push_back(index + offset);
        }
        vertices.insert(vertices.end(), group.first.begin(), group.first.end());
        const rhi::Texture* textures[] = {key.first->base, key.first->bumpmap ? key.first->bumpmap : materials.white()};
        batch.bind_group = device.create_bind_group(*pipeline_, *sampler_, textures);
        for (std::size_t r = 0; r < ranges.size(); ++r) {
            if (ranges[r].first == key) {
                ropes_[r].batch = batches_.size();
                ropes_[r].first_index = batch.first_index + ranges[r].second.first;
                ropes_[r].index_count = ranges[r].second.second;
                batch.ropes.push_back(static_cast<std::uint32_t>(r));
            }
        }
        batches_.push_back(std::move(batch));
    }
    if (!vertices.empty()) {
        vertices_ = device.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                         std::as_bytes(std::span(vertices)));
        indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                        std::as_bytes(std::span(indices)));
    }
}

RopeRenderer::~RopeRenderer() = default;

void RopeRenderer::set_entity_states(const std::vector<EntityState>& states,
                                     const std::vector<std::pair<std::int32_t, std::uint8_t>>& let_go) {
    changed_ = 0;
    const auto state = [&](std::int32_t i) {
        return i >= 0 && static_cast<std::size_t>(i) < states.size() ? &states[static_cast<std::size_t>(i)] : nullptr;
    };
    const auto moved = [](const EntityState* s, const V3& p) {
        if (!s || !s->transform) {
            return p;
        }
        const std::array<float, 12>& m = *s->transform;
        return V3{m[0] * p[0] + m[1] * p[1] + m[2] * p[2] + m[3], m[4] * p[0] + m[5] * p[1] + m[6] * p[2] + m[7],
                  m[8] * p[0] + m[9] * p[1] + m[10] * p[2] + m[11]};
    };
    for (Rope& r : ropes_) {
        const EntityState* from = state(r.from);
        r.hidden = from && from->hidden;
        r.at_a = moved(from, r.a);
        r.at_b = moved(state(r.to), r.b);
        std::uint8_t bits = 0;
        for (const auto& [id, b] : let_go) {
            if (id == r.from) {
                bits = b;
            }
        }
        const bool free_a = (bits & 1) != 0, free_b = (bits & 2) != 0;
        const bool off = distance(r.at_a, r.a) > 0.05f || distance(r.at_b, r.b) > 0.05f;
        // Held again after it was let go (a save from before loaded): as the map has it.
        const bool held_again = (r.free_a && !free_a) || (r.free_b && !free_b);
        if (held_again || (!r.live && (off || free_a || free_b))) {
            r.chain.nodes = r.rest;
            r.chain.previous = r.rest;
            r.chain.carry = 0;
            r.live = off || free_a || free_b;
        }
        r.free_a = free_a;
        r.free_b = free_b;
        if (free_a && free_b) {
            if (r.free_since < 0) {
                r.free_since = time_;
            }
        } else {
            r.free_since = -1;
            r.gone = false;
        }
        if (r.hidden || r.live) {
            ++changed_;
        }
    }
}

void RopeRenderer::update(float time) {
    const float dt = time_ < 0 ? 0.0f : std::clamp(time - time_, 0.0f, 0.1f);
    time_ = time;
    if (changed_ == 0 || dt <= 0.0f) {
        return;
    }
    for (Rope& r : ropes_) {
        if (!r.live || r.gone) {
            continue;
        }
        // Its links: as long as the map hung it, or as its ends now ask (spawnflag 1).
        const float span = r.resize ? distance(r.at_a, r.at_b) : distance(r.a, r.b);
        r.chain.link = (span + r.slack) / static_cast<float>(r.rest.size() - 1);
        r.chain.step(dt, r.at_a, r.at_b, r.free_a, r.free_b);
        if (r.free_a && r.free_b && time - r.free_since > kGone) {
            r.gone = true;
        }
    }
}

std::size_t RopeRenderer::live() const {
    return static_cast<std::size_t>(std::count_if(ropes_.begin(), ropes_.end(), [](const Rope& r) { return r.live && !r.gone && !r.hidden; }));
}

std::size_t RopeRenderer::hidden() const {
    return static_cast<std::size_t>(std::count_if(ropes_.begin(), ropes_.end(), [](const Rope& r) { return r.hidden || r.gone; }));
}

void RopeRenderer::draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                               const std::array<float, 3>& eye, const Fog& fog, bool skybox,
                               const std::array<float, 3>& wind, float shake,
                               const std::array<float, 2>& thin_viewport) {
    if (!vertices_) {
        return;
    }
    bool bound = false;
    const auto fog_rows = fog.rows();
    rhi::ShaderDataRef fog_ref;
    for (const Batch& batch : batches_) {
        if (batch.skybox != skybox) {
            continue;
        }
        if (!bound) {
            cmd.set_pipeline(*pipeline_);
            fog_ref = cmd.set_shader_data(fog_rows.data(), sizeof(fog_rows));
            cmd.set_vertex_buffer(*vertices_);
            cmd.set_index_buffer(*indices_);
            bound = true;
        }
        PushConstants pc{};
        std::memcpy(pc.view_projection, view_projection.data(), sizeof(pc.view_projection));
        pc.eye[0] = eye[0];
        pc.eye[1] = eye[1];
        pc.eye[2] = eye[2];
        pc.eye[3] = shake >= 0.0f ? shake : wind[2];
        pc.wind[0] = wind[0];
        pc.wind[1] = wind[1];
        pc.viewport[0] = thin_viewport[0];
        pc.viewport[1] = thin_viewport[1];
        const RenderMaterial& m = *batch.material;
        pc.flags = (m.alpha_test ? kAlphaTest : 0) | (m.unlit ? kUnlit : 0) | (shake >= 0.0f ? kShake : 0);
        pc.alpha_ref = shader_alpha_ref(m);
        cmd.set_bind_group(*batch.bind_group);
        cmd.push_constants(&pc, sizeof(pc));
        if (changed_ == 0) {
            cmd.draw_indexed(batch.index_count, batch.first_index);
            continue;
        }
        // As the map has them, in runs between those hidden or moving.
        std::uint32_t first = 0, count = 0;
        bool any_live = false;
        for (const std::uint32_t index : batch.ropes) {
            const Rope& r = ropes_[index];
            any_live = any_live || (r.live && !r.hidden && !r.gone);
            if (r.hidden || r.live) {
                continue;
            }
            if (count != 0 && first + count == r.first_index) {
                count += r.index_count;
                continue;
            }
            if (count != 0) {
                cmd.draw_indexed(count, first);
            }
            first = r.first_index;
            count = r.index_count;
        }
        if (count != 0) {
            cmd.draw_indexed(count, first);
        }
        if (!any_live) {
            continue;
        }
        // Those that move, each with its nodes after the fog's two rows.
        pc.flags |= kLive;
        cmd.push_constants(&pc, sizeof(pc));
        for (const std::uint32_t index : batch.ropes) {
            const Rope& r = ropes_[index];
            if (!r.live || r.hidden || r.gone) {
                continue;
            }
            std::array<float, 8 + 4 * kNodesPerRope> data{};
            std::copy(fog_rows.begin(), fog_rows.end(), data.begin());
            for (std::size_t n = 0; n < r.chain.nodes.size() && n < kNodesPerRope; ++n) {
                for (std::size_t k = 0; k < 3; ++k) {
                    data[8 + n * 4 + k] = r.chain.nodes[n][k];
                }
            }
            cmd.set_shader_data(data.data(), sizeof(data));
            cmd.draw_indexed(r.index_count, r.first_index);
        }
        cmd.bind_shader_data(fog_ref);
    }
}

} // namespace openbl::render
