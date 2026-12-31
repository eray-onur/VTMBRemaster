#pragma once

// NPC entities (npc_VHumanCombatant, npc_VPedestrian, ...: every class
// npc_character_class names). Alive, they are the game's: fighting
// (game::NpcCombat), reacting (game::NpcReactions), talking (the program's
// dialogue). Dead, the body holds nothing: the weapon in its hand has dropped,
// what else it carried is gone (docs/scripting/containers.md#bodies).

#include "openbl/sim/entity.hpp"
#include "openbl/sim/follower.hpp"
#include "openbl/sim/bach.hpp"
#include "openbl/sim/sheriff.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/patrol.hpp"

#include <algorithm>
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
    // supernatural displays (the five pl_ levels at 999999). So does a
    // ghoul croucher (CNPC_VGhoulCroucher's, 0x1037b040 and 0x1037b2d0;
    // docs/scripting/ghoul_crouchers.md): its template and its model by its
    // fire and its sex, its claws or knife, its hatred of the player.
    Npc(EntityId id, formats::BspEntityPairs kv);
    const Npc* as_npc() const override { return this; }

    // How many times it has been struck (every hit that reaches its
    // OnTakeDamage, hurting or not): a zombie flinches at each.
    // And who struck it last (kNoEntity: no one, or the world).
    std::uint32_t hits() const { return hits_; }
    EntityId last_attacker() const { return last_attacker_; }
    void note_hit(EntityId attacker) {
        ++hits_;
        last_attacker_ = attacker;
    }

    // CorpseFade (CBaseCombatCharacter, 0x10326040), as Event_Gibbed
    // (0x102658f0) leaves a body blown apart into explosive gibs: it stops
    // where it is, frozen in its pose (StopAnimation), stops nothing, and
    // fades out, unseen (it is hidden first: World::die), from 10 s on (SUB_StartFadeOut, 0x102695d0; SUB_FadeOut,
    // 0x10269960: its alpha 7 less every 0.1 s, once 7 or less 0, and
    // removed 0.2 s later). corpse_fade_start: when it began; -1 never.
    void corpse_fade(World& world);
    double corpse_fade_start() const { return corpse_fade_; }
    float alpha(double time) const override;

    // A vendor's: what the player sold it, one entry a unit, in the order
    // sold (the Sell command, vampire.dll 0x100da721: the item goes into
    // the vendor's inventory, which keeps it from barter to barter and in
    // the save). docs/UI.md#barter.
    std::vector<std::string>& sold_goods() { return sold_goods_; }
    const std::vector<std::string>& sold_goods() const { return sold_goods_; }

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

    // At an interesting place whose type prefers an instant death (its
    // InstantDeathPreference: a wall lean, a card table; game::NpcPlaces
    // says so while it is there): a blow that does any damage and leaves it
    // alive is its death there, its death activity first if it has one
    // (CAI_BaseNPCTroika::OnTakeDamage_Alive, vampire.dll 0x102beda0;
    // docs/scripting/interesting_places.md#deaths-at-a-place). World::hurt_npc
    // marks it struck, the attacker kept; game::NpcPlaces plays it out.
    bool place_death() const { return place_death_; }
    void set_place_death(bool armed) { place_death_ = armed; }
    std::optional<EntityId> place_death_struck() const { return place_death_struck_; }
    void strike_place_death(EntityId attacker) {
        if (place_death_ && !place_death_struck_) {
            place_death_struck_ = attacker;
        }
    }
    void clear_place_death() {
        place_death_ = false;
        place_death_struck_.reset();
    }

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
    // The power's hold is the task's (`by_task`), which tells the map: it
    // fires OnIncapacitatedStart (StartTask, 0x102a72e3). OnIncapacitatedEnd
    // is the task's with FALSE, which no schedule of the original's runs,
    // so its maps never hear it; OpenBL fires it as the hold lets go
    // (docs/ORIGINAL_ISSUES.md).
    void make_oblivious(World& world, bool by_task = true);
    void make_not_oblivious(World& world, bool by_task = true);
    bool oblivious() const { return oblivious_ > 0; }

    // ONE_HIT_KILL (the troika's NPC flag 0x40000000): a blow of any damage
    // that leaves it alive is its death (CAI_BaseNPCTroika::
    // OnTakeDamage_Alive, vampire.dll 0x102bee93; World::hurt_npc). The
    // knockout sets it while the NPC lies there (TASK_KNOCKOUT, 0x102a3339;
    // game::DisciplineVictims). Not saved: what sets it is not either.
    bool one_hit_kill() const { return one_hit_kill_; }
    void set_one_hit_kill(bool on) { one_hit_kill_ = on; }

    // A stake through its heart (OpenBL's; docs/scripting/melee.md#staking):
    // it stands frozen (game::DisciplineVictims::stake), can be fed on
    // whatever its template says, dies of any melee blow of the player's, and
    // comes to at any other damage (World::hurt_npc clears this). Not saved,
    // as a power's hold is not.
    bool staked() const { return staked_; }
    void set_staked(bool on) { staked_ = on; }
    // *OpenBL's:* how fast it moves and shoots by a Celerity it uses itself
    // (game::NpcPowers sets it each frame; docs/scripting/enemy_powers.md).
    float quickness() const { return quickness_; }
    void set_quickness(float times) { quickness_ = times; }

    // What a map has its eyes on (LookAtEntityEye, LookAtEntityCenter,
    // LookAtEntityOrigin, LookAtEntityDefault; docs/ANIMATION.md#eyes): the
    // entity, and 1 for its eyes, 3 for its origin, 0 for none (its own
    // looks). The game aims the eyes (game::EyeGaze).
    EntityId look_at() const { return look_at_; }
    int look_at_mode() const { return look_at_mode_; }

    // Its follower boss (docs/scripting/followers.md): its follower_boss
    // key's name, resolved (resolve_follower_boss) when first asked after
    // the map starts or a game loads (NPCInit, Restore), and at each
    // SetFollowerBoss; kNoEntity: none. A boss gone stays its boss.
    EntityId follower_boss(const World& world) const;
    // Its follower_type's distances (rules.txt's Npc_Follower_Info).
    FollowerType follower_type(const World& world) const;

    // A ghoul croucher rolls its unaware pose (its Spawn, 0x1037b040);
    // Ming Xiao sets her tentacles up (hers, 0x103927a0).
    void spawn(World& world) override;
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
    // npc_VSabbatLeader's and npc_VMingXiao's StartTransformation;
    // docs/scripting/disciplines.md#the-bosses-change): for kTransformTime
    // from transform_start() (the world's time; below 0: none) it and its
    // double (transform_partner(); of the two, transform_double() says
    // which this is) fade one into the other.
    static constexpr double kTransformTime = 2.0;
    // SUB_StartFadeOut's wait before a corpse fades (corpse_fade).
    static constexpr double kCorpseFadeDelay = 10.0;
    // What it changes into (CNPC_VVampireBoss +0x6680): its MorphModel, or
    // for npc_VSabbatLeader his beast's (set by his NPCInit, 0x103a6db8), for
    // npc_VMingXiao her monster's (her change's start, 0x1039a750).
    std::string morph_model() const;
    // Ming Xiao's change done (m_bHasTransformed, +0x6678: her SET_AS_MONSTER).
    bool ming_transformed() const { return ming_transformed_; }
    // Zygaena's change begun or done (npc_VHengeyokai's StartTransformation,
    // 0x10383180; docs/scripting/zygaena.md#his-change): his monster's hull.
    bool hengeyokai_changed() const { return hengeyokai_changed_; }
    // How many blasts of point_explosions have hurt this Hengeyokai: each
    // freezes him (game::Hengeyokai).
    std::uint32_t freezes() const { return freezes_; }
    void freeze() { ++freezes_; }
    // The NPCs it hates by name (SetRelationship with another NPC's:
    // AddEntityRelationship): those there were when it was told.
    // game::NpcCombat has it fight them.
    bool hates(EntityId other) const {
        return std::find(hated_.begin(), hated_.end(), other) != hated_.end();
    }
    bool hates_someone() const { return !hated_.empty(); }
    void set_hates(EntityId other, bool hate);
    // A proxy of hers is made changed (her SpawnProxy, 0x10397c70).
    void set_ming_transformed() { ming_transformed_ = true; }
    // Ming Xiao's fight (npc_VMingXiao: her, the double of her change and
    // her proxies; docs/scripting/ming_xiao.md): her tentacles, timers and
    // brood, saved with her. game::MingXiao changes it, on the simulation
    // thread; ming_xiao_body after her severed mask changes.
    MingXiaoState* ming_xiao() { return ming_ ? &*ming_ : nullptr; }
    const MingXiaoState* ming_xiao() const { return ming_ ? &*ming_ : nullptr; }
    // Her body value from her severed mask (0x10398800), so a severed
    // tentacle is not drawn.
    void ming_xiao_body(World& world);
    // A severed tentacle's (npc_VMingXiaoTentacle): whose and which, saved.
    MingXiaoTentacleState* ming_xiao_tentacle() { return ming_tentacle_ ? &*ming_tentacle_ : nullptr; }
    const MingXiaoTentacleState* ming_xiao_tentacle() const {
        return ming_tentacle_ ? &*ming_tentacle_ : nullptr;
    }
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

    // Bach's fight (npc_VBach; docs/scripting/bach.md): his fields, saved
    // with him. game::Bach changes it, on the simulation thread.
    BachState* bach() { return bach_ ? &*bach_ : nullptr; }
    const BachState* bach() const { return bach_ ? &*bach_ : nullptr; }
    // The Sheriff's fight (npc_VSheriffMan, then npc_VManBat;
    // docs/scripting/sheriff.md): their fields, saved with them.
    // game::Sheriff and game::ManBat change them, on the simulation thread.
    SheriffState* sheriff() { return sheriff_ ? &*sheriff_ : nullptr; }
    const SheriffState* sheriff() const { return sheriff_ ? &*sheriff_ : nullptr; }
    ManBatState* manbat() { return manbat_ ? &*manbat_ : nullptr; }
    const ManBatState* manbat() const { return manbat_ ? &*manbat_ : nullptr; }
    // The Gargoyle's (npc_VGargoyle; docs/scripting/gargoyle.md), saved with
    // him: the blow that kills him begins his death, which game::Gargoyle
    // plays out (CNPC_VGargoyle::Event_Killed sets SCHED_VGARGOYLE_DEATH).
    struct Stone {
        bool dying = false;
    };
    Stone* stone() { return stone_ ? &*stone_ : nullptr; }
    const Stone* stone() const { return stone_ ? &*stone_ : nullptr; }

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

    // A ghoul croucher (npc_VGhoulCroucher, CNPC_VGhoulCroucher;
    // docs/scripting/ghoul_crouchers.md). Undisturbed, it crouches in its
    // madness and senses nothing; disturbed, it gets out of it and fights.
    struct Croucher {
        bool disturbed = false;     // m_bWasDisturbed (+0x6666): its "disturbed" key, then OnDisturbed.
        bool exited = false;        // m_bUnawareExited (+0x6667): out of its unaware pose, or struck.
        bool burning = false;       // m_bSpawnBurning (+0x6665): its "on_fire" key.
        int unaware = 0;            // m_nUnawareType (+0x6668): its pose, 0 to 3, rolled as it spawns.
        double next_touch_burn = 0; // m_flNextTouchBurnTime (+0x666c).
        // Its fire (m_hBurningParticle, +0x6670): an env_particle on its
        // body, made at its first think (kNoEntity: none yet, or none).
        EntityId fire = kNoEntity;
        bool fire_made = false;
        double next_think = 0; // Its NPCThink's next (CAI_BaseNPCTroika, 0x10292de0).
    };
    bool ghoul_croucher() const { return croucher_.has_value(); }
    const Croucher* croucher() const { return croucher_ ? &*croucher_ : nullptr; }
    // Undisturbed: its madness (SCHED_VGHOUL_CROUCHER_UNAWARE).
    bool unaware() const { return croucher_ && !croucher_->disturbed; }
    // OnDisturbed (0x1037b6e0): once only, disturbed and still to get out of
    // its pose; OnDisturbedByPlayer when `activator` is the player, else
    // OnDisturbed, `activator` and itself the caller. (Its hatred of the
    // player, which it then adds, it has had since it spawned.)
    void disturb(World& world, EntityId activator);
    // Its get-out played (TASK_VGHOUL_CROUCHER_PLAY_UNAWARE_EXIT_ACTIVITY),
    // or its model has none: it fights from now on.
    void croucher_exited(World& world);
    // Something starts to touch it (StartTouch, 0x1037bf60): the player, or
    // an NPC, disturbs it; one burning burns the player that touches it,
    // at most every 5 seconds.
    void start_touch(World& world, EntityId other);
    // A blow of its lands on `victim`, blocked or not (OnVictimHitByMe,
    // 0x1037be80): one burning burns the player for 10.
    void victim_hit_by_me(World& world, EntityId victim);
    // Taken into a grapple by `partner` (CAI_BaseNPCTroika's, 0x102b5c00:
    // a feed, a seductive feed, a stealth kill): OnGrappleBegin, `partner`
    // the activator. A burning croucher refuses the player (0x1037b500):
    // it burns them for 10 instead, and false.
    bool enter_grapple(World& world, EntityId partner);
    // Its think, from World::advance: its fire made at the first; burning,
    // the fire's rate by the player's distance, every 0.1 s.
    void croucher_think(World& world);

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
    bool one_hit_kill_ = false;
    bool staked_ = false;
    float quickness_ = 1.0f;
    EntityId look_at_ = kNoEntity;
    int look_at_mode_ = 0;
    std::vector<std::string> sold_goods_;
    std::optional<PatrolPath> patrol_;
    std::uint32_t patrol_epoch_ = 0;
    std::vector<std::string> patrol_warnings_;
    bool place_death_ = false;
    std::optional<EntityId> place_death_struck_;
    std::uint32_t hits_ = 0;
    EntityId last_attacker_ = kNoEntity;
    mutable bool boss_resolved_ = false;
    mutable EntityId boss_ = kNoEntity;
    double transform_start_ = -1;
    double corpse_fade_ = -1;
    EntityId transform_partner_ = kNoEntity;
    bool transform_double_ = false;
    bool ming_transformed_ = false;
    bool hengeyokai_changed_ = false;
    std::uint32_t freezes_ = 0;
    std::vector<EntityId> hated_;
    BloodBoss blood_boss_;
    double small_at_ = -1; // When it was last made small (this+0x6674).
    std::optional<Croucher> croucher_; // A ghoul croucher's; none for every other class.
    std::optional<MingXiaoState> ming_; // npc_VMingXiao's; none for every other class.
    std::optional<BachState> bach_;     // npc_VBach's.
    std::optional<SheriffState> sheriff_; // npc_VSheriffMan's.
    std::optional<ManBatState> manbat_;   // npc_VManBat's.
    std::optional<Stone> stone_;          // npc_VGargoyle's.
    std::optional<MingXiaoTentacleState> ming_tentacle_; // npc_VMingXiaoTentacle's.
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
// npc_VHengeyokai: Zygaena (docs/scripting/zygaena.md).
bool hengeyokai_class(std::string_view classname);
// npc_VGargoyle: the Gargoyle of the Chinese theatre (docs/scripting/gargoyle.md).
bool gargoyle_class(std::string_view classname);
// npc_VTzimisceHeadClaw: its second (creation2_full.mdl), the Hollywood
// warrens and la_bradbury_2 (docs/scripting/tzimisce.md#the-second-creation).
bool tzimisce_headclaw_class(std::string_view classname);
// npc_VGhoulCroucher: the Malkavian mansion's ghouls (la_malkavian_2 to _4).
bool ghoul_croucher_class(std::string_view classname);

// What the console's picker commands act on (FindPickerEntity, vampire.dll
// 0x10172710): what a line from `eye` along `forward` meets within 16384
// units (FindEntityForward, 0x10172410: solid, windows, grates, moving
// things and NPCs); failing that the entity most nearly straight ahead,
// within the cone of cosine 0.95 (FindEntityNearestFacing). kNoEntity: none.
// *OpenBL's:* the second looks only among the entities shown that have a model.
EntityId picker_entity(World& world, const formats::Vec3& eye, const formats::Vec3& forward, EntityId ignore);
// npc_freeze's toggle (CAI_BaseNPC::ToggleFreeze, 0x1027c1f0): frozen, an
// NPC neither thinks nor moves and its animation stands still (its
// playback rate 0, which scripts read as `npc.playbackrate`); toggled
// again, it goes on. False for what is no NPC.
bool npc_toggle_freeze(World& world, EntityId id);
bool npc_frozen(const Entity& e);

// The ghoul crouchers' share of World::advance, once its squads have merged
// their reports: each croucher in the order of the ids (its think every
// 0.1 s), and SquadNewEnemy (0x103161a0) for the enemies new to a squad's
// memory: an undisturbed croucher listed in that squad takes it for its new
// enemy, which its GatherConditions (0x1037b570) answers with OnDisturbed,
// itself the activator.
void advance_ghoul_crouchers(World& world);

} // namespace openbl::sim
