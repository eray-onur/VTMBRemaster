#include "openbl/sim/npc.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/squads.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace openbl::sim {
namespace {

} // namespace

Npc::Npc(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    // The original's NPCs are given their alternateequipment and hold it,
    // then their additionalequipment, held instead (0x1029a2ae); neither
    // when empty, "0" or item_w_unarmed. With only an alternate, that is the
    // weapon in hand, which is OpenBL's additionalequipment.
    const auto none = [&](std::string_view key) {
        const std::string_view v = value(key);
        return v.empty() || v == "0" || v == "item_w_unarmed";
    };
    if (none("additionalequipment") && !none("alternateequipment")) {
        set_value("additionalequipment", std::string(value("alternateequipment")));
        set_value("alternateequipment", "");
    }
    // Classes whose Spawn forces their stat template, whatever the map says:
    // the werewolf's (0x103caa30), the rat's (0x103ad630: six placed rats
    // name NPCGeneric).
    if (werewolf_class(classname())) {
        set_value("stattemplate", "Werewolf");
    } else if (formats::iequals(classname(), "npc_VRat")) {
        set_value("stattemplate", "Rat");
    } else if (tzimisce_runner_class(classname())) {
        // CNPC_VTzimisceRunner::Spawn (0x103c3b30): its template, hatred
        // of the player (the placed runners' D_NU 0 with it), and every
        // occlusion level its chase.
        set_value("stattemplate", "TzimisceCreation3");
        set_value("player_reaction", "D_HT 10");
        for (const char* key : {"percent_occluded_wait", "percent_occluded_cover", "percent_occluded_walk",
                                "percent_occluded_flank"}) {
            set_value(key, "0");
        }
        set_value("percent_occluded_chase", "100");
        // Its claws: its template's starting kit (items.txt's StartingEquip
        // TzimisceCreation3) is item_w_tzimisce3_claw alone, which its
        // Precache precaches, and its Excluded_Equipment table (ClawedForm
        // required) lets it wield nothing else, not even empty hands. No map
        // gives a runner other equipment. OpenBL's NPCs fight with their
        // additionalequipment, so the claws are put there.
        const std::string_view held = value("additionalequipment");
        if (held.empty() || held == "0" || formats::iequals(held, "item_w_unarmed")) {
            set_value("additionalequipment", "item_w_tzimisce3_claw");
        }
    }
    if (zombie_class(classname())) {
        set_value("additionalequipment", "item_w_zombie_fists");
        for (const char* key : {"pl_investigate", "pl_criminal_flee", "pl_criminal_attack",
                                "pl_supernatural_flee", "pl_supernatural_attack"}) {
            set_value(key, "999999");
        }
        if (value("ZombieAIType").empty()) {
            set_value("ZombieAIType", "0");
        }
    }
    if (ghoul_croucher_class(classname())) {
        // CNPC_VGhoulCroucher::Spawn (0x1037b040) and NPCInit (0x1037b290),
        // whatever the map says: its template by its keys; disturbed, the
        // stalker's model and the ghoul claws, else the crouching woman's
        // and a knife, its inventory emptied first (Inventory_Destroy: the
        // map's alternateequipment goes too); its hatred of the player
        // (AddClassRelationship CLASS_PLAYER D_HT 10, after the base read
        // the map's player_reaction into the same class relationship), and
        // no notice taken of the player's crimes or supernatural displays.
        Croucher c;
        c.disturbed = c.exited = std::atoi(std::string(value("disturbed")).c_str()) != 0;
        c.burning = std::atoi(std::string(value("on_fire")).c_str()) != 0;
        set_value("stattemplate", c.burning     ? "MalkMansionStalkerBurning"
                                  : c.disturbed ? "MalkMansionStalker"
                                                : "MalkMansionCroucher");
        set_value("model",
                  c.disturbed
                      ? "models/character/npc/unique/Malkavian_mansion/Stalker/stalker.mdl"
                      : "models/character/npc/unique/Malkavian_mansion/Stalker_Female/stalker_female.mdl");
        set_value("additionalequipment", c.disturbed ? "item_w_claws_ghoul" : "item_w_knife");
        set_value("alternateequipment", "");
        set_value("player_reaction", "D_HT 10");
        for (const char* key : {"pl_investigate", "pl_criminal_flee", "pl_criminal_attack",
                                "pl_supernatural_flee", "pl_supernatural_attack"}) {
            set_value(key, "999999");
        }
        croucher_ = c;
    }
    if (gargoyle_class(classname())) {
        // His fists: his template's starting kit (items.txt's StartingEquip
        // Gargoyle) is item_w_gargoyle_fist alone. The map gives him
        // nothing; as the runner's claws, they are put where OpenBL's NPCs
        // look for their weapon.
        stone_.emplace();
        const std::string_view held = value("additionalequipment");
        if (held.empty() || held == "0" || formats::iequals(held, "item_w_unarmed")) {
            set_value("additionalequipment", "item_w_gargoyle_fist");
        }
    }
    if (dog(*this)) {
        // *OpenBL's:* something to bite with. The dog's template asks for
        // the starting kit "Civilian", in which the fists are commented out
        // ("only giving this on-demand"), and its bite (0x10374f40) needs an
        // active weapon: the original's never hurts anyone.
        const std::string_view held = value("additionalequipment");
        if (held.empty() || held == "0" || formats::iequals(held, "item_w_unarmed")) {
            set_value("additionalequipment", "item_w_fists");
        }
    }
    if (ming_xiao_class(classname())) {
        ming_.emplace();
    }
    if (ming_xiao_tentacle_class(classname())) {
        ming_tentacle_.emplace();
    }
    if (bach_class(classname())) {
        bach_.emplace();
    }
    if (sheriff_man_class(classname())) {
        sheriff_.emplace();
    }
    if (manbat_class(classname())) {
        manbat_.emplace();
    }
}

namespace {

// The weapon in the starting kit of `e`'s template (clandoc's
// Starting_Equipment, a StartingEquip of items.txt): its first that strikes
// or shoots. Empty: none.
std::string kit_weapon(const Rules& rules, const Entity& e) {
    const std::string name(e.value("stattemplate"));
    if (std::none_of(rules.templates.begin(), rules.templates.end(),
                     [&](const formats::CharTemplate& t) { return formats::iequals(t.template_name, name); })) {
        return {};
    }
    const formats::CharTemplate t = formats::resolve_char_template(rules.templates, name);
    const std::string_view kit = formats::vdata_field(t.attributes, "Starting_Equipment");
    for (const formats::StartingEquipment& s : rules.items.starting_equipment) {
        if (kit.empty() || !formats::iequals(s.internal_name, kit)) {
            continue;
        }
        for (const std::string& item : s.items) {
            const auto def = rules.item_defs.find(item);
            if (def != rules.item_defs.end() && (melee_item(def->second) || ranged_item(def->second))) {
                return item;
            }
        }
    }
    return {};
}

} // namespace

void Npc::spawn(World& world) {
    Entity::spawn(world);
    // One the map says nothing of has its template's weapon: the bat's
    // minions their claws (ManBatMinion), without which they stood where
    // they were made. Put where OpenBL's NPCs look for their weapon, as the
    // gargoyle's fists are. ("0" is the map's own no.)
    if (formats::iequals(classname(), "npc_VHumanCombatant") && value("additionalequipment").empty() && world.rules()) {
        if (std::string weapon = kit_weapon(*world.rules(), *this); !weapon.empty()) {
            set_value("additionalequipment", std::move(weapon));
        }
    }
    if (croucher_) {
        croucher_->unaware = std::uniform_int_distribution<int>(0, 3)(world.sound_rng()); // RandomInt(0, 3).
    }
    // CNPC_VMingXiao::Spawn (0x103927a0): not a proxy, not changed, nothing
    // severed; her first spit not before her spit delay; each tentacle with
    // TentacleHPInitial and no regrowth due; all six on, her body value from
    // that, and her ideal range.
    if (ming_) {
        const MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : MingXiaoRules{};
        ming_.emplace();
        ming_->spit_timer = world.time() + ming_xiao_spit_delay(rules, *ming_);
        ming_->hit_points.fill(rules.tentacle_hp_initial);
        ming_->ideal_range = ming_xiao_ideal_range(*ming_);
        ming_xiao_body(world);
    }
    // CNPC_VMingXiaoTentacle::Spawn (0x1039c380): the flopping tentacle,
    // invincible, its timers 0. (It also lets nothing collide with it for
    // 5 s, m_flIgnoreCollisionTimer: OpenBL's NPCs walk through each other
    // already.)
    // CNPC_VBach::Spawn (0x10363850): on his perch, every other field 0.
    if (bach_) {
        bach_.emplace();
    }
    // CNPC_VSheriffMan::NPCInit (0x103ae6c0): no fight yet, his last
    // teleport's place his own, his health marked.
    if (sheriff_) {
        sheriff_.emplace();
        sheriff_->last_place = position();
    }
    if (manbat_) {
        manbat_.emplace();
    }
    if (ming_tentacle_) {
        const MingXiaoTentacleState old = *ming_tentacle_;
        ming_tentacle_.emplace();
        ming_tentacle_->mother = old.mother;
        ming_tentacle_->tentacle_id = old.tentacle_id;
        set_value("invincible", "1");
    }
}

void Npc::ming_xiao_body(World& world) {
    if (ming_) {
        set_body(world, ming_->body());
    }
}

std::optional<float> Npc::floor_under(const World& world, const Entity& e, float reach, bool step_out) {
    // Source's "pizza box": the hull's width, no height (CAI_MoveProbe's
    // FloorPoint). Those without an upright hull (rats, the prone) a small one.
    const float half = npc_solid_class(e.classname()) ? npc_hull(e).maxs[0] : 4.0f;
    const formats::Vec3 mins{-half, -half, 0.0f}, maxs{half, half, 0.0f};
    // What NPCs stand on, not each other.
    constexpr std::int32_t mask =
        contents::Solid | contents::Window | contents::Grate | contents::Moveable | contents::MonsterClip;
    const formats::Vec3 p = e.position();
    const formats::Vec3 down{p[0], p[1], p[2] - reach};
    Trace t = world.trace(p, down, mins, maxs, mask, e.id());
    if (t.start_solid && step_out) {
        // In the floor by a hair, or a step: from a step's height up.
        constexpr float kStep = 18.0f;
        t = world.trace({p[0], p[1], p[2] + kStep}, down, mins, maxs, mask, e.id());
    }
    if (t.start_solid || t.all_solid || t.fraction >= 1.0f) {
        return std::nullopt;
    }
    return t.end[2];
}

void Npc::activate(World& world) {
    Entity::activate(world);
    settle(world);
}

void Npc::settle(World& world, bool teleported) {
    // The original (vampire.dll 0x10273ae0, CAI_BaseNPC's start) looks for
    // the floor up to 256 units under an NPC and puts it there, unless its
    // spawnflag 4 is set; then it is let go and falls. 1,446 of the maps'
    // 1,479 npc_V* entities have the flag, so they fall, by however much it is: here
    // they are on the floor from the start, without the fall. One that
    // starts in something solid does not fall (the seated and the lying,
    // in their chairs and beds) and stays where the map has it; one without
    // the flag is looked for a floor from a step higher, as the original does.
    static constexpr std::string_view kNot[] = {"npc_VManBat"}; // It flies.
    if (!npc_character_class(classname()) || parent() != kNoEntity ||
        std::any_of(std::begin(kNot), std::end(kNot), [&](std::string_view n) { return classname() == n; })) {
        return;
    }
    const bool falls = teleported || (spawnflags() & 4) != 0;
    const formats::Vec3 p = position();
    if (const auto floor = floor_under(world, *this, falls ? 4096.0f : 256.0f, !falls); floor && *floor != p[2]) {
        place(world, {p[0], p[1], *floor}, yaw());
    }
}

EntityId Npc::follower_boss(const World& world) const {
    if (!boss_resolved_) {
        boss_resolved_ = true;
        boss_ = resolve_follower_boss(world, id(), value("follower_boss"));
        // A boss is refused to an NPC in a squad (0x102c4580).
        if (boss_ != kNoEntity && !world.squads().squad_of(id()).empty()) {
            boss_ = kNoEntity;
            std::fprintf(stderr,
                         "%s - Followers can not be in squads.  This functionality not implemented.\n",
                         targetname().c_str());
        }
    }
    return boss_;
}

FollowerType Npc::follower_type(const World& world) const {
    const Rules* rules = world.rules();
    return rules ? rules->followers.find(value("follower_type")) : FollowerType{};
}

bool Npc::input(World& world, std::string_view name, std::string_view parameter, EntityId activator, EntityId) {
    // TakeDamage (InputTakeDamage, 0x102c29a0): that many points of plain
    // damage from the activator (the cemetery's shot zombies take 500).
    // ToggleDoorState (the werewolf's, 0x103d99a0): the telescope doors'
    // state, 0 closed, 1 closing, 2 open, 3 opening (anything else 0),
    // for game::Werewolf.
    // SetFollowerBoss (0x102c4430): its boss by name, resolved now; the
    // name is kept whether it names anyone or not. SetFollowerType: its
    // distances by name (an unknown one gives the first type's).
    // (docs/scripting/followers.md.)
    // TeleportToEntity (InputTeleportToEntity, 0x102c24a0): to the first
    // entity of that name, standing and facing as it does (its origin and
    // angles taken over, then relinked); a name that finds nobody does
    // nothing. Nothing else about it changes: it carries on with what it
    // was doing from there. The tutorial moves Jack so, 8 times. A
    // destination over the floor is left to its step physics, under which
    // it falls (teleport_3 is 247 units over the yard); here it is put on
    // the floor at once, as at spawn (OpenBL's: no fall, as settle).
    // MakeInvincible (InputMakeInvincible, 0x102c2a30): m_bInvincible,
    // the "invincible" key, from a boolean parameter (its datadesc entry's
    // FIELD_BOOLEAN: the I/O system turns the text into one, a number not 0
    // true); while it is set, damage is refused (World::hurt_npc).
    if (formats::iequals(name, "MakeInvincible")) {
        set_value("invincible", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        world.touch();
        return true;
    }
    if (formats::iequals(name, "TeleportToEntity")) {
        if (const auto named = world.find_by_name(parameter); !named.empty()) {
            if (const Entity* to = world.entity(named.front()); to && !to->removed()) {
                place(world, to->position(), to->yaw());
                settle(world, true);
            }
        }
        return true;
    }
    // SetScriptedDiscipline ("potence 5"): sim::set_scripted_discipline.
    // The alley fight's Jack takes Potence 5 for his blow, then 0.
    if (formats::iequals(name, "SetScriptedDiscipline")) {
        const auto space = parameter.find(' ');
        if (Character* c = world.character(id()); c && space != std::string_view::npos) {
            set_scripted_discipline(*c, parameter.substr(0, space), std::atoi(std::string(parameter.substr(space + 1)).c_str()));
        }
        return true;
    }
    // SetBloodShieldDiscipline (0x102c32d0): 1 casts Thaumaturgy's Blood
    // Shield on itself, 0 ends it (Gallery Noir's Blood Guardian, as it
    // appears).
    if (formats::iequals(name, "SetBloodShieldDiscipline")) {
        if (std::atoi(std::string(parameter).c_str()) != 0 || formats::iequals(parameter, "true")) {
            world.discipline_hits().cast_on_self(world, "Thaumaturgy_Bloodshield", id());
        } else {
            world.discipline_hits().end_on(world, "Thaumaturgy_Bloodshield", id());
        }
        return true;
    }
    if (formats::iequals(name, "SetFollowerBoss")) {
        set_value("follower_boss", std::string(parameter));
        boss_resolved_ = false;
        (void)follower_boss(world);
        world.touch();
        return true;
    }
    // TweakParam: npc_tweak_param.
    if (formats::iequals(name, "TweakParam")) {
        npc_tweak_param(world, *this, parameter);
        return true;
    }
    if (formats::iequals(name, "SetFollowerType")) {
        set_value("follower_type", std::string(parameter));
        world.touch();
        return true;
    }
    // LookAtEntityEye, LookAtEntityCenter, LookAtEntityOrigin and
    // LookAtEntityDefault (CBaseCombatCharacter, vampire.dll 0x10325940 to
    // 0x10325c10, through SetLookAtEntity, 0x10325cb0): from then on its eyes
    // are on the entity named, not where its own looks take them, until
    // Default, or a name that finds nobody. Eye and Center both set mode 1,
    // the entity's eyes (the original has a mode 2 for its centre, which no
    // input sets); Origin sets 3.
    for (const auto& [input, mode] : {std::pair{"LookAtEntityEye", 1}, std::pair{"LookAtEntityCenter", 1},
                                      std::pair{"LookAtEntityOrigin", 3}, std::pair{"LookAtEntityDefault", 0}}) {
        if (formats::iequals(name, input)) {
            // The name as FindEntityByName has it, the procedural ones too.
            EntityId found = kNoEntity;
            if (mode == 0) {
            } else if (formats::iequals(parameter, "!playercontroller")) {
                found = world.player_controller();
            } else if (formats::iequals(parameter, "!player")) {
                found = world.player() ? world.player()->id() : kNoEntity;
            } else if (formats::iequals(parameter, "!activator")) {
                found = activator;
            } else if (formats::iequals(parameter, "!self") || formats::iequals(parameter, "!caller")) {
                found = id();
            } else if (const auto named = world.find_by_name(parameter); !named.empty()) {
                found = named.front();
            }
            const Entity* at = world.entity(found);
            look_at_ = at && !at->removed() ? found : kNoEntity;
            look_at_mode_ = look_at_ != kNoEntity ? mode : 0;
            world.touch();
            return true;
        }
    }
    // SetInvestigateMode, SetInvestigateModeCombat (vampire.dll 0x102c2ab0,
    // 0x102c2b20): the modes the keys investigate_mode and
    // investigate_mode_combat give (docs/scripting/reactions.md), 0 to 6.
    for (const bool combat : {false, true}) {
        if (formats::iequals(name, combat ? "SetInvestigateModeCombat" : "SetInvestigateMode")) {
            const int mode = std::atoi(std::string(parameter).c_str());
            if (mode < 0 || mode > 6) {
                std::fprintf(stderr, "%s requires integer from %d to %d\n",
                             combat ? "SetInvestigateModeCombat" : "SetInvestigateMode", 0, 6);
            } else {
                set_value(combat ? "investigate_mode_combat" : "investigate_mode", std::to_string(mode));
            }
            return true;
        }
    }
    if (formats::iequals(name, "ToggleDoorState")) {
        set_value("door_state", std::to_string(std::clamp(std::atoi(std::string(parameter).c_str()), 0, 3)));
        return true;
    }
    if (formats::iequals(name, "TakeDamage")) {
        // The werewolf refuses all damage in the original, and OpenBL's takes
        // that of fights, not the map's own. The Unofficial Patch answers
        // each OnDamaged of its with TakeDamage 10: taken, that was another
        // OnDamaged, and one blow of a blade went on until it was dead.
        if (formats::iequals(classname(), "npc_VWerewolf")) {
            return true;
        }
        world.hurt_npc(id(), static_cast<float>(std::atoi(std::string(parameter).c_str())), 0, activator);
        return true;
    }
    // SetZombieAIType (0x103e0e30, a zombie's): the type by name;
    // AttackRandom is one of the three attack types, chosen now.
    if (formats::iequals(name, "SetZombieAIType") && zombie_class(classname())) {
        int type = zombie_ai_from_name(parameter);
        if (type == static_cast<int>(ZombieAi::AttackRandom)) {
            type = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
        }
        set_value("ZombieAIType", std::to_string(type));
        world.touch();
        return true;
    }
    // DisableThink (InputDisableThink, 0x1029f2a0): its think skipped from
    // now on, so it neither acts nor changes what it plays, until 0 lets it
    // go on (the Giovanni crypt's zombies wait so for their doors).
    if (formats::iequals(name, "DisableThink")) {
        set_value("think_disabled", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        world.touch();
        return true;
    }
    // TransformModel (CNPC_VVampireBoss::InputTransformModel, 0x103c75f0):
    // the boss changes into its MorphModel (nothing without one). Its
    // TransformationStart (0x103c60a0) makes a second npc_VVampireBoss of
    // that model where it stands, facing as it does (spawnflags 4), and
    // gives itself render fx 30 and the double 31: for two seconds
    // (0x104ce8bc) the client fades the one out and the other in and
    // changes their skeletons one into the other, as it does the player's
    // war form. Then (think) the boss is given the model, the double fires
    // the boss's OnTransformComplete and goes. A second input while one
    // change lasts is not taken (OpenBL's; the original would start another).
    if (formats::iequals(name, "TransformModel") && formats::iequals(classname(), "npc_VVampireBoss")) {
        if (!morph_model().empty() && transform_start_ < 0) {
            begin_transform(world, "npc_VVampireBoss");
        }
        return true;
    }
    // StartTransformation (CNPC_VSabbatLeader's, 0x103aa3b0): la_bradbury_3's
    // Andrei, as his conversation ends. He hates the player
    // (AddClassRelationship, 0x10332aa0: CLASS_PLAYER, D_HT, priority 10)
    // and starts SCHED_VSABBATLEADER_TRANSFORM_TO_BEAST: untargetable, his
    // ACT_ANDREI_TRANSFORM pose (the program plays it), then his
    // TransformationStart (0x103ab310), which gives him andrei_no_mouth
    // and starts the boss's change into his beast, the double an
    // npc_VSabbatLeader. Two seconds on he is the beast (SET_AS_MONSTER,
    // 0x103c5dac), and the schedule goes on to the fight's
    // SCHED_VSABBATLEADER_RUN_TO_TOP, where game::Andrei takes him
    // (docs/scripting/andrei.md). *OpenBL's:* the
    // original names the mouthless model without ".mdl", which the engine's
    // loader does not find, drawing models/error/missing.mdl instead
    // (docs/ORIGINAL_ISSUES.md); the model meant is used. A second input while the change lasts is not taken.
    if (formats::iequals(name, "StartTransformation") && formats::iequals(classname(), "npc_VSabbatLeader")) {
        set_value("player_reaction", "D_HT 10");
        if (transform_start_ < 0) {
            world.set_model(id(), "models/character/npc/unique/hollywood/andrei/andrei_no_mouth.mdl");
            begin_transform(world, "npc_VSabbatLeader");
        }
        world.touch();
        return true;
    }
    // StartTransformation (CNPC_VMingXiao's, 0x1039a700): ch_temple_4's Ming
    // Xiao, as her conversation ends (logic_switch_mx, 0.5 s on). She hates
    // the player (AddClassRelationship: CLASS_PLAYER, D_HT, priority 10)
    // and starts SCHED_VMING_XIAO_TRANSFORM, which nothing interrupts. Its
    // start (0x1039a750) makes a double of the monster (an npc_VMingXiao,
    // spawnflags 4) where she stands, render fx 31 to her 30, the fade over
    // two seconds, and plays Ming_xiao_transform_emitter and _emitter2 on
    // her (game::MingXiao); her wait over (0x1039aa20), SET_AS_MONSTER gives
    // her the monster's model (docs/scripting/ming_xiao.md#her-change). No
    // pose of her own: she stands as she was. A second input while the
    // change lasts is not taken (OpenBL's, as the others').
    if (formats::iequals(name, "StartTransformation") && formats::iequals(classname(), "npc_VMingXiao")) {
        set_value("player_reaction", "D_HT 10");
        if (transform_start_ < 0) {
            begin_transform(world, "npc_VMingXiao");
        }
        world.touch();
        return true;
    }
    // StartTransformation (CNPC_VHengeyokai's, 0x10383180): Zygaena, as his
    // conversation ends (ch_fishmarket_1's Relay_Combat_Start, which also
    // sets his hatreds). SCHED_VHENGEYOKAI_TRANSFORM_TO_SHARK_MAN, which
    // nothing interrupts: untargetable; its start (0x103831c0) gives him his
    // monster's hull and makes a double of the monster, an npc_VHengeyokai,
    // which he fades into over two seconds; then SET_AS_MONSTER (0x10380939)
    // gives him its model, and game::Hengeyokai takes him
    // (docs/scripting/zygaena.md).
    if (formats::iequals(name, "StartTransformation") && hengeyokai_class(classname())) {
        if (transform_start_ < 0 && !hengeyokai_changed_) {
            hengeyokai_changed_ = true;
            begin_transform(world, "npc_VHengeyokai");
        }
        world.touch();
        return true;
    }
    // StartAttacking (CNPC_VSheriffMan's, 0x103b1470): la_ventruetower_3's
    // Sheriff, as the opening shot ends. He hates the player
    // (AddClassRelationship: CLASS_PLAYER, D_HT, priority 10), his fight is
    // on and the time is that of his last teleport; game::Sheriff takes him
    // (docs/scripting/sheriff.md).
    if (sheriff_ && formats::iequals(name, "StartAttacking")) {
        set_value("player_reaction", "D_HT 10");
        sheriff_->attacking = true;
        sheriff_->last_teleport = world.time();
        world.touch();
        return true;
    }
    // StartTransformation (CNPC_VSheriffMan's, 0x103b15e0):
    // SCHED_VSHERIFFMAN_TRANSFORM_TO_BEAST, the bosses' change into the bat's
    // model (its double an npc_VSheriffMan, his NPCInit's 0x103ae77c); its
    // end fires OnFinishTransformation (think). His ACT_SHERIFF_TAUNT is
    // game::Sheriff's to play.
    if (sheriff_ && formats::iequals(name, "StartTransformation")) {
        if (transform_start_ < 0) {
            begin_transform(world, "npc_VSheriffMan");
        }
        world.touch();
        return true;
    }
    // ManBatStun (0x1038fa50) and ManBatFlyBegin (0x1038fa90, its integer
    // the number of script nodes): game::ManBat starts the schedules.
    if (manbat_ && formats::iequals(name, "ManBatStun")) {
        manbat_->stun = true;
        world.touch();
        return true;
    }
    if (manbat_ && formats::iequals(name, "ManBatFlyBegin")) {
        manbat_->script = std::max(std::atoi(std::string(parameter).c_str()), 0);
        world.touch();
        return true;
    }
    // TriggerCombat (CNPC_VAndreiBlood::InputTriggerCombat, 0x1035dd00):
    // hw_609_1's Andrei begins his fight as his conversation ends. He hates
    // the player (AddClassRelationship: CLASS_PLAYER, D_HT, priority 10),
    // and game::AndreiBlood starts his SCHED_VANDREIBLOOD_WAIT_TO_TELEPORT.
    // Bach's SignalVulnerable, GrenadeEnter and GrenadeExit (docs/scripting/bach.md#his-inputs).
    if (bach_ && bach_->input(name, parameter)) {
        world.touch();
        return true;
    }
    if (formats::iequals(name, "TriggerCombat") && andrei_blood_class(classname())) {
        blood_boss_.activated = true;
        set_value("player_reaction", "D_HT 10");
        world.touch();
        return true;
    }
    // UseInteresting (InputUseInteresting, 0x102c2a70): whether it goes
    // about its interesting places (docs/scripting/interesting_places.md).
    if (formats::iequals(name, "UseInteresting")) {
        set_value("use_interesting", parameter.empty() || parameter == "0" ? "0" : "1");
        world.touch();
        return true;
    }
    // The cutscene camera looks at it (docs/scripting/camera_tracks.md#an-npc-as-the-target;
    // CBaseCombatCharacter::SetAsCameraTarget, 0x103322e0): at the middle of
    // its body or at its head, at once or over the parameter's seconds.
    for (const auto& [input, head, fades] : {std::tuple{"SetBodyAsCameraTarget", false, false},
                                             std::tuple{"SetHeadAsCameraTarget", true, false},
                                             std::tuple{"FadeBodyAsCameraTarget", false, true},
                                             std::tuple{"FadeHeadAsCameraTarget", true, true}}) {
        if (formats::iequals(name, input)) {
            world.look_camera_at(id(), head, fades ? std::strtof(std::string(parameter).c_str(), nullptr) : 0.0f);
            return true;
        }
    }
    // A ghoul croucher's ScriptHide and ScriptUnhide (0x1037c1c0,
    // 0x1037c2f0) hide and show its fire with it; its own are every
    // entity's (Entity::common_input).
    if (croucher_ && croucher_->fire != kNoEntity &&
        (formats::iequals(name, "ScriptHide") || formats::iequals(name, "ScriptUnhide"))) {
        world.fire_input(croucher_->fire, name, "", activator, id());
        return false;
    }
    const bool setup = formats::iequals(name, "SetupPatrolType"), follow = formats::iequals(name, "FollowPatrolPath");
    if (!setup && !follow && !formats::iequals(name, "ClearPatrolPath")) {
        return false;
    }
    if (const Character* c = world.character(id()); c && dead(*c)) {
        return true;
    }
    ++patrol_epoch_;
    if (setup) {
        const PatrolSetup s = parse_patrol_setup(parameter);
        for (const std::string& w : s.warnings) {
            patrol_warnings_.push_back(w);
        }
        if (s.ok) {
            patrol_ = PatrolPath{s.type, s.repeats, s.kind, {}, -1};
        }
    } else if (follow) {
        std::vector<EntityId> points;
        std::size_t at = 0;
        while (at < parameter.size()) {
            const std::size_t end = std::min(parameter.find_first_of(" ,", at), parameter.size());
            if (end > at) {
                const std::string_view group = parameter.substr(at, end - at);
                const EntityId point = find_patrol_point(world, group);
                if (point == kNoEntity) {
                    patrol_warnings_.push_back("Could not find node with id " + std::string(group));
                    return true; // The whole call is dropped.
                }
                points.push_back(point);
            }
            at = end + 1;
        }
        if (!patrol_) {
            patrol_.emplace();
        }
        for (const EntityId point : points) {
            if (patrol_->points.size() < 64) {
                patrol_->points.push_back(point);
            }
        }
        patrol_->begin();
    } else {
        patrol_.reset();
    }
    world.touch();
    return true;
}

void Npc::advance_patrol() {
    if (patrol_ && !patrol_->advance()) {
        patrol_.reset();
    }
}

std::string Npc::morph_model() const {
    if (formats::iequals(classname(), "npc_VSabbatLeader")) {
        return "models/character/monster/Andrei/andrei.mdl";
    }
    if (formats::iequals(classname(), "npc_VMingXiao")) {
        return "models/character/monster/MingXiao/MingXiao.mdl"; // (0x10647058.)
    }
    if (hengeyokai_class(classname())) {
        return "models/character/monster/Hengeyokai/hengeyokai.mdl"; // (0x1063f444.)
    }
    if (sheriff_man_class(classname())) {
        return "models/character/monster/manbat/manbat.mdl"; // (0x10651230.)
    }
    return std::string(value("MorphModel"));
}

void Npc::begin_transform(World& world, std::string_view double_class) {
    const formats::Vec3 at = position();
    formats::BspEntityPairs pairs;
    pairs.emplace_back("classname", std::string(double_class));
    pairs.emplace_back("model", morph_model());
    pairs.emplace_back("origin", std::to_string(at[0]) + " " + std::to_string(at[1]) + " " + std::to_string(at[2]));
    pairs.emplace_back("angles", "0 " + std::to_string(yaw()) + " 0");
    pairs.emplace_back("spawnflags", "4");
    // It only stands there (its schedule: ACT_IDLE, the wait, its removal).
    pairs.emplace_back("think_disabled", "1");
    const EntityId twin = world.create(std::move(pairs));
    world.spawn(twin);
    if (auto* other = dynamic_cast<Npc*>(world.entity(twin))) {
        other->place(world, at, yaw()); // Where the boss is, whatever floor it found.
        other->transform_start_ = world.time();
        other->transform_partner_ = id();
        other->transform_double_ = true;
        transform_start_ = world.time();
        transform_partner_ = twin;
        transform_double_ = false;
        set_next_think(world.time() + kTransformTime);
    }
    world.touch();
}

void Npc::think(World& world) {
    Entity::think(world);
    if (transform_start_ < 0 || transform_double_) {
        return;
    }
    // WaitForTransformation (0x103c63c0) done, two seconds on. The boss's
    // next task (0x103c5dac) sets its model; the double's wait fires its
    // partner's OnTransformComplete (itself the activator) and its next
    // task (0x103c5d83) removes it 0.01 s later (here: at once). Ming
    // Xiao's own wait (0x1039aa20) fires nothing, and her SET_AS_MONSTER
    // marks her changed (m_bHasTransformed). Either wait, as it ends, heals
    // the one waiting whole: CVStatList_t::Set (0x10200be0) of Health (stat
    // 15, the damage taken) to 0 on its sheet.
    const EntityId twin = transform_partner_;
    transform_start_ = -1;
    transform_partner_ = kNoEntity;
    world.set_model(id(), morph_model());
    if (Character* c = world.character(id())) {
        c->set("Health", 0);
    }
    if (formats::iequals(classname(), "npc_VMingXiao")) {
        ming_transformed_ = true;
    } else {
        fire_output(world, "OnTransformComplete", twin);
    }
    // TASK_VSHERIFFMAN_FINISH_TRANSFORM (0x103af0f9): his own output, himself
    // the activator. *OpenBL's:* now; the original's schedule idles 0.1 s first.
    if (sheriff_) {
        fire_output(world, "OnFinishTransformation", id());
    }
    world.remove(twin);
    world.touch();
}

void Npc::make_oblivious(World& world, bool by_task) {
    ++oblivious_;
    world.squads().disconnect(id());
    if (by_task) {
        fire_output(world, "OnIncapacitatedStart", id());
    }
    world.touch();
}

void Npc::make_not_oblivious(World& world, bool by_task) {
    oblivious_ = std::max(oblivious_ - 1, 0);
    world.squads().reconnect(id()); // Whatever the count was (0x1026d179).
    if (by_task) {
        fire_output(world, "OnIncapacitatedEnd", id());
    }
    world.touch();
}

void Npc::corpse_fade(World& world) {
    if (corpse_fade_ >= 0) {
        return;
    }
    corpse_fade_ = world.time();
    // SUB_FadeOut's last think at 10 + 3.6 s (alpha 255 down by 7 a tenth
    // of a second: 37 thinks), SUB_Remove 0.2 s after.
    // (A think, not an input: a hidden body goes too.)
    world.queue_direct_input("!self", "Kill", "", kCorpseFadeDelay + 3.6 + 0.2, kNoEntity, id());
    world.touch();
}

float Npc::alpha(double time) const {
    if (corpse_fade_ < 0 || time < corpse_fade_ + kCorpseFadeDelay) {
        return Entity::alpha(time);
    }
    // Thinks done: one at the start, then one a tenth of a second.
    const int n = static_cast<int>(std::floor((time - corpse_fade_ - kCorpseFadeDelay) / 0.1 + 1e-6)) + 1;
    const int a = n <= 36 ? 255 - 7 * n : 0;
    return static_cast<float>(a) / 255.0f;
}

void Npc::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "settled", "1");
    if (corpse_fade_ >= 0) {
        formats::add_number(out, "corpse_fade", corpse_fade_);
    }
    if (transform_start_ >= 0) {
        formats::add_number(out, "transform_start", transform_start_);
        formats::add_number(out, "transform_partner", transform_partner_);
        formats::add_value(out, "transform_double", transform_double_ ? "1" : "0");
    }
    if (ming_transformed_) {
        formats::add_value(out, "ming_transformed", "1");
    }
    if (hengeyokai_changed_) {
        formats::add_value(out, "hengeyokai_changed", "1");
    }
    if (look_at_mode_ != 0) {
        formats::add_number(out, "look_at", look_at_);
        formats::add_number(out, "look_at_mode", look_at_mode_);
    }
    if (!hated_.empty()) {
        std::string all;
        for (const EntityId other : hated_) {
            all += (all.empty() ? "" : " ") + std::to_string(other);
        }
        formats::add_value(out, "hates", all);
    }
    if (blood_boss_.activated || blood_boss_.dying) {
        formats::add_value(out, "blood_activated", blood_boss_.activated ? "1" : "0");
        formats::add_value(out, "blood_dying", blood_boss_.dying ? "1" : "0");
        formats::add_number(out, "blood_hits", blood_boss_.hits);
    }
    if (ming_) {
        const MingXiaoState& m = *ming_;
        formats::KvNode& b = formats::add_block(out, "ming_xiao");
        const auto list = [](const auto& values) { // As add_number writes each.
            std::string text;
            for (const auto v : values) {
                char number[40];
                std::snprintf(number, sizeof number, "%.17g", static_cast<double>(v));
                text += (text.empty() ? "" : " ") + std::string(number);
            }
            return text;
        };
        // A regrowth not due is -1 (FLT_MAX in the original, which its
        // save and restore, +0x1f8 and +0x1fc, keep as it is).
        std::array<double, kMingTentacles> regrow{}, gestures{};
        for (std::size_t i = 0; i < regrow.size(); ++i) {
            regrow[i] = m.regrow_timers[i] == MingXiaoState::kNever ? -1.0 : m.regrow_timers[i];
            gestures[i] = m.regrow_gestures[i] == MingXiaoState::kNever ? -1.0 : m.regrow_gestures[i];
        }
        formats::add_number(b, "parent", m.parent);
        formats::add_number(b, "tentacle_id", m.tentacle_id);
        formats::add_value(b, "proxy_registered", list(m.proxy_registered));
        formats::add_value(b, "proxies", list(m.proxies));
        formats::add_number(b, "proxy_ready", m.proxy_ready);
        formats::add_value(b, "severed", list(m.severed));
        formats::add_number(b, "spit_timer", m.spit_timer);
        formats::add_value(b, "attack_timers", list(m.attack_timers));
        formats::add_value(b, "hit_points", list(m.hit_points));
        formats::add_value(b, "regrow_timers", list(regrow));
        formats::add_value(b, "regrow_gestures", list(gestures));
        formats::add_number(b, "connected", m.connected);
        formats::add_number(b, "severed_mask", m.severed_mask);
        formats::add_number(b, "last_lost", m.last_lost);
        formats::add_number(b, "ideal_range", m.ideal_range);
        formats::add_number(b, "charge_ready", m.charge_ready);
        formats::add_value(b, "blocked_by_friend", m.blocked_by_friend ? "1" : "0");
        formats::add_number(b, "coordinate_id", m.coordinate_id);
        formats::add_value(b, "played_death_anim", m.played_death_anim ? "1" : "0");
        formats::add_value(b, "dying", m.dying ? "1" : "0");
        formats::add_number(b, "killer", m.killer);
        formats::add_value(b, "blood_boil", m.blood_boil ? "1" : "0");
        formats::add_number(b, "last_hit_group", m.last_hit_group);
        formats::add_number(b, "throw_object", m.throw_object);
        formats::add_number(b, "throwing_tentacle", m.throwing_tentacle);
        formats::add_value(b, "pickup_target", list(m.pickup_target));
        formats::add_value(b, "pickup_forward", list(m.pickup_forward));
        formats::add_number(b, "animlink", m.animlink);
        formats::add_number(b, "throw_mode", m.throw_mode);
        formats::add_number(b, "ignoring", m.ignoring);
        formats::add_number(b, "ignoring_until", m.ignoring_until == MingXiaoState::kNever ? -1.0 : m.ignoring_until);
    }
    if (bach_) {
        bach_->save(formats::add_block(out, "bach"));
    }
    if (sheriff_) {
        sheriff_->save(formats::add_block(out, "sheriff"));
    }
    if (manbat_) {
        manbat_->save(formats::add_block(out, "manbat"));
    }
    if (stone_) {
        formats::add_number(formats::add_block(out, "stone"), "dying", stone_->dying);
    }
    if (ming_tentacle_) {
        formats::KvNode& t = formats::add_block(out, "ming_tentacle");
        const MingXiaoTentacleState& m = *ming_tentacle_;
        formats::add_number(t, "mother", m.mother);
        formats::add_number(t, "tentacle_id", m.tentacle_id);
        formats::add_number(t, "phase", m.phase);
        formats::add_number(t, "phase_expire", m.phase_expire);
        formats::add_number(t, "failed_evade", m.failed_evade);
        formats::add_number(t, "update_evade", m.update_evade);
        formats::add_number(t, "hide_ready", m.hide_ready);
        formats::add_value(t, "scatter_center",
                           std::to_string(m.scatter_center[0]) + " " + std::to_string(m.scatter_center[1]) +
                               " " + std::to_string(m.scatter_center[2]));
        formats::add_value(t, "scatter", m.scatter ? "1" : "0");
        formats::add_value(t, "hit_ground", m.hit_ground ? "1" : "0");
        formats::add_value(t, "played_death_anim", m.played_death_anim ? "1" : "0");
        formats::add_number(t, "hull", static_cast<double>(m.hull));
        formats::add_value(t, "dying", m.dying ? "1" : "0");
        formats::add_number(t, "killer", m.killer);
    }
    if (croucher_) {
        formats::KvNode& c = formats::add_block(out, "croucher");
        formats::add_value(c, "disturbed", croucher_->disturbed ? "1" : "0");
        formats::add_value(c, "exited", croucher_->exited ? "1" : "0");
        formats::add_number(c, "unaware", croucher_->unaware);
        formats::add_number(c, "next_touch_burn", croucher_->next_touch_burn);
        formats::add_value(c, "fire_made", croucher_->fire_made ? "1" : "0");
        formats::add_number(c, "fire", croucher_->fire);
    }
    if (patrol_) {
        formats::KvNode& p = formats::add_block(out, "patrol");
        formats::add_value(p, "type", std::to_string(patrol_->type));
        formats::add_value(p, "repeats", std::to_string(patrol_->repeats));
        formats::add_value(p, "kind", std::to_string(static_cast<int>(patrol_->kind)));
        formats::add_value(p, "index", std::to_string(patrol_->index));
        std::string points;
        for (const EntityId point : patrol_->points) {
            points += (points.empty() ? "" : " ") + std::to_string(point);
        }
        formats::add_value(p, "points", points);
    }
    if (script_ != kNoEntity) {
        formats::add_number(out, "script", script_);
        formats::add_number(out, "script_state", static_cast<int>(script_state_));
    }
    if (!sold_goods_.empty()) {
        std::string all;
        for (const std::string& i : sold_goods_) {
            all += (all.empty() ? "" : " ") + i;
        }
        formats::add_value(out, "sold_goods", all);
    }
}

void Npc::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    boss_resolved_ = false; // Its boss found again by name (Restore).
    transform_start_ = in.find("transform_start") ? formats::number_of(in, "transform_start") : -1;
    corpse_fade_ = in.find("corpse_fade") ? formats::number_of(in, "corpse_fade") : -1;
    transform_partner_ = transform_start_ >= 0 ? static_cast<EntityId>(formats::number_of(in, "transform_partner")) : kNoEntity;
    transform_double_ = formats::value_of(in, "transform_double") == "1";
    ming_transformed_ = formats::value_of(in, "ming_transformed") == "1";
    hengeyokai_changed_ = formats::value_of(in, "hengeyokai_changed") == "1";
    look_at_mode_ = in.find("look_at_mode") ? static_cast<int>(formats::number_of(in, "look_at_mode")) : 0;
    look_at_ = look_at_mode_ != 0 ? static_cast<EntityId>(formats::number_of(in, "look_at")) : kNoEntity;
    freezes_ = 0;
    hated_.clear();
    for (std::string all(formats::value_of(in, "hates")); !all.empty();) {
        const std::size_t end = all.find(' ');
        hated_.push_back(static_cast<EntityId>(std::strtoul(all.c_str(), nullptr, 10)));
        all = end == std::string::npos ? std::string() : all.substr(end + 1);
    }
    // Untouchable is not kept: a game loaded mid-teleport starts his
    // schedule over (game::AndreiBlood).
    blood_boss_ = {};
    blood_boss_.activated = formats::value_of(in, "blood_activated") == "1";
    blood_boss_.dying = formats::value_of(in, "blood_dying") == "1";
    blood_boss_.hits = in.find("blood_hits") ? static_cast<int>(formats::number_of(in, "blood_hits")) : 0;
    // A save from before her state keeps what her spawn gave.
    if (const formats::KvNode* b = formats::block_of(in, "ming_xiao"); b && ming_) {
        MingXiaoState& m = *ming_;
        const auto list = [&](std::string_view key, auto& out) {
            std::istringstream text{std::string(formats::value_of(*b, key))};
            for (auto& v : out) {
                double d = 0;
                if (text >> d) {
                    v = static_cast<std::remove_reference_t<decltype(v)>>(d);
                }
            }
        };
        m.parent = static_cast<EntityId>(formats::number_of(*b, "parent", m.parent));
        m.tentacle_id = static_cast<int>(formats::number_of(*b, "tentacle_id", m.tentacle_id));
        list("proxy_registered", m.proxy_registered);
        list("proxies", m.proxies);
        m.proxy_ready = formats::number_of(*b, "proxy_ready", m.proxy_ready);
        list("severed", m.severed);
        m.spit_timer = formats::number_of(*b, "spit_timer", m.spit_timer);
        list("attack_timers", m.attack_timers);
        list("hit_points", m.hit_points);
        list("regrow_timers", m.regrow_timers);
        list("regrow_gestures", m.regrow_gestures);
        for (double& t : m.regrow_timers) {
            t = t < 0 ? MingXiaoState::kNever : t;
        }
        for (double& t : m.regrow_gestures) {
            t = t < 0 ? MingXiaoState::kNever : t;
        }
        m.connected = static_cast<int>(formats::number_of(*b, "connected", m.connected));
        m.severed_mask = static_cast<std::uint32_t>(formats::number_of(*b, "severed_mask", m.severed_mask));
        m.last_lost = static_cast<int>(formats::number_of(*b, "last_lost", m.last_lost));
        m.ideal_range = static_cast<float>(formats::number_of(*b, "ideal_range", m.ideal_range));
        m.charge_ready = formats::number_of(*b, "charge_ready", m.charge_ready);
        m.blocked_by_friend = formats::value_of(*b, "blocked_by_friend") == "1";
        m.coordinate_id = static_cast<int>(formats::number_of(*b, "coordinate_id", m.coordinate_id));
        m.played_death_anim = formats::value_of(*b, "played_death_anim") == "1";
        m.dying = formats::value_of(*b, "dying") == "1";
        m.killer = static_cast<EntityId>(formats::number_of(*b, "killer", kNoEntity));
        m.blood_boil = formats::value_of(*b, "blood_boil") == "1";
        m.last_hit_group = static_cast<std::int32_t>(formats::number_of(*b, "last_hit_group", 0));
        m.throw_object = static_cast<EntityId>(formats::number_of(*b, "throw_object", kNoEntity));
        m.throwing_tentacle = static_cast<int>(formats::number_of(*b, "throwing_tentacle", 0));
        list("pickup_target", m.pickup_target);
        list("pickup_forward", m.pickup_forward);
        m.animlink = static_cast<EntityId>(formats::number_of(*b, "animlink", kNoEntity));
        m.throw_mode = static_cast<int>(formats::number_of(*b, "throw_mode", MingXiaoState::ThrowNone));
        m.ignoring = static_cast<EntityId>(formats::number_of(*b, "ignoring", kNoEntity));
        m.ignoring_until = formats::number_of(*b, "ignoring_until", 0);
        if (m.ignoring_until < 0) {
            m.ignoring_until = MingXiaoState::kNever;
        }
    }
    if (const formats::KvNode* b = formats::block_of(in, "bach"); b && bach_) {
        bach_->load(*b);
    }
    if (const formats::KvNode* b = formats::block_of(in, "sheriff"); b && sheriff_) {
        sheriff_->load(*b);
    }
    if (const formats::KvNode* b = formats::block_of(in, "manbat"); b && manbat_) {
        manbat_->load(*b);
    }
    if (const formats::KvNode* b = formats::block_of(in, "stone"); b && stone_) {
        stone_->dying = formats::number_of(*b, "dying", 0) != 0;
    }
    if (const formats::KvNode* t = formats::block_of(in, "ming_tentacle"); t && ming_tentacle_) {
        MingXiaoTentacleState& m = *ming_tentacle_;
        m.mother = static_cast<EntityId>(formats::number_of(*t, "mother", kNoEntity));
        m.tentacle_id = static_cast<int>(formats::number_of(*t, "tentacle_id", -1));
        m.phase = static_cast<int>(formats::number_of(*t, "phase", m.phase));
        m.phase_expire = formats::number_of(*t, "phase_expire", m.phase_expire);
        m.failed_evade = formats::number_of(*t, "failed_evade", m.failed_evade);
        m.update_evade = formats::number_of(*t, "update_evade", m.update_evade);
        m.hide_ready = formats::number_of(*t, "hide_ready", m.hide_ready);
        std::istringstream center{std::string(formats::value_of(*t, "scatter_center"))};
        center >> m.scatter_center[0] >> m.scatter_center[1] >> m.scatter_center[2];
        m.scatter = formats::value_of(*t, "scatter") == "1";
        m.hit_ground = formats::value_of(*t, "hit_ground") == "1";
        m.played_death_anim = formats::value_of(*t, "played_death_anim") == "1";
        m.hull = static_cast<std::size_t>(formats::number_of(*t, "hull", 0));
        m.dying = formats::value_of(*t, "dying") == "1";
        m.killer = static_cast<EntityId>(formats::number_of(*t, "killer", kNoEntity));
        m.take_hit = false;
    }
    // A save from before the crouchers keeps what the map and its spawn gave.
    if (const formats::KvNode* c = formats::block_of(in, "croucher"); c && croucher_) {
        croucher_->disturbed = formats::value_of(*c, "disturbed") == "1";
        croucher_->exited = formats::value_of(*c, "exited") == "1";
        croucher_->unaware = static_cast<int>(formats::number_of(*c, "unaware"));
        croucher_->next_touch_burn = formats::number_of(*c, "next_touch_burn");
        croucher_->fire_made = formats::value_of(*c, "fire_made") == "1";
        croucher_->fire =
            croucher_->fire_made ? static_cast<EntityId>(formats::number_of(*c, "fire")) : kNoEntity;
        croucher_->next_think = 0;
    }
    // A save from before NPCs were stood on the floor has those that never
    // moved up where the map has them.
    if (formats::value_of(in, "settled").empty() && position() == origin()) {
        settle(world);
    }
    patrol_.reset();
    if (const formats::KvNode* p = formats::block_of(in, "patrol")) {
        PatrolPath path;
        path.type = static_cast<int>(formats::number_of(*p, "type"));
        path.repeats = static_cast<int>(formats::number_of(*p, "repeats"));
        path.kind = static_cast<PatrolKind>(static_cast<int>(formats::number_of(*p, "kind")));
        path.index = static_cast<int>(formats::number_of(*p, "index"));
        const std::string points(formats::value_of(*p, "points"));
        std::size_t at = 0;
        while (at < points.size()) {
            const std::size_t sp = std::min(points.find(' ', at), points.size());
            if (sp > at) {
                path.points.push_back(static_cast<EntityId>(std::strtoul(points.substr(at, sp - at).c_str(), nullptr, 10)));
            }
            at = sp + 1;
        }
        patrol_ = std::move(path);
    }
    // Not kept: whoever holds it oblivious and is kept holds it again
    // (Entity::loaded), the game's holds are gone with their hits.
    oblivious_ = 0;
    script_ = kNoEntity;
    script_state_ = ScriptState::None;
    ++script_epoch_;
    if (in.find("script")) {
        script_ = static_cast<EntityId>(formats::number_of(in, "script"));
        script_state_ = static_cast<ScriptState>(static_cast<int>(formats::number_of(in, "script_state")));
    }
    const auto words = [](const std::string& all) {
        std::vector<std::string> out;
        std::size_t at = 0;
        while (at < all.size()) {
            const std::size_t sp = std::min(all.find(' ', at), all.size());
            if (sp > at) {
                out.push_back(all.substr(at, sp - at));
            }
            at = sp + 1;
        }
        return out;
    };
    sold_goods_.clear();
    if (const formats::KvNode* n = in.find("sold_goods")) {
        sold_goods_ = words(n->value);
    }
}

bool andrei_blood_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VAndreiBlood");
}

bool tzimisce_runner_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VTzimisceRunner");
}

bool hengeyokai_class(std::string_view classname) { return formats::iequals(classname, "npc_VHengeyokai"); }

bool gargoyle_class(std::string_view classname) { return formats::iequals(classname, "npc_VGargoyle"); }

void Npc::set_hates(EntityId other, bool hate) {
    std::erase(hated_, other);
    if (hate && other != id()) {
        hated_.push_back(other);
    }
}

bool tzimisce_creation_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VTzimisce");
}

bool tzimisce_headclaw_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VTzimisceHeadClaw");
}

void Npc::notify_small(World& world) {
    if (!tzimisce_runner_class(classname())) {
        return;
    }
    set_value("small_hull", "1");
    small_at_ = world.time();
}

void Npc::notify_normal(World& world) {
    if (!tzimisce_runner_class(classname()) || world.time() == small_at_) {
        return;
    }
    set_value("small_hull", "0");
    // Its normal hull where the small one rested low in a pipe's curved
    // floor would stand in the pipe's sides: it is set on the floor the
    // normal one rests on, up to a step higher. OpenBL's: the original sets
    // the size where it stands (SetHullSizeNormal, 0x10273070) and leaves
    // the rest to its movement.
    constexpr std::int32_t mask =
        contents::Solid | contents::Window | contents::Grate | contents::Moveable | contents::MonsterClip;
    const NpcHull hull = npc_hull(*this);
    const formats::Vec3 p = position();
    if (!world.trace(p, p, hull.mins, hull.maxs, mask, id()).start_solid) {
        return;
    }
    const Trace t = world.trace({p[0], p[1], p[2] + 18.0f}, p, hull.mins, hull.maxs, mask, id());
    if (!t.start_solid && t.fraction < 1.0f) {
        place(world, t.end, yaw());
    }
}

EntityId picker_entity(World& world, const formats::Vec3& eye, const formats::Vec3& forward, EntityId ignore) {
    const formats::Vec3 end{eye[0] + forward[0] * 16384.0f, eye[1] + forward[1] * 16384.0f,
                            eye[2] + forward[2] * 16384.0f};
    const Trace t = world.trace(eye, end, {0, 0, 0}, {0, 0, 0},
                                contents::Solid | contents::Moveable | contents::Window | contents::Monster |
                                    contents::Grate,
                                ignore);
    if (t.fraction < 1.0f && t.entity >= 0 && world.entity(static_cast<EntityId>(t.entity))) {
        return static_cast<EntityId>(t.entity);
    }
    float best = 0.95f;
    EntityId found = kNoEntity;
    for (EntityId id = 0; id < static_cast<EntityId>(world.entity_count()); ++id) {
        const Entity* e = world.entity(id);
        if (!e || id == ignore || e->removed() || e->hidden() || e->value("model").empty()) {
            continue;
        }
        const formats::Vec3 at = e->position();
        const formats::Vec3 to{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float d = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
        if (d <= 0.0f) {
            continue;
        }
        const float dot = (to[0] * forward[0] + to[1] * forward[1] + to[2] * forward[2]) / d;
        if (dot > best) {
            best = dot;
            found = id;
        }
    }
    return found;
}

bool npc_frozen(const Entity& e) {
    return e.value("npc_frozen") == "1";
}

bool npc_toggle_freeze(World& world, EntityId id) {
    Entity* e = world.entity(id);
    if (!e || e->removed() || !npc_character_class(e->classname())) {
        return false;
    }
    // Frozen: COND_NPC_FREEZE, no movement, m_flPlaybackRate 0, its
    // velocity none. Unfrozen: COND_NPC_UNFREEZE, stepping again, its
    // activity reset, the rate 1.
    const bool freeze = !npc_frozen(*e);
    e->set_value("npc_frozen", freeze ? "1" : "0");
    e->set_value("playbackrate", freeze ? "0" : "1");
    world.touch();
    return true;
}

bool ghoul_croucher_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VGhoulCroucher");
}

namespace {

// Alive, shown and thinking.
bool thinking_npc(World& world, EntityId id) {
    const Entity* e = world.entity(id);
    if (!e || e->removed() || e->hidden() || e->think_disabled() || !npc_character_class(e->classname())) {
        return false;
    }
    const Character* c = world.character(id);
    return c && !dead(*c);
}

// BurnPlayer (0x1037c090): `damage` points of DMG_BURN from the croucher.
// (It also sets each of the player's hitboxes alight for 5 seconds,
// BurnHitbox, 0x1032f770: fire OpenBL does not draw.)
void burn_player(World& world, EntityId croucher, float damage) {
    if (Player* p = world.player()) {
        p->hurt_unsoaked(world, damage, damage_bits::Burn, croucher);
    }
}

} // namespace

void Npc::disturb(World& world, EntityId activator) {
    if (!croucher_ || croucher_->disturbed) {
        return;
    }
    croucher_->disturbed = true;
    croucher_->exited = false;
    const bool by_player = world.player() && activator == world.player()->id();
    fire_output(world, by_player ? "OnDisturbedByPlayer" : "OnDisturbed", activator);
    world.touch();
}

void Npc::croucher_exited(World& world) {
    if (croucher_ && !croucher_->exited) {
        croucher_->exited = true;
        world.touch();
    }
}

void Npc::start_touch(World& world, EntityId other) {
    if (!croucher_) {
        return;
    }
    const Player* p = world.player();
    const bool player = p && other == p->id();
    if (!player && !thinking_npc(world, other)) {
        return;
    }
    disturb(world, other);
    if (croucher_->burning && player && world.time() > croucher_->next_touch_burn) {
        croucher_->next_touch_burn = world.time() + 5.0;
        burn_player(world, id(), 5.0f);
    }
}

void Npc::victim_hit_by_me(World& world, EntityId victim) {
    if (croucher_ && croucher_->burning && world.player() && victim == world.player()->id()) {
        burn_player(world, id(), 10.0f);
    }
}

bool Npc::enter_grapple(World& world, EntityId partner) {
    if (croucher_ && croucher_->burning && world.player() && partner == world.player()->id()) {
        burn_player(world, id(), 10.0f);
        return false;
    }
    // EnterGrappleState (0x1026cdc0). (The base first applies the damage
    // records it holds for the grapple, +0x65b4: not read.)
    fire_output(world, "OnGrappleBegin", partner);
    return true;
}

void Npc::croucher_think(World& world) {
    if (!croucher_ || world.time() < croucher_->next_think) {
        return;
    }
    croucher_->next_think = world.time() + 0.1;
    Croucher& c = *croucher_;
    if (c.burning && !c.fire_made) {
        // Its NPCInit's fire (CreateParticle, 0x100fbc90, at the world's
        // origin, then attached to its body's bones: attach type Tree),
        // hidden while it is. Made at its first think, not as it spawns,
        // so that the entities made while playing keep their places in
        // the saves made before.
        c.fire_made = true;
        const EntityId fire = world.create({{"classname", "env_particle"},
                                            {"particle_definition", "la_malkavian_4_ghoul_body_fire_emitter"},
                                            {"origin", "0 0 0"},
                                            {"angles", "0 0 0"},
                                            {"active", "0"},
                                            {"attach_type", "1"}});
        world.spawn(fire);
        world.fire_input(fire, "SetParent", "!activator", id(), id());
        world.fire_input(fire, "TurnOn", "", id(), id());
        if (hidden()) {
            world.fire_input(fire, "ScriptHide", "", id(), id());
        }
        croucher_->fire = fire;
    }
    // Its NPCThink (0x1037b3f0): the fire's rate by the player's distance
    // (m_flPlayerDist, 20000 without a player): whole within 200 units,
    // down to a tenth at 600 and beyond (SetRateScale, 0x100fb980).
    const auto* fire = croucher_->fire != kNoEntity
                           ? dynamic_cast<const EnvParticle*>(world.entity(croucher_->fire))
                           : nullptr;
    if (!croucher_->burning || !fire || fire->removed()) {
        return;
    }
    float distance = 20000.0f;
    if (const Player* p = world.player()) {
        const formats::Vec3 a = position(), b = p->feet();
        distance = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
                             (a[2] - b[2]) * (a[2] - b[2]));
    }
    const float rate = std::max(1.0f - std::clamp((distance - 200.0f) / 400.0f, 0.0f, 1.0f), 0.1f);
    if (rate != fire->rate_scale()) {
        char text[32];
        std::snprintf(text, sizeof text, "%.9g", rate);
        world.call_input(croucher_->fire, "SetRateScale", text, id(), id()); // A call, hidden or not.
    }
}

void advance_ghoul_crouchers(World& world) {
    // SquadNewEnemy, for each enemy new to a squad: its listed members in
    // their order.
    for (const Squads::News& news : world.squads().news()) {
        for (const EntityId member : world.squads().listed(news.squad)) {
            auto* npc = dynamic_cast<Npc*>(world.entity(member));
            if (npc && npc->unaware() && thinking_npc(world, member)) {
                npc->disturb(world, member);
            }
        }
    }
    // (By index: its fire is an entity made in the loop.)
    const std::vector<EntityId>& npcs = world.ids_of<Npc>();
    for (std::size_t i = 0; i < npcs.size(); ++i) {
        auto* npc = static_cast<Npc*>(world.entity(npcs[i]));
        if (npc->ghoul_croucher() && !npc->removed() && !npc->think_disabled()) {
            npc->croucher_think(world);
        }
    }
}

void npc_tweak_param(World& world, Entity& npc, std::string_view parameter) {
    std::vector<std::string> words;
    std::string word;
    for (const char ch : parameter.substr(0, 255)) {
        if (ch == ' ' || ch == ',') {
            if (!word.empty()) {
                words.push_back(std::exchange(word, {}));
            }
        } else {
            word += ch;
        }
    }
    if (!word.empty()) {
        words.push_back(std::move(word));
    }
    if (words.size() < 2) {
        std::fprintf(stderr,
                     "ERROR: %s - Argument to ProcessTweakParam(%s) is in the wrong format.\nShould be "
                     "'Param Value'\n",
                     npc.targetname().c_str(), std::string(parameter).c_str());
        return;
    }
    // GetDebugName: its targetname, else its class.
    const std::string debug_name = npc.targetname().empty() ? npc.classname() : npc.targetname();
    if (formats::iequals(words[0], "SQUAD")) {
        world.squads().join(npc.id(), words[1]);
        npc.set_value("squadname", words[1]);
        world.touch();
    } else if (formats::iequals(words[0], "VISION") || formats::iequals(words[0], "HEARING")) {
        // Kept as given, a negative one too (-1: the tables'), with the
        // original's complaint (0x1029aafb, 0x1029ab6c).
        const bool vision = formats::iequals(words[0], "VISION");
        const float value = static_cast<float>(std::atof(words[1].c_str()));
        if (value < 0 && value != -1.0f) {
            std::fprintf(
                stderr,
                vision ? "ProcessTweakParam:  %s - You specified a negative VISION parameter.  NPCs are "
                         "not allowed to view their inner-selves.\n"
                       : "ProcessTweakParam:  %s - You specified a negative HEARING parameter.  Inside "
                         "of your ears there are drums.\n",
                debug_name.c_str());
        }
        char text[32];
        std::snprintf(text, sizeof text, "%.9g", value);
        npc.set_value(vision ? "vision" : "hearing", text);
        world.perception().forget_senses(npc.id());
        world.touch();
    } else if (formats::iequals(words[0], "NPCPERCEPTION")) {
        // 1 to 10, held there with a complaint (0x1029aa6e).
        int perception = std::atoi(words[1].c_str());
        if (perception < 1 || perception > 10) {
            std::fprintf(
                stderr,
                "ProcessTweakParam:  %s - You specified an invalid NPCPERCEPTION parameter (%d).  Must "
                "be between 1 and %d\n",
                debug_name.c_str(), perception, 10);
            perception = std::clamp(perception, 1, 10);
        }
        npc.set_value("npc_perception", std::to_string(perception));
        world.perception().forget_senses(npc.id());
        world.touch();
    } else if (formats::iequals(words[0], "IPGROUPS") || formats::iequals(words[0], "HINTGROUPS") ||
               formats::iequals(words[0], "TPMOVETIMER") || formats::iequals(words[0], "IGNOREATTACK") ||
               formats::iequals(words[0], "NOALERTSTATE")) {
        std::fprintf(stderr, "TweakParam %s %s on %s: not built\n", words[0].c_str(), words[1].c_str(),
                     debug_name.c_str());
    }
}

} // namespace openbl::sim
