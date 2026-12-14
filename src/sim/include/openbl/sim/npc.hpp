#pragma once

// NPC entities (npc_VHumanCombatant, npc_VPedestrian, ...: every class
// npc_character_class names). Alive, they are the game's: fighting
// (game::NpcCombat), reacting (game::NpcReactions), talking (the viewer's
// dialogue). Dead, the body is loot (docs/scripting/containers.md#bodies):
// what it still carries, looted as a container is (Entity::contents,
// take_item); the HUD's Lootable icon while there is something.

#include "openbl/sim/entity.hpp"
#include "openbl/sim/follower.hpp"
#include "openbl/sim/patrol.hpp"

#include <optional>

#include <string>
#include <utility>
#include <vector>

namespace openbl::sim {

// Where a scripted_sequence has its NPC (docs/scripting/scripted_sequences.md).
enum class ScriptState : std::uint8_t { None, WalkToMark, RunToMark, CustomMoveToMark, FaceMark, Wait, Playing, PostIdle };

class Npc final : public Entity {
public:
    // A zombie (npc_VZombie; docs/scripting/zombies.md) arms and sets
    // itself up as it spawns, whatever its keys say (CNPC_VZombie's Spawn
    // and NPCInit, 0x103df170 and 0x103defc0): its fists
    // (item_w_zombie_fists), and no notice taken of the player's crimes or
    // supernatural displays (the five pl_ levels at 999999).
    Npc(EntityId id, formats::BspEntityPairs kv);

    // How many times it has been struck (every hit that reaches its
    // OnTakeDamage, hurting or not): a zombie flinches at each.
    // And who struck it last (kNoEntity: no one, or the world).
    std::uint32_t hits() const { return hits_; }
    EntityId last_attacker() const { return last_attacker_; }
    void note_hit(EntityId attacker) {
        ++hits_;
        last_attacker_ = attacker;
    }

    // Dead (World::hurt_npc): what the body holds from now on. Its
    // additionalequipment when it was not dropped on the floor (`dropped`:
    // World::drop_weapon made a pickup of it) and is a real item (not the
    // hidden fists and claws), its alternateequipment likewise, and the
    // items its character was given.
    void fill_loot(World& world, bool dropped);
    const std::vector<std::string>& loot() const { return loot_; }

    bool can_use() const override { return !loot_.empty() || Entity::can_use(); }
    float use_radius() const override { return loot_.empty() ? Entity::use_radius() : 32.0f; }
    formats::Vec3 use_point() const override;
    // Looting the body: the loot screen (World::request_loot).
    bool use(World& world, EntityId activator) override;
    const std::vector<std::string>* contents() const override { return loot_.empty() ? nullptr : &loot_; }
    bool take_item(World& world, std::size_t index, EntityId taker) override;
    // Nothing goes into a body.
    bool give_item(World&, std::string_view, EntityId) override { return false; }

    // Its patrol (docs/scripting/patrols.md), by its inputs:
    // SetupPatrolType "repeats type schedule" starts a path anew;
    // FollowPatrolPath "group group ..." adds those patrol points (all of
    // them, or none if one is missing) and starts from the path's first;
    // ClearPatrolPath ends it. The dead take none of them.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    const std::optional<PatrolPath>& patrol() const { return patrol_; }
    // The game walks it: on to the next point (the patrol over when there is
    // none), or cleared.
    void advance_patrol();
    void clear_patrol() { patrol_.reset(); }
    // A number new with each change of the path by an input.
    std::uint32_t patrol_epoch() const { return patrol_epoch_; }
    // What the inputs complained of, as the original prints it, until taken.
    std::vector<std::string> take_patrol_warnings() { return std::exchange(patrol_warnings_, {}); }

    // The scripted_sequence that has it (kNoEntity: none), and where in it;
    // the script's to set (sim::ScriptedSequence).
    EntityId script() const { return script_; }
    ScriptState script_state() const { return script_state_; }
    void set_script(EntityId script, ScriptState state) {
        if (script != script_ || state == ScriptState::None) {
            ++script_epoch_;
        }
        script_ = state == ScriptState::None ? kNoEntity : script;
        script_state_ = state;
    }
    // A number new each time a script takes it or lets it go.
    std::uint32_t script_epoch() const { return script_epoch_; }

    // Oblivious (m_iIsOblivious, counted; docs/scripting/squads.md#oblivious):
    // it senses nothing (CAI_BaseNPC::PerformSensing, 0x1026e55a), a
    // stealth kill need not come from behind (0x101be3fa), and it is cut
    // off from its squad. MakeOblivious (0x1026d130) and MakeNotOblivious
    // (0x1026d160, the count held at 0 or more) come in pairs: a power's
    // hold on it (TASK_MAKE_OBLIVIOUS TRUE, undone as its schedule changes,
    // 0x102a0a45) and a script that cannot be interrupted (from taking it,
    // 0x101a916b, to letting it go, 0x1027d1c8). Its enemy, which the
    // original clears too, is the game's to forget. On the simulation
    // thread, outside the NPCs' updates.
    void make_oblivious(World& world);
    void make_not_oblivious(World& world);
    bool oblivious() const { return oblivious_ > 0; }

    // Its follower boss (docs/scripting/followers.md): its follower_boss
    // key's name, resolved (resolve_follower_boss) when first asked after
    // the map starts or a game loads (NPCInit, Restore), and at each
    // SetFollowerBoss; kNoEntity: none. A boss gone stays its boss.
    EntityId follower_boss(const World& world) const;
    // Its follower_type's distances (rules.txt's Npc_Follower_Info).
    FollowerType follower_type(const World& world) const;

    // Stood on the floor under it as it starts (the maps place nearly all
    // of them some units up: docs/scripting/movement.md#npcs-start-on-the-floor).
    void activate(World& world) override;
    // That step: the floor under `e` within `reach` units, as a flat box of
    // its hull's width meets it; nothing if there is none, or it stands in
    // something solid (`step_out`: then looked for from a step higher).
    static std::optional<float> floor_under(const World& world, const Entity& e, float reach, bool step_out);
    // Put somewhere over the floor (a point_teleport's Teleport): the
    // original's falls there; here it is on it at once, as at spawn.
    void land(World& world) { settle(world, true); }

    // A boss changing shape (npc_VVampireBoss's TransformModel input,
    // npc_VSabbatLeader's StartTransformation;
    // docs/scripting/disciplines.md#the-bosses-change): for kTransformTime
    // from transform_start() (the world's time; below 0: none) it and its
    // double (transform_partner(); of the two, transform_double() says
    // which this is) fade one into the other.
    static constexpr double kTransformTime = 2.0;
    // What it changes into (CNPC_VVampireBoss +0x6680): its MorphModel, or
    // for npc_VSabbatLeader his beast's (set by his NPCInit, 0x103a6db8).
    std::string morph_model() const;
    double transform_start() const { return transform_start_; }
    EntityId transform_partner() const { return transform_partner_; }
    bool transform_double() const { return transform_double_; }
    // The change over: the boss takes the model and tells of it, the double goes.
    void think(World& world) override;

    // Andrei in hw_609_1 (npc_VAndreiBlood, CNPC_VAndreiBlood;
    // docs/scripting/andrei_blood.md): what his OnTakeDamage_Alive
    // (0x1035e6d0, World::hurt_npc) reads. Before TriggerCombat
    // (InputTriggerCombat, 0x1035dd00) every blow is zeroed; after it each
    // one counts, and the one that would kill him is zeroed and marks him
    // dying instead. Untouchable (m_takedamage DAMAGE_NO, game::AndreiBlood
    // sets it from the middle of his vanishing until he is back), nothing
    // reaches him at all.
    struct BloodBoss {
        bool activated = false;   // m_bActivated.
        bool dying = false;       // m_bDead.
        bool untouchable = false; // m_takedamage 0.
        int hits = 0;             // m_iHitCounter: blows since he last came back.
    };
    BloodBoss& blood_boss() { return blood_boss_; }
    const BloodBoss& blood_boss() const { return blood_boss_; }

    // A trigger_small_hull's touch starting and ending
    // (docs/scripting/andrei_blood.md#the-pipes). A runner
    // (CNPC_VTzimisceRunner) is made small (NotifyChangeSizeSmall,
    // 0x103c3cd0: "small_hull" 1, its small hull, its crawling activities)
    // and normal again (NotifyChangeSizeNormal, 0x103c3d10), but not at the
    // very time it was made small: one pipe's trigger left as the next is
    // entered. Other NPCs make nothing of it (CBaseCombatCharacter's,
    // 0x103415f0, is empty).
    void notify_small(World& world);
    void notify_normal(World& world);

    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

private:
    // To the floor under it (`teleported`: from any height, as one marked to
    // fall at spawn is).
    void settle(World& world, bool teleported = false);
    // TransformationStart (CNPC_VVampireBoss's, 0x103c60a0): its double, a
    // `double_class` of the model it changes into, where it stands.
    void begin_transform(World& world, std::string_view double_class);

    EntityId script_ = kNoEntity;
    ScriptState script_state_ = ScriptState::None;
    std::uint32_t script_epoch_ = 0;
    int oblivious_ = 0;
    std::vector<std::string> loot_;
    std::optional<PatrolPath> patrol_;
    std::uint32_t patrol_epoch_ = 0;
    std::vector<std::string> patrol_warnings_;
    std::uint32_t hits_ = 0;
    EntityId last_attacker_ = kNoEntity;
    mutable bool boss_resolved_ = false;
    mutable EntityId boss_ = kNoEntity;
    double transform_start_ = -1;
    EntityId transform_partner_ = kNoEntity;
    bool transform_double_ = false;
    BloodBoss blood_boss_;
    double small_at_ = -1; // When it was last made small (this+0x6674).
};

// TweakParam ("SQUAD stern"; InputTweakParam, 0x1029ea40), every NPC's, the
// cameras' too: its text cut at spaces and commas, the first word a key and
// the second its value (ProcessTweakParam, 0x1029aa10, the key without
// case). SQUAD (0x1029a930): out of its squad and into the one named, made
// if there is none, whatever its class (docs/scripting/squads.md); kept in
// its squadname for saves. VISION (m_flSeekDistBase), HEARING
// (m_flHearingScalarBase) and NPCPERCEPTION (m_iNPCPerception) set its
// "vision", "hearing" and "npc_perception", as made, and its senses are
// worked out anew (0x1028fb70; docs/scripting/perception.md). Those and
// SQUAD are the keys the maps and scripts use. CAPABILITIES, GOALS and a
// key it does not know do nothing (a developer message only). IPGROUPS,
// HINTGROUPS, TPMOVETIMER, IGNOREATTACK and NOALERTSTATE set what no
// shipped content sets, read by systems OpenBL has not built
// (docs/scripting/squads.md#tweakparam).
void npc_tweak_param(World& world, Entity& npc, std::string_view parameter);

// npc_VAndreiBlood: Andrei's class in hw_609_1.
bool andrei_blood_class(std::string_view classname);
// npc_VTzimisceRunner: the Tzimisce's runners (headrunners), hw_609_1 and
// the Hollywood warrens.
bool tzimisce_runner_class(std::string_view classname);
// npc_VTzimisce: the Tzimisce's first creation (creation1_full.mdl), the
// Hollywood warrens (docs/scripting/tzimisce.md).
bool tzimisce_creation_class(std::string_view classname);
// npc_VTzimisceHeadClaw: its second (creation2_full.mdl), the Hollywood
// warrens and la_bradbury_2 (docs/scripting/tzimisce.md#the-second-creation).
bool tzimisce_headclaw_class(std::string_view classname);

} // namespace openbl::sim
