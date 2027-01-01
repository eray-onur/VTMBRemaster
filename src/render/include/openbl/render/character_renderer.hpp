#pragma once

// Animated characters placed in a map (npc_* entities): GPU-skinned studio
// models playing a looping sequence, with animations found through the
// model's include chain (e.g. models/character/shared/male/*.mdl).

#include "openbl/render/dynamic_light.hpp"
#include "openbl/render/light_walls.hpp"
#include "openbl/render/entity_state.hpp"
#include "openbl/anim/animation.hpp"
#include "openbl/anim/bone_chains.hpp"
#include "openbl/anim/cloth.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/render/fog.hpp"
#include "openbl/render/fire_lights.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/lamp_receiver.hpp"
#include "openbl/render/body_shade.hpp"
#include "openbl/render/self_shadow.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/render/asset_source.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/render/model_lod.hpp"
#include "openbl/render/eased_lighting.hpp"
#include "openbl/render/prop_lighting.hpp"
#include "openbl/render/shadow_receiver.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/render/translucent.hpp"
#include "openbl/render/wetness.hpp"
#include "openbl/rhi/rhi.hpp"

#include "openbl/render/burn_peel.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openbl::render {

// Loads and caches parsed model files.
class ModelLibrary {
public:
    explicit ModelLibrary(const AssetSource& assets) : assets_(assets) {}

    // Null if the file is missing or malformed.
    std::shared_ptr<const formats::MdlFile> load(const std::string& path);

    struct SequenceRef {
        std::shared_ptr<const formats::MdlFile> file; // File holding the sequence and its animation.
        std::size_t sequence = 0;
    };
    // Searches `model_path` and its include models (depth first) for the first
    // playable sequence accepted by `accept`.
    template <typename Fn> std::optional<SequenceRef> find_sequence(const std::string& model_path, Fn&& accept);
    // Every playable sequence accepted by `accept`, in the same order.
    template <typename Fn> std::vector<SequenceRef> find_sequences(const std::string& model_path, Fn&& accept);

private:
    const AssetSource& assets_;
    std::unordered_map<std::string, std::shared_ptr<const formats::MdlFile>> files_;
};

struct CharacterStats {
    std::size_t instances = 0;
    std::size_t models = 0;
    std::size_t missing_models = 0;
    std::size_t without_sequence = 0; // Shown in their bind pose.
    std::size_t with_cloth = 0;       // Instances simulating cloth (hair, skirts, coats).
    std::size_t with_envmap = 0;      // Instances with an environment-mapped material.
    std::size_t with_shadow = 0;      // Instances casting a shadow from some light in the last update.
    std::size_t styled_lighting = 0;  // Lit by lights with a style, rebuilt when it changes.
};

struct CharacterOptions {
    // Sequence every character plays, by label or activity (case-insensitive);
    // empty: the idle (first ACT_IDLE sequence, else one named like an idle).
    std::string sequence;
    // Pose parameter values, e.g. {"move_yaw", 90} (others stay 0).
    std::vector<std::pair<std::string, float>> pose_parameters;
    // Targetnames of StartHidden NPCs to draw anyway (as if a script had shown them).
    std::vector<std::string> shown;
    // Facial flex controller values by name, e.g. {"right_lid_raiser", 1}; others stay 0.
    std::vector<std::pair<std::string, float>> flex_controllers;
    // Simulate cloth (hair, skirts, coats); false: cloth vertices are skinned like the rest.
    bool cloth = true;
    // Character shadows on the world and static props (docs/RENDERING.md#character-shadows).
    bool shadows = true;
    // The casting lamps' depth maps as the shader reads them
    // (WorldRenderer::lamp_shadow_depths), which every material's bind group
    // holds; null ones: none to read.
    std::array<const rhi::Texture*, kLampMaps> lamp_maps{};
};

struct CharacterDrawSettings {
    float light_scale = 1.0f; // As for the world (docs/RENDERING.md).
    bool fullbright = false;
    // Material params table (MaterialSystem::params()); null: defaults only.
    const std::vector<MaterialParams>* material_params = nullptr;
    Fog fog;
    std::array<float, 3> eye{}; // Camera position, for environment maps.
    bool envmaps = true;
    bool bumpmaps = true; // Light and reflect $bumpmap materials about the bumped normal.
    // OpenBL's Model Lighting: every lit material's light worked out at each
    // pixel, not at each vertex (docs/RENDERING.md#model-lighting).
    bool pixel_light = false;
    // OpenBL's: skin lit through its edge with a sheen, eyes catching the
    // light (docs/RENDERING.md#skin-and-eyes).
    bool skin = false;
    // OpenBL's: with skin, the Kindred's (EntityState::kindred,
    // set_player_kindred) a shade colder (docs/RENDERING.md#kindred-skin).
    bool kindred_skin = false;
    // OpenBL's: see-through hair in two parts, what is solid of it drawn as
    // a cut-out with the opaque things, the rest blended after it
    // (docs/RENDERING.md#hair-in-two-parts).
    bool solid_hair = false;
    // OpenBL's: the conversation face (set_face_subject) is shaded in this
    // view (docs/RENDERING.md#the-conversation-face).
    bool face = false;
    // OpenBL's: characters shade themselves, by the depth maps their
    // shadows are cast from (render/self_shadow.hpp;
    // docs/RENDERING.md#characters-shade-themselves). It needs pixel_light.
    bool self_shadows = false;
    // The view's zoom for their reach (self_zoom of its projection).
    float self_zoom = 1.0f;
    // For looking at them: such a character is drawn in the grey of what its
    // own shadows leave of its lights (the least of them), white for all.
    bool self_shadows_shown = false;
    // OpenBL's: the lamps' highlights on latex, leather and metal, by the
    // artists' masks (docs/RENDERING.md#lamp-highlights). It needs pixel_light.
    bool lamp_highlights = false;
    // OpenBL's: the first-person hands by their shipped normal maps
    // (RenderMaterial::shipped_bumpmap; docs/RENDERING.md#first-person-hands). It
    // needs pixel_light.
    bool hand_maps = false;
    // OpenBL's: under a body and beside it, its ambient shadow in the
    // contact shadow's place (render/body_shade.hpp;
    // docs/RENDERING.md#the-bodys-ambient-shadow).
    bool body_shade = false;
    // OpenBL's: skin, clothes and hair wet from the rain (update_wetness;
    // docs/RENDERING.md#wet-characters).
    bool wet = false;
    // OpenBL's: the prop entities shown now, for the shadows to fall on
    // too (PropRenderer::moving_shadow_receivers); null: none.
    const std::vector<MovingShadowReceiver>* moving_receivers = nullptr;
    // What this view can see (docs/RENDERING.md#visibility); null: everything.
    const formats::ViewVisibility* visibility = nullptr;
    // The dynamic lights this frame (DynamicLights::at); null: none.
    const std::vector<DynamicLight>* dynamic_lights = nullptr;
    // OpenBL's (render/light_walls.hpp): what stops each of them, one a light
    // of that list (null: nothing does). A character takes a light by the
    // share that reaches it, the whole of it alike.
    const LightWallsList* light_walls = nullptr;
    // In the feeding view (Fog::feeding_view): the victim, drawn in colour
    // as the player is, with what each holds; the rest are grey.
    std::int32_t feeding_victim = -1;
    // OpenBL's lamp shadows on the characters (render/lamp_receiver.hpp;
    // docs/RENDERING.md#lamp-shadows): LampShadows::rows() while lamps cast;
    // null: none. With pixel_light (or on a $bumpmap material).
    const LampRows* lamp_shadows = nullptr;
    // OpenBL's: the fires' lights that waver now (render/fire_lights.hpp); null: none.
    const FireRows* fires = nullptr;
};

// The player's body, drawn in third person (docs/CAMERA.md#the-players-body).
struct PlayerBody {
    std::string model; // Game path of the .mdl.
    formats::Vec3 feet{};
    float yaw = 0.0f;   // Degrees.
    float alpha = 1.0f; // Fading out as the camera closes in; 0 is not drawn.
    // The sequence it plays, by label or activity (an activity names one
    // sequence where shared weapon models repeat a label); a new one fades
    // in over the old.
    std::string sequence;
    float move_yaw = 0.0f; // Direction of travel against the facing (degrees, right positive).
    // Ground speed: moving sequences play at this over their own ground speed.
    float speed = 0.0f;
    // A new number starts the sequence over (the same attack again).
    std::uint32_t restart = 0;
    // How fast sequences that do not move it play (Celerity's attacks: 1.19
    // to 2.5); moving ones keep pace with `speed`.
    float rate = 1.0f;
    // aim_pitch: the view's pitch (Source's, down positive), which the gun
    // stances' aim layers follow; aim_yaw is always 0 (vampire.dll's
    // SetAnimation, 0x10164a5c).
    float aim_pitch = 0.0f;
    // A change of shape under way (the war form's,
    // docs/scripting/disciplines.md#the-war-form): `morph_model` stands as a
    // double in the body's place playing the same sequence, drawn `morph`
    // (0 to 1) of what the body would be while the body is drawn the rest,
    // their skeletons changing one into the other (anim::morph_skeletons).
    // Empty: none.
    std::string morph_model;
    float morph = 0.0f;
    // While a choreographed scene's cinematic has the player's controller
    // NPC (game::ChoreoScenes::Extra): its extra animation models, where the
    // sequence is looked for after the body's own model, and the prefix the
    // body's skeleton takes there. The body is then posed wherever the
    // cinematic carries it, its box following its bones as an actor's does.
    std::vector<std::string> extra_models;
    std::string rename_from, rename_to;
    // A layer over what it plays (Source's overlay layer: the gun's reload,
    // ACT_RELOAD_LAYER_GLOCK, or shot), by label or activity: begun at `layer_start`
    // (on the clock the body is drawn on) and lasting `layer_seconds`. It
    // is placed by that start, so a body first seen part-way through shows
    // it as far along as it is. Its weight eases in and out over a fifth of
    // its cycle (AnimationPlayer::gesture). Empty: none; a new name or start
    // plays the new one.
    std::string layer;
    float layer_start = 0.0f, layer_seconds = 0.0f;
    std::vector<EntityState::Flinch> flinches; // EntityState::flinches, the player's.
    // OpenBL's (docs/RENDERING.md#character-shadows): at alpha 0, posed all
    // the same and casting its shadow, unseen (first person), its
    // animation's events left unfired.
    bool shadow_only = false;
    // The entity held in a feed, a silent kill or a zombie's grab (-1: none).
    // The player's capsule is left out of its cloth: the pair shares one
    // origin, and the capsule stood in the coat and held it spread.
    std::int32_t held = -1;
};

// The weapon in first person (its item's viewmodel), drawn at the eyes
// facing the view, playing its ACT_VM_ activities.
struct ViewModel {
    std::string model;   // Game path of the .mdl.
    formats::Vec3 eye{};
    float yaw = 0, pitch = 0; // Degrees; pitch down positive (Source's).
    // The activity it plays (ACT_VM_PRIMARYATTACK); a new `restart` number
    // starts it over. A sequence that does not loop goes on to `idle` when done.
    std::string activity, idle = "ACT_VM_IDLE";
    std::uint32_t restart = 0;
    // When `activity` began, on the clock it is drawn on; below 0, as it is
    // first set. A view model drawn again part-way through (back from third
    // person) shows it as far along as it is, and plays none of the events
    // it passed unseen.
    float started = -1.0f;
    // The hands holding it (models/hands/...), bone-merged onto it.
    std::string hands;
    // The hands' own activities for `activity` and `idle`, as the weapon's
    // table translates them (ACT_VM_RELOAD_GLOCK; game::player_view_activities).
    // Empty, or one the hands lack: their sequence of the view model's
    // sequence's name (the lockpick's v_lockpicks_atk).
    std::string hands_activity, hands_idle;
    // Drawn as with its own field of view (viewmodel_fov, 54) in the main
    // view's: across the view, scaled by tan(main / 2) / tan(54 / 2).
    float lateral_scale = 1.0f;
    // How fast it plays: the player's Celerity rate, as client.dll sets the
    // view model's playback rate to m_flSpeedScale (0x1007c0a1); on the
    // world's clock, slowed by as much, it plays at its own speed.
    float rate = 1.0f;
    // How opaque it and the hands are drawn (Obfuscate's translucency is
    // the view models' too).
    float alpha = 1.0f;
    // Posed and played on, but not drawn (the lockpick's while the lock's
    // camera flies to it).
    bool hidden = false;
};

class CharacterRenderer {
public:
    CharacterRenderer(rhi::Device& device, MaterialSystem& materials, const AssetSource& assets,
                      const formats::BspFile& bsp, const CharacterOptions& options = {});
    ~CharacterRenderer();

    // The player's body as it is at `time` (call before update()); empty
    // hides it. It casts a shadow as the NPCs do, built again as it moves.
    void set_player_body(const std::optional<PlayerBody>& body, float time);
    // The first-person weapon (call before update()); empty hides it.
    void set_view_model(const std::optional<ViewModel>& view, float time);

    // Advances every character's animation to `time` (seconds) and computes its skinning matrices.
    // `visible`: the main view's visibility; characters outside its PVS are
    // not animated (their cloth catches up when they come back). Null: all.
    // `monitors`: what the monitors' cameras see (func_monitor screens), whose
    // characters are animated too: a haven's newscaster, out of the main
    // view's sight in his hidden studio, is seen on its TV.
    // Every character's cloth starts over from its pose (cloth_reset).
    void reset_cloth();
    void update(float time, const formats::ViewVisibility* visible = nullptr,
                std::span<const formats::ViewVisibility* const> monitors = {});
    // This frame's light styles (LightStyles::values): characters lit by
    // styled lights choose their lights again when one changes.
    void update_lighting(const std::array<float, LightStyles::kCount>& styles);
    // OpenBL's Model Lighting (docs/RENDERING.md#model-lighting), before
    // update(): each character's light is read along the world's axes, kept
    // through its turns, and eased from one reading to the next.
    void set_eased_lighting(bool on) { eased_lighting_ = on; }
    // OpenBL's (render/self_shadow.hpp), before update(): characters shade
    // themselves, so a light's depth map is kept for the body's own sake
    // too, where it casts no shadow on the floor.
    void set_self_shadows(bool on) { self_shadows_ = on; }
    // OpenBL's conversation face (docs/RENDERING.md#the-conversation-face,
    // render/face_shadow.hpp): whose head is shaded by its key light's own
    // depth map, with its eyes shaded under their lids and its lenses as
    // glass, in the views whose settings ask for it; -1: nobody's. It comes
    // and goes over kFaceEase.
    void set_face_subject(std::int32_t entity) { face_.wanted = entity; }
    // Whether the player is Kindred, for the skin of their body and hands
    // (CharacterDrawSettings::kindred_skin); before set_player_body and set_view_model.
    void set_player_kindred(bool kindred) { player_kindred_ = kindred; }
    // OpenBL's wet characters (docs/RENDERING.md#wet-characters): each
    // character's wetness (render::Wetness) moved on to `time`. `rain`: how
    // hard rain falls on a point (the top of a head), 0..1, 0 under cover;
    // nothing where that is not known yet, which holds them as they are.
    // Weapons and ornaments take their holder's.
    void update_wetness(float time, const std::function<std::optional<float>(const std::array<float, 3>&)>& rain);
    // The characters' levels of detail for this frame (the options'
    // Geometric Detail), chosen from the main camera. The model panel's is
    // always LOD 0.
    void update_lods(const LodView& view);
    // What the simulation says of each map entity (render/entity_state.hpp;
    // hidden, skin), indexed like BspFile::entities. Until this is
    // called, entities with StartHidden are hidden unless named in CharacterOptions::shown.
    void set_entity_states(const std::vector<EntityState>& states);
    // One character's state, whatever its number: one drawn for something
    // that is no entity (a summoned creature copying a power's victim,
    // added under a number below kViewModel), which set_entity_states
    // passes over.
    void set_entity_state(std::int32_t entity, const EntityState& state);
    void draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                     const CharacterDrawSettings& settings);
    // The translucent pass in the original's order (render/translucent.hpp):
    // one item per character with translucent meshes.
    void collect_translucent(const formats::BspDrawOrder& order, const CharacterDrawSettings& settings,
                             std::uint32_t source, std::vector<TranslucentItem>& out) const;
    void begin_translucent(const std::array<float, 16>& view_projection, const CharacterDrawSettings& settings);
    void draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index);

    // The options' Shadows (cl_v_shadows; client.dll 0x100d7fc0), as
    // OpenBL draws them (docs/RENDERING.md#character-shadows): None draws
    // none; Simple a round blob from each light (engine/simpleshadow, as
    // cl_simpleshadows); Complex the character's shape hard-edged; Soft its
    // shape with soft edges, sharp where it touches the ground. With
    // Options::shadows off, none whatever this says.
    enum class ShadowMode : std::uint8_t { None, Simple, Complex, Soft };
    void set_shadow_mode(ShadowMode mode) { shadow_mode_ = mode; }

    // The static props, for shadows to fall on as on the world
    // (PropRenderer::shadow_receivers). Set once the map is loaded.
    void set_shadow_receivers(std::vector<ShadowReceiverProp> props) {
        receiver_props_ = std::move(props);
        receiver_sources_.reset();
    }

    // Shadows (docs/RENDERING.md#character-shadows). Draws the depth of the
    // characters whose shadows `settings.visibility` (the main view) can see,
    // from each light they cast one from, into their render targets. Call
    // after update(), before anything is drawn to the window.
    void draw_shadow_textures(rhi::CommandList& cmd, const CharacterDrawSettings& settings);
    // OpenBL's (render/flash_shadow.hpp): draws the bodies that stop a
    // flash's light into its depth map, in its view `face`. Not the gun that
    // made it, nor one the light lies inside of (a blow's flash, a muzzle at
    // someone's chest), but for the shooter; and with `settings.visibility`
    // (a scene's camera) not a shooter it does not see: a stand-in, who
    // fires from behind the camera for the one it shows. How many.
    std::size_t draw_flash_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                   const DynamicLight& flash, std::size_t face,
                                   const CharacterDrawSettings& settings);
    // Draws those shadows on the world and static props: after both, before
    // characters cover them. After update(), it and draw_opaque may be
    // recorded at once (rhi::CommandList::record_parallel).
    void draw_shadows(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                      const CharacterDrawSettings& settings);

    const CharacterStats& stats() const { return stats_; }
    // How many characters have one of the casting lamps among the local lights
    // they show (render/lamp_receiver.hpp), for a capture's report.
    std::size_t lit_by_lamps(const LampRows& lamps) const;
    // The boxes round those playing in a choreographed scene now, for what
    // they hold (PropRenderer::draw_shadow_casters).
    std::vector<ActorBox> scene_actors() const;
    // OpenBL's (render/self_shadow.hpp): the characters whose shadow lights'
    // depth maps were drawn this frame and are among the lights they are
    // drawn by, so that they shade themselves; how many such lights in
    // all; and the most of a light a shadowed pixel of theirs loses.
    struct SelfShaded {
        std::size_t characters = 0;
        std::size_t lights = 0;
        float most = 0.0f;
    };
    SelfShaded self_shaded() const;
    // The entity number for the player's body (set_player_body) in
    // bone_position and the hitbox queries.
    static constexpr std::int32_t kPlayerBody = -2;
    // The entity number for the first-person weapon (set_view_model) in
    // take_anim_events and attachment_position.
    static constexpr std::int32_t kViewModel = -3;
    // Where a model attachment (MdlAttachment, by name: "mouth", "0") of a
    // map entity's character is now, in the world; `weapon`: of the weapon in
    // its hands (set_weapon) instead (the view model is its own weapon).
    // nullopt if there is no such character, weapon or attachment, or it has
    // not been posed yet.
    std::optional<std::array<float, 3>> attachment_position(std::int32_t entity, std::string_view attachment,
                                                            bool weapon = false) const;
    // An attachment by its number (1 the model's first, as Source's
    // GetAttachment counts) of the entity's own model (`weapon`: of the
    // weapon in its hands, as above): where it is and its
    // axes (x forward, y left, z up) in the world; nullopt as above.
    struct AttachmentFrame {
        std::array<float, 3> origin{}, forward{}, left{}, up{};
    };
    std::optional<AttachmentFrame> attachment_frame(std::int32_t entity, std::size_t number, bool weapon = false) const;
    // The same by name, as attachment_position finds it (`weapon`: of the
    // weapon in its hands).
    std::optional<AttachmentFrame> attachment_frame(std::int32_t entity, std::string_view attachment,
                                                    bool weapon = false) const;
    // The muzzle of the gun in its hands: its weapon's first attachment
    // (every held gun's is the muzzle), or with no weapon out that of a gun
    // hung on it as an ornament (a model under models/weapons: the Antitribu
    // mod's raider in the tutorial, his own put away). nullopt with neither,
    // or where the gun has no attachments.
    std::optional<AttachmentFrame> muzzle_frame(std::int32_t entity) const;
    // The characters with one of these models in their hands (set_weapon,
    // set_player_weapon; normalized game paths): their entity numbers,
    // kPlayerBody for the player's body.
    std::vector<std::int32_t> holders_of(const std::vector<std::string>& paths) const;
    // A decal on a character's model (a bullet's blood; docs/scripting/damage.md#impact-effects):
    // on map entity `entity`'s body (kPlayerBody: the player's), projected
    // where `origin` (world) lies onto its mesh as it is posed now, its
    // vertices carried by the bones of the triangles they lie on, so that it
    // moves with the body; the material's $modelmaterial variant when it has
    // one. At most 50 on a body, the oldest going (r_maxmodeldecal). False
    // if there is no such body, it is not posed, or no triangle is within 8 units.
    // OpenBL's lasting blood (docs/RENDERING.md#lasting-blood): `scale`
    // times the material's size, and `key` (not 0) to fade it by.
    bool add_decal(std::int32_t entity, const std::string& material, const formats::Vec3& origin, float scale = 1.0f,
                   std::uint64_t key = 0);
    // The decals placed under `key`, drawn this opaque (0..1); at 0 they go.
    void set_decal_opacity(std::uint64_t key, float opacity);
    // How wet a character's skin is (update_wetness), 0..1; 0 for none.
    float skin_wetness(std::int32_t entity) const;
    // A model shown in a UI panel (client.dll's model panel, 0x1018b600:
    // the inventory's infomodel, the character screen's body;
    // docs/UI.md#model-panels): kept apart from the map's characters,
    // playing `activity` again and again, turned `yaw` degrees about its
    // up; empty hides it.
    struct PanelModel {
        std::string model, activity;
        float yaw = 0;
        // The mod editor's: this sequence by its label in place of an
        // activity's (empty: none, the model as built), and which of the
        // model's skins and body values it wears.
        std::optional<std::string> sequence;
        std::size_t skin = 0;
        std::int32_t body = 0;
    };
    void set_panel_model(const std::optional<PanelModel>& panel, float time);
    // Its render bounds, as the engine gives a model panel them
    // (GetModelRenderBounds, engine.dll 0x200b5970): the model's view box,
    // or its hull where the view box is all zero, grown to hold the box of
    // the sequence playing; none without a panel model.
    std::optional<std::array<formats::Vec3, 2>> panel_bounds() const;
    // Draws it with `view_projection` into whatever is being drawn to (the
    // caller's render target), lit by `lighting` (its space is the world
    // here: the model stands at the origin).
    void draw_panel(rhi::CommandList& cmd, const std::array<float, 16>& view_projection, const ModelLighting& lighting,
                    const CharacterDrawSettings& settings);
    static constexpr std::size_t kMaxModelDecals = 50;
    std::size_t decal_count(std::int32_t entity) const;
    // Where a bone of a map entity's character is now, in the world (the pose
    // of the last update); nullopt if there is no such character or bone, or
    // it has not been posed yet.
    std::optional<std::array<float, 3>> bone_position(std::int32_t entity, std::string_view bone) const;
    // A bone of a model it holds (its weapon or ornament: a gun's "flash"),
    // as bone_position; nullopt if none of them has the bone.
    std::optional<std::array<float, 3>> held_bone_position(std::int32_t entity, std::string_view bone) const;
    // Where particles attached to a character start, in the world, as
    // client.dll's C_EnvParticle builds them from the model's first hitbox
    // set (0x100b0540; docs/PARTICLES.md#on-characters). Nothing if there is
    // no such character, it has not been posed, or the model gives none.
    using Segment = std::array<std::array<float, 3>, 2>;
    // Attach type Tree (and BoneTree; any bone named is ignored): from each
    // bone that has a hitbox to each of its children further than 2 units
    // away.
    std::vector<Segment> hitbox_tree(std::int32_t entity) const;
    // Attach type Bone: the centre of the first hitbox on the bone or a bone
    // under it, taken in the bone's own space; the bone itself when it has
    // none. A name the model lacks is its root bone, as the original's.
    std::optional<std::array<float, 3>> hitbox_point(std::int32_t entity, std::string_view bone) const;
    // Attach type HitBox: for each hitbox on exactly the bone, the segment
    // through its centre along its longest side.
    std::vector<Segment> hitbox_axes(std::int32_t entity, std::string_view bone) const;
    // The bone of each hitbox of the model's first set, in order (BurnModel
    // gives each its own ember effect); empty if there is no such character.
    std::vector<std::string> hitbox_bones(std::int32_t entity) const;
    // Every bone of a map entity's character in the world (3x4, the pose of
    // the last update); nullopt if there is no such character or it has not
    // been posed yet.
    std::optional<std::vector<formats::MdlMatrix>> bone_pose(std::int32_t entity) const;
    // A character for an entity made while the map runs (an npc_maker's
    // NPC), from its keys as a map entity's ("model", "origin", "angles",
    // "skin", "StartHidden"...), as the map's characters are made. Also
    // "activity_copy_prop" (game::CopyProps) and "vdisciplineprojectile"
    // (a power's projectile), under their own numbers.
    void add_character(std::int32_t entity, const formats::BspEntity& keys);
    // A character's model swapped (a script's SetModel): what comes from
    // the model made again (its pose, idle, faces, cloth, the weapon in its
    // hands fitted to its new bones), where it stands and how it is lit
    // kept. Nothing if the model does not load.
    void set_model(std::int32_t entity, const std::string& path);
    // A weapon in a map entity's character's hands (its item's wield model,
    // wieldmodel_m or _f): bone-merged, its bones that the character has
    // (Bip01 R Hand...) placed as the character's, the others carried as in
    // its bind pose. An empty path takes it away.
    void set_weapon(std::int32_t entity, const std::string& path);
    // The same for the player's body (set_player_body).
    void set_player_weapon(const std::string& path);
    // A highlight over a character's body (Blood Shield's, docs/RENDERING.md#highlights-on-characters):
    // its opaque meshes drawn again over themselves, first multiplying what
    // is there by `multiply`, then adding the body's own lit colour times
    // `sheen`. nullopt takes it away. kPlayerBody for the player's.
    struct Overlay {
        std::array<float, 3> multiply{1, 1, 1};
        std::array<float, 3> sheen{0, 0, 0};
    };
    void set_overlay(std::int32_t entity, const std::optional<Overlay>& overlay);
    // A character's body drawn again over itself in one material, whatever
    // its own: the original's ForcedMaterialOverride, as client.dll draws a
    // character's render effects after the model itself (0x10092970:
    // Fortitude's blow, render fx 0x1a, is highlights/Fortitude_Hit_character).
    // `material` is relative to materials/, without extension; empty takes
    // it away. kPlayerBody for the player's. What it holds is not drawn so.
    // `alpha`: its $alpha set to that (the original's AlphaModulate, as
    // SetBlend gives it); nullopt keeps the material's.
    void set_material_override(std::int32_t entity, const std::string& material,
                               std::optional<float> alpha = std::nullopt);
    // Blood Boil's throbbing on map entity `entity`'s body (render fx 29:
    // anim::make_throb, apply_throb), from `start` (the scene time it began);
    // nullopt stops it.
    void set_throb(std::int32_t entity, std::optional<float> start);
    // The motion trail (m_nMotionTrail; docs/scripting/disciplines.md#the-trail-of-copies):
    // `count` see-through copies of the character, each `interval` seconds
    // further back in what it just did, fainter the older. 0: none.
    void set_trail(std::int32_t entity, int count, float interval);
    // A boss changing shape (render fx 30 and 31, drawn by the client code
    // that draws the player's war form:
    // docs/scripting/disciplines.md#the-bosses-change): map entity `entity`
    // fades out and `into`, its double standing where it does, fades in,
    // `t` (0 to 1) of the way, their skeletons changing one into the other
    // (anim::morph_skeletons). nullopt: over, both drawn as ever.
    void set_shape_change(std::int32_t entity, std::int32_t into, std::optional<float> t);
    // A body burning to ash (render fx 27, CBaseAnimating::BurnModel;
    // docs/scripting/damage.md#burning-death) from `start`, the scene time
    // it died: every mesh drawn with the BurnPeel shader (client.dll
    // 0x10092ddb and its material callback 0x10192bf0; stdshader_dx8's
    // BurnPeel), its own base texture and materials/effects/burnpeel's
    // noise: where burn_fade() x the base's alpha plus the noise's alpha
    // is over 0.5 its skin, from 0.35 to 0.5 the noise's charred colour,
    // and below 0.35 nothing (alpha test). `skeleton` (empty: none) stands in it,
    // bone-merged to it, peeling likewise from 0.5 s later (BurnModel's
    // dynamic_prop, its burn start curtime + 0.5, following the body by
    // SetAimEnt). kPlayerBody for the player's. (openbl/render/burn_peel.hpp.)
    void set_burn(std::int32_t entity, float start, const std::string& skeleton);
    // A Refract material (`material`, Blood Shield's
    // highlights/Bloodshield_character) drawn over map entity `entity`'s
    // body (kPlayerBody: the player's), in the last view drawn: what lies
    // behind it, `behind` (a copy of that view's frame, `width` by `height`),
    // bent by the material's dudv map by $refractamount of the frame's
    // size, times its $refracttint, its reflection added (client.dll's
    // render fx 0x24, the body drawn again in it:
    // docs/RENDERING.md#refract). Into whatever is being drawn to, which
    // should start as that copy. Nothing if the body is not drawn.
    // `strength` under 1 shows that much of it, the frame as it is for the
    // rest. `held`: over what the body holds too (the weapon in its hand;
    // with kViewModel, the view model's hands), as Obfuscate's
    // highlights/Obfuscate_character goes.
    void draw_refraction(rhi::CommandList& cmd, std::int32_t entity, const std::string& material,
                         const rhi::Texture& behind, float width, float height, float strength = 1.0f,
                         bool held = false);

    // An ornament a character holds besides its weapon (a cigarette, a
    // bottle: the animation events 4100-4102, docs/formats/models.md#events),
    // bone-merged as a weapon is; empty takes it away. kPlayerBody for the player's.
    void set_ornament(std::int32_t entity, const std::string& path);
    // An animation event a character's sequence crossed in the last update()
    // (docs/formats/models.md#events): whose (a map entity, or kPlayerBody),
    // which, with its options.
    struct AnimEvent {
        std::int32_t entity = -1;
        std::int32_t id = 0;
        std::string options;
        std::string sequence; // The sequence's label.
    };
    // The events since last taken, in the order crossed.
    std::vector<AnimEvent> take_anim_events() { return std::exchange(anim_events_, {}); }
    // A ragdoll's pose for a map entity's character from now on: every bone
    // in the world, as bone_pose gives them, instead of its animation;
    // empty: back to its animation.
    void set_ragdoll(std::int32_t entity, std::vector<formats::MdlMatrix> bones);
    // Whether a map entity's character has its pose: after its first update()
    // (at once for one without animation). nullopt: no such character.
    std::optional<bool> posed(std::int32_t entity) const;
    // Facial flex controller values for a map entity's character from now on
    // (lip-sync), by controller name, over CharacterOptions::flex_controllers;
    // empty: back to those alone. Kept for a character made after it (an
    // NPC spawned later), which takes it at its first update.
    void set_face(std::int32_t entity, const std::map<std::string, float>& controllers);
    // Where the player stands (call before update()): characters farther
    // than 512 units from it start no blinks, as vampire.dll's NPCs blink
    // only within 512 units of the closest player (0x102bff20). Empty: all
    // blink.
    void set_blink_centre(std::optional<formats::Vec3> at) { blink_centre_ = at; }
    // Where a map entity's character looks, in the world: its eyes turn each
    // iris to the point (Source's eyeball projection, R_StudioEyeballPosition).
    // nullopt: they look the way its eyeballs rest.
    void set_view_target(std::int32_t entity, std::optional<std::array<float, 3>> target);
    // A gesture over a map entity's character's sequences (a .vcd gesture
    // event; anim::AnimationPlayer::gesture): its sequence `label` from
    // `start` (seconds on update()'s clock), stretched to `duration`
    // seconds. False if it has no such sequence.
    bool play_gesture(std::int32_t entity, std::string_view label, float start, float duration);
    // Its gesture fades out from `time` over `seconds`.
    void end_gesture(std::int32_t entity, float time, float seconds);
    // A map entity's character's eyes, in the world (the pose of the last
    // update): the point between its eyeballs and the way they rest (a unit
    // vector). nullopt if it has no eyeballs or has not been posed yet.
    struct Eyes {
        std::array<float, 3> position{}, forward{};
    };
    std::optional<Eyes> eyes(std::int32_t entity) const;
    // Whether a map entity's character was in view at the last update (in a
    // leaf the view sees), so posed.
    bool in_view(std::int32_t entity) const;

private:
    struct Mesh {
        std::uint32_t first_index = 0;
        std::uint32_t index_count = 0;
        const RenderMaterial* material = nullptr;
        const formats::MdlEyeball* eyeball = nullptr; // An eye's mesh: its eyeball (in Model::mdl).
        std::unique_ptr<rhi::BindGroup> bind_group;
        std::vector<std::unique_ptr<rhi::BindGroup>> frame_bind_groups; // Animated base texture.
        // For "env_cubemap" materials: one bind group per cubemap an instance uses.
        mutable std::unordered_map<const rhi::Texture*, std::unique_ptr<rhi::BindGroup>> cubemap_groups;
        mutable std::unique_ptr<rhi::BindGroup> burn_group; // Its base texture, the burn noise in the detail slot.
        // LOD 1 on: its first index and count (0: nothing at that LOD).
        std::vector<std::array<std::uint32_t, 2>> lods;
        std::int32_t part = 0, choice = 0; // Its body part, and which of the part's models it is.
        std::array<std::uint32_t, 2> range(std::size_t lod) const {
            return lod == 0 || lod > lods.size() ? std::array{first_index, index_count} : lods[lod - 1];
        }
    };
    // One mesh flex: a morph of some vertices, by flex slot.
    struct ModelFlex {
        std::int32_t flex = 0; // Index into MdlFile::flex_names.
        std::array<float, 4> targets{};
        struct Delta {
            std::uint32_t slot = 0;
            std::array<float, 3> position{}, normal{}; // Offsets at full weight.
        };
        std::vector<Delta> deltas;
    };
    // A cloth piece at LOD 0, with what is needed to skin its particles on the CPU.
    struct ClothPiece {
        const formats::MdlCloth* cloth = nullptr; // In Model::mdl.
        std::uint32_t first_slot = 0;              // Its particles' first index in the instance's cloth data.
        std::vector<formats::MdlVertex> particles; // Bind-pose vertex of each particle.
    };
    struct ClothCapsule {
        std::int32_t bone = 0;
        anim::ClothCapsule bind; // Bind pose, model space.
    };
    struct ClothSphere {
        std::int32_t bone = 0;
        anim::ClothSphere bind; // Bind pose, model space.
    };
    struct Model {
        std::shared_ptr<const formats::MdlFile> mdl;
        std::vector<ModelFlex> flexes;
        std::uint32_t flex_slots = 0; // Vertices any flex moves; each has a slot.
        std::vector<ClothPiece> cloth;
        std::uint32_t cloth_particles = 0; // Over all pieces.
        std::vector<ClothCapsule> cloth_capsules;
        std::vector<ClothSphere> cloth_spheres;
        std::unique_ptr<rhi::Buffer> vertices;
        std::unique_ptr<rhi::Buffer> indices;
        std::vector<std::vector<Mesh>> skins;
        // For decals: the vertices (as the buffer has them), the triangles
        // of every mesh but the eyes', and each triangle's body part and
        // model (Mesh::part, Mesh::choice).
        std::vector<std::uint8_t> cpu_vertices; // Vertex structs (character_renderer.cpp's).
        std::vector<std::uint32_t> decal_indices;
        std::vector<std::array<std::int32_t, 2>> decal_parts;
        std::vector<float> lod_switch; // The VTX's switch points, LOD 0's first.
        // Each body part's base and number of models (MdlBodyPart).
        std::vector<std::array<std::int32_t, 2>> parts;
        // Whether a body value (m_nBody) shows a part's model: the model of
        // the part that body picks (body_part_model) is that one.
        bool shows(std::int32_t part, std::int32_t choice, std::int32_t body) const {
            const auto p = static_cast<std::size_t>(part);
            return p >= parts.size() || body_part_model(body, parts[p][0], parts[p][1]) == choice;
        }
        bool shows(const Mesh& mesh, std::int32_t body) const { return shows(mesh.part, mesh.choice, body); }
    };
    // A decal on one body, its vertices in the bind pose, skinned as the body.
    struct BodyDecal {
        std::unique_ptr<rhi::Buffer> vertices;
        std::unique_ptr<rhi::Buffer> indices;
        std::uint32_t index_count = 0;
        const RenderMaterial* material = nullptr;
        std::unique_ptr<rhi::BindGroup> bind_group;
        // Its triangles by the body part and model they lie on, each run
        // drawn while the body value shows that model (*OpenBL's*:
        // docs/RENDERING.md#body-groups).
        struct Piece {
            std::int32_t part = 0, choice = 0;
            std::uint32_t first = 0, count = 0;
        };
        std::vector<Piece> pieces;
        std::uint64_t key = 0;  // add_decal's (OpenBL's lasting blood).
        float opacity = 1.0f;
    };
    // A character's shadows (docs/RENDERING.md#character-shadows): the
    // world and static-prop triangles around it they fall on, and the
    // lights it casts them from, each with its depth as that light sees it.
    struct ShadowReceivers {
        std::unique_ptr<rhi::Buffer> vertices; // Position and normal, world space, and a texture coordinate.
        std::unique_ptr<rhi::Buffer> indices;
        std::uint32_t index_count = 0; // Of what is lit all over; the rest is in `glowing`.
        // The world's faces that glow in part (a wall with its lit window in
        // one texture): what of them is lit takes the shadows, by the
        // texture's alpha. A run of indices for each texture.
        struct Glowing {
            const rhi::Texture* texture = nullptr;
            std::uint32_t first = 0, count = 0;
        };
        std::vector<Glowing> glowing;
        std::vector<std::uint32_t> leaves; // Around them, for culling.
        formats::Vec3 mins{}, maxs{};
    };
    // What they are gathered from, which no gathering changes: a thread of
    // its own may read it while the game goes on.
    struct ReceiverSources {
        std::vector<std::size_t> disp_faces; // The map's displacement faces (receivers wherever a shadow falls).
        // The faces' materials, by BspTexData: whether one takes shadows, and
        // the texture of one that glows in part.
        struct Surface {
            bool takes = false;
            const rhi::Texture* glowing = nullptr;
        };
        std::vector<Surface> surfaces;
        std::vector<ShadowReceiverProp> props;
    };
    // Receivers gathered, before they are on the graphics card.
    struct GatheredReceivers {
        std::vector<float> vertices;
        std::vector<std::uint32_t> indices;
        std::uint32_t index_count = 0;
        std::vector<ShadowReceivers::Glowing> glowing;
        std::vector<std::uint32_t> leaves;
        formats::Vec3 mins{}, maxs{};
    };
    // A mesh's textures with depth maps among them: the conversation face's
    // (`map` 1: in the second texture's place; 2: in the last one's; 0:
    // nowhere) and, for a character that shades itself, its shadow lights'
    // (own_group), with `cube` its cube map.
    struct OwnGroup {
        const Mesh* mesh = nullptr;
        const rhi::Texture* cube = nullptr;
        int map = 0;
        std::unique_ptr<rhi::BindGroup> group;
    };
    struct ShadowLight {
        LocalLight light;                          // Type None: unused.
        float weight = 0.0f;                       // How dark its shadow is now, easing to `target`.
        float target = 0.0f;
        // How much of it a pixel of the body in its own shadow loses now
        // (self_strength), easing to `self_target`.
        float self = 0.0f;
        float self_target = 0.0f;
        std::array<float, 16> view_projection{};   // From the light onto the character.
        std::array<float, 20> rows{};              // shadow.hlsl's five rows for it.
        std::unique_ptr<rhi::RenderTarget> depth;  // Made when first needed.
        bool drawn = false;                        // Its depth was drawn this frame.
        bool own = false;                          // And for the body's own sake too (within the reach of that).
    };
    static constexpr std::size_t kShadowLights = kSelfMaps;
    struct Shadow {
        std::unique_ptr<ShadowReceivers> receivers;    // Null: none near.
        formats::Vec3 gathered_at{0.0f, 0.0f, -1e9f}; // Where its feet were when they were gathered.
        // The next ones, being gathered on another thread, and where its feet
        // were as that began; the ones above are used until then.
        std::future<GatheredReceivers> gathering;
        formats::Vec3 gathering_at{};
        std::array<ShadowLight, kShadowLights> lights;
        // The lights' depth maps (white where none is made yet) and the blob,
        // made again when a depth map is made.
        std::unique_ptr<rhi::BindGroup> bind_group;
        std::array<const rhi::Texture*, kShadowLights> bound{};
        std::vector<std::unique_ptr<rhi::BindGroup>> glowing; // One for each of the receivers' textures.
        std::array<float, 4> feet{}; // The contact shadow: where (xyz) and how dark (w).
        // The body's ambient shadow (render/body_shade.hpp), in the contact
        // shadow's place: the posed body, a box round it, and how dark.
        std::vector<BodyCapsule> body;
        formats::Vec3 body_mins{}, body_maxs{};
        float body_dark = 0.0f;
        // OpenBL's: the body shaded by these maps in its own draw
        // (render/self_shadow.hpp). Its meshes' textures with the maps
        // among them, made as each is first drawn so (own_group), for
        // the model they are of.
        std::vector<OwnGroup> groups;
        const void* model = nullptr;
        float time = -1.0f;          // update()'s time when last updated; below 0: never.
        bool ready = false;          // Drawn this frame.
    };
    // What a shadow drew with until it was replaced, kept for the frames still using it.
    struct RetiredShadow {
        std::unique_ptr<ShadowReceivers> receivers;
        std::unique_ptr<rhi::BindGroup> bind_group;
    };
    struct Instance {
        const Model* model = nullptr;
        std::size_t skin = 0;
        std::int32_t body = 0; // Its body value (EntityState::body).
        std::array<float, 16> transform{};
        std::array<float, 16> map_transform{}; // Its pose in the map; transform adds the entity's motion.
        ModelLighting lighting;
        std::unique_ptr<StyledLighting> styled; // Set when styled lights reach it.
        // What it is drawn lit by: `lighting`, eased from one reading to the
        // next with OpenBL's Model Lighting and else as it is (show_lighting,
        // update). With Model Lighting a reading's cubes lie along the
        // world's axes, not the model's, so that a turn needs no new one:
        // `lighting`'s (lit_world) and `shown`'s (shown_world).
        EasedLighting shown;
        bool lit_world = false;
        bool shown_world = false;
        std::optional<formats::Vec3> lit_point; // Where `lighting` was read.
        formats::Vec3 lit_at{};                 // Where (its feet) and facing what its lighting was sampled.
        float lit_yaw = 0.0f;
        // Playing a sequence of a choreographed scene's model, not its own:
        // lit where its body is (posed_center), last there; empty while lit
        // where it stands.
        bool cinematic = false;
        std::optional<formats::Vec3> lit_posed;
        std::int32_t entity = -1;               // Its map entity.
        bool hidden = false;
        bool kindred = false; // EntityState::kindred; what is held goes by its holder's.
        float alpha = 1.0f; // Below 1: drawn see-through (the player's body fading out).
        std::array<float, 3> tint{1.0f, 1.0f, 1.0f}; // Its rendercolor (EntityState::color).
        std::optional<anim::AnimationPlayer> player; // Empty: bind pose.
        bool posed = false; // The skinning holds its pose (no animation, or updated once).
        std::vector<float> flex_deltas; // Per flex slot: position and normal offsets (2 float4); empty when no flex is active.
        // The model's mouth's flex as last applied (MdlMouth::flex): how lit a
        // material of the client's mouth shader is (RenderMaterial::mouth_shader).
        float mouth_open = 0.0f;
        std::map<std::string, float> face; // set_face()'s controllers.
        // EntityState::flexes, as last given: under the face's.
        std::vector<std::pair<std::string, float>> flexes;
        std::optional<std::array<float, 3>> view_target; // set_view_target()'s.
        // The up of each eye as it looks, in its bone's space (apply_eyelids);
        // empty while it has no view target. flex_dirty: changed since applied.
        std::vector<std::array<float, 3>> gaze_up;
        bool flex_dirty = false;
        // Blinking: characters with a "blink" controller blink every 2.5 to
        // 6 seconds (dispositiontable.txt), each blink 0.3 s.
        bool blinks = false;
        std::uint32_t blink_seed = 0;
        float next_blink = 0.0f;
        float blink_start = -1.0f;
        bool blinking = false; // Its flexes hold a blink.
        std::vector<formats::MdlMatrix> skinning;    // Updated by update().
        std::vector<formats::MdlMatrix> ragdoll;     // set_ragdoll: its bones in the world.
        std::vector<anim::ClothSimulation> cloth;    // One per Model::cloth piece.
        std::vector<float> cloth_data; // Positions, then normals: float4 per particle; updated by update().
        std::optional<float> cloth_time; // Time of the last cloth update.
        std::uint64_t cloth_frame = 0;   // update() count at the last cloth update.
        // Its model's bone chains (pose_chains), made for chains_model; the
        // chains its animation events have turned off (bit per chain:
        // m_nPhysicsChainDisableMask); and where it stood and faced (x, y,
        // z, yaw) when they last moved.
        std::optional<anim::BoneChains> chains;
        const Model* chains_model = nullptr;
        std::uint32_t chains_off = 0;
        std::optional<std::array<float, 4>> chains_placed;
        bool envmapped = false;                // Some mesh of its skin has an environment map.
        bool has_translucent = false;          // Some mesh of its skin is translucent.
        const rhi::Texture* cubemap = nullptr; // Nearest cubemap, for "env_cubemap" materials.
        std::vector<std::uint32_t> leaves;     // World leaves around it.
        formats::Vec3 mins{}, maxs{};          // A box around it, for culling.
        std::uint8_t lod = 0;                  // This frame's level of detail,
        float lod_next = 0.0f;                 // and the share of the next one drawn over it (LodBlend).
        bool shadow_only = false;              // Not drawn, but casting its shadow (PlayerBody::shadow_only).
        // OpenBL's wet characters (update_wetness): how wet, when last moved
        // on, and the top of it and its height (model z) for the water to run down.
        Wetness wet;
        float wet_time = -1.0f;
        float wet_top = 0.0f, wet_height = 0.0f;
        std::unique_ptr<Shadow> shadow;        // Null: none yet.
        // NPCs: their model's path, their idle, and the sequence the
        // simulation asks for (EntityState::sequence) and the one playing.
        std::string path;
        std::optional<ModelLibrary::SequenceRef> idle;
        std::string wanted;
        std::vector<std::string> extra_models; // EntityState's.
        std::string rename_from, rename_to;
        std::uint32_t wanted_number = 0, played_number = 0;
        bool cut = false; // Put elsewhere at once: its next sequence does not fade in.
        bool replay = false; // Its model changed: what it is asked for, played again on the new bones.
        float wanted_cycle = 0;
        float wanted_rate = 1; // EntityState::sequence_rate.
        float move_yaw = 0; // EntityState::move_yaw, as last given to its player.
        std::vector<std::pair<std::string, float>> poses; // EntityState::poses, as last given.
        bool in_view = false; // Posed in the last update (not culled).
        std::optional<float> hold;
        bool held = false;
        bool frozen = false; // EntityState::frozen.
        bool wanted_paused = false, paused = false; // EntityState::sequence_paused, and whether it is.
        bool unblinking = false; // EntityState::unblinking.
        bool faded = false;  // Drawn at EntityState::alpha (a body fading out).
        // Idling (no sequence asked for, or ACT_IDLE): the idle picked by
        // weight is picked again each time it finishes (pick_idle).
        bool idling = false;
        float idle_cycle = 0.0f;       // Its cycle last update, to see a loop wrap.
        std::uint32_t idle_seed = 0;   // Its picks' random numbers.
        formats::Vec3 placed{}; // Where its leaves and box were taken.
        // The box its leaves were last taken from by its pose (fit_to_pose).
        formats::Vec3 fitted_mins{}, fitted_maxs{};
        // A weapon (set_weapon): the instance it is held by, and per bone of
        // its own the owner's bone of that name (-1: carried by its parent,
        // `carried` from it).
        std::optional<std::size_t> owner;
        // Held no more: an empty place for the next thing held (attach_weapon).
        bool released = false;
        std::vector<std::int32_t> owner_bone;
        std::vector<formats::MdlMatrix> carried;
        // What it is to its owner: the weapon (set_weapon), an ornament
        // (set_ornament), or the skeleton of a body burning (set_burn).
        enum class Slot : std::uint8_t { Weapon, Ornament, Skeleton } slot = Slot::Weapon;
        std::optional<float> burn_start; // set_burn.
        float burn_fade = 1.0f;          // burn_fade() at the last update.
        std::optional<Overlay> overlay; // set_overlay.
        const RenderMaterial* forced = nullptr; // set_material_override.
        std::optional<float> forced_alpha;      // And its $alpha.
        // set_trail, and its last poses, the newest last.
        int trail = 0;
        float trail_interval = 0.0f;
        struct PastPose {
            float time = 0.0f;
            std::array<float, 16> transform{};
            std::vector<formats::MdlMatrix> skinning;
        };
        std::vector<PastPose> past;
        std::optional<float> throb_start;       // set_throb.
        std::optional<anim::Throb> throb;       // Made for its model when it starts.
        // Its animation events: the sequence last looked at and the cycle
        // reached, so that each event fires once as it is crossed.
        const formats::MdlFile* event_file = nullptr;
        std::size_t event_sequence = 0;
        float event_start = 0;
        float event_cycle = 0;
        // Its gestures' (AnimationPlayer::layers): each by its sequence and
        // start, and the cycle reached.
        struct LayerEvents {
            const formats::MdlFile* file = nullptr;
            std::size_t sequence = 0;
            float start = 0, cycle = -1.0f;
        };
        std::vector<LayerEvents> layer_events;
        // EntityState::layers as last given, and those added to its player
        // (by sequence and key), so each is added once.
        std::vector<EntityState::Layer> layers;
        std::vector<std::pair<std::string, double>> layers_added;
        // EntityState::flinches as last given, and the last given to its player.
        std::vector<EntityState::Flinch> flinches;
        std::uint32_t flinched = 0;
        std::vector<BodyDecal> decals; // add_decal's.
        const Model* decals_model = nullptr; // The model they were made on.
    };

    const Model* load_model(const std::string& path);
    // A model's vertices, indices, flexes and cloth, made on any thread
    // (build_geometry), and those prepare_models made for load_model to take.
    struct Geometry;
    static void build_geometry(Geometry& geometry, const AssetSource& assets, const std::string& path);
    void prepare_models(const std::vector<std::string>& paths);
    std::unordered_map<std::string, std::unique_ptr<Geometry>> prepared_;
    // The model an entity is drawn with here (NPCs, the maps' ragdolls); nullopt for others.
    static std::optional<std::string> character_model(const formats::BspEntity& e);
    // set_weapon for the instance `owner` (nothing: takes it away), or
    // the other slots'. What it now holds (null: nothing), until the next
    // instance is made.
    Instance* attach_weapon(std::optional<std::size_t> owner, const std::string& path,
                            Instance::Slot slot = Instance::Slot::Weapon);
    // An idle for `inst`, picked as Source's SelectWeightedSequence picks
    // among a model's ACT_IDLE sequences: each in turn takes the place with
    // a chance of its activity weight over the weights seen so far (misc.mdl:
    // idle01 30, fidget01..03 1 each); else any sequence named like an idle.
    std::optional<ModelLibrary::SequenceRef> pick_idle(Instance& inst);
    void collect_events(Instance& inst, std::int32_t entity, float time);
    void apply_state(Instance& inst, const EntityState& state, int& relights);
    std::vector<AnimEvent> anim_events_;
    // Morphs the instance's flexes by the options' controllers plus `face`.
    void apply_flex(Instance& inst, const std::map<std::string, float>& face) const;
    void update_blink(Instance& inst, float time) const;
    // The up of each eye as it looks at the view target (Instance::gaze_up),
    // from the pose just sampled; its lids follow at the next apply_flex.
    void update_gaze(Instance& inst) const;
    // Its cloth to this frame, `dt` seconds after the last, in world space
    // (the drawn positions back in the model's).
    void update_cloth(Instance& inst, float dt);
    void draw_pass(rhi::CommandList& cmd, const std::array<float, 16>& vp, const CharacterDrawSettings& settings,
                   bool translucent);
    // Draws one character's opaque or translucent meshes (it places its own shader data).
    // `shadow_build`: its opaque meshes as a silhouette (shadow textures).
    // `overlay`: its opaque meshes through `overlay_pipeline` (set_overlay's
    // passes): in that one colour (its fourth component 1), or in their own
    // lit colour times it (0).
    // `forced`: every mesh in that material instead of its own
    // (set_material_override), over what is there.
    // draw_refraction's: the bind group with the frame behind, and its size.
    struct Refraction {
        const rhi::BindGroup* group = nullptr;
        float width = 0, height = 0;
        float strength = 1.0f;
    };
    std::map<std::array<const rhi::Texture*, 3>, std::unique_ptr<rhi::BindGroup>> refract_groups_;
    // A copy of one as it was, in its trail (draw_trail): its place, pose and alpha in the instance's stead.
    struct Ghost {
        std::array<float, 16> transform{};
        std::vector<formats::MdlMatrix> skinning;
        float alpha = 1.0f;
    };
    void draw_instance(rhi::CommandList& cmd, const std::array<float, 16>& vp, const CharacterDrawSettings& settings,
                       const Instance& inst, bool translucent, bool shadow_build = false,
                       const std::array<float, 4>* overlay = nullptr, const rhi::Pipeline* overlay_pipeline = nullptr,
                       const RenderMaterial* forced = nullptr, const Refraction* refraction = nullptr,
                       const Ghost* ghost = nullptr);
    // A forced material's textures, by the cube map it reflects.
    std::map<std::pair<const RenderMaterial*, const rhi::Texture*>, std::unique_ptr<rhi::BindGroup>> forced_groups_;
    // Its shadows for this frame (after posing): the lights it casts them
    // from, easing in and out, and the triangles around it, gathered again
    // as it moves. False: it is to gather and this frame's gatherings are
    // used up (shadow_gathers_left_); it waits with what it has, or with no
    // shadow yet.
    bool update_shadow(Instance& inst, float time);
    // Its posed body as capsules, for its ambient shadow, and shadow.hlsl's
    // rows for them, put after the lights' and a receiver's in `data` (how
    // many capsules: 0, and `data` as it was, without a body to shade).
    void take_body(const Instance& inst, Shadow& s);
    static std::size_t body_rows(const Shadow& s, std::vector<float>& data);
    int shadow_gathers_left_ = 0;
    std::size_t shadow_first_ = 0; // Whose turn it is first, the next frame.
    // OpenBL's: each shadow on the other characters near it, over their
    // opaque meshes as drawn (draw_opaque, after them).
    void draw_shadows_on_characters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                    const CharacterDrawSettings& settings);
    // The world's and static props' triangles round `feet` that shadows can fall on.
    static GatheredReceivers gather_receivers(const formats::BspFile& bsp, const ReceiverSources& from,
                                              const formats::Vec3& feet);
    std::unique_ptr<ShadowReceivers> make_receivers(const GatheredReceivers& g);
    const std::shared_ptr<const ReceiverSources>& receiver_sources(); // Made when first asked for.
    // Its lighting at `origin` facing `yaw` (sampled at chest height).
    void light_instance(Instance& inst, const formats::Vec3& origin, float yaw);
    // Its lighting sampled at `point` itself.
    void light_instance_at(Instance& inst, const formats::Vec3& point, float yaw);
    // Its lighting as it is drawn by, at once.
    static void show_lighting(Instance& inst);
    bool eased_lighting_ = false; // set_eased_lighting's.
    bool self_shadows_ = false;   // set_self_shadows'.
    bool player_kindred_ = false; // set_player_kindred's.
    // The conversation face (set_face_subject).
    struct Face {
        std::int32_t wanted = -1; // set_face_subject's.
        std::int32_t entity = -1; // Whose it shows (one fades out before the next's comes).
        float weight = 0.0f;      // How much of it shows, 0 to 1.
        LocalLight key;           // The light the map is drawn from; Type::None: none.
        float shade = 0.0f;       // How much of that light its shadow takes now (FaceKey::shade, eased).
        std::array<float, 16> view_projection{};
        std::unique_ptr<rhi::RenderTarget> depth; // The head as the key light sees it; made when first needed.
        const void* model = nullptr;              // The model `groups` are of.
        // A mesh's textures with the map among them (own_group), made as each is first drawn.
        using Group = OwnGroup;
        std::vector<Group> groups;
        float time = -1.0f; // update()'s time when last updated; below 0: never.
        bool drawn = false; // The map was drawn this frame (draw_shadow_textures).
    };
    Face face_;
    void update_face(float time);
    // A mesh's textures as its own bind group has them, but `cube` its cube
    // map and the face's map in the second texture's place (`map` 1: the
    // iris's, which only eyes use) or the last one's (2: the detail's, for
    // an eye); 0: without the map (a lens, or one that is not the face's).
    // `self`: the character whose shadow lights' depth maps go with them
    // (it shades itself; it has a shadow); null: none do.
    const rhi::BindGroup* own_group(const Instance* self, const Mesh& mesh, const rhi::Texture* cube, int map);
    float eased_time_ = -1.0f;    // update()'s time when the lighting was last eased; below 0: never.
    // The middle of the box round its posed hitboxes (the first set's; its
    // bones' if it has none), in the world: where the original lights a
    // scene's actor (update).
    static formats::Vec3 posed_center(const Instance& inst);
    // Simulated cloth for an instance in its current skinning.
    void start_cloth(Instance& inst) const;
    // Its model's bone chains on its pose (`bones`, in the model's space),
    // where it stands: made for a new model, settled anew when it jumps or
    // turns sharply.
    static void pose_chains(Instance& inst, std::vector<formats::MdlMatrix>& bones, float time);

    rhi::Device& device_;
    MaterialSystem& materials_;
    const AssetSource& assets_;
    const formats::BspFile& bsp_;
    CharacterOptions options_;
    std::uint32_t seed_ = 12345; // Spreads the characters' blinks and idles.
    std::unordered_map<std::int32_t, std::map<std::string, float>> faces_; // set_face's, by entity.
    std::optional<formats::Vec3> blink_centre_;
    std::unique_ptr<PropLighting> lighting_;
    bool cloth_ = true; // CharacterOptions::cloth.
    std::uint64_t frame_ = 0; // update() calls, for the cloth's three-frame rule.
    // The player's feet and yaw (degrees) while it walks: its capsule pushes
    // the other characters' cloth.
    std::optional<std::pair<formats::Vec3, float>> cloth_player_;
    std::int32_t cloth_held_ = -1; // PlayerBody::held: not this one's.
    ModelLibrary library_;
    CharacterStats stats_;
    std::vector<std::pair<std::string, float>> flex_controllers_; // CharacterOptions::flex_controllers.
    std::unique_ptr<rhi::Sampler> sampler_;
    std::array<const rhi::Texture*, kLampMaps> lamp_maps_{}; // The casting lamps' depth maps.
    // A bind group for the characters' pipelines: a material's six textures, then the lamps' maps.
    // (`self`: a character's own shadow lights' depth maps, kSelfMaps of them; none: white.)
    std::unique_ptr<rhi::BindGroup> material_group(std::span<const rhi::Texture* const> textures,
                                                   std::span<const rhi::Texture* const> self = {}) const;
    std::array<std::array<std::unique_ptr<rhi::Pipeline>, 2>, 3> pipelines_; // [blend][cull]
    // The same with skinned.hlsl's ps_lod, for a body turning into its next
    // LOD (OpenBL's), and set_overlay's first pass so; lod_pipeline() gives
    // the one for a plain one, or none.
    std::array<std::array<std::unique_ptr<rhi::Pipeline>, 2>, 3> lod_pipelines_;
    std::unique_ptr<rhi::Pipeline> lod_overlay_modulate_;
    const rhi::Pipeline* lod_pipeline(const rhi::Pipeline& plain) const;
    std::unique_ptr<rhi::Pipeline> shadow_pipeline_;
    std::unique_ptr<rhi::Pipeline> shadow_skinned_pipeline_; // Shadows on other characters (OpenBL's).
    std::unique_ptr<rhi::Pipeline> shadow_model_pipeline_;   // And on prop entities.
    const rhi::Texture* burn_texture_ = nullptr; // materials/effects/burnpeel, loaded at the first set_burn.
    std::unique_ptr<rhi::Pipeline> overlay_modulate_; // set_overlay's first pass: what is there times a colour.
    std::unique_ptr<rhi::Sampler> shadow_sampler_;
    ShadowMode shadow_mode_ = ShadowMode::Soft;
    const rhi::Texture* blob_texture(); // engine/simpleshadow, for Simple.
    const rhi::Texture* blob_ = nullptr;
    std::vector<ShadowReceiverProp> receiver_props_;
    bool shadows_on() const { return options_.shadows && shadow_mode_ != ShadowMode::None; }
    std::unordered_map<std::string, std::unique_ptr<Model>> models_;
    std::vector<Instance> instances_;
    // update()'s: the instances posed on the workers this frame, and why any failed.
    std::vector<std::size_t> posing_;
    std::vector<std::string> pose_errors_;
    // Decals gone (past the cap, the model changed) kept for the frames still drawing them.
    std::deque<std::pair<BodyDecal, std::uint64_t>> retired_decals_;
    // Shadows' receivers gathered again and bind groups made again, kept
    // until the frames that drew them are done; and what they are gathered from.
    std::deque<std::pair<RetiredShadow, std::uint64_t>> retired_shadows_;
    std::shared_ptr<const ReceiverSources> receiver_sources_;
    std::uint64_t draws_ = 0;
    // The player's body: its instance, and what it was last set to.
    struct PlayerState {
        std::size_t instance = 0;
        std::string model;
        std::string sequence;
        std::uint32_t restart = 0;
        std::vector<std::string> extra_models; // PlayerBody's, as the sequence was looked for.
        bool moving = false;       // The sequence loops with root motion (walk, run, sneak).
        formats::Vec3 lit_at{};    // Where its lighting was sampled, and facing which way.
        float lit_yaw = 0.0f;
        // PlayerBody::morph_model's double: its instance once there was one,
        // what it was last set to, and whether a change is under way.
        std::optional<std::size_t> twin;
        std::string twin_model, twin_sequence;
        std::uint32_t twin_restart = 0;
        bool morphing = false;
        float morph = 0.0f;
        // PlayerBody's layer as last given (name and start).
        std::string layer;
        float layer_start = 0.0f;
    };
    std::optional<PlayerState> player_;
    // set_player_weapon's model, attached again as the body is made or changes model.
    std::string player_weapon_;
    // set_shape_change's pairs under way.
    struct ShapeChange {
        std::int32_t from = -1, into = -1;
        float t = 0.0f;
    };
    std::vector<ShapeChange> shape_changes_;
    // A map entity's character (kPlayerBody: the player's body), or null.
    const Instance* instance_of(std::int32_t entity) const;
    // The weapon `owner` holds (set_weapon), or null.
    const Instance* weapon_of(const Instance& owner) const;
    // Attachment `index` (of its model's list) of a posed instance, in the world.
    static std::optional<AttachmentFrame> frame_of(const Instance& inst, std::size_t index);
    static std::optional<std::size_t> bone_index(const Instance& inst, std::string_view bone);
    // A point given in bone `b`'s space, in the world (bone_at: its origin).
    static std::array<float, 3> point_at(const Instance& inst, std::size_t b, const std::array<float, 3>& local);
    static std::array<float, 3> bone_at(const Instance& inst, std::size_t b);
    // An NPC's box and leaves where its posed bones are, not only where its
    // entity stands: a choreographed scene's sequence carries the body far
    // from its origin. (The original's, for a scene's sequence, round its
    // posed hitboxes: client.dll 0x10094350. The bones' with a margin are
    // OpenBL's.)
    void fit_to_pose(Instance& inst);
    // Whether instance `index` casts a shadow (not the first-person weapon or its hands).
    bool casts_shadow(std::size_t index) const;
    // Its pose now kept for its trail, and the trail's copies drawn.
    static void keep_past(Instance& inst, float time);
    void draw_trail(rhi::CommandList& cmd, const Instance& inst);
    struct ViewState {
        std::size_t instance = 0;
        std::string model, activity, hands;
        std::uint32_t restart = 0;
        bool idling = false;
        float rate = 1.0f;
        formats::Vec3 lit_at{0, 0, -1e9f};
    };
    std::optional<ViewState> view_;
    struct PanelState {
        Instance inst;
        std::string model, activity;
        std::optional<std::string> sequence;
        float last_cycle = 0; // A loop's cycle going back: it has ended, pick again.
    };
    std::optional<PanelState> panel_;
    // The translucent pass under way (begin_translucent).
    std::array<float, 16> pass_view_projection_{};
    CharacterDrawSettings pass_settings_;
};

template <typename Fn>
std::optional<ModelLibrary::SequenceRef> ModelLibrary::find_sequence(const std::string& model_path, Fn&& accept) {
    std::vector<std::string> stack{model_path};
    std::vector<std::string> seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = load(path);
        if (!file) {
            continue;
        }
        for (std::size_t s = 0; s < file->sequences.size(); ++s) {
            if (file->sequences[s].animation >= 0 && accept(file->sequences[s])) {
                return SequenceRef{file, s};
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    return std::nullopt;
}

template <typename Fn>
std::vector<ModelLibrary::SequenceRef> ModelLibrary::find_sequences(const std::string& model_path, Fn&& accept) {
    std::vector<SequenceRef> out;
    std::vector<std::string> stack{model_path};
    std::vector<std::string> seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = load(path);
        if (!file) {
            continue;
        }
        for (std::size_t s = 0; s < file->sequences.size(); ++s) {
            if (file->sequences[s].animation >= 0 && accept(file->sequences[s])) {
                out.push_back(SequenceRef{file, s});
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    return out;
}

} // namespace openbl::render
