#pragma once

// Draws studio-model props placed in a map: static props from the game lump
// and prop_* entities. Each model is loaded once; every placement is drawn
// with its own transform, skin and light tint.

#include "openbl/render/fire_lights.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/lamp_receiver.hpp"
#include "openbl/render/dynamic_light.hpp"
#include "openbl/render/light_walls.hpp"
#include "openbl/render/entity_state.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mesh_decal.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/render/glass_scene.hpp"
#include "openbl/render/asset_source.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/render/model_lod.hpp"
#include "openbl/render/openness.hpp"
#include "openbl/render/prop_lighting.hpp"
#include "openbl/render/shadow_receiver.hpp"
#include "openbl/render/translucent.hpp"
#include "openbl/render/wind.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openbl::render {

class PropLighting;
class LampShadows;

struct PropStats {
    float openness_seconds = 0.0f; // The contact shade's work (take_openness),
    bool openness_kept = false;    // or it was read from its file.
    std::size_t instances = 0;
    std::size_t models = 0;
    std::size_t missing_models = 0;
    std::size_t triangles = 0;          // Per model, LOD 0, summed over unique models.
    std::size_t generated_normals = 0;  // Models whose normals were computed from geometry.
    // Model entities drawn in their default animation's pose rather than the
    // mesh's own (models whose bones move it, such as hw_cemetery_1's gates).
    std::size_t posed_models = 0;
    std::size_t decals = 0;             // infodecals placed on props (those the world could not place).
    std::size_t unplaced_decals = 0;    // infodecals on neither the world nor a prop.
    std::size_t fading = 0;             // Static props with a distance fade.
    std::size_t styled_lighting = 0;    // Lit by lights with a style, rebuilt when it changes.
    // OpenBL's: meshes in the 3D skybox with a repaired picture to draw
    // (PropDrawSettings::sky_layers), and their materials' names.
    std::size_t sky_layers = 0;
    std::vector<std::string> sky_layer_materials;
};

struct PropDrawSettings {
    float light_scale = 1.0f; // As for the world (docs/RENDERING.md).
    bool fullbright = false;
    // Material params table (MaterialSystem::params()); null: defaults only.
    const std::vector<MaterialParams>* material_params = nullptr;
    Fog fog;
    // The dynamic lights this frame (DynamicLights::at); null: none.
    const std::vector<DynamicLight>* dynamic_lights = nullptr;
    // OpenBL's (render/light_walls.hpp): what stops each of them, one a light
    // of that list (null: nothing does).
    const LightWallsList* light_walls = nullptr;

    bool skybox = false; // true: only props in the 3D skybox's area; false: the rest.
    // OpenBL's, with `skybox` (docs/RENDERING.md#the-sky): the see-through
    // layers there (a cloud dome) are drawn from their repaired pictures,
    // where they have one (MaterialSystem::repaired_base).
    bool sky_layers = false;
    std::array<float, 3> eye{}; // Camera position, for environment maps.
    bool envmaps = true;
    bool bumpmaps = true; // Light and reflect $bumpmap materials about the bumped normal.
    // OpenBL's Model Lighting: every lit material's light worked out at each
    // pixel, not at each vertex (docs/RENDERING.md#model-lighting).
    bool pixel_light = false;
    // OpenBL's: props by the normal maps the game ships for them and leaves
    // switched off (RenderMaterial::shipped_bumpmap;
    // docs/RENDERING.md#the-shipped-normal-maps). It needs pixel_light.
    bool shipped_bumps = false;
    // What this view can see (docs/RENDERING.md#visibility); null: everything.
    const formats::ViewVisibility* visibility = nullptr;
    // The wind and the time (render/wind.hpp; OpenBL's); zero: none.
    std::array<float, 3> wind{};
    // OpenBL's realistic glass: the Refract materials bend what is behind
    // them (docs/RENDERING.md#refract-glass); null: their reflection alone.
    const GlassView* glass = nullptr;
    // OpenBL's lamp shadows on the props (render/lamp_receiver.hpp;
    // docs/RENDERING.md#lamp-shadows): LampShadows::rows() while lamps cast;
    // null: none. With pixel_light (or on a $bumpmap material).
    const LampRows* lamp_shadows = nullptr;
    // OpenBL's: the fires' lights that waver now (render/fire_lights.hpp); null: none.
    const FireRows* fires = nullptr;
    // OpenBL's contact shade (render/openness.hpp): how much of it is laid on, 0 to 1.
    float contact_shade = 0.0f;
};

class PropRenderer {
public:
    // `shown`: targetnames of StartHidden prop entities to draw anyway.
    // `lamp_maps`: the casting lamps' depth maps as the shader reads them
    // (WorldRenderer::lamp_shadow_depths), which every material's bind group
    // holds; null ones: none to read.
    // `openness_file`: where the contact shade found for the map is kept
    // from one visit to the next (render/openness.hpp); empty: nowhere; none:
    // it is not worked out, and all is open.
    PropRenderer(rhi::Device& device, MaterialSystem& materials, const AssetSource& assets,
                 const formats::BspFile& bsp, const std::vector<std::string>& shown = {},
                 const std::array<const rhi::Texture*, kLampMaps>& lamp_maps = {},
                 const std::optional<std::filesystem::path>& openness_file = {});
    ~PropRenderer();

    // The static props' distance fade for this frame. The original computes
    // it once per frame from the main camera and uses it in every view (the
    // 3D skybox, reflections and monitors included).
    void update_fades(const std::array<float, 3>& eye);
    // The models' levels of detail for this frame (the options' Geometric
    // Detail), chosen from the main camera as the fades are.
    void update_lods(const LodView& view);
    // This frame's light styles (LightStyles::values): props lit by styled
    // lights choose their lights again when one changes, as the original does.
    void update_lighting(const std::array<float, LightStyles::kCount>& styles);
    // What the simulation says of each map entity (render/entity_state.hpp;
    // hidden, skin), indexed like BspFile::entities. Until this is
    // called, entities with StartHidden are hidden unless named in `shown`.
    void set_entity_states(const std::vector<EntityState>& states);
    // One entity's state, whatever its number: a model drawn for something
    // that is no entity of the map's or the simulation's (a projectile in
    // flight, added under a negative number, which set_entity_states
    // passes over). Not -1, the static props' number.
    void set_entity_state(std::int32_t entity, const EntityState& state);
    // For the mod editor, which moves, hides and swaps the map's static
    // props as it does entities: static prop k (of BspFile::static_props)
    // answers to entity number `first` - k from now on (numbers below -1,
    // so `first` is -2 or less), and no longer fades with distance. Says
    // which of them are drawn (their models loaded).
    std::vector<bool> number_static_props(std::int32_t first);
    // A model entity playing one of its sequences (a switch thrown, a gate
    // banged open: sim::Entity::animation): posed by `sequence` (its label)
    // at `cycle` (0 to 1). The mesh is posed on the CPU, so the cycle is
    // taken in steps: 60 a second (between its frames too), 256 at most
    // and 256 in all; each step's mesh is made once and kept. A model
    // whose vertices all follow one bone is not stepped: its mesh moves
    // whole by that bone, at the exact cycle. Nothing happens for a model
    // without that sequence.
    void set_entity_pose(std::int32_t entity, const std::string& sequence, float cycle);

    // The thing the player can use glowing (client.dll's highlights/*, see
    // docs/UI.md#use-icons): the entity's model drawn again over itself,
    // unlit, with `material`'s texture at `alpha`, added or blended. -1: none.
    void set_highlight(std::int32_t entity, const std::string& material, float alpha, bool additive);

    // A computer's screen (docs/scripting/computers.md#the-screen): the
    // picture on the meshes of the entity's model whose material has the
    // TextConsole proxy, `size` texels square, RGBA. Kept until set again.
    void set_screen(std::int32_t entity, std::span<const std::uint8_t> rgba, std::uint32_t size);
    // Where that screen is in the world: its middle, the way it faces
    // (towards `viewer`'s side of it), its up, and how wide and high it is.
    struct ScreenRect {
        std::array<float, 3> centre{}, normal{}, up{};
        float width = 0, height = 0;
    };
    std::optional<ScreenRect> screen_rect(std::int32_t entity, const std::array<float, 3>& viewer) const;

    // Props that are fading are left out here and drawn whole as translucent items.
    void draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                     const PropDrawSettings& settings);

    // The translucent pass in the original's order (render/translucent.hpp):
    // one item per prop with something translucent to draw (translucent
    // meshes, decals, or the whole prop while it fades).
    void collect_translucent(const formats::BspDrawOrder& order, const PropDrawSettings& settings,
                             std::uint32_t source, std::vector<TranslucentItem>& out) const;
    void begin_translucent(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                           const PropDrawSettings& settings);
    // `rebind`: another renderer drew since this one last did.
    void draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index, bool rebind);
    // Whether the item has a Refract material (PropDrawSettings::glass), which needs the view copied first.
    bool refract_item(std::uint32_t index) const;

    // A decal made in play on a prop (a bullet's hole;
    // docs/scripting/damage.md#impact-effects): on the model of map or
    // runtime entity `entity` (-1: the static prop nearest `origin` within
    // 8 units), projected onto its mesh where `origin` lies, in its model
    // space so that it follows the prop; the material's $modelmaterial
    // variant when it has one. At most 50 on a prop, the oldest going
    // (r_maxmodeldecal). False if it lies on none.
    bool add_decal(std::int32_t entity, const std::string& material, const formats::Vec3& origin);
    static constexpr std::size_t kMaxModelDecals = 50;

    // A model drawn for an entity made while the map runs (a dropped
    // weapon), posed by its first sequence, lit where it lies; it follows
    // the entity's state as map entities do. False if the model does not load.
    // `body`: its body value (Source's m_nBody: a broken func_breakable's
    // pieces), picking each body part's model. `small`: too small for its
    // shadow to be seen (a spent shell): it casts none and none are worked
    // out for it.
    bool add_entity_model(std::int32_t entity, const std::string& path, const formats::Vec3& origin,
                          const formats::Vec3& angles, std::int32_t body = 0, bool small = false);
    // An entity's model swapped (a script's SetModel), posed by its first
    // sequence, lit as it was; false if it has none drawn or the model does
    // not load.
    bool set_entity_model(std::int32_t entity, const std::string& path);

    const PropStats& stats() const { return stats_; }

    // OpenBL's contact shade (render/openness.hpp), worked out beside the
    // rest of the map's load from the constructor on: waits for it, gives
    // the props theirs, and returns what the static props hide of the light
    // on the map's own faces (for WorldRenderer::set_openness). Once, before
    // the first frame.
    std::vector<std::vector<std::uint8_t>> take_openness();
    // How many props have one of the casting lamps among their local lights
    // (render/lamp_receiver.hpp), for a capture's report.
    std::size_t lit_by_lamps(const LampRows& lamps) const;

    // The static props character shadows can fall on (docs/RENDERING.md#character-shadows):
    // those outside the 3D skybox with no translucent mesh.
    std::vector<ShadowReceiverProp> shadow_receivers() const;
    // OpenBL's: the prop entities shown now, for character shadows to fall
    // on (docs/RENDERING.md#character-shadows). Those posed bone by bone
    // in the shader, translucent, fading or in the 3D skybox are left out.
    std::vector<MovingShadowReceiver> moving_shadow_receivers() const;
    // OpenBL's lamp shadows (render/lamp_shadows.hpp): the props `lamp` (one
    // of the map's) casts shadows of within `reach`, drawn with the bound
    // pipeline (the position at 0; push constants: the 64-byte mvp from
    // `view_projection`). Their opaque, lit, solid meshes; not those posed
    // bone by bone in the shader, in the 3D skybox, fading out, or the
    // lamp's own (lamps_own: its fixture, its post), nor what one of a
    // scene's `actors` holds (held_size), nor glowing meshes. With `cutouts`, their
    // alpha-tested meshes too (a tree's leaves, a handrail's bars), drawn
    // after the solid ones by `shadows`' cut-out pipeline; `params`: the
    // materials' rows (MaterialSystem::params), for a texture transform and
    // $alpha. In the layer Unbaked, without those whose shadow the map's
    // lightmaps hold (baked_props.hpp).
    void draw_shadow_casters(rhi::CommandList& cmd, std::span<const LampView> views,
                             const formats::BspWorldLight& lamp, float reach, LampLayer layer,
                             LampShadows& shadows, bool cutouts,
                             const std::vector<MaterialParams>* params, std::span<const ActorBox> actors) const;
    // OpenBL's (render/flash_shadow.hpp): the props that stop a flash's
    // light at `origin` within `reach`, in its view `face`: the same meshes,
    // whatever the lightmaps hold of them. How many.
    std::size_t draw_flash_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                   const formats::Vec3& origin, float reach, std::size_t face, LampShadows& shadows,
                                   const std::vector<MaterialParams>* params) const;

private:
    struct Mesh {
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        const RenderMaterial* material = nullptr;
        std::unique_ptr<rhi::BindGroup> bind_group;
        std::vector<std::unique_ptr<rhi::BindGroup>> frame_bind_groups; // Animated base texture.
        // For "env_cubemap" materials: one bind group per cubemap an instance uses.
        mutable std::unordered_map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> cubemap_groups;
        // For a see-through layer of a model in the 3D skybox: the group with
        // its base texture repaired (repair_sky_layers); null: none.
        mutable std::unique_ptr<rhi::BindGroup> sky_group;
        mutable bool sky_asked = false;
        // LOD 1 on: its first index and count (0: nothing at that LOD).
        std::vector<std::array<std::uint32_t, 2>> lods;
        std::array<std::uint32_t, 2> range(std::size_t lod) const {
            return lod == 0 || lod > lods.size() ? std::array{first_index, index_count} : lods[lod - 1];
        }
    };
    struct Model {
        std::unique_ptr<rhi::Buffer> vertices;
        std::unique_ptr<rhi::Buffer> indices;
        std::vector<std::vector<Mesh>> skins; // [skin family][mesh]
        std::array<float, 3> center{};        // Bounds centre in model space.
        float radius = 0;                     // Bounding sphere around `center`.
        std::array<float, 3> half_extent{};   // Bounding box half sizes, model space.
        std::vector<formats::Vec3> positions; // LOD 0 triangles, for projecting decals.
        std::vector<std::uint32_t> triangle_indices;
        std::vector<formats::Vec3> normals;   // Of the same vertices.
        // OpenBL's contact shade: a texel of openness a vertex, by the model
        // itself alone (or all open), for a prop with none of its own place.
        std::unique_ptr<rhi::Buffer> open;
        std::vector<float> lod_switch; // The VTX's switch points, LOD 0's first.
        // Skinned in the shader (kSkinnedPose): each bone's box around the
        // vertices it carries, as stored (lo, hi; empty where it has none).
        std::vector<std::array<float, 6>> bone_boxes;
    };
    // An infodecal projected onto one placed prop, in the prop's model space.
    struct Decal {
        std::unique_ptr<rhi::Buffer> vertices;
        std::unique_ptr<rhi::Buffer> indices;
        std::unique_ptr<rhi::Buffer> open; // Each vertex's openness (Model::open).
        struct On { // Where a vertex lies on the model.
            std::array<std::uint32_t, 3> vertex{};
            std::array<float, 3> share{};
        };
        std::vector<On> on;
        std::uint32_t index_count = 0;
        const RenderMaterial* material = nullptr;
        std::unique_ptr<rhi::BindGroup> bind_group;
    };
    struct Instance {
        const Model* model = nullptr;
        std::string path;                  // Its model's, for posing it anew.
        std::string pose;                  // The pose it is drawn in now.
        std::size_t skin = 0;
        std::array<float, 16> transform{}; // Column-major model matrix.
        std::array<float, 16> map_transform{}; // Its pose in the map (transform follows the simulation).
        std::optional<std::array<float, 12>> moved; // The motion its box and leaves were last found for.
        // A one-bone model's pose as it plays a sequence (set_entity_pose):
        // its mesh as stored, moved whole by its bone, after the map pose
        // and the motion. Unset: the pose is in the mesh.
        std::optional<std::array<float, 16>> rigid_pose;
        formats::Vec3 rigid_fitted{1e30f, 1e30f, 1e30f}; // Its centre as its box was last fitted to that pose.
        // A model whose vertices each follow one bone, playing a sequence
        // (set_entity_pose): its bones' skinning matrices this frame (3 rows
        // of 4 per bone), which the shader moves its stored mesh by. Empty:
        // the pose is in the mesh.
        std::vector<float> palette;
        // That pose's box in model space (lo, hi), and the one its box and
        // leaves were last fitted to.
        std::optional<std::array<float, 6>> posed_box;
        std::array<float, 6> posed_fitted{};
        ModelLighting lighting;            // Model space.
        formats::Vec3 lit_at{};            // Where `lighting` was sampled.
        bool explicit_lighting_origin = false; // A static prop's lighting origin: never resampled.
        std::unique_ptr<StyledLighting> styled; // Set when styled lights reach it.
        std::int32_t entity = -1;          // Its map entity (prop_* entities); -1: a static prop.
        std::int32_t static_prop = -1;     // Which of the map's static props it is; -1: none.
        bool hidden = false;
        bool small = false;                // add_entity_model's: no shadows.
        // Its vertices' openness where it stands (placed_open_), from this one on; -1: the model's own.
        std::int64_t open_at = -1;
        std::vector<Decal> decals;
        bool skybox = false;               // In the 3D skybox's area.
        WindBend wind;                     // How the wind moves it (outdoors only; OpenBL's).
        bool envmapped = false;            // Some mesh of its skin has an environment map.
        bool has_translucent = false;      // Some mesh of its skin is translucent.
        const rhi::Texture* cubemap = nullptr; // Nearest cubemap, for "env_cubemap" materials.
        std::optional<formats::BspStaticProp> fade; // Static props with a distance fade.
        std::vector<std::uint32_t> leaves;  // World leaves its bounds touch.
        formats::Vec3 mins{}, maxs{};       // Its world-space box.
        float alpha = 1.0f;                 // This frame's fade: 0 hidden, 1 solid.
        std::array<float, 3> tint{1.0f, 1.0f, 1.0f}; // Its rendercolor (EntityState::color).
        std::uint8_t lod = 0;               // This frame's level of detail,
        float lod_next = 0.0f;              // and the share of the next one drawn over it (LodBlend).
    };

    // A decal projected onto `inst` (in its model space), drawn with `mat`'s
    // model variant; the oldest past kMaxModelDecals goes. False if `mat`
    // cannot be drawn.
    bool make_decal(Instance& inst, const RenderMaterial& mat, const formats::MeshDecal& projected);
    // `pose`: the sequence (by label; "#0": the model's first) that poses
    // the mesh, at its first frame, or at step k of n with "label@k/n";
    // empty: the mesh as stored (static props). Each path and pose is
    // loaded once.
    const Model* load_model(const std::string& path, const std::string& pose = {});
    // The steps set_entity_pose takes through a model's sequence; 0 if the
    // model has no such sequence.
    std::uint32_t pose_steps(const std::string& path, const std::string& sequence);
    // Places a model (static prop or entity); false if it does not load.
    // `light` false: only where it is lit from is set (trace_light lights it).
    bool add_instance(const formats::BspFile& bsp, const PropLighting& lighting, const std::string& path,
                      const formats::Vec3& origin, const formats::Vec3& angles, std::size_t skin,
                      const std::optional<formats::Vec3>& lighting_origin, const formats::BspStaticProp* static_prop,
                      const std::string& pose, bool light = true);
    void place_decals(const formats::BspFile& bsp);
    // OpenBL's contact shade: starts working out every instance's openness.
    void find_openness(const std::filesystem::path& file);
    std::unique_ptr<rhi::Buffer> decal_open(const Instance& inst, const Decal& decal) const;
    std::unique_ptr<rhi::Buffer> open_buffer(std::span<const std::uint8_t> open) const;
    void bind_open(rhi::CommandList& cmd, const Instance& inst) const;
    // Lights `inst` where its transform puts it now: at its model's centre
    // (or `lighting_origin`), else, embedded in the world, from outside each
    // side of its box.
    void light_instance(Instance& inst, const PropLighting& lighting, const std::optional<formats::Vec3>& lighting_origin);
    void apply_state(Instance& inst, const EntityState& state);
    // Where light_instance lights `inst` from (its lit_at).
    static std::array<float, 3> lighting_point(const Instance& inst, const std::optional<formats::Vec3>& lighting_origin);
    // light_instance's tracing, from inst.lit_at: touches nothing but `inst`,
    // so instances may be lit on several threads at once.
    void trace_light(Instance& inst, const PropLighting& lighting) const;
    // The box it is culled by and the leaves it is seen from, where it is now.
    void fit_box(Instance& inst) const;
    // Its model-space box as posed now: centre and half sizes.
    static std::pair<std::array<float, 3>, std::array<float, 3>> model_box(const Instance& inst);
    // Fills shader_data_ and instance_blocks_ for `settings`; returns the material params rows held.
    // The instances' blocks are the same for every pass of a frame (each
    // view's opaque and translucent passes, the water's two views more):
    // made once and kept until something of the instances changes
    // (blocks_changed), one set for the 3D skybox's props and one for the rest.
    std::size_t build_shader_data(const PropDrawSettings& settings);
    void blocks_changed();
    struct Blocks {
        bool valid = false;
        float light_scale = 0.0f;
        std::size_t head = 0; // The floats before them, which their room depends on.
        std::vector<float> data;
        std::vector<std::uint32_t> index; // instance_blocks_ as built.
        LampPlaces lamps{}; // The casting lamps the blocks' tags were made for (lamp_tag).
    };
    std::array<Blocks, 2> blocks_; // [1]: the 3D skybox's.
    struct Bound {
        const rhi::Pipeline* pipeline = nullptr;
        const Model* model = nullptr;
        const void* open = nullptr; // The instance whose openness is bound.
    };
    // Draws one instance's opaque or translucent part (a fading instance's
    // translucent part is all of it); `data`: shader data to bind, or null to place shader_data_.
    void draw_instance(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const PropDrawSettings& settings,
                       std::size_t rows, std::size_t index, bool translucent, Bound& bound,
                       const rhi::ShaderDataRef* data);
    const rhi::Pipeline& pipeline_for(const RenderMaterial& m, bool translucent) const;

    rhi::Device& device_;
    MaterialSystem& materials_;
    const AssetSource& assets_;
    const formats::BspFile& bsp_;
    std::unique_ptr<PropLighting> lighting_; // For models added later.
    std::optional<std::uint16_t> sky_area_;  // The 3D skybox's area (the sky_camera's).
    PropStats stats_;
    // Gives the see-through layers of a model that stands in the 3D skybox
    // their repaired pictures (Mesh::sky_group), once a model.
    void repair_sky_layers(const Model& model);
    std::unique_ptr<rhi::Sampler> sampler_;
    std::array<const rhi::Texture*, kLampMaps> lamp_maps_{}; // The casting lamps' depth maps.
    // A bind group for the props' pipelines: a material's six textures, then the lamps' maps.
    // A material's normal map, its own or a shipped one; white: none.
    const rhi::Texture* bump_of(const RenderMaterial& m) const;
    std::unique_ptr<rhi::BindGroup> material_group(std::span<const rhi::Texture* const> textures) const;
    std::array<std::array<std::unique_ptr<rhi::Pipeline>, 2>, 3> pipelines_; // [blend][cull]
    std::unique_ptr<rhi::Pipeline> modulate_pipeline_; // DecalModulate decals.
    // Decals gone (the oldest past the cap, a model swapped) kept a while
    // for the frames still drawing with them, by the draw they went at.
    std::deque<std::pair<Decal, std::uint64_t>> retired_decals_;
    std::uint64_t draws_ = 0;
    std::unordered_map<std::string, std::unique_ptr<Model>> models_; // Null caches failures.
    // A model's files as parsed, kept for its poses (each pose is skinned
    // from them without reading and parsing them again); null: unreadable.
    struct ParsedModel;
    std::unordered_map<std::string, std::shared_ptr<const ParsedModel>> parsed_;
    std::shared_ptr<const ParsedModel> parsed(const std::string& path);
    static std::shared_ptr<const ParsedModel> read_files(const AssetSource& assets, const std::string& path);
    // A model's vertices and indices, made on any thread (build_geometry),
    // and those prepare_models made for load_model to take, by model_key.
    struct Geometry;
    static void build_geometry(const AssetSource& assets, Geometry& geometry, const std::string& pose);
    static std::string model_key(const std::string& path, const std::string& pose);
    // Reads and builds the models (path, pose) on every thread at once, for
    // load_model to finish in its own order.
    void prepare_models(const std::vector<std::pair<std::string, std::string>>& models);
    std::unordered_map<std::string, std::unique_ptr<Geometry>> prepared_;
    std::unordered_map<std::string, std::uint32_t> pose_steps_;      // By "path|sequence".
    // OpenBL's contact shade: each model's own openness by its path (its
    // poses take it too), and that of the static props where they stand,
    // one after another.
    std::unordered_map<std::string, std::vector<std::uint8_t>> own_open_;
    std::vector<std::uint8_t> placed_open_;
    std::unique_ptr<rhi::Buffer> placed_open_buffer_;
    struct Openness;
    std::unique_ptr<Openness> openness_; // While it is worked out (take_openness).
    std::unordered_map<std::int32_t, std::vector<std::size_t>> entity_instances_; // Built when first asked.
    const std::vector<std::size_t>& instances_of(std::int32_t entity); // Those of a number not -1.
    std::vector<Instance> instances_;
    // draw_shadow_casters: whether a static prop is a lamp's own, by the prop and the lamp's place.
    mutable std::unordered_map<std::uint64_t, bool> fixture_cache_;
    // Draws them into a depth map with `shadows`' pipelines, the solid one bound.
    void draw_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                      std::span<const Instance* const> cast, LampShadows& shadows, bool cutouts,
                      const std::vector<MaterialParams>* params) const;
    // The same for whether the lightmaps hold its shadow from that lamp.
    mutable std::unordered_map<std::uint64_t, bool> baked_cache_;
    std::vector<float> shader_data_; // Fog rows, eye, material params table, envmap blocks.
    std::vector<std::uint32_t> instance_blocks_; // Per instance, this pass: its block, or UINT32_MAX.
    // The translucent pass under way (begin_translucent).
    std::int32_t highlight_entity_ = -1;
    float highlight_alpha_ = 0;
    bool highlight_additive_ = true;
    struct Screen {
        std::unique_ptr<rhi::Texture> texture;
        std::unique_ptr<rhi::BindGroup> group;
    };
    std::unordered_map<std::int32_t, Screen> screens_;
    const RenderMaterial* highlight_material_ = nullptr;
    std::unique_ptr<rhi::BindGroup> highlight_group_;
    // Refract materials', with the view's copy (PropDrawSettings::glass): the dudv map and the cubemap.
    std::map<std::array<const void*, 2>, std::unique_ptr<rhi::BindGroup>> refract_groups_;
    std::uint64_t refract_version_ = 0;
    std::string highlight_name_;
    struct TranslucentPass {
        std::array<float, 16> view_projection{};
        PropDrawSettings settings;
        std::size_t rows = 1;
        rhi::ShaderDataRef data;
        Bound bound;
    } pass_;
};

} // namespace openbl::render
