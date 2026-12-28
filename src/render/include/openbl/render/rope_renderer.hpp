#pragma once

// Ropes and cables (keyframe_rope, move_rope): each rope entity with a
// NextKey hangs a rope from its origin to that entity's, shaped at rest
// (anim/rope.hpp) and lit at its nodes when the map loads
// (docs/RENDERING.md#ropes-and-cables). A rope whose key the simulation has
// hidden is not drawn; one whose key has moved, or that the Break input let
// go, is a chain that moves (anim::RopeChain).

#include "openbl/anim/rope.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/render/entity_state.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/render/thin_things.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace openbl::render {

struct RopeStats {
    std::size_t ropes = 0;
    std::size_t missing_materials = 0;
};

class RopeRenderer {
public:
    RopeRenderer(rhi::Device& device, MaterialSystem& materials, const formats::BspFile& bsp);
    ~RopeRenderer();

    // `skybox`: only the ropes in the 3D skybox's area, or only the rest;
    // `eye`: camera position (the strips turn to face it); `wind`: x, y and
    // the time (render/wind.hpp; OpenBL's), zero for none. `shake`: the
    // time while the cvar rope_shake is on (docs/RENDERING.md#ropes-and-cables),
    // negative for none. `thin_viewport`: the target's size in pixels, where
    // the pass is multisampled and thin ropes are widened (thin_rope); zero
    // draws every rope at its own width.
    void draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                     const std::array<float, 3>& eye, const Fog& fog, bool skybox,
                     const std::array<float, 3>& wind = {}, float shake = -1.0f,
                     const std::array<float, 2>& thin_viewport = {});

    // The map's entities as the simulation has them (indexed like
    // BspFile::entities): a rope is hidden with the key it starts at, and
    // follows a key that has moved. `let_go`: the rope entities with an end
    // let go by the Break input (bit 1: the rope's start, at the entity
    // itself; bit 2: its end, at the next key).
    void set_entity_states(const std::vector<EntityState>& states,
                           const std::vector<std::pair<std::int32_t, std::uint8_t>>& let_go);
    // To the simulation's time `time`, seconds: the ropes that move take their steps.
    void update(float time);
    // Ropes drawn as chains that move now, and ropes not drawn (hidden, or fallen away).
    std::size_t live() const;
    std::size_t hidden() const;

    const RopeStats& stats() const { return stats_; }

private:
    struct Rope {
        std::int32_t from = -1, to = -1; // Its keys among the map's entities.
        std::array<float, 3> a{}, b{};   // Their places in the map.
        float slack = 0;
        bool resize = false; // Spawnflag 1: its length follows its ends (their distance and the slack).
        std::size_t batch = 0;
        std::uint32_t first_index = 0, index_count = 0;
        std::vector<anim::Vec3> rest; // Its nodes as the map has it.
        bool hidden = false;
        bool live = false; // Drawn from `chain`, not as the map has it.
        anim::RopeChain chain;
        std::array<float, 3> at_a{}, at_b{}; // Where its ends are held now.
        bool free_a = false, free_b = false;
        float free_since = -1; // Both ends let go: when.
        bool gone = false;     // Fallen out of sight.
    };
    // The ropes sharing a material and the skybox flag: one index range.
    struct Batch {
        const RenderMaterial* material = nullptr;
        bool skybox = false;
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        std::unique_ptr<rhi::BindGroup> bind_group;
        std::vector<std::uint32_t> ropes; // Its ropes, in the order of their indices.
    };

    RopeStats stats_;
    std::vector<Batch> batches_;
    std::vector<Rope> ropes_;
    std::size_t changed_ = 0; // Ropes hidden or live.
    float time_ = -1;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> vertices_;
    std::unique_ptr<rhi::Buffer> indices_;
};

} // namespace openbl::render
