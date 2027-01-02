#include "openbl/game/bach.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
// What stops sight (CAI_Senses' FVisible: his ten lines use its mask).
constexpr std::int32_t kSight = 0x2804091;
constexpr const char* kRifle = "item_w_rem_m_700_bach";
constexpr const char* kKatana = "item_w_katana";
constexpr const char* kHolyLight = "item_d_holy_light";
constexpr const char* kGrenade = "item_w_grenade_frag";
constexpr int kChanVoice = 2;
// Hinttypes (FValidateHintType: 17000 to 17005): the teleport nodes', then
// the two run nodes'.
constexpr int kTeleportHint = 17000;
constexpr int kRunHint1 = 17004, kRunHint2 = 17005;
constexpr float kRunReach = 16.0f; // OpenBL's: how near his run node counts as there.

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !(c && sim::dead(*c));
}

// The node of a hinttype nearest `at` within `reach` (FindHint).
std::optional<formats::Vec3> hint_node(const sim::World& world, int hinttype, const formats::Vec3& at, float reach) {
    std::optional<formats::Vec3> best;
    float best_d = reach;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || !e->classname().starts_with("info_node") ||
            static_cast<int>(e->number("hinttype", -1.0f)) != hinttype) {
            continue;
        }
        if (const float d = distance(e->origin(), at); d <= best_d) {
            best_d = d;
            best = e->origin();
        }
    }
    return best;
}

// Whether `to` is in the PVS of `from` (no visibility data: all of it is).
bool in_pvs(const sim::World& world, const formats::Vec3& from, const formats::Vec3& to) {
    const formats::BspFile& bsp = world.bsp();
    if (bsp.visibility.clusters <= 0 || bsp.leafs.empty()) {
        return true;
    }
    const std::int32_t mine = bsp.leafs[bsp.leaf_at(from)].cluster;
    const std::int32_t its = bsp.leafs[bsp.leaf_at(to)].cluster;
    if (mine < 0 || its < 0) {
        return true;
    }
    const std::vector<std::uint8_t> bits = bsp.visibility.decompress(mine);
    return static_cast<std::size_t>(its >> 3) < bits.size() &&
           ((bits[static_cast<std::size_t>(its >> 3)] >> (its & 7)) & 1) != 0;
}

formats::Vec3 angles_of(const sim::Entity& e) {
    formats::Vec3 a{0, 0, 0};
    std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
    return a;
}

// The suffix of his weapon's activities.
const char* suffix_of(std::string_view item) {
    if (formats::iequals(item, kKatana)) {
        return "KATANA";
    }
    if (formats::iequals(item, kHolyLight)) {
        return "HOLY_LIGHT";
    }
    return "REM700";
}

} // namespace

float Bach::holy_light_reach(int teleport_state) {
    static constexpr float kReach[4] = {768.0f, 768.0f, 384.0f, 384.0f};
    return kReach[std::clamp(teleport_state, 0, 3)];
}

float Bach::skip_time(int teleport_state) {
    static constexpr float kSkip[4] = {1.3f, 1.0f, 1.2f, 1.2f};
    return kSkip[std::clamp(teleport_state, 0, 3)];
}

void Bach::reset() {
    looked_ = false;
    id_ = sim::kNoEntity;
    engaged_ = false;
    katana_ = false;
    next_think_ = 0;
    cond_ = {};
    phase_ = Phase::None;
    phase_end_ = 0;
    wait_finished_ = 0;
    last_weapon_.clear();
    run_to_.reset();
    walk_ = {};
    grenades_.clear();
    holy_light_until_ = 0;
    holy_active_ = holy_pull_ = false;
    rearmed_.clear();
    blows_.clear();
    log_.clear();
    bursts_.clear();
}

void Bach::find(sim::World& world) {
    // The Unofficial Patch has two of him, and after the talk hides the one
    // for the other: it is the one who is there.
    const auto there = [&](sim::EntityId id) {
        const auto* npc = id == sim::kNoEntity ? nullptr : dynamic_cast<const sim::Npc*>(world.entity(id));
        return npc && !npc->removed() && !npc->hidden() && npc->bach();
    };
    if (!there(id_)) {
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            if (there(id)) {
                id_ = id;
                engaged_ = false;
                phase_ = Phase::None;
                last_weapon_.clear();
                run_to_.reset();
                break;
            }
        }
    }
    if (looked_) {
        return;
    }
    looked_ = true;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        // A loaded game's grenades still flying (created while playing:
        // their fuse is on them).
        if (const sim::Entity* e = world.entity(id);
            e && !e->removed() && formats::iequals(e->targetname(), "openbl_bach_grenade")) {
            grenades_.push_back({id, e->number("openbl_fuse", 0.0f)});
        }
    }
}

bool Bach::busy(sim::EntityId id) const {
    return id != sim::kNoEntity && id == id_ && (phase_ != Phase::None || !katana_);
}

bool Bach::rooted(const sim::World& world, sim::EntityId id) const {
    if (id == sim::kNoEntity || id != id_) {
        return false;
    }
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    return npc && npc->bach() && !npc->bach()->can_move;
}

std::string Bach::held(const sim::World& world) const {
    const sim::Entity* e = world.entity(id_);
    return e ? std::string(e->value("additionalequipment")) : std::string();
}

bool Bach::wield(sim::World& world, NpcCombat& combat, std::string_view item) {
    sim::Entity* e = world.entity(id_);
    if (!e || formats::iequals(e->value("additionalequipment"), item)) {
        return false;
    }
    // Weapon_Switch: the weapon he carries put in his hand, the one there
    // carried. The holy light is a weapon given him (TASK_VBACH_HOLY_LIGHT_
    // WIELD) and taken away after its flash.
    const std::string now(e->value("additionalequipment"));
    if (formats::iequals(e->value("alternateequipment"), item)) {
        e->set_value("alternateequipment", formats::iequals(now, kHolyLight) ? std::string() : now);
    }
    e->set_value("additionalequipment", std::string(item));
    // The holy light is no weapon the fights know: made anew for it he had
    // no fight, and a blow meanwhile frightened him. He keeps the one he has.
    if (!formats::iequals(item, kHolyLight)) {
        combat.rearm(world, id_);
    }
    rearmed_.push_back(id_);
    katana_ = formats::iequals(item, kKatana);
    return true;
}

void Bach::voice(sim::World& world, const char* sound) {
    world.play_on_channel(id_, kChanVoice, sound, kCampVolume, kCampLevel);
}

void Bach::raise_shield(sim::World& world, sim::BachState& s, double now, float lasts) {
    if (sim::Character* c = world.character(id_)) {
        sim::set_scripted_discipline(*c, "shield_of_faith", 5);
    }
    s.shield_active = true;
    s.shield_time = now + lasts;
    voice(world, "Character/Boss/Bach/bach_shield.wav");
    say("raises his shield");
}

void Bach::update(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, float time, float dt,
                  std::mt19937& rng) {
    if (const sim::Entity* e = id_ == sim::kNoEntity ? nullptr : world.entity(id_);
        !looked_ || (e && (e->hidden() || e->removed()))) {
        find(world);
    }
    grenades(world);
    // The holy light on the player's screen (client.dll 0x1019231d–
    // 0x1019247e): begun, a white fade in over 0.5 s and one out to its end
    // (crossing, the screen never under 2/3 white, wholly white at the
    // end); over, one in over 0.75 s.
    {
        const double now = world.time();
        const bool blinded = now < holy_light_until_ && !player.dead();
        using Fade = sim::World::Fade;
        if (blinded && !holy_active_) {
            holy_active_ = true;
            holy_pull_ = true;
            world.screen_fade(Fade{Fade::Kind::In, {1, 1, 1}, 1.0f, 0.5f, 0.0f});
            world.screen_fade(Fade{Fade::Kind::Out, {1, 1, 1}, 1.0f, static_cast<float>(holy_light_until_ - now), 0.0f});
        } else if (!blinded && holy_active_) {
            holy_active_ = false;
            world.screen_fade(Fade{Fade::Kind::In, {1, 1, 1}, 1.0f, 0.75f, 0.0f});
        }
    }
    auto* npc = id_ == sim::kNoEntity ? nullptr : dynamic_cast<sim::Npc*>(world.entity(id_));
    if (!npc || !npc->bach() || !alive(world, id_)) {
        phase_ = Phase::None;
        return;
    }
    sim::BachState& s = *npc->bach();
    const double now = world.time();
    katana_ = formats::iequals(npc->value("additionalequipment"), kKatana);
    // RunAI (0x10363b60): his shield runs out; before his fight he drops
    // his enemy every think.
    if (s.shield_active && now > s.shield_time) {
        if (sim::Character* c = world.character(id_)) {
            sim::set_scripted_discipline(*c, "shield_of_faith", 0);
        }
        s.shield_active = false;
        say("lowers his shield");
    }
    if (!s.can_fight || player.dead()) {
        combat.forget(id_);
        engaged_ = false;
        if (phase_ != Phase::None) {
            phase_ = Phase::None;
            actions.stop(world, id_);
        }
        return;
    }
    if (time >= next_think_) {
        next_think_ = time + kThink;
        gather(world, actions, combat, player, s, time);
    }
    if (!engaged_) {
        return;
    }
    // SCHED_VBACH_RANGE_ATTACK1's interrupts: MELEE_RANGE, HOLY_LIGHT (and
    // ENEMY_DEAD: the player dead ends his fight above).
    if ((phase_ == Phase::Aim || phase_ == Phase::AfterShot) && (cond_.melee_range || cond_.holy_light)) {
        phase_ = Phase::None;
    }
    if (phase_ != Phase::None) {
        run(world, actions, combat, player, s, time, dt, rng);
        return;
    }
    // With the katana the melee is combat's, which asks choose() at the end
    // of each of its schedules; when it is not fighting him (the player
    // unseen), his own conditions are looked at here.
    if (katana_ && combat.fighting(id_)) {
        return;
    }
    if (!katana_ || cond_.holy_light || cond_.ranged_range) {
        select(world, actions, combat, player, s, time, dt, rng);
    }
}

bool Bach::choose(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::EntityId id, float time) {
    if (id == sim::kNoEntity || id != id_ || phase_ != Phase::None || !engaged_) {
        return false;
    }
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id_));
    sim::Player* player = world.player();
    if (!npc || !npc->bach() || !player) {
        return false;
    }
    std::mt19937 rng(0);
    return select(world, actions, combat, *player, *npc->bach(), time, 0.0f, rng);
}

void Bach::gather(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                  float time) {
    const sim::Entity& e = *world.entity(id_);
    const double now = world.time();
    const formats::Vec3 feet = player.feet();
    cond_ = {};
    // COND_SEE_ENEMY: the player hated (his OnDialogEnd's SetRelationship)
    // and seen (his vision, raised by the same output's TweakParam).
    const sim::Awareness* a = world.perception().awareness(id_);
    cond_.sees = a && a->sees && combat.hates_player(world, id_);
    if (cond_.sees && !engaged_) {
        engaged_ = true;
        // In combat from here on, whichever weapon he holds: the fights'
        // loop passes by one busy with his own moves and never saw it (his
        // bar and the music waited for the first blow).
        combat.provoke(world, id_);
        say("sees the player");
    }
    // His camper look (vt+0x324 ten times, the sight mask): lines from his
    // eyes to ten heights of the player (OpenBL's points: the original's
    // are its own).
    const formats::Vec3 eye = sim::npc_eye(world, e);
    const float height = std::max(player.eye()[2] - feet[2], 16.0f);
    for (int k = 0; k < kSightTraces && !cond_.visible; ++k) {
        const formats::Vec3 to{feet[0], feet[1], feet[2] + height * (static_cast<float>(k) + 0.5f) / kSightTraces};
        const sim::Trace t = world.trace(eye, to, {0, 0, 0}, {0, 0, 0}, kSight, id_);
        cond_.visible = t.fraction >= 1.0f || t.entity == static_cast<std::int32_t>(player.id());
    }
    if (engaged_) {
        camper(world, actions, combat, player, s, time);
    }
    // GatherAttackConditions (0x10363db0), with the player in sight. Hurt
    // (COND_LIGHT_DAMAGE, COND_HEAVY_DAMAGE): the holy light if near enough
    // and due, else the shield if due. Then the weapon's range, past the
    // pause after a switch.
    if (cond_.sees) {
        const float d = distance(e.position(), feet);
        if (s.hurt) {
            if (d < holy_light_reach(s.teleport_state) && now > s.next_holy_light) {
                cond_.holy_light = true;
            } else if (now > s.next_shield) {
                s.next_shield = now + kShieldPause;
                raise_shield(world, s, now, kShieldTime);
            }
        }
        if (now > s.next_weapon_switch) {
            (d < kMeleeRange ? cond_.melee_range : cond_.ranged_range) = true;
        }
    }
    s.hurt = false;
}

void Bach::camper(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                  float time) {
    // GatherConditions' tail (0x10365a90; docs/scripting/bach.md#campers).
    (void)combat;
    const double now = world.time();
    const formats::Vec3 at = player.feet();
    if (cond_.visible) {
        // Seen again after hiding: a camper is shot at once (SetSchedule
        // SCHED_VBACH_RANGE_ATTACK1, whose wait is then 0.15 s).
        if (s.was_occluded) {
            s.was_occluded = false;
            if (s.camper && !katana_ && phase_ != Phase::Teleport && phase_ != Phase::HolyWield) {
                say("sees the camper again");
                begin_aim(world, actions, player, s, time);
            }
        }
        return;
    }
    bool fresh = false; // A camper now that was not.
    const auto mark = [&] {
        fresh = fresh || !s.camper;
        s.camper = true;
    };
    const auto keep_place = [&] {
        s.last_occlude = at;
        s.occlude_enter = now;
    };
    if (!s.was_occluded) {
        // Hidden: the same hiding place as the last (|dx| times |dy| under
        // 20000) a second time running makes a camper.
        s.was_occluded = true;
        s.occlude_enter = now;
        if (std::abs(at[0] - s.last_occlude[0]) * std::abs(at[1] - s.last_occlude[1]) < kCamperArea) {
            if (++s.reused_occlude >= kCamperReuses) {
                mark();
            }
        } else {
            s.reused_occlude = 0;
        }
        s.last_occlude = at;
    } else if (now - s.occlude_enter > kCamperStay) {
        // Hidden over 4 s, moved under 200 units along either axis.
        if (std::max(std::abs(at[0] - s.last_occlude[0]), std::abs(at[1] - s.last_occlude[1])) < kCamperMove) {
            mark();
        }
        keep_place();
    }
    // Zones 7 and 10 make a camper every think, hidden; "new" each time,
    // so his line is said again each think (the engine lets the same
    // sound go on: it plays over and over while the player stays).
    if (s.grenade_zone == 7 || s.grenade_zone == 10) {
        s.camper = true;
        fresh = true;
        keep_place();
    }
    bool zone_ok = true;
    if (s.camper && s.grenade_zone != 0 && s.starting_position) {
        // On his perch: a grenade at the zone's spawn point.
        switch (s.grenade_zone) {
        case 5: throw_grenade(world, s, "grenade_spawn_5", 300.0f); break;
        case 6: throw_grenade(world, s, "grenade_spawn_6", 80.0f); break;
        case 7: throw_grenade(world, s, "grenade_spawn_7", -26.0f); break;
        case 9: throw_grenade(world, s, "grenade_spawn_9", 85.0f); break;
        case 10: throw_grenade(world, s, "grenade_spawn_10", -26.0f); break;
        default: break; // 8 (only off his perch), others.
        }
    } else if (s.camper && s.grenade_zone != 0 && !s.starting_position && s.teleport_state == 0) {
        // Off it, after a full round of teleports: zone 8's spawn point,
        // which sp_soc_4 lacks (no grenade).
        if (s.grenade_zone == 8) {
            throw_grenade(world, s, "grenade_spawn_8", 15.0f);
        }
    } else {
        zone_ok = false;
    }
    if (fresh) {
        voice(world, zone_ok ? "Character/Boss/Bach/bach_grenade.wav" : "Character/Boss/Bach/bach_camp_warn.wav");
    }
}

void Bach::throw_grenade(sim::World& world, sim::BachState& s, std::string_view spawn, float speed) {
    // 0x10365860: one each 5 s at most, from the named point along its
    // facing at `speed`, going off 3 s on.
    const double now = world.time();
    if (now - s.last_grenade < kGrenadePause) {
        return;
    }
    const std::vector<sim::EntityId> found = world.find_by_name(spawn);
    const sim::Entity* point = found.empty() ? nullptr : world.entity(found.front());
    if (!point) {
        return;
    }
    s.last_grenade = now;
    const sim::Rules* rules = world.rules();
    if (!rules) {
        return;
    }
    const auto item = rules->item_defs.find(kGrenade);
    if (item == rules->item_defs.end() || item->second.world_model.empty()) {
        return;
    }
    const formats::Vec3 at = point->origin();
    const formats::Vec3 angles = angles_of(*point);
    char origin_text[96], angles_text[96], fuse_text[48];
    std::snprintf(origin_text, sizeof origin_text, "%g %g %g", at[0], at[1], at[2]);
    std::snprintf(angles_text, sizeof angles_text, "%g %g %g", angles[0], angles[1], angles[2]);
    const float fuse = static_cast<float>(now) + kGrenadeFuse;
    std::snprintf(fuse_text, sizeof fuse_text, "%.9g", fuse);
    // Live, it takes damage with 1 health (m_takedamage 2, m_iHealth 1):
    // shot, it is gone without going off (CBaseEntity's OnTakeDamage and
    // Event_Killed).
    const sim::EntityId g = world.create({{"classname", "prop_physics"},
                                          {"targetname", "openbl_bach_grenade"},
                                          {"health", "1"},
                                          {"model", item->second.world_model},
                                          {"origin", origin_text},
                                          {"angles", angles_text},
                                          {"openbl_fuse", fuse_text}});
    world.spawn(g);
    if (!world.physics().has(g)) {
        say("'s grenade has no physics (" + item->second.world_model + ")");
        world.remove(g); // No hull to fly with (VPhysicsInitNormal failing: UTIL_Remove).
        return;
    }
    const float yaw = angles[1] / kDegrees, pitch = angles[0] / kDegrees;
    // The points for zones 5, 6 and 9 are over the top of the cliff, 20 units
    // up and some 60 short of its edge along the throw, which is meant to
    // take the grenade over it. OpenBL's (how the original's solver slides
    // and rolls it there was not read): tossed up too, it clears the edge in
    // the air. It lay where it came down, and went off up there, where its
    // blast reaches nobody.
    const bool ledge =
        world.trace(at, {at[0], at[1], at[2] - kGrenadeLedge}, {-2, -2, -2}, {2, 2, 2}, sim::contents::Solid, g).fraction < 1.0f;
    world.physics().set_velocity(g,
                                 {std::cos(pitch) * std::cos(yaw) * speed, std::cos(pitch) * std::sin(yaw) * speed,
                                  -std::sin(pitch) * speed + (ledge ? kGrenadeToss : 0.0f)},
                                 {0, 0, 0});
    grenades_.push_back({g, fuse});
    s.camper = false;
    say("throws a grenade from " + std::string(spawn));
}

void Bach::grenades(sim::World& world) {
    const double now = world.time();
    for (auto it = grenades_.begin(); it != grenades_.end();) {
        sim::Entity* e = world.entity(it->id);
        if (!e || e->removed()) {
            say("'s grenade is gone before it goes off");
            it = grenades_.erase(it);
            continue;
        }
        if (now < it->fuse) {
            ++it;
            continue;
        }
        // Its Detonate (0x103ef260): grenade_frag_emitter, the light, the
        // botch sound, and the game rules' RadiusDamage over twice its
        // radius with its activation's damage (item_w_grenade_frag's "1
        // Lethal Throwing DMG_BLAST": 1 die), Bach not spared.
        const formats::Vec3 at = e->position();
        bursts_.push_back(at);
        sim::play_item_sound_at(world, kGrenade, "botch", at);
        sim::World::Blast blast;
        blast.origin = at;
        blast.radius = kGrenadeRadius;
        blast.dice = 1;
        blast.kind = sim::DamageKind::Lethal;
        blast.bits = sim::damage_bits::Blast;
        if (const sim::Rules* rules = world.rules()) {
            if (const auto item = rules->item_defs.find(kGrenade);
                item != rules->item_defs.end() && !item->second.activations.empty()) {
                const sim::MeleeWeapon w =
                    sim::MeleeWeapon::from_activation(item->second.activations[item->second.primary()]);
                blast.dice = static_cast<float>(std::max(sim::blow_dice(nullptr, w), 1));
                blast.kind = w.damage.kind;
                blast.bits = w.damage.bits;
            }
        }
        blast.inflictor = it->id;
        blast.attacker = id_; // (The original credits whoever its damage record names: inferred the world.)
        if (const auto dice = world.radius_damage(blast, false)) {
            blows_.push_back({id_, nullptr, nullptr, sim::DiceDamage{blast.kind, *dice, blast.bits}});
            blows_.back().blast_at = at;
        }
        world.remove(it->id);
        say("'s grenade goes off at " + std::to_string(std::lround(at[0])) + " " + std::to_string(std::lround(at[1])) + " " +
            std::to_string(std::lround(at[2])));
        it = grenades_.erase(it);
    }
}

bool Bach::select(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                  float time, float dt, std::mt19937& rng) {
    // SelectSchedule: the holy light first, then by the weapon held
    // (0x10364080, 0x103642f0).
    const double now = world.time();
    if (cond_.holy_light) {
        s.next_holy_light = now + kHolyLightPause;
        begin_holy_light(world, actions, combat, s, time);
        return true;
    }
    const std::string item = held(world);
    if (formats::iequals(item, kKatana)) {
        // The melee's own choice, unless the player has got away.
        if (cond_.ranged_range) {
            begin_switch(world, actions, combat, s, kRifle, time);
            return true;
        }
        return false;
    }
    if (formats::iequals(item, kRifle)) {
        if (cond_.melee_range) {
            begin_switch(world, actions, combat, s, kKatana, time);
            return true;
        }
        // The troika's ranged choice: a reload when due; else his shot (the
        // chase and the attacks translated into SCHED_VBACH_RANGE_ATTACK1).
        if (combat.reload(world, actions, id_, cond_.sees, time, dt, rng)) {
            phase_ = Phase::Reload;
            return true;
        }
        begin_aim(world, actions, player, s, time);
        return true;
    }
    // Nothing in his hand: whichever the range calls for.
    if (cond_.melee_range) {
        begin_switch(world, actions, combat, s, kKatana, time);
        return true;
    }
    begin_switch(world, actions, combat, s, kRifle, time);
    return true;
}

void Bach::begin_switch(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::BachState& s,
                        std::string_view item, float time) {
    // TASK_VBACH_RANGED_SWITCH / _MELEE_SWITCH: the switch, the next no
    // sooner than 0.5 s on (the rifle's shot not yet due), then a 1 s wait.
    actions.stop(world, id_);
    wield(world, combat, item);
    s.next_weapon_switch = world.time() + kSwitchPause;
    if (formats::iequals(item, kRifle)) {
        s.rifle_armed = false;
    }
    actions.loop(world, id_, formats::iequals(item, kKatana) ? "ACT_READY_KATANA" : "ACT_AIM_REM700", time);
    phase_ = Phase::Switch;
    phase_end_ = time + kSwitchWait;
    say(formats::iequals(item, kKatana) ? "draws his katana" : "takes up his rifle");
}

void Bach::begin_holy_light(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::BachState& s,
                            float time) {
    // TASK_VBACH_HOLY_LIGHT_WIELD: the light in his hand (ACT_AIM:
    // ACT_IDLE_HOLY_LIGHT), his line, off his perch for good.
    actions.stop(world, id_);
    const std::string item = held(world);
    if (!formats::iequals(item, kHolyLight)) {
        last_weapon_ = item;
    }
    wield(world, combat, kHolyLight);
    actions.loop(world, id_, "ACT_IDLE_HOLY_LIGHT", time);
    voice(world, "Character/Boss/Bach/bach_holy_light.wav");
    s.starting_position = false;
    phase_ = Phase::HolyWield;
    phase_end_ = time + kHolyLightWield;
    say("raises the holy light");
}

void Bach::begin_aim(sim::World& world, NpcActions& actions, const sim::Player& player, sim::BachState& s, float time) {
    // SCHED_VBACH_RANGE_ATTACK1's TASK_WAIT_ATTACK_TIME (0x103645a0).
    const double now = world.time();
    if (s.camper && s.was_occluded) {
        wait_finished_ = now + kNever; // A camper hidden: no shot until seen.
        s.warning_time = wait_finished_;
    } else if (s.camper) {
        wait_finished_ = now + kCamperShot; // Seen again: shot at once, unwarned.
        s.camper = false;
        s.reused_occlude = 0;
        s.warning_time = wait_finished_ + kNever;
    } else {
        // 0.2 s and 0.08 a dot of the player's Defensive_Maneuvers (or the
        // skip's from a new place), and 0.1 a dot of the better of their
        // Close_Combat_Melee and _Brawl: the warning; the shot 1.5 s on.
        double wait = now;
        const sim::Character* c = player.character();
        if (!s.skip_to_warning) {
            wait += kAimWait + kAimDodge * static_cast<float>(c ? c->trait("Defensive_Maneuvers").value_or(0) : 0);
        } else {
            wait += s.skip_time;
            s.skip_time = 0;
            s.skip_to_warning = false;
        }
        const int close = c ? std::max(c->trait("Close_Combat_Melee").value_or(0),
                                       c->trait("Close_Combat_Brawl").value_or(0))
                            : 0;
        wait += kAimClose * static_cast<float>(close);
        s.warning_time = wait;
        wait_finished_ = wait + kAimWarning;
    }
    actions.loop(world, id_, "ACT_AIM_REM700", time);
    phase_ = Phase::Aim;
}

void Bach::teleport(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
                    float time) {
    sim::Entity& e = *world.entity(id_);
    const double now = world.time();
    // TASK_VBACH_SELECT_TELEPORT: the node of his state's hinttype.
    const auto node = hint_node(world, kTeleportHint + s.teleport_state, e.position(), kTeleportSearch);
    if (!node) {
        phase_ = Phase::None; // The schedule fails.
        return;
    }
    // TASK_VBACH_TELEPORT: there at once (his facing kept), unable to walk,
    // the next node's state, and a shield for 3 s.
    actions.stop(world, id_);
    s.can_move = false;
    s.movement_spot = false;
    e.place(world, *node, e.yaw());
    s.teleport_state = (s.teleport_state + 1) % 4;
    s.next_shield += kTeleportShieldPause;
    raise_shield(world, s, now, kTeleportShieldTime);
    say("teleports (state " + std::to_string(s.teleport_state) + ")");
    // SCHED_VBACH_AFTER_TELEPORT's TASK_VBACH_FIND_RUN_TARGET (0x10364e43).
    std::optional<int> run;
    switch (s.teleport_state) {
    case 1:
        s.can_move = true;
        run = kRunHint1;
        s.movement_spot = true;
        break;
    case 0:
        s.can_move = true;
        run = kRunHint2;
        break;
    case 3:
        s.can_move = true;
        s.movement_spot = true;
        [[fallthrough]];
    default:
        break;
    }
    if (run) {
        run_to_ = hint_node(world, *run, e.position(), kTeleportSearch);
    }
    if (!run || !run_to_) {
        // No run: his first shot from here comes sooner (the task fails
        // into SCHED_VBACH_AT_TARGET).
        s.skip_to_warning = true;
        s.skip_time = skip_time(s.teleport_state);
        run_to_.reset();
        phase_ = Phase::AtTarget;
        phase_end_ = time;
        actions.loop(world, id_, std::string("ACT_AIM_") + suffix_of(held(world)), time);
        return;
    }
    walk_ = {};
    phase_ = Phase::Run;
    say("runs");
    (void)player;
    (void)combat;
}

void Bach::run(sim::World& world, NpcActions& actions, NpcCombat& combat, sim::Player& player, sim::BachState& s,
               float time, float dt, std::mt19937& rng) {
    sim::Entity& e = *world.entity(id_);
    const double now = world.time();
    const formats::Vec3 feet = player.feet();
    switch (phase_) {
    case Phase::Switch:
        npc_turn_to(world, e, yaw_to(e.position(), feet), dt);
        if (time >= phase_end_) {
            phase_ = Phase::None;
        }
        return;
    case Phase::HolyWield: {
        npc_turn_to(world, e, yaw_to(e.position(), feet), dt);
        if (time < phase_end_) {
            return;
        }
        // TASK_VBACH_HOLY_LIGHT_FIRE: its flash (the weapon's PrimaryAttack,
        // 0x103f2ae0, at level 1) blinds every Kindred in his PVS for
        // pow(1, 1.43) s; it does no damage. The weapon goes back.
        actions.play(world, id_, {"ACT_CAST_HOLY_LIGHT"}, time, 1.0f, false);
        if (in_pvs(world, sim::npc_eye(world, e), player.eye())) {
            holy_light_until_ = std::max(holy_light_until_, now + std::pow(1.0, 1.43));
            say("blinds the player with the holy light");
        } else {
            say("casts the holy light out of the player's sight");
        }
        wield(world, combat, last_weapon_.empty() ? std::string(kRifle) : last_weapon_);
        // SCHED_VBACH_TELEPORT.
        phase_ = Phase::Teleport;
        teleport(world, actions, combat, player, s, time);
        return;
    }
    case Phase::Teleport:
        phase_ = Phase::None;
        return;
    case Phase::Run: {
        const std::string item = held(world);
        const auto done =
            npc_walk_to(world, actions, combat.graph(), e, walk_, *run_to_, std::string("ACT_RUN_") + suffix_of(item),
                        kRunReach, time, dt);
        if (done && !*done) {
            return;
        }
        if (done) {
            // TASK_VBACH_ARRIVED_RUN_TARGET: rooted unless a movement spot;
            // the rifle; his first shot from here sooner.
            if (!s.movement_spot) {
                s.can_move = false;
            }
            wield(world, combat, kRifle);
            s.rifle_armed = false;
            s.skip_to_warning = true;
            s.skip_time = skip_time(s.teleport_state);
            say("reaches his run node");
        }
        run_to_.reset();
        actions.loop(world, id_, std::string("ACT_AIM_") + suffix_of(held(world)), time);
        phase_ = Phase::AtTarget;
        phase_end_ = time;
        return;
    }
    case Phase::AtTarget:
        if (time >= phase_end_) {
            phase_ = Phase::None;
        }
        return;
    case Phase::Aim: {
        // Its RunTask (0x103652b0): facing the player; a camper's wait set
        // again each think; the warning; the shot due.
        npc_turn_to(world, e, yaw_to(e.position(), feet), dt);
        if (s.camper && s.was_occluded) {
            wait_finished_ = now + kNever;
            s.warning_time = wait_finished_;
        } else if (s.camper) {
            wait_finished_ = now + kCamperShot;
            s.camper = false;
            s.reused_occlude = 0;
            s.warning_time = wait_finished_ + kNever;
        }
        if (now >= s.warning_time) {
            voice(world, "Character/Boss/Bach/snipe_warn6.wav");
            s.warning_time += kNever;
            say("takes aim (the warning)");
        }
        if (now < wait_finished_) {
            return;
        }
        s.rifle_armed = true;
        // TASK_RANGE_ATTACK1: the shot, if armed.
        if (s.rifle_armed) {
            for (NpcBlow& b : combat.fire(world, actions, id_, time, rng)) {
                blows_.push_back(std::move(b));
            }
            s.rifle_armed = false;
            say("fires");
        }
        phase_ = Phase::AfterShot;
        phase_end_ = time + std::uniform_real_distribution<float>(0.0f, kAfterShot)(rng);
        return;
    }
    case Phase::AfterShot:
        if (time >= phase_end_) {
            phase_ = Phase::None;
        }
        return;
    case Phase::Reload:
        if (!combat.reload(world, actions, id_, cond_.sees, time, dt, rng)) {
            phase_ = Phase::None;
        }
        return;
    case Phase::None:
        return;
    }
}

} // namespace openbl::game
