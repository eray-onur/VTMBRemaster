#pragma once

// Sprites placed in a map (env_sprite): glows, halos and light cones. Each is
// one textured quad sized from its texture and `scale`, tinted by its render
// colour and amount, and blended by its render mode (docs/RENDERING.md).
// A glow (rendermode 3 or 9) is as bright as the share of it that shows
// (render/glow.hpp).

#include "openbl/render/entity_state.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/render/translucent.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace openbl::render {

// How a pass draws its sprites.
struct SpritePass {
    // The player's view: a glow's brightness goes to the share of it that
    // shows over time, as in the original, kept from one frame to the next.
    // In any other view it is that share at once.
    bool eased = false;
    // What is opaque in the view, for the soft edge of the sprites that add
    // light (OpenBL's; docs/RENDERING.md#soft-particles); null: they end
    // where they meet it.
    const rhi::Texture* depth = nullptr;
    // Flames shown between two of their frames (OpenBL's;
    // docs/RENDERING.md#sprites-env_sprite).
    bool blended = false;
};

struct SpriteStats {
    std::size_t sprites = 0;           // Drawn (switched on at map start).
    std::size_t off = 0;               // Switched off until a script turns them on.
    std::size_t missing_materials = 0;
};

class SpriteRenderer {
public:
    // `shown`: targetnames of sprites to draw although they start off.
    SpriteRenderer(rhi::Device& device, MaterialSystem& materials, const formats::BspFile& bsp,
                   const std::vector<std::string>& shown = {});
    ~SpriteRenderer();

    // One item per sprite, drawn in the original's order (render/translucent.hpp).
    // `view`: column-major view matrix (its rows are the camera axes); `eye`:
    // camera position. A glow sprite is as bright as the share of it the
    // world leaves in sight of `eye`. `skybox`: only sprites in the 3D
    // skybox's area, or only the rest; `world_scale`: world units per unit of
    // distance (the skybox's scale), for distance-driven material proxies.
    // `visibility`: skips sprites outside this view's PVS and frustum (null: none).
    // `eased`: the pass will be SpritePass::eased; then a glow inside the
    // frustum and outside the PVS is listed too, to be taken as hidden and
    // not drawn, so that it comes up over time when the world uncovers it.
    // What the simulation says of each map entity (render/entity_state.hpp;
    // hidden, skin), indexed like BspFile::entities. Until this is
    // called, a sprite with a name is off without "Start on", and any with
    // StartHidden, unless named in `shown`.
    void set_entity_states(const std::vector<EntityState>& states);
    // What hides a glow from the eye: true if something opaque stands on
    // the line from `from` to `to` (the program gives the map's brushes and
    // displacements). Without one, the map's solid leaves, which leave out
    // detail brushes (most pillars and trim) and displacements.
    using Sight = std::function<bool(const std::array<float, 3>& from, const std::array<float, 3>& to)>;
    void set_sight(Sight blocked) { blocked_ = std::move(blocked); }
    void collect_translucent(const formats::BspDrawOrder& order, const std::array<float, 3>& eye, bool skybox,
                             std::uint32_t source, std::vector<TranslucentItem>& out,
                             const formats::ViewVisibility* visibility = nullptr, bool eased = false) const;
    void begin_translucent(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                           const std::array<float, 16>& view, const std::array<float, 3>& eye, float time,
                           const Fog& fog = {}, bool skybox = false, float world_scale = 1.0f,
                           const SpritePass& options = {});
    // `rebind`: another renderer drew since this one last did. `index`: the item's.
    void draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index, bool rebind);

    const SpriteStats& stats() const { return stats_; }

private:
    struct Sprite {
        const RenderMaterial* material = nullptr;
        std::array<float, 3> origin{};
        std::array<float, 3> angles{};   // Pitch, yaw, roll (degrees), for oriented sprites.
        std::array<float, 3> color{};    // rendercolor, 0-1.
        float amount = 1.0f;             // renderamt / 255.
        std::array<float, 3> map_color{}; // Both as the map has them (EntityState::tint replaces them).
        float map_amount = 1.0f;
        int mode = 0;                    // rendermode.
        int fx = 0;                      // renderfx.
        float scale = 1.0f;
        float framerate = 10.0f;
        float phase = 0.0f;              // Pulse offset (entity index x 363, as in Source).
        float radius = 0.0f;             // Of a ball round its origin that holds its picture.
        bool once = false;               // Runs through its frames once (spawnflag 2).
        // When it was last turned on (its frames start over then); `restart`:
        // turned on since it was last drawn, so the next pass's time is it.
        float started = 0.0f;
        bool restart = false;
        // A glow's brightness in the player's view (SpritePass::eased), the
        // pass it had it in (0: none yet), and whether it was switched on
        // since: then it comes up from nothing.
        float glow_level = 1.0f;
        std::uint32_t glow_pass = 0;
        bool glow_from_dark = false;
        // The share of it in sight as last traced through the map's brushes
        // (set_sight), and where the eye was then (render::glow_sight_kept).
        float sight_share = 1.0f;
        std::array<float, 3> sight_from{};
        bool sight_traced = false;
        bool skybox = false;             // In the 3D skybox's area.
        std::vector<std::uint32_t> leaves; // World leaves within its size of its origin.
        std::int32_t entity = -1;        // Its map entity.
        bool hidden = false;             // Off ("Start on" unset, StartHidden, HideSprite...).
    };

    const rhi::BindGroup& bind_group(const rhi::Texture* texture);
    // A glow's brightness in the pass under way, from the share of it in
    // sight; `unseen`: outside the PVS, so none of it.
    float glow_level(Sprite& s, float distance, bool unseen);

    rhi::Device& device_;
    const formats::BspFile& bsp_;
    MaterialSystem& materials_;
    Sight blocked_;
    // Glows whose sight may still be traced through the brushes in this
    // frame's eased passes; the rest keep what they had until the next.
    static constexpr std::uint32_t kSightBudget = 32;
    std::uint32_t sight_budget_ = 0;
    SpriteStats stats_;
    std::vector<Sprite> sprites_;
    std::unique_ptr<rhi::Pipeline> pipeline_; // Depth-tested, glows included.
    std::unique_ptr<rhi::Pipeline> soft_pipeline_; // With the soft edge (SpritePass::depth).
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_;
    std::unique_ptr<rhi::Buffer> indices_;
    std::unordered_map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> bind_groups_;
    std::unordered_map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> soft_groups_;
    const rhi::Texture* soft_depth_ = nullptr; // The depth those were made for.
    bool states_set_ = false;                  // set_entity_states has been called.
    // The eased passes (SpritePass::eased): the last one's time, the step
    // to it from the one before and its number; a frame's passes share one.
    float eased_time_ = 0.0f;
    float eased_step_ = 0.0f;
    std::uint32_t eased_pass_ = 0;
    // The pass under way (begin_translucent).
    struct Pass {
        std::array<float, 16> view_projection{};
        std::array<float, 16> view{};
        std::array<float, 3> eye{};
        float time = 0;
        bool skybox = false;
        float world_scale = 1.0f;
        SpritePass options;
        rhi::ShaderDataRef data;
        bool bound = false;
    } pass_;
};

} // namespace openbl::render
