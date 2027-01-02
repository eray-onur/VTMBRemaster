#pragma once

// Draws the brush geometry of a map: the world model and brush entities,
// textured and lit by the baked lightmaps, with every light style weighted
// by its current brightness (switchable lights in their default state,
// animated styles flickering).

#include "openbl/render/dynamic_light.hpp"
#include "openbl/render/light_walls.hpp"
#include "openbl/render/entity_state.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/lightmap_ring.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/render/glass_scene.hpp"
#include "openbl/render/fire_lights.hpp"
#include "openbl/render/light_styles.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/render/room_box.hpp"
#include "openbl/render/translucent.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::render {

class LampShadows;

struct WorldStats {
    std::size_t faces = 0;
    std::size_t triangles = 0;
    std::size_t batches = 0;
    std::size_t skipped_faces = 0; // Tool, sky and not-yet-supported surfaces.
    std::size_t hidden_entities = 0; // Brush entities with StartHidden (not drawn until shown).
    std::size_t monitors = 0;        // func_monitor screens drawing a camera view.
    std::size_t dark_faces = 0;      // Drawn faces that take light and have no lightmap: black.
    std::size_t skybox_faces = 0;    // Faces in the 3D skybox's area.
    std::size_t water_planes = 0;    // Heights of water surfaces.
    std::size_t decals = 0;        // infodecals placed on brush faces.
    std::size_t unplaced_decals = 0;
    std::size_t missing_materials = 0;
    std::uint32_t lightmap_width = 0;
    std::uint32_t lightmap_height = 0;
    std::uint64_t lightmap_luxels_left_out = 0; // Of faces that are never drawn (a style's flat block each).
};

// A lamp glinting off enhanced water (OpenBL's; docs/RENDERING.md#enhanced-water).
struct WaterLamp {
    std::array<float, 3> origin{};
    std::array<float, 3> color{}; // Hue times strength times how far it has faded in.
    float reach = 1500.0f;        // Water this far from it shows none.
};

struct WorldDrawSettings {
    // Lightmap scale in linear space. The original pixel shaders compute
    // base * texel * 2 in gamma space, and texel = luxel^(1/2.2) / 2, so the
    // result is base * luxel in linear terms (measured against the original;
    // see docs/RENDERING.md). The combined lightmap saturates at 2^2.2.
    float light_scale = 1.0f;
    bool fullbright = false;
    std::array<float, 3> camera_position{}; // For water.
    float time = 0.0f;                      // Seconds; animates water and light styles.
    bool light_styles = true;               // false: lightmap style 0 only (debugging).
    // Every style's brightness this frame (switchable ones from the
    // simulation); null: LightStyles::values(time).
    const std::array<float, LightStyles::kCount>* style_values = nullptr;
    float contact_shade = 0.0f; // OpenBL's (set_openness): how much of it is laid on, 0 to 1.
    // Material params table (MaterialSystem::params()); null: defaults only.
    const std::vector<MaterialParams>* material_params = nullptr;
    // false while drawing into a monitor's render target, so no target is
    // sampled while it is being drawn.
    bool draw_monitors = true;
    Fog fog;
    // true: draw only the 3D skybox (the sky_camera's area); false: everything else.
    bool skybox = false;
    // false while drawing a water reflection or refraction (or a monitor), so
    // no water target is sampled while it is being drawn.
    bool draw_water = true;
    // The water targets hold this frame's reflection and refraction; if not,
    // water shows its fog colour.
    bool water_targets = false;
    // OpenBL's enhanced water (docs/RENDERING.md#enhanced-water): two layers
    // of waves, soft shores, the lamps' glints, and the sea under a map whose
    // only water is invisible (the Santa Monica pier).
    bool enhanced_water = false;
    // The lamps that glint off it (at most kMaxWaterLamps); null: none.
    const std::vector<WaterLamp>* water_lamps = nullptr;
    // The refraction's projection (oblique: clipped at the water): its depth
    // row (a, b, c, d) and its [0][0] and [1][1], so the water can tell from
    // the refraction's depth how deep it is. All zero: unknown (no soft shores).
    std::array<float, 6> refraction_depth{};
    bool envmaps = true; // Environment-map reflections ($envmap).
    bool bumpmaps = true; // Normal maps lit by the directional lightmaps ($bumpmap).
    // What this view can see (docs/RENDERING.md#visibility); null: everything.
    const formats::ViewVisibility* visibility = nullptr;
    // The dynamic lights this frame (DynamicLights::at); null: none.
    const std::vector<DynamicLight>* dynamic_lights = nullptr;
    // OpenBL's (render/light_walls.hpp): what stops each of them, one a light
    // of that list (null: nothing does), and where a light's rim starts as a
    // share of its radius: over 0, the lights are worked out at the pixel
    // (kDynamicLightRim); 0, at the luxels as the original's.
    const LightWallsList* light_walls = nullptr;
    // OpenBL's room reflections (render/room_box.hpp): the box round each of
    // the map's cubemaps, and the params rows whose materials show one
    // (MaterialSystem::cubemap_rows). Null: reflections as if at no end.
    const std::vector<RoomBox>* rooms = nullptr;
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>* cubemap_rows = nullptr;
    float dynamic_rim = 0.0f;
    // Night vision (docs/RENDERING.md#night-vision; game::night_vision): each
    // lightmap colour c is drawn as c + (c - its mean) * n / 30 + n / 500.
    float night_vision = 0.0f;
    // OpenBL's lamp shadows (render/lamp_shadows.hpp): LampShadows::rows()
    // for the lamps casting now; null: none.
    const std::array<float, 4 * 9 * 4>* lamp_shadows = nullptr;
    // The walls round each of those lamps, in the same order: behind them
    // none of its props' shadows falls. Null: not asked about.
    const LampWallsList* lamp_walls = nullptr;
    // OpenBL's: the fires' lights that waver now (render/fire_lights.hpp); null: none.
    const FireRows* fires = nullptr;
    // Whether the world's cut-out faces were drawn into the lamps' maps
    // (draw_shadow_casters): such a face then takes no lamp shadow.
    bool lamp_cutouts = true;
    // OpenBL's: the lightmaps filtered by a cubic B-spline in place of
    // bilinear (docs/RENDERING.md#smooth-lighting).
    bool smooth_lightmaps = false;
    // OpenBL's surface detail (docs/RENDERING.md#surface-detail): the
    // textures seen close up read by a smoother filter, with their grain
    // (RenderMaterial::grain) finer than their texels.
    bool surface_filter = false;
    bool surface_grain = false;
    // OpenBL's realistic glass (docs/RENDERING.md#realistic-glass); null:
    // the original's.
    const GlassView* glass = nullptr;
};

// A horizontal water surface: the water faces at one height. As in the
// original, all water samples one reflection and one refraction target per
// frame, drawn for one plane (the nearest in view): the scene mirrored about
// its surface (only what is above it) and the scene as seen (only what is
// below it, in its water fog).
struct WaterPlane {
    float z = 0;
    std::array<float, 3> mins{}, maxs{}; // Bounds of its faces.
    bool skybox = false;                 // In the 3D skybox's area (drawn without targets).
    const RenderMaterial* fog_material = nullptr; // Its water fog ($fogcolor, $fogstart, $fogend).
    // The clusters of the leaves listing its faces, sorted: an eye whose
    // PVS holds none of them cannot see it. `everywhere`: a face that no
    // leaf lists (a brush entity's) leaves it never ruled out.
    std::vector<std::int32_t> clusters;
    bool everywhere = false;
    // Where its faces lie, a box each (x and y: least, then most), and
    // whether a brush entity carries any (WaterSight asks about the rest).
    std::vector<std::array<float, 4>> patches;
    bool carried = false;
    // OpenBL's: the sea made for a map whose only water is invisible (drawn
    // only with enhanced water; docs/RENDERING.md#enhanced-water).
    bool enhanced = false;
};

inline constexpr std::size_t kMaxWaterLamps = 8;

// The 3D skybox: a miniature scene in a sealed area of the map, seen from
// `origin` plus the player's position divided by `scale`.
struct SkyCamera {
    std::array<float, 3> origin{};
    float scale = 16.0f;
    Fog fog;
    std::uint16_t area = 0; // BSP area holding the skybox.
};

// A quad of a broken func_breakable_surf (game::broken_glass_pieces): its
// corners in order (triangles 0 1 2 and 0 2 3), their texture coordinates,
// and its material (models/brokenglass/glassbroken_*).
struct GlassPiece {
    std::array<formats::Vec3, 4> corners{};
    std::array<std::array<float, 2>, 4> uv{};
    std::string material;
};

// A piece of realistic glass left in a broken func_breakable_surf
// (game::FramedGlass): a convex polygon; a side, how much the crack along it
// shows (0 to 1), or 2 where nothing is beyond it; and how it leans.
struct GlassCell {
    std::vector<formats::Vec3> corners;
    std::vector<float> sides;
    formats::Vec3 lean{};
};

// A func_monitor screen showing its point_camera's view.
struct MonitorView {
    std::array<float, 3> origin{};  // Camera position.
    std::array<float, 3> look_at{}; // Point the camera looks at.
    float fov = 90.0f;               // Degrees, across the (square) picture.
    std::unique_ptr<rhi::RenderTarget> target;
};

class WorldRenderer {
public:
    // `shown`: targetnames of StartHidden entities to draw anyway (as if a
    // script had shown them, e.g. the haven TV's "tv_screen").
    WorldRenderer(rhi::Device& device, MaterialSystem& materials, const formats::BspFile& bsp,
                  const std::vector<std::string>& shown = {});
    ~WorldRenderer();

    // OpenBL's contact shade (render/openness.hpp): what the furniture hides
    // of the light on each face's luxels, put beside the lightmaps
    // (lightmap_openness; faces with nothing near them empty). Once, as the
    // map loads.
    void set_openness(const formats::BspFile& bsp, const std::vector<std::vector<std::uint8_t>>& open);

    // OpenBL's lamp shadows (render/lamp_shadows.hpp): the lamps' depth
    // maps the world's shader reads, made with it (sampled depth) since
    // every bind group binds them.
    static constexpr std::size_t kLampShadowMaps = 4;
    std::array<rhi::RenderTarget*, kLampShadowMaps> lamp_shadow_targets();
    // The same maps as a shader reads them, for the props' and the
    // characters' bind groups (render/lamp_receiver.hpp).
    std::array<const rhi::Texture*, kLampShadowMaps> lamp_shadow_depths() const;
    // The world's faces a lamp at `origin` casts shadows of within `reach`,
    // into each of its pictures (LampShadows::Casters): the solid ones of
    // what moves (doors, lifts, crates of brushes: casts_solid), which the
    // bake let the light through too, and with `cutouts` those drawn through
    // their texture's holes, which the bake let the light through whole. A
    // fence, a railing, a grate, a fire escape: alpha-tested materials, and
    // translucent ones that are lit and are not glass, water or additive.
    // Each is drawn by `shadows`' cut-out pipeline where its texture covers
    // it, a brush entity where it is now. Not what lies within kCasterNear
    // of the lamp along its view (its own cage), the 3D skybox, decals, a
    // hidden or broken brush, a material whose texture has no alpha, or
    // faces that lie on something solid (Batch::resting: a rug, a road
    // marking). A face that casts takes no lamp shadow itself
    // (it would find itself in the map), and is drawn into the map a little
    // behind where it is, kCasterPush units and kCasterPushShare of its
    // distance from the lamp, for what lies on it (a poster on a fence).
    static constexpr float kCasterNear = 16.0f;
    static constexpr float kCasterPush = 2.0f;
    static constexpr float kCasterPushShare = 0.012f;
    void draw_shadow_casters(rhi::CommandList& cmd, std::span<const LampView> views, const formats::Vec3& origin,
                             float reach, LampShadows& shadows, bool cutouts) const;
    // OpenBL's (render/flash_shadow.hpp): the solid brush entities (doors,
    // lifts, crates of brushes) that stop a flash's light at `origin` within
    // `reach`, in its view `face`, where they are now. How many batches.
    std::size_t draw_flash_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                   const formats::Vec3& origin, float reach, std::size_t face,
                                   LampShadows& shadows) const;

    // `view_projection` is a column-major 4x4 matrix. Callers mixing in other
    // geometry draw all opaque passes before the translucent pass.
    void draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                     const WorldDrawSettings& settings);

    // OpenBL's floor reflections (docs/RENDERING.md#floor-reflections):
    // outside any pass, once the view is drawn into a target with sampled
    // depth (`depth`, its depth_texture(); `depth_to_z`, its projection's
    // [2][2] and [3][2]), how much each pixel of a polished floor mirrors (an
    // environment-mapped world face looking up: its $envmaptint's
    // brightness times its mask), in .r of a target of its own the depth's
    // size; null when the map has no such faces.
    const rhi::Texture* draw_floor_gloss(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                         const rhi::Texture& depth, const std::array<float, 2>& depth_to_z);
    // Whether the map has any such faces.
    bool has_floor_gloss() const { return gloss_pipeline_ != nullptr; }

    // The translucent pass, in the original's order and mixed with other
    // renderers' items (render/translucent.hpp): water first, then each
    // collected item. Translucent faces of the world are grouped by the BSP
    // node they lie on; those of brush entities count as entities.
    void draw_water_surfaces(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                             const WorldDrawSettings& settings);
    // What the simulation says of each map entity (render/entity_state.hpp;
    // hidden, skin), indexed like BspFile::entities. Named brush
    // entities have batches of their own for this. Until this is called,
    // those with StartHidden are hidden unless named in `shown`.
    void set_entity_states(const std::vector<EntityState>& states);
    // A decal made in play (a bullet hole, blood on a wall): `material`'s
    // base texture times its $decalscale, projected onto the world's faces
    // within `reach` in front of `origin` (failing that, up to 8 behind), as
    // an infodecal is (formats::project_decal), lit by their lightmaps; with
    // `facing` (the struck surface's normal), only onto faces that look the
    // same way (not the back of a thin wall). The world's faces,
    // displacements and brush entities that never move, not doors, movers,
    // trains, breakables or buttons (it would not follow them), unless
    // `entity` names the one struck (a map entity's index): then on its own
    // faces, following it as it moves and gone when it is hidden (a
    // breakable broken). Past 4096 the oldest goes (r_decals). False if it
    // lies on none or the material is missing. Drawn with the opaque world,
    // after the infodecals. (The BSP given to the constructor must outlive this.)
    // `combat`: a combat decal (the original's decal flag 4: bullet holes,
    // blood splatters), which the options' Combat Effects turn off.
    // `scale`: times the material's size (OpenBL's marks of Potence).
    bool add_decal(const std::string& material, const formats::Vec3& origin, float reach = 4.0f,
                   const std::optional<formats::Vec3>& facing = std::nullopt, std::int32_t entity = -1,
                   bool combat = false, float scale = 1.0f);
    std::size_t decal_count() const;
    // OpenBL's lasting blood (docs/RENDERING.md#lasting-blood): a pool of
    // `material` (blood_pool_material) on the floor at `origin`, a square
    // `size` units across, on the faces looking up (within 60 degrees)
    // within 6 units of it, as add_decal places a decal on the world's
    // faces; placed again under the same `key` (not 0), the one before
    // goes, so it grows. `opacity` fades it; `envmap` the cube map it
    // reflects (null: its material's). A combat decal: none while Combat
    // Effects are off. False if it lies on none.
    bool set_pool(std::uint64_t key, const RenderMaterial& material, const formats::Vec3& origin, float size,
                  float opacity, const rhi::Texture* envmap);
    void set_pool_opacity(std::uint64_t key, float opacity);
    void remove_pool(std::uint64_t key);
    // A func_breakable_surf broken (`entity`: its map entity's index;
    // docs/scripting/props.md#func_breakable_surf): its brush and the decals
    // on it are drawn no more, but `pieces` in its place in the translucent
    // pass, as C_BreakableSurface draws them over each drawn face of its
    // brush (client.dll 0x100b7bb0) with the face material's $crackmaterial,
    // a ShatteredGlass material (stdshader_dx8.dll 0x1000e270): each piece's
    // texture times the crack texture at the face's own texture coordinates,
    // lit by 0.7 of the face's lightmap and 0.3 of full light ($unlitfactor),
    // and its envmap masked by the piece's texture. An empty list draws
    // nothing. Not one of the map's func_breakable_surf: ignored.
    void set_broken_glass(std::int32_t entity, const std::vector<GlassPiece>& pieces);
    // The same, in pieces of realistic glass (OpenBL's).
    void set_broken_glass(std::int32_t entity, const std::vector<GlassCell>& cells);
    // Drawn whole again (a game loaded from before it broke).
    void clear_broken_glass(std::int32_t entity);
    // cl_v_combat_effects for decals (engine.dll's R_DecalShoot, 0x20085350,
    // and its decal drawing, 0x20085dc1): off, a combat decal is not placed
    // (add_decal is still true where it would lie), and those placed go.
    void set_combat_decals(bool on);

    void collect_translucent(const formats::BspDrawOrder& order, const WorldDrawSettings& settings,
                             std::uint32_t source, std::vector<TranslucentItem>& out) const;
    void begin_translucent(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                           const WorldDrawSettings& settings);
    // `rebind`: another renderer drew since this one last did.
    void draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index, bool rebind);
    // Whether the item is drawn as realistic glass (WorldDrawSettings::glass), which needs the view copied first.
    bool glass_item(std::uint32_t index) const;
    // Whether the surface (a trace's texinfo) is a pane of glass (RenderMaterial::glass).
    bool glass_surface(std::int32_t texinfo) const;
    // Whether it is one that is seen through in part or whole: glass, a
    // fence's or a grate's cut-outs, water.
    bool see_through_surface(std::int32_t texinfo) const;
    // The material of a face by its texinfo; null for none.
    const RenderMaterial* surface_material(std::int32_t texinfo) const;
    // A point on a brush entity, where the map places it (GlassHit::at).
    formats::Vec3 map_point(std::int32_t entity, const formats::Vec3& at) const;

    const WorldStats& stats() const { return stats_; }
    // Visible monitors; draw each camera's view into its target before the frame's main view.
    const std::vector<MonitorView>& monitors() const { return monitors_; }
    const std::optional<SkyCamera>& sky_camera() const { return sky_camera_; }

    const std::vector<WaterPlane>& water_planes() const { return water_planes_; }
    // (Re)creates the water's reflection and refraction targets at this size
    // (the window's, so they match the view they are sampled in); a no-op if
    // unchanged. Null targets until then, or if the map has no water.
    void create_water_targets(std::uint32_t width, std::uint32_t height);
    const rhi::RenderTarget* water_reflection() const { return water_reflection_.get(); }
    const rhi::RenderTarget* water_refraction() const { return water_refraction_.get(); }

private:
    struct Batch {
        const RenderMaterial* material = nullptr;
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        std::unique_ptr<rhi::BindGroup> bind_group;
        // One per frame of an animated texture (base, or the water normal map).
        std::vector<std::unique_ptr<rhi::BindGroup>> frame_bind_groups;
        bool decal = false;
        bool skybox = false; // In the 3D skybox's area.
        // Water: the bind groups of its material's $bottommaterial, for eyes below the surface.
        std::unique_ptr<rhi::BindGroup> bottom_bind_group;
        std::vector<std::unique_ptr<rhi::BindGroup>> bottom_frame_bind_groups;
        int monitor = -1; // Screen faces of monitors_[monitor], showing its render target.
        bool enhanced = false; // OpenBL's sea (WaterPlane::enhanced): drawn only with enhanced water.
        // OpenBL's: water painted on a brush entity that lies on the map's
        // real water (Prelude I's bp_soc_3): not drawn with enhanced water.
        bool over_water = false;
        // Translucent batches: the BSP node the faces lie on (-1: none; then
        // the leaves their bounds touch), whether they belong to a brush
        // entity, and the centre of their bounds.
        std::int32_t node = -1;
        std::vector<std::uint32_t> leaves;
        bool entity = false;
        std::array<float, 3> center{};
        formats::Vec3 mins{}, maxs{}; // Bounds of its faces (translucent batches are culled by them and `leaves`).
        // The brush of a func_areaportalwindow (its "target"): drawn by the
        // window, fading in with the viewer's distance from FadeStartDist
        // (TranslucencyLimit) to FadeDist (opaque), as in Source.
        struct PortalFade {
            float start = 0, end = 0, limit = 0;
        };
        std::optional<PortalFade> portal_fade;
        // A named brush entity's own batch: its map entity, whose visibility
        // scripts can change (-1: world faces and unnamed entities).
        std::int32_t entity_index = -1;
        // OpenBL's lamp shadows: most of its faces (by area) lie on
        // something solid, the world's or their own brush's: a rug, a road
        // marking, a wall's skin. Found for materials drawn through their
        // texture's holes alone; such a batch casts nothing (casts_cutout).
        bool resting = false;
        // OpenBL's lasting blood: a pool's decal (its key), drawn so opaque.
        std::uint64_t pool = 0;
        float opacity = 1.0f;
        // Opaque batches and decals: their faces grouped by the clusters they lie in,
        // each group with its bounds, so a view draws only the groups in its
        // PVS and frustum (docs/RENDERING.md#visibility).
        struct Run {
            std::uint32_t first_index = 0;
            std::uint32_t index_count = 0;
            std::vector<std::int32_t> clusters;
            formats::Vec3 mins{}, maxs{};
        };
        std::vector<Run> runs;

        const rhi::BindGroup& current_bind_group() const;
    };

    // Whether a batch's faces cast lamp shadows through their texture.
    static bool casts_cutout(const Batch& batch);
    bool casts_solid(const Batch& batch) const; // A solid face of what moves (caster_entities_).
    void build_lightmap_atlas(const formats::BspFile& bsp, std::vector<std::array<float, 2>>& face_offsets);
    // The box of a batch whose brush entity the simulation has moved, where it is now; none if it has not.
    std::optional<std::pair<formats::Vec3, formats::Vec3>> moved_box(const Batch& batch) const;
    // `data`: shader_data_ as build_shader_data made it (`rows`), placed already.
    void draw_batches(rhi::CommandList& cmd, const std::vector<Batch>& batches, const std::array<float, 16>& vp,
                      const WorldDrawSettings& settings, std::size_t rows, rhi::ShaderDataRef data);
    // Fills shader_data_ for `settings`; returns the material params rows it holds.
    std::size_t build_shader_data(const WorldDrawSettings& settings);
    // `solid`: only the part of a translucent batch that hides what is behind it, as an opaque one (OpenBL's).
    void draw_batch(rhi::CommandList& cmd, const Batch& batch, const std::array<float, 16>& vp,
                    const WorldDrawSettings& settings, std::size_t rows, const rhi::Pipeline*& bound,
                    const rhi::ShaderDataRef* data, bool solid = false);
    const rhi::Pipeline& pipeline_for(const RenderMaterial& m) const;

    rhi::Device& device_;
    WorldStats stats_;
    std::unique_ptr<rhi::Texture> lightmap_;
    std::vector<std::uint16_t> lightmap_pixels_; // Its texels, kept until set_openness.
    std::vector<std::vector<formats::LightmapRingSource>> lightmap_rings_; // Likewise.
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> vertices_;
    std::unique_ptr<rhi::Buffer> indices_;
    // [blend: opaque, alpha, additive][cull: back, none]
    std::array<std::array<std::unique_ptr<rhi::Pipeline>, 2>, 3> pipelines_;
    void draw_water(rhi::CommandList& cmd, const std::array<float, 16>& vp, const WorldDrawSettings& settings);

    std::vector<Batch> opaque_;
    std::vector<Batch> translucent_;
    std::vector<Batch> water_;
    std::vector<Batch> decals_; // infodecals, drawn over the opaque world.
    std::vector<std::uint8_t> entity_hidden_; // By map entity.
    // Likewise: how a brush entity's render keys draw it: its rendercolor
    // (PushConstants::entity_color) and how opaque it is.
    struct EntityLook {
        std::uint32_t color = 0;
        float alpha = 1.0f;
    };
    std::vector<EntityLook> entity_looks_;
    static EntityLook entity_look(const EntityState& state);
    std::vector<std::uint8_t> caster_entities_; // Likewise: a brush that moves or breaks (moving_class).
    std::vector<std::optional<std::array<formats::Vec3, 2>>> door_boxes_; // Likewise: a door's box as the map has it.
    // Moved named brush entities (doors, fans): their transform rows by map
    // entity, and where this pass's shader data holds them (float4 index; 0: none).
    std::vector<std::optional<std::array<float, 12>>> entity_transforms_;
    std::vector<std::uint32_t> transform_rows_;
    bool hidden(const Batch& batch) const {
        return batch.entity_index >= 0 && entity_hidden_[static_cast<std::size_t>(batch.entity_index)] != 0;
    }
    std::vector<MonitorView> monitors_;
    std::optional<SkyCamera> sky_camera_;
    std::vector<WaterPlane> water_planes_;
    std::unique_ptr<rhi::RenderTarget> water_reflection_, water_refraction_;
    std::array<std::uint32_t, 2> water_target_size_{};
    std::unique_ptr<rhi::Texture> black_;  // Stands in for water targets not drawn.
    std::array<std::unique_ptr<rhi::RenderTarget>, kLampShadowMaps> lamp_shadow_maps_;
    // A bind group's seven textures and the lamp shadows' depth maps after them.
    std::array<const rhi::Texture*, 7 + kLampShadowMaps>
    with_lamp_maps(const std::array<const rhi::Texture*, 7>& textures) const;
    const rhi::Texture* black_cube_ = nullptr; // Stands in for a missing water envmap (MaterialSystem's).
    std::unique_ptr<rhi::Pipeline> water_pipeline_;
    std::vector<float> water_data_; // Water shader data: camera and time, world fog.
    std::array<std::unique_ptr<rhi::Pipeline>, 2> decal_pipelines_; // [alpha, modulate]
    struct DynamicDecals; // add_decal's (world_renderer.cpp).
    std::unique_ptr<DynamicDecals> dynamic_;
    struct BrokenGlass; // set_broken_glass's (world_renderer.cpp).
    std::vector<BrokenGlass> glass_; // The map's func_breakable_surf.
    BrokenGlass* find_glass(std::int32_t entity);
    bool broken_glass(std::int32_t entity) const;
    void draw_broken_glass(rhi::CommandList& cmd, BrokenGlass& glass);
    std::map<std::array<const void*, 3>, std::unique_ptr<rhi::BindGroup>> glass_groups_; // Piece, crack, envmap.
    // Realistic glass (OpenBL's): its pipelines (cull: back, none), and the
    // groups made with the view's textures (a batch and its picture, or a
    // broken pane's three), until those change.
    static bool pane(const Batch& batch);
    const rhi::BindGroup& pane_group(const GlassView& glass, const std::array<const void*, 3>& key,
                                     const std::array<const rhi::Texture*, 7>& textures);
    std::array<std::unique_ptr<rhi::Pipeline>, 2> pane_pipelines_;
    std::map<std::array<const void*, 3>, std::unique_ptr<rhi::BindGroup>> pane_groups_;
    std::uint64_t pane_version_ = 0;
    std::uint64_t translucent_passes_ = 0; // begin_translucent's, for retiring broken glass's old buffers.
    bool combat_decals_ = true;
    MaterialSystem* materials_ = nullptr;
    // Floor reflections' (draw_floor_gloss): the opaque batches with an
    // environment map, each with its tint's brightness and mask mode; their
    // pipeline, target, and bind groups (by batch, made with gloss_depth_).
    struct GlossBatch {
        std::size_t batch = 0;
        float tint = 0;
        std::uint32_t mask_mode = 0;
    };
    std::vector<GlossBatch> gloss_batches_;
    std::unique_ptr<rhi::Pipeline> gloss_pipeline_;
    std::unique_ptr<rhi::RenderTarget> gloss_target_;
    std::map<std::size_t, std::unique_ptr<rhi::BindGroup>> gloss_groups_;
    const rhi::Texture* gloss_depth_ = nullptr;
    void draw_dynamic_decals(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                             const WorldDrawSettings& settings, std::size_t rows, rhi::ShaderDataRef data);
    std::unique_ptr<rhi::Sampler> decal_sampler_;                    // Clamped, so edges do not wrap.
    std::array<float, 2> white_luxel_{}; // Lightmap coordinates used by faces that take no light (SURF_NOLIGHT).
    std::array<float, 2> black_luxel_{}; // And by faces that take light and were given none.
    LightStyles styles_;
    // Shader data: style brightness (16 float4), then the material params table.
    std::vector<float> shader_data_;
    // The translucent pass under way (begin_translucent).
    struct TranslucentPass {
        std::array<float, 16> view_projection{};
        WorldDrawSettings settings;
        std::size_t rows = 1;
        rhi::ShaderDataRef data;
        const rhi::Pipeline* bound = nullptr;
    } pass_;
};

} // namespace openbl::render
