#pragma once

// Particle effects placed in a map (active env_particle entities), simulated
// with openbl::particles and drawn as camera-facing sprites, one effect at a
// time in the translucent queue. See docs/PARTICLES.md.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/particles/particle_system.hpp"
#include "openbl/render/fire_air.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/render/asset_source.hpp"
#include "openbl/render/translucent.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace openbl::render {

struct ParticleStats {
    std::size_t systems = 0;          // Active env_particle and func_particle effects found.
    std::size_t volumes = 0;          // Of those, func_particle volumes.
    std::size_t following = 0;        // Of those, effects following the viewer (rain).
    std::size_t missing_definitions = 0;
    std::size_t missing_sprites = 0;
};

class ParticleRenderer {
public:
    // `shown`: targetnames of StartHidden or inactive emitters to run anyway.
    ParticleRenderer(rhi::Device& device, const AssetSource& assets, const formats::BspFile& bsp,
                     const std::vector<std::string>& shown = {});
    // No map: effects are placed with add() and place() (the main menu).
    ParticleRenderer(rhi::Device& device, const AssetSource& assets);
    ~ParticleRenderer();

    // Adds an effect at `origin`, turned by `angles` (pitch, yaw, roll); its
    // index, or nothing if its definition is missing.
    std::optional<std::size_t> add(const std::string& definition, const particles::Vec3& origin,
                                   const particles::Vec3& angles = {});
    // A definition made while running, for add() (ParticleLibrary::define).
    void define(std::string_view name, std::string text) { library_.define(name, std::move(text)); }
    // The map's own effect made from its entity `entity` (its place in
    // BspFile::entities, a sim::EntityId), if the constructor made one.
    std::optional<std::size_t> map_effect(std::size_t entity) const;
    // Sets how fast an effect's particles come (SystemPlacement::rate_scale:
    // the env_particle's ramp, sim::EnvParticle::rate_scale_at).
    void set_rate_scale(std::size_t index, float scale);
    // Moves an effect and sets where its particles start and how fast they come.
    void place(std::size_t index, const particles::Vec3& origin, const particles::SystemPlacement& placement);
    // Ends an effect added with add() at once (its particles gone); its index
    // may be given to a later add().
    void remove(std::size_t index);
    // Stops an effect emitting (ParticleSystem::stop_emitting): its live
    // particles finish their lives; remove() it later.
    void stop(std::size_t index);
    // It has run and no particle of it is left (a burst over).
    bool ended(std::size_t index) const {
        const Emitter& em = emitters_.at(index);
        return em.system->time() > 0 && em.system->particle_count() == 0;
    }
    // Where colliding particles' real decals go (ParticleWorld::decal).
    // Those made while update() steps the effects on the workers are put on
    // once all have stepped, an effect's in the order it made them and the
    // effects in their order, as stepped one after another.
    void set_decal_handler(std::function<void(const std::string&, const particles::Vec3&, const particles::Vec3&)> handler);
    // Keeps an effect running but undrawn (the player's own effects in the
    // view they are not drawn in: C_EnvParticle::ShouldDraw, client.dll 0x100aef40).
    void set_hidden(std::size_t index, bool hidden);
    // An effect drawn in the view (attach types ScreenCenter and
    // ScreenBorder): it runs in view space (x ahead, y left, z up, units as
    // the original's view model's), and is drawn at `origin` + x `ahead` +
    // y `left` + z `up`, its sprites scaled by `scale`. Set each frame;
    // empty: the world's.
    struct ViewFrame {
        particles::Vec3 origin{}, ahead{}, left{}, up{};
        float scale = 1.0f;
    };
    void set_view_frame(std::size_t index, const std::optional<ViewFrame>& frame);

    // Advances every effect to `time` (seconds); going back in time restarts
    // them. `eye`: the player's eyes, whom rain and other attached effects
    // follow (attach type 11 is the player, not a third-person camera).
    void update(float time, const std::array<float, 3>& eye);
    // One item per effect in the translucent queue (render/translucent.hpp),
    // placed by the leaves its particles reach; its particles are drawn back
    // to front. `skybox`: only effects in the 3D skybox's area, or only the
    // rest; `visibility`: skips effects this view cannot see (null: none).
    void collect_translucent(const formats::BspDrawOrder& order, const std::array<float, 3>& eye, bool skybox,
                             std::uint32_t source, std::vector<TranslucentItem>& out,
                             const formats::ViewVisibility* visibility = nullptr);
    // Without a map: one item per effect, by its distance from `eye`.
    void collect_translucent(const std::array<float, 3>& eye, std::uint32_t source, std::vector<TranslucentItem>& out);
    // `right`/`up`: camera axes in world space; `eye`: camera position.
    // `depth`: what is opaque in the view, for soft particles (OpenBL's;
    // docs/RENDERING.md#soft-particles); null: they end where they meet it.
    void begin_translucent(const std::array<float, 16>& view_projection, const std::array<float, 3>& right,
                           const std::array<float, 3>& up, const std::array<float, 3>& eye, const Fog& fog = {},
                           const rhi::Texture* depth = nullptr);
    // The height of the water a particle at `at` hangs over or in, `reach`
    // units down at most; far below everything if none.
    float water_under(const particles::Vec3& at, float reach) const;
    // How far before a surface a particle this wide and high starts to fade.
    static float soft_stretch(float width, float height);
    void draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index);
    // Refracting particles (a definition with `normal`:
    // docs/PARTICLES.md#refracting) are left out of the translucent pass,
    // for they bend a copy of the frame: whether the view last collected
    // holds any, and their draw, after everything else in that view, into
    // the same target with `behind` a copy of it as it stands.
    bool has_refracting() const;
    void draw_refracting(rhi::CommandList& cmd, const rhi::Texture& behind);

    const ParticleStats& stats() const { return stats_; }
    // The live particles, and the effects with the most, for a capture's report.
    std::string report() const;

private:
    void create_pipeline();
    // A sprite, or a refracting particle's normal map as the engine keeps
    // it in its atlas.
    const rhi::Texture* sprite(const std::string& name, bool normal = false);
    // An effect's particles of the view last collected: the ordinary ones
    // (`behind` null) or the refracting ones.
    void draw_quads(rhi::CommandList& cmd, std::uint32_t index, const rhi::Texture* behind);

    struct Emitter {
        std::string definition;
        particles::Vec3 origin{};
        particles::Vec3 angles{};
        std::uint32_t seed = 1;
        std::optional<std::size_t> entity; // The map's entity it was made from.
        particles::SystemPlacement placement;
        bool skybox = false; // In the 3D skybox's area.
        bool removed = false; // Ended (remove()); its slot free.
        bool stopped = false; // stop(): kept when time restarts it.
        bool hidden = false;  // set_hidden().
        std::optional<ViewFrame> frame; // Drawn in the view (set_view_frame).
        std::unique_ptr<particles::ParticleSystem> system;
        bool shown = false; // It has particles this view may see (collect_translucent).
        bool refracting = false; // Some of them refract.
        // Its particles as collect_quads makes them, kept until the system
        // or the emitter changes (update() and every setter drop them):
        // each view of a frame (the water's two, the main one) draws the same.
        std::vector<particles::ParticleQuad> made;
        // The box round them and the leaves that reaches (with a map, but
        // for an effect drawn in the view).
        formats::Vec3 lo{}, hi{};
        std::vector<std::uint32_t> leaves;
        bool made_ready = false;
        // It falls round the player and holds banks of smoke: a burning
        // forest's air, drawn by fire_air_ with Soft Particles on (OpenBL's;
        // docs/RENDERING.md#fire-air), this much of it, 0 to 1.
        bool burning_air = false;
        float air = 0.0f;
    };
    // How much of a sprite's picture is filled, 0 to 1 (its mean alpha).
    float filled(const std::string& name);
    void update_fire_air(const std::array<float, 3>& eye, float dt);
    void gather_blazes(const std::array<float, 3>& eye); // Into air_frame_.
    void draw_fire_air(rhi::CommandList& cmd, const Emitter& em);
    // Makes `em`'s particles ready to draw, carried out of its view frame if it has one.
    void collect_quads(Emitter& em) const;
    // Its made particles carried out of its view frame (a no-op without one).
    static void carry_out_of_frame(Emitter& em);

    rhi::Device& device_;
    const AssetSource& assets_;
    // Whether a place is in the 3D skybox (the sky_camera's BSP area), for
    // what the map starts with and for what its scripts start later alike.
    bool in_skybox(const particles::Vec3& at) const;
    const formats::BspFile* bsp_ = nullptr; // Null without a map.
    std::optional<std::uint16_t> sky_area_; // Unset: no sky_camera.
    particles::Vec3 sky_origin_{};          // The sky_camera's, and its scale.
    float sky_scale_ = 1.0f;
    std::unique_ptr<FireAir> fire_air_;     // Made when first drawn.
    FireAirFrame air_frame_;
    std::unordered_map<std::string, float> filled_; // By lowercase name.
    float outdoors_ = -1.0f; // How far the player is outdoors, 0 to 1, eased; -1: not looked at yet.
    particles::ParticleLibrary library_;
    particles::ParticleWorld world_; // Collisions and open sky, from the map.
    std::function<void(const std::string&, const particles::Vec3&, const particles::Vec3&)> decal_handler_;
    struct PendingDecal {
        std::string material;
        particles::Vec3 point{}, normal{};
    };
    std::vector<std::vector<PendingDecal>> pending_decals_; // update()'s, by emitter.
    ParticleStats stats_;
    std::vector<Emitter> emitters_;
    float time_ = 0;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Pipeline> view_pipeline_; // For effects drawn in the view: no depth test.
    std::unique_ptr<rhi::Pipeline> refract_pipeline_; // Refracting particles.
    std::unique_ptr<rhi::Pipeline> soft_pipeline_;    // Soft particles.
    std::map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> soft_groups_;
    const rhi::Texture* soft_depth_ = nullptr; // The depth those were made for.
    const rhi::Texture* pass_depth_ = nullptr; // begin_translucent's.
    std::map<std::array<const rhi::Texture*, 3>, std::unique_ptr<rhi::BindGroup>> refract_groups_;
    const rhi::Texture* refract_behind_ = nullptr; // The copy those were made for.
    std::vector<std::pair<float, std::uint32_t>> order_; // draw_quads': farthest first.
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_;
    std::unique_ptr<rhi::Buffer> indices_;
    std::unique_ptr<rhi::Texture> white_; // Stand-in for a missing normal map, and a refracting particle's missing sprite.
    std::unordered_map<std::string, std::unique_ptr<rhi::Texture>> sprites_; // Lowercase name; null = missing.
    std::unordered_map<const std::string*, const rhi::Texture*> sprite_by_definition_; // Resolved once per definition.
    std::unordered_map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> bind_groups_;
    std::vector<float> data_;
    // The translucent pass under way (begin_translucent).
    std::array<float, 16> pass_view_projection_{};
    std::array<float, 3> pass_right_{}, pass_up_{}, pass_eye_{};
    Fog pass_fog_;
};

} // namespace openbl::render
