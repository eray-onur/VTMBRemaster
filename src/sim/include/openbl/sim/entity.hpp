#pragma once

// Server-side entities (docs/ARCHITECTURE.md, decision 1): created from the
// map's entity lump, they receive inputs, fire outputs and think over time.
// Classes without their own behaviour yet are plain Entity objects: they keep
// their keyvalues, take the inputs every entity understands and fire their
// outputs when told to (FireUser).

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/entity_io.hpp"
#include "openbl/formats/save_state.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/transform.hpp"

#include <array>
#include <initializer_list>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::sim {

class Character;
class World;
struct TerminalState;

// A saved entity's fields by name (all its classes' structs together; the
// first of a name), as the original's save holds them. A field the save
// leaves out has its default: zero.
using SavedFields = std::map<std::string, const formats::SaveRecord*, std::less<>>;
SavedFields saved_fields(const formats::SaveEntity& saved);
int saved_int(const SavedFields& fields, std::string_view name, int fallback = 0);
std::optional<formats::Vec3> saved_vec3(const SavedFields& fields, std::string_view name);
// A float field (0 when left out).
float saved_float(const SavedFields& fields, std::string_view name);
// An output variable's value (math_counter's m_OutValue): its records are
// "Value", the variant's type (1 float, 5 integer), then "m_Value", an i32
// and the value in a record of its own. None if the bytes are not so.
std::optional<float> saved_output_value(const SavedFields& fields, std::string_view name);

class Npc;

class Entity {
public:
    Entity(EntityId id, formats::BspEntityPairs keyvalues);
    virtual ~Entity() = default;
    // Itself if it is an Npc, else null: a dynamic_cast's answer, sooner.
    virtual const Npc* as_npc() const { return nullptr; }
    Entity(const Entity&) = delete;
    Entity& operator=(const Entity&) = delete;

    EntityId id() const { return id_; }
    const std::string& classname() const { return classname_; }
    const std::string& targetname() const { return targetname_; }
    // The last value of `key` (case-insensitive), or empty.
    std::string_view value(std::string_view key) const;
    float number(std::string_view key, float fallback = 0.0f) const;
    int spawnflags() const { return static_cast<int>(number("spawnflags")); }
    const formats::BspEntityPairs& keyvalues() const { return keyvalues_; }
    // Sets a keyvalue (its last value if it has several); "targetname" renames.
    void set_value(std::string_view key, std::string value);
    // A field of the class that lives apart from its keyvalue, as scripts
    // read and set it (the datadesc's, which the original's entities give
    // Python): none when the name is no such field.
    virtual std::optional<float> script_field(std::string_view) const { return std::nullopt; }
    virtual bool set_script_field(std::string_view, float) { return false; }

    // Hidden entities are not drawn ("StartHidden", ScriptHide / ScriptUnhide).
    bool hidden() const { return hidden_; }
    // The original's m_bScriptHidden (+0xf4): hidden by StartHidden or a
    // ScriptHide, so it takes no input but ScriptUnhide (World::fire_input).
    // Never without hidden(); hidden() is also OpenBL's own undrawn states
    // (an env_sprite turned off, the player's controller, the stand-ins
    // show(..., false) makes).
    bool script_hidden() const { return script_hidden_; }
    // Hides or shows it, as ScriptHide and ScriptUnhide do. Hiding with
    // `script` false leaves m_bScriptHidden as it was: OpenBL's stand-in
    // for a vanishing the original does otherwise (Andrei's and the Chang
    // brothers' teleports, a zombie's corpse).
    void show(World& world, bool shown, bool script = true);
    // How many times ScriptUnhide has reached it (CBaseEntity::Unhide, which
    // clears EF_NODRAW whatever set it: a zombie not yet out of the ground).
    std::uint32_t unhides() const { return unhides_; }
    // Its sounds unheard (CBaseEntity's m_bFakeSilence: SetFakeSilence,
    // vampire.dll 0x100a8fc0, its input 0x100a9120). The original's client
    // places them at (4096, 4096, 4096) (C_BaseEntity's
    // GetSoundSpatialization, client.dll 0x100a3010): they play on, out of
    // hearing (World::sound_position). A haven's newscaster while its TV is
    // off, a radio switched off.
    bool fake_silent() const { return fake_silence_; }
    void set_fake_silence(bool silent) { fake_silence_ = silent; }
    // Where its sounds come from instead of itself (m_hSoundOverrideEnt:
    // SetSoundOverrideEnt by name, 0x100a8e00; the client's sound origin,
    // 0x1009f5d0): a haven's newscaster, heard from its TV. Empty: none.
    const std::string& sound_override() const { return sound_override_; }
    // An NPC DisableThink 1 holds (Npc::input): it does nothing and keeps
    // what it plays (CAI_BaseNPCTroika::NPCThink leaves at once, 0x10292e58).
    // Read once until the keyvalues change: loops over every entity ask it
    // first, and the miss scans all of an entity's keyvalues.
    // (Frozen by the console's npc_freeze, it does not think either.)
    bool think_disabled() const {
        if (!think_disabled_) {
            think_disabled_ = value("think_disabled") == "1" || value("npc_frozen") == "1";
        }
        return *think_disabled_;
    }
    // Killed entities stay in the world's table until the end of the tick.
    bool removed() const { return removed_; }
    // Made while the map runs (a script's, a gib, the player), not one of the
    // map's own.
    bool created() const { return created_; }
    // Model entities: the skin to draw ("skin", the Skin input); -1 for others.
    std::int32_t skin() const { return skin_; }
    // Model entities: the body value picking each body part's model
    // (CBaseAnimating's m_nBody: its "body" key, then its class's code,
    // as Ming Xiao's severed tentacles); 0 the first of each.
    std::int32_t body() const { return body_; }
    // Model entities that play their sequences (a switch thrown, a prop's
    // SetAnimation): `sequence` from `started` over `seconds`, again and
    // again if it `loops`, else then `then` (empty: held at its end). For
    // the client to pose it by. From `held` on (when not negative) it
    // stands still where it had got to then (a security camera's zoom cut
    // short).
    struct Animation {
        std::string sequence;
        double started = 0;
        float seconds = 0;
        std::string then;
        bool loops = false;
        double held = -1;
    };
    const std::optional<Animation>& animation() const { return animation_; }
    // An ornament (prop_dynamic_ornament): whom it is worn or held by, its
    // model merged onto theirs; kNoEntity for anything else, and for an
    // ornament nobody wears (which is then not drawn).
    virtual EntityId worn_by() const { return kNoEntity; }
    // Whether its model is ever drawn: false for what the original spawns
    // with EF_NODRAW and never shows, used and traced all the same (an
    // item_container_lock: its container is what is seen).
    virtual bool drawn() const { return true; }
    // How far the entity has moved from its pose in the map (doors, fans);
    // empty: not at all. Parents carry their children (World::render_transform).
    const std::optional<Transform>& motion() const { return motion_; }
    // How the map turns its own brushes about its origin
    // (formats::brush_turn): under its motion, and not carried to its
    // children, which the map places as it stands turned.
    const std::optional<Transform>& rest() const { return rest_; }
    // The entity named by "parentname", once the map has spawned.
    EntityId parent() const { return parent_; }
    formats::Vec3 origin() const;
    // Where it is now: its map origin moved by its own motion (a door's
    // brush origin, an NPC where a save left it).
    formats::Vec3 position() const;
    // The way it faces, degrees about +Z: its map "angles" yaw, turned by
    // its own motion.
    float yaw() const;
    // Turns it where it stands to face `yaw` (an NPC turning to whoever
    // talks to it).
    void face(World& world, float yaw);
    // Puts it at `position` facing `yaw` (an NPC knocked back).
    void place(World& world, const formats::Vec3& position, float yaw);

    // After every entity of the map exists, in map order.
    virtual void spawn(World& world);
    // Once the map has spawned and is running (logic_auto fires here).
    virtual void activate(World& world);
    // Each time the map is restored: entered again after a level change
    // (level_change), or loaded from a save (World::revisit).
    virtual void revisit(World&, bool /*level_change*/) {}
    // Takes the state an original save holds for it (a loaded game): its
    // name, whether a script hid it, and where it is (props, NPCs and other
    // entities that move, unless their parent carries them); classes add
    // their own (doors where they were, triggers and relays disabled).
    virtual void restore(World& world, const SavedFields& saved);
    // OpenBL's own saves (docs/formats/openbl_saves.md): what a fresh copy
    // of the map would not know. The base saves whether it is hidden or
    // removed, its skin, motion and next think, and its keyvalues and
    // outputs once they changed; classes add their own fields, calling the
    // base first. load_state takes them back onto an entity the map (or
    // World::create) made.
    virtual void save_state(formats::KvNode& out) const;
    virtual void load_state(World& world, const formats::KvNode& in);
    // After World::load_state has every entity, the physics and the squads
    // back: what it holds on others, held again (a script keeps its NPC
    // oblivious).
    virtual void loaded(World&) {}
    // Spawned: map entities when the map starts, created ones by World::spawn.
    bool spawned() const { return spawned_; }

    // Handles an input of this class; false if the class has no such input
    // (the world then tries the inputs every entity has).
    virtual bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                       EntityId caller);
    // Called when the world's clock reaches next_think().
    virtual void think(World& world);
    // Between two thinks, at the frame's own time: one that moves step by
    // step is put where it has got to by now, for the steps are 66 a second
    // and the frames more (the original's client draws them between two
    // ticks). Told only to those with a think to come.
    virtual void glide(World&) {}
    // A solid brush entity moved into `other` (the player or an NPC) and
    // could not push it clear (Source's Blocked: World::push_characters).
    virtual void blocked(World&, EntityId /*other*/) {}
    // What it does to one it cannot push clear, each step it moves on into
    // them: its "dmg" or "blockdamage" as crushing damage, 0 none.
    virtual float crush_damage() const { return 0.0f; }
    // The player pressed use on it; false if this class cannot be used.
    virtual bool use(World& world, EntityId activator);
    // What `activator` aiming at it uses: itself, or what stands in for it
    // (the original's virtual 0x98, asked of what the use search found both
    // by PlayerUse, vampire.dll 0x10167a5b, and by the use icon's search,
    // 0x10174915): a door's knob on the activator's side, a container's lock
    // while it holds. World::use_target answers with it, so that is what
    // glows, shows its icon and is used.
    virtual EntityId use_entity(const World&, EntityId /*activator*/) const { return id(); }
    // An NPC (`activator`) in its way opens it: doors that open on use and
    // are not locked. False if it does not open for NPCs.
    virtual bool open_for(World&, EntityId) { return false; }
    // Whether use would do something now (the HUD shows the use cursor).
    virtual bool can_use() const { return talks(); }
    // Locked (doors, door knobs by their door, buttons): the HUD shows its
    // locked_icon instead of its use_icon.
    virtual bool is_locked(const World&) const { return false; }
    // A door in its frame, for the sounds that go by it (OpenBL's;
    // World::sound_blockers): how far open it stands, 0 to 1, and the motion
    // that shuts it. nullopt for anything else.
    struct Doorway {
        float open = 0;
        Transform shut;
    };
    virtual std::optional<Doorway> doorway() const { return std::nullopt; }
    // A lock being picked: how far, 0 to 1 (the HUD's lockpick bar); nullopt
    // when not.
    virtual std::optional<float> lock_progress(const World&) const { return std::nullopt; }
    // A container (docs/scripting/containers.md): what it holds, by item
    // classname; null for anything else. Taking one moves it to the player
    // (OnItemRemove), giving one moves it in (OnItemInsert); closing ends the
    // looting (its close sound, OnUseEnd).
    virtual const std::vector<std::string>* contents() const { return nullptr; }
    virtual bool take_item(World&, std::size_t, EntityId) { return false; }
    virtual bool give_item(World&, std::string_view, EntityId) { return false; }
    // One of that item gone from it (scripts' RemoveItem), no output fired.
    virtual void remove_item(World&, std::string_view) {}
    virtual void close_container(World&, EntityId) {}
    // NPCs (and payphones) with a dialogue file ("dialogname"): using them
    // starts talking, which the game layer runs; not while a WillTalk 0 has
    // silenced them (CanTalk, vampire.dll 0x102c21c0).
    // Nor one that hates the player: there is no talking to an enemy (no
    // mouth icon on a Chang brother once the fight is on).
    bool talks() const { return has_dialogue() && value("will_talk") != "0" && !hates_player(); }
    bool hates_player() const { return wanted_ || value("player_reaction").starts_with("D_HT"); }
    // A cop while the player is wanted (CNPC_VCop's IRelationType,
    // vampire.dll 0x10372b70; sim::CopResponse::wanted): it hates them
    // whatever its own relationship says, which is as it was once they no
    // longer are. Set by game::Police, not kept in a save.
    bool wanted() const { return wanted_; }
    void set_wanted(bool wanted) { wanted_ = wanted; }
    // Has a dialogue file, whether or not it will talk now.
    bool has_dialogue() const { return !value("dialogname").empty(); }
    // Usable from a distance without solid geometry (props): within this
    // radius of its origin. 0: only brush entities hit by the use ray.
    virtual float use_radius() const { return talks() ? 24.0f : 0.0f; }
    // A computer's memory of its terminal (openbl/sim/terminal_state.hpp);
    // null for everything else.
    virtual TerminalState* terminal_state() { return nullptr; }
    const TerminalState* terminal_state() const { return const_cast<Entity*>(this)->terminal_state(); }
    // Where that radius is measured from: the origin, or a talker's chest
    // (characters stand on their origin). In the map pose: World::use_target
    // moves it with the entity (render_transform).
    virtual formats::Vec3 use_point() const;
    // Damage to something that is not a character (CBaseEntity::OnTakeDamage
    // and what the class adds; docs/scripting/physics.md#damage): physics
    // props are pushed by it, lose health and break. False if it takes none.
    struct Damage {
        float points = 0;         // As the original's CVDmg_t::GetDmg gives it, or a blast's.
        int bits = 0;             // Source damage bits (damage_bits).
        formats::Vec3 from{};     // The inflictor's middle: the push comes from there.
        EntityId attacker = kNoEntity;
        // The line it came along, start to where it struck (the trace the
        // original's TraceAttack is handed): a shot's, from the eyes; a
        // blow's, from the attacker's middle to the struck thing's
        // (MeleeSwingStep's, 0x10343eb0). None: plain damage (a blast's,
        // a trigger's).
        std::optional<std::array<formats::Vec3, 2>> line;
        // What the original's TraceAttack reads (CVDmg_t::GetDmg of the
        // hit's CVDmg_t): a shot's lethality, a blow's dice. Before the
        // damage, CBaseEntity::TraceAttack (vampire.dll 0x100a7de0) pushes
        // a physics object by it x 10 along the line, where it struck
        // (World::damage). 0: no such push.
        float trace_push = 0;
    };
    virtual bool take_damage(World&, const Damage&) { return false; }
    // Something that breaks besides the physics props (the original's flag
    // 0x20000000: a container with health, docs/scripting/containers.md#breaking-them):
    // melee swings gather it (MeleeSwingStep's mask 0x22102080) and
    // explosions' damage_breakables reach it.
    virtual bool breakable() const { return false; }
    // Impact damage (docs/scripting/physics.md#impact-damage): whether this
    // hurts what it strikes (CausesImpactDamage), and whether it is hurt by
    // what strikes it (ReceivesImpactDamage).
    virtual bool causes_impact_damage() const { return false; }
    virtual bool receives_impact_damage() const { return false; }
    // Its body struck a character (the player, an NPC) this tick, whatever
    // the impact damage (a haunted prop's own: CPropHaunted, 0x10213ef0).
    virtual void struck_character(World&, EntityId /*victim*/) {}
    // Its body struck something this tick (VPhysicsCollision): `other`'s
    // body (kNoEntity: the world), closing at `speed` units a second.
    virtual void struck(World&, EntityId /*other*/, float /*speed*/) {}
    // The player's move ran into it, at `velocity` as it struck (before the
    // move slid off it), or the player stands on it: Source's Touch from
    // ProcessImpacts, each move (Player::move). A func_breakable's BreakTouch.
    virtual void player_touch(World&, EntityId /*player*/, const formats::Vec3& /*velocity*/) {}
    // How opaque it is drawn (a gib fading out): 1 solid, 0 gone.
    virtual float alpha(double /*time*/) const { return 1.0f; }
    // Characters' sheets (stats, money, quests, inventory); null for the rest.
    virtual Character* character() { return nullptr; }
    const Character* character() const { return const_cast<Entity*>(this)->character(); }
    std::optional<double> next_think() const { return next_think_; }

    // The inputs every entity has: Kill, ScriptHide, ScriptUnhide,
    // FireUser1..4 (fire OnUser1..4) and AddOutput; Skin on model entities;
    // the talkers' WillTalk, StartPlayerDialog (and its Remote and Unforced
    // forms), SetDontFacePlayerInDialog and SetDefaultDialogCamera
    // (docs/scripting/dialogue.md).
    bool common_input(World& world, std::string_view name, std::string_view parameter, EntityId activator);

    // Fires every connection of output `name`: their inputs are queued on
    // their targets and their Python statements for the script host, each
    // after its delay. Connections that have used up their times are dropped.
    // `wanted`, if given: only the inputs sent to targets it says yes to (and
    // the scripts, always); the others are spent unsent.
    void fire_output(World& world, std::string_view name, EntityId activator, std::string_view parameter = {},
                     const std::function<bool(std::string_view target)>& wanted = {});
    std::size_t output_count() const { return outputs_.size(); }
    // Connections of output `name` that can still fire.
    std::size_t output_connections(std::string_view name) const;
    // Whether one of those sends `input` ("PlaySound") to something.
    bool output_sends(std::string_view name, std::string_view input) const;
    // The sequence it is posed by (a payphone's receiver in a call,
    // game::PayphoneCall, as well as its own inputs).
    void set_animation(World& world, Animation animation);

protected:
    void set_next_think(std::optional<double> time) { next_think_ = time; }
    // Reads the connections of outputs its class names otherwise than
    // On... (game_ui's PlayerOn, PressedAttack...) from its keyvalues, as the
    // constructor reads the On... ones. For a class's constructor.
    void read_outputs(std::initializer_list<std::string_view> names);
    void set_hidden(bool hidden) { hidden_ = hidden; }
    void set_script_hidden(bool hidden) { script_hidden_ = hidden && hidden_; }
    void set_skin(World& world, std::int32_t skin);
    void set_body(World& world, std::int32_t body);
    void set_motion(World& world, std::optional<Transform> motion);

private:
    friend class World;
    friend class PhysicsProps; // Moves a physics prop by its motion.
    struct Connection {
        std::string output; // e.g. "OnTrigger".
        formats::EntityOutput target;
    };

    EntityId id_;
    formats::BspEntityPairs keyvalues_;
    // A tag a key (key_tag), beside them: a key looked for, which most
    // entities have not, is compared with those of its tag only.
    std::vector<std::uint16_t> key_tags_;
    void add_pair(std::string key, std::string value);
    void clear_pairs();
    std::string classname_;
    std::string targetname_;
    std::vector<Connection> outputs_;
    std::optional<double> next_think_;
    bool hidden_ = false;
    bool script_hidden_ = false;
    std::uint32_t unhides_ = 0;
    bool fake_silence_ = false;
    std::string sound_override_; // m_iszScriptedSoundOverrideEnt: a name.
    bool removed_ = false;
    bool wanted_ = false; // set_wanted.
    std::int32_t skin_ = -1;
    std::int32_t body_ = 0;
    std::optional<Animation> animation_;
    std::optional<Transform> motion_;
    EntityId parent_ = kNoEntity;
    std::optional<Transform> rest_;
    // Between its own motion and its parent's: one the map ties to a door
    // that starts open (World::tie_open).
    std::optional<Transform> tied_;
    bool spawned_ = false;
    bool created_ = false;
    bool initial_hidden_ = false; // As the world made it.
    bool initial_script_hidden_ = false;
    std::int32_t initial_skin_ = -1;
    std::int32_t initial_body_ = 0;
    bool keyvalues_changed_ = false; // Since the map (or create) made it.
    mutable std::optional<formats::Vec3> origin_; // "origin" read, until the keyvalues change.
    mutable std::optional<bool> think_disabled_; // Likewise "think_disabled".
    bool outputs_changed_ = false;
    // Its place may have changed (its motion, or its keyvalues: "origin"):
    // a solid brush entity or prop tells the world's grid of them, which
    // files it again before the next trace (World::trace).
    void note_pose() {
        if (pose_watch_ && !pose_listed_) {
            pose_listed_ = true;
            pose_watch_->push_back(id_);
        }
    }
    std::vector<EntityId>* pose_watch_ = nullptr; // The world's list, for one the grid holds.
    bool pose_listed_ = false;
};

// Case-insensitive comparison, as entity names, classes and inputs use.
bool iequals_same_length(std::string_view a, std::string_view b);
inline bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && iequals_same_length(a, b);
}

} // namespace openbl::sim
