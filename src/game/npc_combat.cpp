#include "openbl/game/npc_combat.hpp"

#include "openbl/sim/loose_things.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/ranged.hpp"
#include "openbl/sim/scripted.hpp"
#include "openbl/sim/zombie.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/collision.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace openbl::game {
namespace {

// A new enemy (CAI_BaseNPC::GatherEnemyConditions, vampire.dll 0x10270d24,
// on COND_NEW_ENEMY): OnFoundPlayer if it is the player (`foe` none), then
// OnFoundEnemy, the NPC itself the activator. An npc_maker's child carries
// the maker's (the tutorial's thug: logic_failed_thug). The original skips
// both for an NPC with its flag 0x20000 (+0x5d8c), which is not read.
void found_enemy(sim::World& world, sim::EntityId id, sim::EntityId foe) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    if (foe == sim::kNoEntity) {
        // A cop's own hatred, for as long as it fights them (its
        // OnStateChange, 0x10371c20: "Player D_HT 10"; stop_hating).
        if (formats::iequals(e->classname(), "npc_VCop")) {
            e->set_value("player_reaction", "D_HT 10");
            e->set_value("was_hateful", "1"); // Kept for Humanity (sim::innocent).
        }
        e->fire_output(world, "OnFoundPlayer", id);
    }
    e->fire_output(world, "OnFoundEnemy", id);
}

// Where along `dir` (a unit vector) from `from`, within `length`, the
// segment enters the box [lo, hi]; nothing if it misses.
std::optional<float> segment_box(const formats::Vec3& from, const formats::Vec3& dir, float length,
                                 const formats::Vec3& lo, const formats::Vec3& hi) {
    float t0 = 0, t1 = length;
    for (int k = 0; k < 3 && t0 <= t1; ++k) {
        if (std::abs(dir[k]) < 1e-6f) {
            if (from[k] < lo[k] || from[k] > hi[k]) {
                return std::nullopt;
            }
            continue;
        }
        float a = (lo[k] - from[k]) / dir[k], b = (hi[k] - from[k]) / dir[k];
        if (a > b) {
            std::swap(a, b);
        }
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
    }
    return t0 <= t1 ? std::optional(t0) : std::nullopt;
}


constexpr float kDegrees = 57.29577951308232f;
// How far a shot reaches (vampire.dll's bullet function, 0x102387b0).
constexpr float kShotReach = 56755.84f;
constexpr float kTurnRate = 360.0f;  // Degrees a second, turning to face the player.
constexpr float kAimMost = 45.0f;    // The most a gunman's aim dials turn either way (0x1049949c).
constexpr float kAimAside = 7.5f;    // Added to the way to his enemy before his facing is taken off (0x1049ae9c).
constexpr float kAimRate = 360.0f;   // Degrees a second his dials turn at (OpenBL's).

// A gunman stands with his gun up (ACT_AIM, which the guns' tables turn into
// their own); a model without it stands as it did.
void stand_aiming(sim::World& world, NpcActions& actions, sim::EntityId id, const std::string& suffix, float time) {
    if (!actions.loop(world, id, "ACT_AIM_" + suffix, time) && !actions.loop(world, id, "ACT_IDLE_" + suffix, time)) {
        actions.loop(world, id, "ACT_IDLE", time);
    }
}
// A friend in a gunman's line of fire (0x1026dfd0): how long one look at them
// blocks his shot, and how long blocked without a break has him move.
constexpr float kBlockedHold = 1.5f, kBlockedExtended = 2.5f;
// Losing the player (docs/scripting/melee.md#losing-the-player): Source's
// enemy memory knows their true place 2.5 s more (its free knowledge) and
// drops them after 60 s unseen; the original's SCHED_TROIKA_CHASE_ENEMY_LKP
// goes to where they were last known within 24 units, looks about 3 to 6 s
// (ACT_ALERT_FIDGET_AGRO_LOOKAROUND), idles up to a second, and waits 10
// to 30 s before the schedule runs again.
constexpr float kFreeKnowledge = 2.5f, kDiscard = 60.0f, kKnownReach = 24.0f;
constexpr float kLookMin = 3.0f, kLookRandom = 3.0f, kWaitMin = 10.0f, kWaitRandom = 20.0f;
constexpr float kStuck = 1.5f;  // Seconds without moving: the way is looked for again.
constexpr float kGotOn = 24.0f; // Units a run has to get it on in that time.
constexpr float kStillRuns = 0.25f; // Seconds after its last step that it still counts as running.
constexpr float kStall = 4.0f;  // Seconds without moving on a hunt's chase (a door takes a while): it hunts where it stands.
constexpr float kReplan = 5.0f; // Seconds a way is kept while it makes progress (looked for sooner, the start node
                                // found nearest can change with each step, and the NPC turn back and forth).
constexpr float kAvoidSeconds = 30.0f; // How long a link it could not walk is kept off its ways.
constexpr int kLinkTries = 4;          // Links found unwalkable and ways looked for again, at most, in one update.
constexpr double kStruckKnowledge = 0.5; // Seconds a blow tells it where the player is (the original's memory of the attacker).

std::string name_of(const sim::Entity& e) {
    return e.targetname().empty() ? e.classname() : e.targetname();
}
constexpr float kSight = 3072.0f;    // How far a hater looks (m_LookDist; whether it sees: openbl/sim/perception.hpp).
constexpr float kStepSize = 18.0f;   // As the player's.
constexpr float kFloorNormal = 0.7f; // The least upward normal of what it can stand on, as the player's.
constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                               sim::contents::Moveable | sim::contents::MonsterClip | sim::contents::Monster;
// What an NPC's shot stops at, the light props its moves pass through too.
constexpr std::int32_t kBulletMask = sim::contents::Solid | sim::contents::Moveable | sim::contents::LightProps;

// OpenBL's: how often a fighter looks over whom it hates for the nearest,
// and how often followers' fights are looked for.
constexpr float kChooseEvery = 0.5f, kJoinEvery = 0.2f;

// An NPC's follower boss (kNoEntity: none).
sim::EntityId boss_of(const sim::World& world, sim::EntityId id) {
    const auto* n = dynamic_cast<const sim::Npc*>(world.entity(id));
    return n ? n->follower_boss(world) : sim::kNoEntity;
}

// A character NPC alive and about.
bool alive_npc(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->hidden() && !e->removed() && sim::npc_character_class(e->classname()) && c && !sim::dead(*c);
}

// Whether a script that cannot be interrupted has it: it does not fight
// (docs/scripting/scripted_sequences.md#interruptions).
bool scripts_own(sim::World& world, sim::EntityId id) {
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const auto* script = npc && npc->script() != sim::kNoEntity
                             ? dynamic_cast<const sim::ScriptedSequence*>(world.entity(npc->script()))
                             : nullptr;
    return script && !script->interruptible();
}

std::string upper(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

// A melee weapon's activities are its class's table in the original, and
// the item's anim_prefix in capitals names them in every class but the
// Sheriff's sword: its file says sheriff_sword, its class's table
// (vampire.dll 0x10670110, 111 rows) turns ACT_MELEE_ATTACK into
// ACT_MELEE_ATTACK_SHERIFFSWORD, ACT_AIM into ACT_READY_SHERIFFSWORD and
// so on, which is what his model names (docs/scripting/sheriff.md).
std::string melee_class(std::string_view item, std::string_view anim_prefix) {
    if (formats::iequals(item, "item_w_sheriff_sword")) {
        return "SHERIFFSWORD";
    }
    return upper(std::string(anim_prefix));
}

} // namespace

std::string NpcCombat::weapon_suffix(const sim::Rules& rules, std::string_view item) {
    const auto def = rules.item_defs.find(std::string(item));
    if (def == rules.item_defs.end() || def->second.anim_prefix.empty() || !def->second.type.starts_with("weapon")) {
        return {};
    }
    if (sim::melee_item(def->second)) {
        return melee_class(def->first, def->second.anim_prefix);
    }
    return gun_class(rules.weapon_kind(def->first), def->second.anim_prefix);
}

Foe Foe::of(const sim::Player& player) {
    return {player.id(), true, player.feet(), player.eye(), player.mins(), player.maxs(), player.lean()};
}

Foe Foe::of(const sim::World& world, const sim::Entity& npc) {
    const sim::NpcHull hull = sim::npc_hull(npc);
    return {npc.id(), false, npc.position(), sim::npc_eye(world, npc), hull.mins, hull.maxs};
}

bool NpcCombat::hates_player(const sim::World& world, sim::EntityId id) const {
    const sim::Entity* e = world.entity(id);
    const sim::Player* p = world.player();
    if (!e || !p || id == p->id() || boss_of(world, id) == p->id()) {
        return false; // A follower likes its boss.
    }
    if (e->hates_player()) {
        return true;
    }
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.player_enemy;
}

bool NpcCombat::hates(const sim::World& world, sim::EntityId a, sim::EntityId b) const {
    if (a == b) {
        return false;
    }
    // A squadmate is never an enemy (UpdateEnemyMemory, 0x102709c0, refuses
    // one; docs/scripting/squads.md).
    if (world.squads().same_squad(a, b)) {
        return false;
    }
    const sim::Player* p = world.player();
    const sim::EntityId player = p ? p->id() : sim::kNoEntity;
    // Without the followers' rules: x hates the player as above; an NPC
    // the one it fights. (The player's own hatred is never asked.)
    const auto plain = [&](sim::EntityId x, sim::EntityId y) {
        if (x == sim::kNoEntity || y == sim::kNoEntity || x == player) {
            return false;
        }
        if (y == player) {
            return hates_player(world, x);
        }
        // Told to hate it (SetRelationship: Yukie and Zygaena).
        if (const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(x)); npc && npc->hates(y)) {
            return true;
        }
        const auto it = fighters_.find(x);
        return it != fighters_.end() && it->second.hostile && it->second.foe == y;
    };
    // A follower: its boss liked; who hates the boss, or whom the boss fights, hated.
    if (const sim::EntityId boss = boss_of(world, a); boss != sim::kNoEntity) {
        if (b == boss) {
            return false;
        }
        if (plain(b, boss) || plain(boss, b)) {
            return true;
        }
    }
    // The followers of those it hates.
    if (const sim::EntityId boss = boss_of(world, b); boss != sim::kNoEntity && boss != a && plain(a, boss)) {
        return true;
    }
    return plain(a, b);
}

bool NpcCombat::sees_npc(sim::World& world, sim::EntityId id, const sim::Entity& e, const Foe& foe) const {
    const formats::Vec3 at = e.position(), to = foe.feet();
    if (std::hypot(at[0] - to[0], at[1] - to[1]) < 48.0f && std::abs(at[2] - to[2]) < 72.0f) {
        return true;
    }
    return world.perception().sees_place(world, id, foe.eye());
}

bool NpcCombat::choose_foe(sim::World& world, sim::EntityId id, Fighter& f, const sim::Entity& e, float time) {
    const sim::Player* p = world.player();
    const bool player_hated = p && !p->dead() && hates_player(world, id);
    const bool valid = f.foe == sim::kNoEntity ? player_hated : alive_npc(world, f.foe) && hates(world, id, f.foe);
    if (valid && time < f.next_choose) {
        return true;
    }
    f.next_choose = time + kChooseEvery;
    const formats::Vec3 at = e.position();
    std::optional<sim::EntityId> best; // kNoEntity: the player.
    float nearest = 1e30f;
    if (player_hated) {
        // Seen, or remembered by its squad (BestEnemy over the squad's memory).
        const sim::Awareness* a = world.perception().awareness(id);
        if (!a || a->sees || f.foe == sim::kNoEntity || world.squads().recall(id, p->id())) {
            best = sim::kNoEntity;
            nearest = std::hypot(p->feet()[0] - at[0], p->feet()[1] - at[1]);
        }
    }
    if (any_followers_ || f.foe != sim::kNoEntity) {
        for (sim::EntityId x = 0; x < world.entity_count(); ++x) {
            if (x == id || !alive_npc(world, x) || !hates(world, id, x)) {
                continue;
            }
            const sim::Entity& o = *world.entity(x);
            const formats::Vec3 to = o.position();
            const float d = std::hypot(to[0] - at[0], to[1] - at[1]);
            if (d < nearest && (world.squads().recall(id, x) ||
                                (d <= kSight && sees_npc(world, id, e, Foe::of(world, o))))) {
                nearest = d;
                best = x;
            }
        }
    }
    sim::EntityId next = f.foe;
    if (best) {
        next = *best;
    } else if (!valid) {
        if (!player_hated) {
            return false;
        }
        next = sim::kNoEntity;
    }
    if (next != f.foe) {
        // A new foe: its hunt and its place in the melee start over.
        brawl_leave(id, f);
        f.foe = next;
        f.lost_at = -1;
        f.hunt = Fighter::Hunt::None;
        f.path.clear();
        f.occluded = {};
        f.unreachable_at.reset();
        f.fighter.stop();
        if (next != sim::kNoEntity) {
            f.next_look = -1;
        }
        if (f.next_look < 0) {
            found_enemy(world, id, next);
        }
        log_.push_back(name_of(e) + " turns on " +
                       (next == sim::kNoEntity ? std::string("the player") : name_of(*world.entity(next))));
    }
    return true;
}

void NpcCombat::join_followers_fights(sim::World& world, float time) {
    if (time < next_join_) {
        return;
    }
    next_join_ = time + kJoinEvery;
    std::vector<sim::EntityId> followers;
    std::vector<sim::EntityId> haters; // Those told to hate another NPC (SetRelationship).
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        if (!alive_npc(world, id)) {
            continue;
        }
        if (boss_of(world, id) != sim::kNoEntity) {
            followers.push_back(id);
        }
        if (const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id)); npc && npc->hates_someone()) {
            haters.push_back(id);
        }
    }
    any_followers_ = !followers.empty() || !haters.empty();
    const auto join = [&](sim::EntityId a, sim::EntityId b) {
        if (fighting(a) || (busy_ && busy_(a)) || (handled_ && handled_(a)) || scripts_own(world, a)) {
            return;
        }
        const sim::Entity* e = world.entity(a);
        Fighter* f = fighter(world, a);
        if (!f || !e || !sees_npc(world, a, *e, Foe::of(world, *world.entity(b)))) {
            return;
        }
        if (!f->hostile) {
            ++sightings_[a];
        }
        brawl_leave(a, *f);
        f->hostile = true;
        f->foe = b;
        f->next_look = -1;
        f->lost_at = -1;
        f->hunt = Fighter::Hunt::None;
        f->path.clear();
        f->occluded = {};
        f->unreachable_at.reset();
        f->next_choose = time + kChooseEvery;
        world.perception().set_fighting(a, true);
        cues_.push_back({a, Cue::Spotted});
        found_enemy(world, a, b);
        log_.push_back(name_of(*e) + " turns on " + name_of(*world.entity(b)));
    };
    for (const sim::EntityId hater : haters) {
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(hater));
        for (sim::EntityId x = 0; x < world.entity_count(); ++x) {
            if (npc->hates(x) && alive_npc(world, x) && hates(world, hater, x)) {
                join(hater, x);
            }
        }
    }
    for (const sim::EntityId follower : followers) {
        for (sim::EntityId x = 0; x < world.entity_count(); ++x) {
            if (x == follower || !alive_npc(world, x)) {
                continue;
            }
            if (hates(world, follower, x)) {
                join(follower, x);
            }
            if (hates(world, x, follower)) {
                join(x, follower);
            }
        }
    }
}

NpcCombat::Fighter* NpcCombat::fighter(sim::World& world, sim::EntityId id) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        return &it->second;
    }
    if (unarmed_.count(id)) {
        return nullptr;
    }
    const sim::Entity* e = world.entity(id);
    const sim::Rules* rules = world.rules();
    unarmed_[id] = true;
    if (!e || !rules || !world.character(id)) {
        return nullptr;
    }
    if (sim::zombie_class(e->classname()) || sim::werewolf_class(e->classname()) ||
        sim::tzimisce_creation_class(e->classname()) || sim::tzimisce_headclaw_class(e->classname()) ||
        sim::ming_xiao_class(e->classname()) || sim::ming_xiao_tentacle_class(e->classname())) {
        // A zombie's, the werewolf's, the Tzimisce creations' or Ming
        // Xiao's fight is its own (game::Zombies, game::Werewolf,
        // game::Tzimisce, game::TzimisceHeadClaw, game::MingXiao), and her
        // severed tentacles never fight (game::MingXiaoTentacle).
        return nullptr;
    }
    const auto item = rules->item_defs.find(e->value("additionalequipment"));
    // The Chang brothers (npc_VChangBros*, sp_giovanni_5): their blade and
    // claws (item_w_chang_blade, anim_prefix katana; item_w_chang_claw,
    // claw) are their weapons, but their models name the attacks by the
    // brother (ACT_MELEE_ATTACK_CHANG_BLADE, _CHANG_CLAW); they also throw
    // the energy ball, item_w_chang_energy_ball (docs/scripting/melee.md#npcs-throwing).
    if (std::string_view(e->classname()).starts_with("npc_VChangBros") && item != rules->item_defs.end() &&
        !item->second.activations.empty()) {
        const bool claw = formats::iequals(e->classname(), "npc_VChangBrosClaw"); // (Whatever its file names.)
        const std::string suffix = claw ? "CHANG_CLAW" : "CHANG_BLADE";
        MeleeMoves moves = MeleeMoves::load(files_, formats::normalize_game_path(e->value("model")), suffix);
        if (moves.ground().empty()) {
            return nullptr;
        }
        unarmed_.erase(id);
        Fighter f;
        f.moves = std::move(moves);
        f.weapon = sim::MeleeWeapon::from_activation(item->second.activations[item->second.primary()]);
        f.suffix = suffix;
        const auto ball = rules->item_defs.find("item_w_chang_energy_ball");
        if (ball != rules->item_defs.end() && !ball->second.activations.empty()) {
            f.throws = true;
            f.ball_damage = sim::MeleeWeapon::from_activation(ball->second.activations[ball->second.primary()]).damage;
            // Aggravated by Bloodlines' own bits, not DMG_BURN (the item
            // names DMG_BLAST alone: the ball sets no one alight).
            if (f.ball_damage.kind == sim::DamageKind::Aggravated) {
                f.ball_damage.bits |= sim::damage_bits::Aggravated & ~sim::damage_bits::Burn;
            }
        }
        return &fighters_.emplace(id, std::move(f)).first->second;
    }
    if (item != rules->item_defs.end() && sim::ranged_item(item->second) &&
        !item->second.activations.empty()) {
        // A gun.
        const formats::VdataFields& a = item->second.activations[item->second.primary()];
        const auto number = [&](std::string_view key, float fallback) {
            const std::string_view v = formats::vdata_field(a, key);
            return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
        };
        unarmed_.erase(id);
        Fighter f;
        f.held_item = item->first;
        f.ranged = true;
        f.weapon = sim::MeleeWeapon::from_activation(a);
        f.suffix = gun_class(rules->weapon_kind(item->first), item->second.anim_prefix);
        f.spread = number("SpreadAngle", 5.0f);
        f.range = number("Range", 30.0f) * 40.0f;
        f.attack_rate = number("Attack_Rate", 0.5f);
        f.pellets = std::max(1, static_cast<int>(number("Ammo_Fired", std::max(number("Ammo_Cost", 0.0f), 1.0f))));
        f.npc_rate_min = number("NPC_Attack_Rate_Min", 1.0f);
        f.npc_rate_max = number("NPC_Attack_Rate_Max", 2.5f);
        f.npc_rate_range = std::max(number("NPC_Attack_Rate_Base_Range", 120.0f), 1.0f);
        f.fires_projectile = item->second.fires_projectile;
        f.projectile_sticks = item->second.projectile_sticks;
        f.projectile_velocity = item->second.projectile_velocity;
        f.projectile_particles = item->second.projectile_particles;
        f.projectile_model = item->second.projectile_model;
        f.magazine_size = std::max(item->second.magazine, 0);
        f.magazine = f.magazine_size;
        const auto share = [&](std::string_view key) { return std::atoi(std::string(e->value(key)).c_str()); };
        f.occluded_shares = occluded_thresholds(share("percent_occluded_wait"), share("percent_occluded_cover"),
                                                share("percent_occluded_walk"), share("percent_occluded_flank"),
                                                share("percent_occluded_chase"));
        return &fighters_.emplace(id, std::move(f)).first->second;
    }
    if (item == rules->item_defs.end() || !sim::melee_item(item->second)) {
        return nullptr;
    }
    auto moves = melee_moves(e->value("model"), item->first, item->second.anim_prefix);
    if (!moves) {
        return nullptr;
    }
    unarmed_.erase(id);
    Fighter f;
    f.moves = std::move(moves->first);
    f.weapon = sim::MeleeWeapon::from_activation(item->second.activations[item->second.primary()]);
    f.suffix = std::move(moves->second);
    return &fighters_.emplace(id, std::move(f)).first->second;
}

std::optional<std::pair<MeleeMoves, std::string>> NpcCombat::melee_moves(std::string_view of, const std::string& item,
                                                                         const std::string& anim_prefix) const {
    // The weapon's activities: its anim_prefix in capitals (TIREIRON), or
    // that plural (fist: FISTS, claw: CLAWS); a model with neither, the
    // plain ACT_MELEE_ATTACK the weapon's falls back on (activity_chain's
    // last; Andrei's beast, docs/scripting/andrei.md), its other
    // activities still sought as the weapon's first. The monsters' own
    // weapons name no prefix (the runner's item_w_tzimisce3_claw, the
    // Gargoyle's fist, ...): the plain ones alone.
    const std::string model = formats::normalize_game_path(of);
    // The zombie fists' class has the fists' activity table (vampire.dll
    // 0x103e5b40: ACT_MELEE_ATTACK is ACT_MELEE_ATTACK_FISTS), whatever the
    // item's file says: Bloodlines Prelude's leaves it blank (Ash's).
    const std::string prefix =
        formats::iequals(item, "item_w_zombie_fists") ? std::string("FIST") : melee_class(item, anim_prefix);
    const std::vector<std::string> suffixes =
        prefix.empty() ? std::vector<std::string>{std::string()}
                       : std::vector<std::string>{prefix, prefix + "S", std::string()};
    for (const std::string& suffix : suffixes) {
        MeleeMoves moves = MeleeMoves::load(files_, model, suffix);
        if (moves.ground().empty()) {
            continue;
        }
        return std::pair{std::move(moves), suffix.empty() ? prefix : suffix};
    }
    return std::nullopt;
}

NpcCombat::Spare NpcCombat::spare(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Rules* rules = world.rules();
    if (!e || !rules) {
        return Spare::None;
    }
    const std::string_view name = e->value("alternateequipment");
    if (name.empty() || name == "0") {
        return Spare::None;
    }
    if (e->classname() == "npc_VSabbatGunman" &&
        formats::iequals(e->value("stattemplate"), "BishopVick")) {
        const auto held = rules->item_defs.find(e->value("additionalequipment"));
        if (held != rules->item_defs.end() && sim::ranged_item(held->second)) {
            return Spare::None;
        }
    }
    auto& known = spares_[id];
    if (known.first == name) {
        return known.second;
    }
    known = {std::string(name), Spare::None};
    // Bach, Andrei, the Sheriff and the Chang brothers fight by their own code.
    const std::string_view c = e->classname();
    const auto item = rules->item_defs.find(name);
    if (c == "npc_VBach" || c == "npc_VSabbatLeader" || c == "npc_VSheriffMan" || c.starts_with("npc_VChangBros") ||
        item == rules->item_defs.end() || item->second.activations.empty()) {
        return Spare::None;
    }
    if (sim::ranged_item(item->second)) {
        known.second = Spare::Ranged;
    } else if (sim::melee_item(item->second) && melee_moves(e->value("model"), item->first, item->second.anim_prefix)) {
        known.second = Spare::Melee;
    }
    return known.second;
}

void NpcCombat::to_gun(sim::EntityId id, Fighter& f, float time, std::mt19937& rng) {
    brawl_leave(id, f);
    f.melee_until.reset();
    f.no_melee_until = time + std::uniform_real_distribution<float>(kMeleeAgainMin, kMeleeAgainMax)(rng);
    changing_.push_back(id);
}

void NpcCombat::change_weapon(sim::World& world, sim::EntityId id, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    const auto it = fighters_.find(id);
    if (!e || it == fighters_.end() || !it->second.hostile || spare(world, id) == Spare::None) {
        return;
    }
    if (it->second.cover.hint != sim::kNoEntity) {
        leave_cover(world, id, it->second, 0.0f, time);
    }
    const std::optional<float> until = it->second.melee_until;
    const float again = it->second.no_melee_until;
    const bool placed = until && places_of(it->second).member(id);
    const std::string now(e->value("additionalequipment")), next(e->value("alternateequipment"));
    e->set_value("additionalequipment", next);
    e->set_value("alternateequipment", now);
    rearm(world, id);
    rearmed_.push_back(id);
    Fighter* f = fighter(world, id);
    if (!f) {
        return;
    }
    f->melee_until = until;
    f->no_melee_until = again;
    if (f->ranged) {
        // SCHED_TROIKA_SWITCH_TO_RANGED: 1 to 2 s before its next choice.
        // (*OpenBL's:* standing; the original steps back meanwhile.)
        f->next_attack = time + 1.0f + std::uniform_real_distribution<float>(0.0f, 1.0f)(rng);
        f->aiming = true;
    } else if (placed) {
        // The place it asked for the change (CanEnterMelee) is its still.
        const Fighter& mine = *f;
        places_of(mine).add(id, [](sim::EntityId) { return 0.0f; });
        f->brain.placed = true;
    }
    log_.push_back(name_of(*e) + (f->ranged ? " goes back to its gun: " : " draws its other weapon: ") + next);
}

bool NpcCombat::hold_weapon(sim::World& world, sim::EntityId id, const std::string& item) {
    sim::Entity* e = world.entity(id);
    const sim::Rules* rules = world.rules();
    if (!e || !rules) {
        return false;
    }
    const auto def = rules->item_defs.find(item);
    if (def == rules->item_defs.end() || !melee_moves(e->value("model"), def->first, def->second.anim_prefix)) {
        return false;
    }
    e->set_value("additionalequipment", item);
    rearm(world, id);
    rearmed_.push_back(id);
    return true;
}

void NpcCombat::rearm(sim::World& world, sim::EntityId id) {
    unarmed_.erase(id);
    if (updating_) {
        // Asked from the fights' own loop (Bach's choice, set_chooser): its
        // fighter is the one being looked at, and is made anew after it.
        rearm_due_.push_back(id);
        return;
    }
    const auto it = fighters_.find(id);
    if (it == fighters_.end()) {
        return; // Made from its weapon when it first fights.
    }
    Fighter old = std::move(it->second);
    brawl_leave(id, old);
    fighters_.erase(id);
    const sim::Entity* e = world.entity(id);
    if (old.ranged && old.magazine_size > 0 && !old.held_item.empty()) {
        stowed_rounds_[{id, old.held_item}] = old.magazine;
    }
    Fighter* f = fighter(world, id);
    if (!f || !e) {
        return; // Its new weapon is none it fights with.
    }
    // What it knows of its fight.
    f->hostile = old.hostile;
    f->foe = old.foe;
    f->player_enemy = old.player_enemy;
    f->next_choose = old.next_choose;
    f->next_look = old.next_look;
    f->known = old.known;
    f->goal = old.goal;
    f->known_velocity = old.known_velocity;
    f->lost_at = old.lost_at;
    f->struck_at = old.struck_at;
    f->gave_up_at = old.gave_up_at;
    f->hits_seen = old.hits_seen;
    f->health_seen = old.health_seen;
    f->fake_reload_count = old.fake_reload_count;
    f->unreachable_at = old.unreachable_at;
    f->unreachable_until = old.unreachable_until;
    f->hunt = old.hunt;
    f->stood = old.stood;
    f->moved_at = old.moved_at;
    if (const auto r = stowed_rounds_.find({id, f->held_item}); r != stowed_rounds_.end() && f->ranged) {
        f->magazine = r->second;
        f->reload_due = f->magazine_size > 0 && f->magazine <= 0;
    }
}

std::vector<NpcBlow> NpcCombat::fire(sim::World& world, NpcActions& actions, sim::EntityId id, float time,
                                     std::mt19937& rng) {
    std::vector<NpcBlow> blows;
    Fighter* f = fighter(world, id);
    sim::Entity* e = world.entity(id);
    const sim::Player* player = world.player();
    if (!f || !f->ranged || !e) {
        return blows;
    }
    const sim::Entity* other = f->foe == sim::kNoEntity ? nullptr : world.entity(f->foe);
    if (!other && !player) {
        return blows;
    }
    const Foe foe = other ? Foe::of(world, *other) : Foe::of(*player);
    shoot(world, actions, foe, id, *f, *e, {"ACT_RANGE_ATTACK_" + f->suffix}, time, rng, blows);
    return blows;
}

bool NpcCombat::reload(sim::World& world, NpcActions& actions, sim::EntityId id, bool sees, float time, float dt,
                       std::mt19937& rng) {
    Fighter* f = fighter(world, id);
    sim::Entity* e = world.entity(id);
    const sim::Player* player = world.player();
    if (!f || !f->ranged || !e) {
        return false;
    }
    const sim::Entity* other = f->foe == sim::kNoEntity ? nullptr : world.entity(f->foe);
    if (!other && !player) {
        return false;
    }
    const Foe foe = other ? Foe::of(world, *other) : Foe::of(*player);
    return reload_think(world, actions, foe, id, *f, *e, sees, time, dt, rng);
}

void NpcCombat::refit(sim::World& world, sim::EntityId id) {
    unarmed_.erase(id); // (Its new model may have the moves its old one lacked.)
    const auto it = fighters_.find(id);
    const sim::Entity* e = world.entity(id);
    if (it == fighters_.end() || !e || it->second.suffix.empty()) {
        return;
    }
    // Its weapon's, else the plain ones (a model naming them by no weapon).
    const std::string path = formats::normalize_game_path(e->value("model"));
    MeleeMoves moves = MeleeMoves::load(files_, path, it->second.suffix);
    if (moves.ground().empty() && !it->second.ranged) {
        moves = MeleeMoves::load(files_, path, "");
    }
    if (!moves.ground().empty()) {
        // The swing under way is one of the old moves': it ends with them.
        it->second.fighter.stop();
        it->second.moves = std::move(moves);
    }
}

void NpcCombat::reset(std::optional<NavGraph> graph) {
    places_.clear();
    npc_places_.clear();
    any_followers_ = false;
    next_join_ = 0;
    no_attack_until_ = 0;
    fighters_.clear();
    hit_buildup_.clear();
    unarmed_.clear();
    spares_.clear();
    changing_.clear();
    rearm_due_.clear();
    updating_ = false;
    rearmed_.clear();
    bullets_.clear();
    landed_.clear();
    balls_.clear();
    bursts_.clear();
    tracers_.clear();
    shooters_.clear();
    reloaders_.clear();
    world_hits_.clear();
    cues_.clear();
    last_.reset();
    hints_.reset();
    hint_floors_.clear();
    hint_free_at_.clear();
    graph_ = std::move(graph);
}

bool NpcCombat::throws(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.throws;
}

bool NpcCombat::charging(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.throw_started >= 0 && !it->second.thrown;
}

bool NpcCombat::throw_due(sim::EntityId id, float time) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.throws && it->second.throw_started < 0 && time >= it->second.next_throw;
}

void NpcCombat::charge(sim::EntityId id, float time) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        it->second.throw_started = time;
        it->second.thrown = false;
    }
}

void NpcCombat::release(sim::World& world, sim::EntityId id, float time, std::mt19937& rng) {
    const auto it = fighters_.find(id);
    const sim::Entity* e = world.entity(id);
    if (it == fighters_.end() || !e) {
        return;
    }
    it->second.thrown = true;
    it->second.next_throw = time + std::uniform_real_distribution<float>(kThrowPauseMin, kThrowPauseMax)(rng);
    launch_ball(*e, id, it->second.ball_damage, time);
}

void NpcCombat::end_throw(sim::EntityId id) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        it->second.throw_started = -1;
    }
}

void NpcCombat::launch_ball(const sim::Entity& e, sim::EntityId id, const sim::DiceDamage& damage, float time) {
    // CNPC_VChangBros::SpawnEnergyBall (0x1036dd20): the origin, 40 along
    // the forward, -10 along the right and 50 up; the ball's Launch
    // (0x103efe40): the owner's angles with the pitch raised 45 degrees,
    // at 800 (0x104ada30), gravity off.
    const float yaw = e.yaw() / kDegrees;
    const formats::Vec3 at = e.position();
    const float c = std::cos(yaw), s = std::sin(yaw);
    EnergyBall b;
    b.number = ++ball_number_;
    b.attacker = id;
    b.position = {at[0] + c * 40.0f - s * 10.0f, at[1] + s * 40.0f + c * 10.0f, at[2] + 50.0f};
    const float level = kBallSpeed * 0.70710678f;
    b.velocity = {c * level, s * level, level};
    b.facing = {c * 0.70710678f, s * 0.70710678f, 0.70710678f};
    b.launched = time;
    b.last_think = time;
    b.next_think = time + kBallThink;
    b.damage = damage;
    balls_.push_back(b);
}

float npc_shot_pause(float attack_rate, float pause, float distance, float base_range) {
    if (base_range <= 0.0f) {
        return std::max(pause, attack_rate);
    }
    return attack_rate + std::max(pause - attack_rate, 0.0f) * std::sqrt(std::max(distance, 0.0f) / base_range);
}

NpcBlow boss_blast(const sim::World& world, sim::EntityId boss, const formats::Vec3& centre, const formats::Vec3& feet,
                   float facing, int fallback) {
    NpcBlow blow;
    blow.attacker = boss;
    int dice = fallback;
    const sim::Entity* e = world.entity(boss);
    if (const sim::Rules* rules = world.rules(); rules && e) {
        const auto t = formats::resolve_char_template(rules->templates, e->value("stattemplate"));
        const std::string_view v = formats::vdata_field(t.general, "SpecialMoveADamage");
        if (!v.empty()) {
            dice = static_cast<int>(std::atof(std::string(v).c_str())); // ftol: truncated.
        }
    }
    blow.blast = sim::DiceDamage{sim::DamageKind::Lethal, dice, sim::damage_bits::Blast};
    blow.knockback = blast_knockback(feet, facing, centre);
    return blow;
}

std::string blast_knockback(const formats::Vec3& player, float player_yaw, const formats::Vec3& centre) {
    const float dx = player[0] - centre[0], dy = player[1] - centre[1];
    int side = 0;
    if (std::hypot(dx, dy) >= 1e-7f) {
        float a = std::fmod(player_yaw - std::atan2(dy, dx) * 57.29577951308232f, 360.0f);
        if (a < 0.0f) {
            a += 360.0f;
        }
        side = a > 316.0f || a <= 45.0f ? 2 : a <= 135.0f ? 3 : a <= 225.0f ? 0 : 1;
    }
    return side == 1   ? "ACT_KNOCKBACK_BIGUPPERCUTLEFT"
           : side == 3 ? "ACT_KNOCKBACK_BIGUPPERCUTRIGHT"
                       : "ACT_KNOCKBACK_BIGUPPERCUT";
}

sim::EntityId break_relief(sim::World& world, const formats::Vec3& at, std::mt19937& rng) {
    static constexpr std::string_view kBroken = "models/scenery/misc/relief/relief_damaged";
    static constexpr float kReach = 80.0f; // 0x104e15f8.
    // The search (0x103f0200): the entities whose bounds meet the sphere
    // (CEntitySphereQuery) that take damage, are solid (IsSolid) and are
    // named so (_strnicmp, 11 letters, 0x103f01b0); the nearest by origin.
    sim::EntityId nearest = sim::kNoEntity;
    float best = std::numeric_limits<float>::max();
    for (const sim::EntityId id : world.find_by_name("changcoffin*")) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->hidden() || formats::normalize_game_path(std::string(e->value("model"))).starts_with(kBroken)) {
            continue;
        }
        const auto box = world.prop_box(id); // None: not solid.
        if (!box) {
            continue;
        }
        float d = 0;
        for (int k = 0; k < 3; ++k) {
            const float c = std::clamp(at[k], box->first[k], box->second[k]) - at[k];
            d += c * c;
        }
        if (d > kReach * kReach) {
            continue;
        }
        const formats::Vec3 origin = e->origin();
        const float dd = (origin[0] - at[0]) * (origin[0] - at[0]) + (origin[1] - at[1]) * (origin[1] - at[1]) +
                         (origin[2] - at[2]) * (origin[2] - at[2]);
        if (dd < best) {
            best = dd;
            nearest = id;
        }
    }
    if (nearest == sim::kNoEntity) {
        return sim::kNoEntity;
    }
    // The touch (0x103f00c0): m_takedamage none, and one of three models
    // by RandomInt(0, 2) through its SetModel (vt+0x1a4).
    static constexpr const char* kModels[] = {"models/scenery/misc/relief/relief_damaged.mdl",
                                              "models/scenery/misc/relief/relief_damaged2.mdl",
                                              "models/scenery/misc/relief/relief_damaged3.mdl"};
    world.set_model(nearest, kModels[std::uniform_int_distribution<int>(0, 2)(rng)]);
    return nearest;
}

std::string gun_class(std::string_view item, std::string_view anim_prefix) {
    static constexpr std::pair<std::string_view, std::string_view> kClasses[] = {
        {"item_w_thirtyeight", "SMITH"},        {"item_w_sw_m64", "SMITH"},
        {"item_w_glock_17c", "GLOCK"},          {"item_w_colt_anaconda", "ANACONDA"},
        {"item_w_deserteagle", "DESERTEAGLE"},  {"item_w_mac_10", "SUBMACHINEGUN"},
        {"item_w_uzi", "SUBMACHINEGUN"},        {"item_w_ithaca_m_37", "M37"},
        {"item_w_steyr_aug", "STEYR"},          {"item_w_remington_m_700", "REM700"},
        {"item_w_rem_m_700_bach", "REM700"},    {"item_w_crossbow", "CROSSBOW"},
        {"item_w_crossbow_flaming", "CROSSBOW"}, {"item_w_supershotgun", "SUPERSHOTGUN"},
        {"item_w_flamethrower", "FLAMETHROWER"},
    };
    for (const auto& [name, cls] : kClasses) {
        if (formats::iequals(name, item)) {
            return std::string(cls);
        }
    }
    return upper(std::string(anim_prefix));
}

std::optional<NpcCombat::Body> NpcCombat::first_body(sim::World& world, sim::EntityId shooter, sim::EntityId foe,
                                                     const formats::Vec3& from, const formats::Vec3& dir,
                                                     float reach) const {
    if (reach <= 0.0f) {
        return std::nullopt;
    }
    const formats::Vec3 to{from[0] + dir[0] * reach, from[1] + dir[1] * reach, from[2] + dir[2] * reach};
    std::optional<Body> best;
    const auto meet = [&](sim::EntityId who, const formats::Vec3& at, const formats::Vec3& mins,
                          const formats::Vec3& maxs, bool by_hull) {
        const formats::Vec3 lo{at[0] + mins[0], at[1] + mins[1], at[2] + mins[2]};
        const formats::Vec3 hi{at[0] + maxs[0], at[1] + maxs[1], at[2] + maxs[2]};
        std::optional<float> met = segment_box(from, dir, reach, lo, hi);
        if (!met) {
            return;
        }
        if (!by_hull) {
            if (body_test_) {
                const auto body = body_test_(who, from, to, *met / reach);
                met = body ? std::optional(*body * reach) : std::nullopt;
            } else if (who != sim::kNoEntity && *met <= 0.0f) {
                return; // From inside his hull: past him, as a trace goes.
            }
        }
        if (met && (!best || *met < best->at)) {
            best = Body{who, *met};
        }
    };
    if (const sim::Player* p = world.player(); p && p->id() != shooter) {
        // (The player's box as the shots have it: 16 across, 72 tall.)
        // (Leaning out, as far as they lean.)
        const formats::Vec3& lean = p->lean();
        meet(sim::kNoEntity, p->feet(), {-16 + std::min(lean[0], 0.0f), -16 + std::min(lean[1], 0.0f), 0},
             {16 + std::max(lean[0], 0.0f), 16 + std::max(lean[1], 0.0f), 72}, false);
    }
    if (foe != sim::kNoEntity && alive_npc(world, foe)) {
        const Foe v = Foe::of(world, *world.entity(foe));
        meet(foe, v.feet(), v.mins(), v.maxs(), true);
    }
    for (const sim::EntityId id : world.npc_solids()) {
        if (id == shooter || id == foe || !alive_npc(world, id)) {
            continue;
        }
        const sim::Entity* e = world.entity(id);
        const sim::NpcHull hull = sim::npc_hull(*e);
        meet(id, e->position(), hull.mins, hull.maxs, false);
    }
    return best;
}

bool NpcCombat::friend_on_line(sim::World& world, sim::EntityId id, const sim::Entity& e, const Foe& foe) const {
    // WeaponLOSCondition (0x1024f3d0): to the enemy's middle, then to their
    // eyes if a wall stops that; the first thing met decides.
    const formats::Vec3 at = e.position(), feet = foe.feet();
    const formats::Vec3 muzzle{at[0], at[1], at[2] + 56.0f};
    const sim::EntityId aimed = foe.player ? sim::kNoEntity : foe.id();
    const sim::Player* p = world.player();
    for (const formats::Vec3& to : {formats::Vec3{feet[0] + foe.lean[0], feet[1] + foe.lean[1], feet[2] + foe.middle()}, foe.eye()}) {
        formats::Vec3 dir{to[0] - muzzle[0], to[1] - muzzle[1], to[2] - muzzle[2]};
        const float reach = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (reach < 1.0f) {
            return false;
        }
        dir = {dir[0] / reach, dir[1] / reach, dir[2] / reach};
        const sim::Trace wall = world.trace(muzzle, to, {0, 0, 0}, {0, 0, 0},
                                            kBulletMask, id);
        const auto body = first_body(world, id, aimed, muzzle, dir, reach);
        if (body && body->at <= wall.fraction * reach) {
            return body->who != aimed &&
                   !hates(world, id, body->who != sim::kNoEntity ? body->who : p ? p->id() : sim::kNoEntity);
        }
        if (wall.fraction >= 1.0f) {
            return false;
        }
    }
    return false; // Walls both ways.
}

namespace {

// What a shot meets on its line, what the player holds up weighed (OpenBL's:
// docs/scripting/loose_things.md#shields): a shield stops it, or half of it;
// anything else they carry it passes.
struct ShotLine {
    sim::Trace line;
    std::optional<sim::Trace> shield; // Where it met the shield.
    bool through = false;             // Half of it went on.
};
ShotLine shot_line(const sim::World& world, const formats::Vec3& from, const formats::Vec3& to, sim::EntityId shooter) {
    ShotLine s;
    s.line = world.trace(from, to, {0, 0, 0}, {0, 0, 0}, kBulletMask, shooter);
    const auto& carried = world.physics().carried();
    if (!sim::kLooseThings || !carried || s.line.entity != static_cast<std::int32_t>(carried->body)) {
        return s;
    }
    const auto shield = world.physics().shield(world);
    if (shield != sim::PhysicsProps::Shield::None) {
        s.shield = s.line;
    }
    if (shield != sim::PhysicsProps::Shield::Whole) {
        s.through = shield == sim::PhysicsProps::Shield::Half;
        s.line = world.trace(from, to, {0, 0, 0}, {0, 0, 0}, kBulletMask, shooter, carried->body);
    }
    return s;
}

} // namespace

void NpcCombat::look_along_line(sim::World& world, sim::EntityId id, Fighter& f, const sim::Entity& e, const Foe& foe,
                                bool can, float time) {
    Fighter::Line& l = f.line;
    if (time < l.next_look) {
        return;
    }
    l.next_look = time + 0.1f;
    // His shots stopped by what the player holds up: after a while he goes
    // round it (OpenBL's).
    const formats::Vec3 from{e.position()[0], e.position()[1], e.position()[2] + 56.0f};
    const formats::Vec3 to{foe.feet()[0] + foe.lean[0], foe.feet()[1] + foe.lean[1], foe.feet()[2] + foe.middle()};
    if (can && foe.player && shot_line(world, from, to, id).shield) {
        if (l.shield_since < 0) {
            l.shield_since = time;
        }
        if (time - l.shield_since > sim::kShieldPatience) {
            l.shielded = true;
            l.blocked_until = time + kBlockedHold;
            l.extended_at = time - 0.001f;
            return;
        }
    } else if (can && l.shield_since >= 0) {
        l.shield_since = -1;
        if (std::exchange(l.shielded, false)) {
            l.blocked_until = time; // The way is clear.
        }
    }
    if (can && friend_on_line(world, id, e, foe)) {
        if (l.extended_at < 0) {
            l.extended_at = time + kBlockedExtended;
        }
        if (time >= l.blocked_until) {
            log_.push_back(name_of(e) + " holds his fire: a friend in the way");
        }
        l.blocked_until = time + kBlockedHold;
    } else if (time >= l.blocked_until) {
        l.extended_at = -1;
    }
}

bool NpcCombat::shoots(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.ranged;
}

int NpcCombat::shots_to_fake_reload(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it == fighters_.end() || !it->second.fake_reload_count ? -1 : *it->second.fake_reload_count;
}

void NpcCombat::set_shots_to_fake_reload(sim::EntityId id, int shots) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        it->second.fake_reload_count = shots;
    }
}

int NpcCombat::rounds(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it == fighters_.end() || !it->second.ranged ? -1 : it->second.magazine;
}

bool NpcCombat::armed(sim::World& world, sim::EntityId id) {
    return fighter(world, id) != nullptr;
}

void NpcCombat::falter(sim::EntityId id, float time, float seconds) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        Fighter& f = it->second;
        f.next_attack = std::max(f.next_attack, time + seconds);
        f.brain.next_attack = std::max(f.brain.next_attack, time + seconds);
    }
}

void NpcCombat::provoke(sim::World& world, sim::EntityId id) {
    const sim::Player* p = world.player();
    if (p && boss_of(world, id) == p->id()) {
        return; // A follower never turns on its boss.
    }
    if (Fighter* f = fighter(world, id)) {
        if (!f->hostile) {
            ++sightings_[id];
        }
        if (!f->hostile || f->next_look >= 0) {
            cues_.push_back({id, Cue::Spotted});
        }
        const bool found = !f->hostile || f->next_look >= 0 || f->foe != sim::kNoEntity;
        if (f->foe != sim::kNoEntity) {
            brawl_leave(id, *f);
            f->foe = sim::kNoEntity;
            f->lost_at = -1;
            f->hunt = Fighter::Hunt::None;
            f->path.clear();
            f->occluded = {};
            f->unreachable_at.reset();
        }
        f->player_enemy = true;
        f->hostile = true;
        f->next_look = -1; // Struck: it knows where the player is.
        f->struck_at = world.time();
        world.perception().set_fighting(id, true); // Fighting, it sees as far as it looks.
        if (found) {
            found_enemy(world, id, sim::kNoEntity);
        }
    }
}

void NpcCombat::provoke(sim::World& world, sim::EntityId id, sim::EntityId by) {
    // One that takes no damage does nothing about the blow
    // (docs/scripting/damage.md#invincible); one a script has does not fight.
    const sim::Entity* struck = world.entity(id);
    if (!struck || struck->number("invincible") != 0 || scripts_own(world, id)) {
        return;
    }
    const sim::Player* p = world.player();
    if (p && by == p->id()) {
        provoke(world, id);
        return;
    }
    if (by == id || by == sim::kNoEntity || boss_of(world, id) == by || !alive_npc(world, by)) {
        return;
    }
    Fighter* f = fighter(world, id);
    if (!f) {
        return;
    }
    if (!f->hostile) {
        ++sightings_[id];
    }
    const bool found = !f->hostile || f->next_look >= 0 || f->foe != by;
    if (found) {
        cues_.push_back({id, Cue::Spotted});
    }
    if (f->foe != by) {
        brawl_leave(id, *f);
        f->foe = by;
        f->lost_at = -1;
        f->hunt = Fighter::Hunt::None;
        f->path.clear();
        f->occluded = {};
        f->unreachable_at.reset();
    }
    f->hostile = true;
    f->next_look = -1;
    f->struck_at = world.time();
    world.perception().set_fighting(id, true);
    if (found) {
        found_enemy(world, id, by);
    }
}

void NpcCombat::stop_hating(sim::World& world, NpcActions& actions, sim::EntityId id) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    e->set_value("player_reaction", "D_NU 10");
    const auto it = fighters_.find(id);
    if (it == fighters_.end()) {
        return;
    }
    Fighter& f = it->second;
    f.player_enemy = false;
    if (f.foe != sim::kNoEntity) {
        return; // It fights another.
    }
    if (f.hostile && f.next_look < 0) {
        f.gave_up_at = world.time();
        cues_.push_back({id, Cue::Lost});
        log_.push_back(name_of(*e) + " lets the player be");
        actions.stop(world, id);
        world.perception().set_fighting(id, false);
    }
    brawl_leave(id, f);
    f.cover = {};
    f.brain.dodge_due = f.brain.block_due = false;
    f.hostile = false;
    f.next_look = 0;
    f.lost_at = -1;
    f.hunt = Fighter::Hunt::None;
    f.occluded = {};
    f.fighter.stop();
}

bool NpcCombat::fighting(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it != fighters_.end() && it->second.hostile && it->second.next_look < 0;
}

bool NpcCombat::hunting(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return fighting(id) && it->second.lost_at >= 0;
}

bool NpcCombat::fighting_anyone(sim::World& world) const {
    for (const auto& [id, f] : fighters_) {
        const sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        // (One the map hides or stops in its fight is out of it: update()
        // passes it by, as it is.)
        if (f.hostile && f.next_look < 0 && e && !e->removed() && !e->hidden() && !e->think_disabled() && c &&
            !sim::dead(*c)) {
            return true;
        }
    }
    return false;
}

bool NpcCombat::seeing_anyone(sim::World& world) const {
    return std::ranges::any_of(fighters_, [&](const auto& entry) {
        const sim::Entity* e = world.entity(entry.first);
        const sim::Character* c = world.character(entry.first);
        return fighting(entry.first) && entry.second.lost_at < 0 && e && !e->removed() && !e->hidden() &&
               !e->think_disabled() && c && !sim::dead(*c);
    });
}

const sim::MeleeWeapon* NpcCombat::weapon(sim::EntityId id) const {
    const auto it = fighters_.find(id);
    return it == fighters_.end() ? nullptr : &it->second.weapon;
}

bool NpcCombat::recoil(sim::World& world, NpcActions& actions, sim::EntityId id, float time) {
    const auto it = fighters_.find(id);
    if (it == fighters_.end() || !it->second.fighter.current()) {
        return false;
    }
    Fighter& f = it->second;
    if (const MeleeAttack* r = f.moves.reaction(f.fighter.current()->blocked)) {
        f.fighter.recoil(*r, time);
        actions.play(world, id, {r->label}, time);
    } else {
        f.fighter.stop();
    }
    return true;
}

void NpcCombat::interrupt(sim::EntityId id) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        it->second.fighter.stop();
        Brain& b = it->second.brain;
        if (b.doing == Brawl::Dodge || b.doing == Brawl::Guard || b.doing == Brawl::Block) {
            b.doing = Brawl::None;
        }
        // Struck, its reaction's schedule begins: SetSchedule (0x10280e50)
        // clears its conditions, the notice's too.
        b.dodge_due = b.block_due = false;
    }
}

bool NpcCombat::may_knock_back(sim::EntityId id, const std::array<std::vector<std::string>, 4>* reactions) const {
    const auto it = hit_buildup_.find(id);
    return it == hit_buildup_.end() || it->second <= kHitBuildup || (reactions && blow_throws(*reactions));
}

void NpcCombat::note_swing(sim::EntityId id, const MeleeFighter& fighter, float time) {
    const MeleeAttack* swing = fighter.current();
    // (A blocked reaction, played as an attack, strikes nothing: no swing.)
    if (swing && !swing->hits.empty() && (time - fighter.started()) * fighter.rate() >= kSwingDone * swing->duration) {
        hit_buildup_.erase(id);
    }
}

std::optional<float> line_box(const formats::Vec3& from, const formats::Vec3& dir, float length,
                              const formats::Vec3& lo, const formats::Vec3& hi) {
    float t0 = 0, t1 = length;
    for (int k = 0; k < 3 && t0 <= t1; ++k) {
        if (std::abs(dir[k]) < 1e-6f) {
            if (from[k] < lo[k] || from[k] > hi[k]) {
                return std::nullopt;
            }
            continue;
        }
        float a = (lo[k] - from[k]) / dir[k], b = (hi[k] - from[k]) / dir[k];
        if (a > b) {
            std::swap(a, b);
        }
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
    }
    return t0 <= t1 ? std::optional(t0) : std::nullopt;
}

float grounded_height(const sim::World& world, const sim::Entity& e, const formats::Vec3& from,
                      const formats::Vec3& to) {
    constexpr float kLift = 2.0f; // As far off the ground as one who stands on it may be.
    const sim::NpcHull hull = sim::npc_hull(e);
    const auto down = [&](const formats::Vec3& at, float top, float bottom) {
        return world.trace({at[0], at[1], top}, {at[0], at[1], bottom}, hull.mins, hull.maxs, kMask, e.id());
    };
    const sim::Trace here = down(from, from[2] + kLift, from[2] - kLift);
    const bool stood = !here.start_solid && here.fraction < 1.0f;
    const sim::Trace there = down(to, to[2], from[2] - (stood ? kStepSize : 0.0f));
    return !there.start_solid && there.fraction < 1.0f && there.normal[2] >= kFloorNormal ? there.end[2] : from[2];
}

void npc_step(sim::World& world, sim::Entity& e, float dx, float dy, bool aside, NpcPass* pass) {
    // Its class's hull (a rat's is small); the player never blocks a rat
    // (CNPC_VRat's slot 0x110, 0x103ad6d0, true for the player).
    const sim::NpcHull hull = sim::npc_hull(e);
    const sim::Player* player = world.player();
    const sim::EntityId passes = player && sim::scurrying_class(e.classname()) ? player->id() : sim::kNoEntity;
    const formats::Vec3 p = e.position();
    const formats::Vec3 lifted{p[0], p[1], p[2] + 1.0f};
    // No character stops one whose scripted sequence says so
    // (`pass->through_all`: the original's NAV_IGNORE_NPC, which its slot
    // 0x110, 0x1029afc0, answers to the move's trace filter with, for
    // every NPC and the player), nor one whose walker goes through whoever
    // held it up (`pass->through`, OpenBL's); the latter still stops
    // before the player, where the player is the first in its way. (One
    // that stands in another character is stopped by that one in no case:
    // World::trace's sweep of a character's box leaves out a box it starts in.)
    std::int32_t mask = kMask;
    if (pass && pass->through_all) {
        mask &= ~sim::contents::Monster;
    } else if (pass && pass->through != sim::kNoEntity) {
        const sim::Trace first = world.trace(lifted, {lifted[0] + dx, lifted[1] + dy, lifted[2]}, hull.mins, hull.maxs,
                                             sim::contents::Monster, e.id(), pass->through);
        if (!player || first.entity != static_cast<std::int32_t>(player->id())) {
            mask &= ~sim::contents::Monster;
        }
    }
    sim::Trace t = world.trace(lifted, {lifted[0] + dx, lifted[1] + dy, lifted[2]}, hull.mins,
                               hull.maxs, mask, e.id(), passes);
    if (t.start_solid) {
        // In something (a door's leaf that swung against it, a wall it
        // touches): out of it by the nearest free spot, a few units off at
        // most, and on from there the next time.
        // Set a little into the floor (a script's teleport or its mark: the
        // Sheriff's, a unit under the alley's floor), straight up out of it:
        // no spot aside is any freer. (OpenBL's; until 2026-12-31 only spots
        // aside were tried, and he stood where he was as the raid ended.)
        for (const float rise : {1.0f, 2.0f, 4.0f}) {
            const formats::Vec3 spot{lifted[0], lifted[1], lifted[2] + rise};
            if (!world.trace(spot, spot, hull.mins, hull.maxs, mask, e.id(), passes).start_solid) {
                e.place(world, {p[0], p[1], p[2] + rise}, e.yaw());
                return;
            }
        }
        for (const float r : {1.0f, 2.0f, 4.0f}) {
            for (int k = 0; k < 8; ++k) {
                const float a = static_cast<float>(k) * 0.7853982f;
                const formats::Vec3 spot{lifted[0] + std::cos(a) * r, lifted[1] + std::sin(a) * r, lifted[2]};
                if (!world.trace(spot, spot, hull.mins, hull.maxs, mask, e.id(), passes).start_solid) {
                    e.place(world, {spot[0], spot[1], p[2]}, e.yaw());
                    return;
                }
            }
        }
        // Deeper in the floor, by up to a step: up out of it, and set down
        // on it there. Maps stand NPCs so (hw_warrens_4's Nosferatu, 7 units
        // inside a sloping floor, who is to fight the two creatures beyond
        // and never left his spot: the owner's report). (OpenBL's.)
        for (float rise = 5.0f; rise <= kStepSize; rise += 1.0f) {
            const formats::Vec3 spot{lifted[0], lifted[1], lifted[2] + rise};
            if (!world.trace(spot, spot, hull.mins, hull.maxs, mask, e.id(), passes).start_solid) {
                const sim::Trace floor = world.trace(spot, {spot[0], spot[1], p[2]}, hull.mins, hull.maxs, mask, e.id(), passes);
                e.place(world, {p[0], p[1], floor.start_solid ? p[2] + rise : floor.end[2]}, e.yaw());
                return;
            }
        }
        return;
    }
    if (!aside && t.fraction < 1.0f && (t.contents & sim::contents::Monster)) {
        // An attack's movement: up to them and no further.
        e.place(world, {t.end[0], t.end[1], grounded_height(world, e, p, t.end)}, e.yaw());
        return;
    }
    if (t.fraction < 0.5f && (t.contents & sim::contents::Monster)) {
        // Another NPC (or the player) in the way: a step aside. Along the
        // side of it that was met, if that is clear; else turned to the
        // left or the right, whichever is. (OpenBL's. Until 2026-12-13 only the turns were
        // tried: a quarter turn from a heading not square to the other's
        // side leans into that side, so the one way was clear at one step
        // and the other way at the next, and an NPC shook from side to
        // side before a standing one for two seconds to get past it.)
        float along_x = 0, along_y = 0;
        int way = 0;      // Along the side met: 1, to the right of its heading; -1, to the left.
        bool slant = false; // Met at a slant: the other way along the side leads back.
        if (const float flat = std::hypot(t.normal[0], t.normal[1]); flat > 0.5f && t.entity >= 0) {
            if (const sim::Entity* other = world.entity(static_cast<sim::EntityId>(t.entity))) {
                // (The player's feet: until 2026-12-28 the spot the map made
                // the player at was taken, and the short way round the
                // player was the same side wherever they stood.)
                const formats::Vec3 o = player && player->id() == other->id() ? player->feet() : other->position();
                // The side's direction to the right of a heading into it.
                const float tx = -t.normal[1] / flat, ty = t.normal[0] / flat;
                const float length = std::max(std::hypot(dx, dy), 1e-6f);
                // Which way along it. Met at a slant (its heading more
                // than 30 degrees off square), the way the heading leans:
                // it slides by. Met squarely, away from the other's middle,
                // the short way round, which sends two that meet head-on
                // to opposite sides; middle to middle, by its right. One
                // whose walker keeps the choice (`pass`) holds to it while
                // the same one is in its way, until its heading is 45
                // degrees off square the other way; and it turns to the
                // other side, the first not clear, once: with no room on
                // either it stands before them (it went from wall to wall
                // along them, for as long as they stood). (Until 2026-12-28 the
                // lean decided from 3 degrees off square, with nothing
                // kept: with the point it headed for close behind the
                // other, the lean pulled it back before the other's middle
                // and the middle sent it out again, at every other step,
                // and two pedestrians who met on a pavement stood face to
                // face for good.)
                const float lean = (tx * dx + ty * dy) / length;
                const float off = tx * (p[0] - o[0]) + ty * (p[1] - o[1]);
                const int leans = lean < 0 ? -1 : 1;
                slant = std::abs(lean) >= 0.7f;
                const int kept = pass && pass->whom == other->id() ? pass->way : 0;
                if (kept != 0) {
                    way = slant ? leans : kept;
                } else if (std::abs(lean) >= 0.5f) {
                    way = leans;
                } else {
                    way = off < -1.0f ? -1 : 1;
                }
                along_x = tx * length;
                along_y = ty * length;
                if (pass) {
                    if (pass->whom != other->id()) {
                        pass->turned = 0;
                    }
                    pass->whom = other->id();
                    pass->way = way;
                    pass->met = true;
                }
            }
        }
        // Along that side the way chosen, then (met squarely) the other
        // way, a wall on the first; then turned off its heading. One that
        // has turned to the other side already tries no more than the way
        // it is on.
        const bool settled = pass && way != 0 && pass->turned > 0;
        for (const int go : {0, 1, 2, 3, 4, 5}) {
            if ((go < 2 && way == 0) || (go == 1 && slant) || (go > 0 && settled)) {
                continue;
            }
            const float turn = go == 2 ? 60.0f : go == 3 ? -60.0f : go == 4 ? 90.0f : -90.0f;
            const float c = std::cos(turn / kDegrees), s = std::sin(turn / kDegrees);
            const float sign = static_cast<float>(go == 0 ? way : -way);
            const float ax = go < 2 ? along_x * sign : c * dx - s * dy, ay = go < 2 ? along_y * sign : s * dx + c * dy;
            const sim::Trace aside = world.trace(lifted, {lifted[0] + ax, lifted[1] + ay, lifted[2]}, hull.mins,
                                                 hull.maxs, mask, e.id(), passes);
            if (!aside.start_solid && aside.fraction >= 1.0f) {
                dx = ax;
                dy = ay;
                t = aside;
                if (pass && go == 1) {
                    pass->way = -way; // The side it goes by after all.
                    ++pass->turned;
                }
                break;
            }
        }
    }
    formats::Vec3 to = t.end;
    if (t.fraction < 1.0f) {
        // Up a step and on, if that gets further.
        const sim::Trace up = world.trace(lifted, {lifted[0], lifted[1], lifted[2] + kStepSize}, hull.mins,
                                          hull.maxs, mask, e.id(), passes);
        const sim::Trace over = world.trace(up.end, {up.end[0] + dx, up.end[1] + dy, up.end[2]}, hull.mins,
                                            hull.maxs, mask, e.id(), passes);
        // Only onto something it can stand on (or off a ledge). Against a
        // tapering pole the move a step up gets a hair further, and the
        // sweep down then stops at once on the pole's side: taken, the NPC
        // stood a step higher on it, and climbed another step with every
        // move, up the telephone poles and street lights of Hollywood
        // (OpenBL's; Source's NPCs stand on nothing steeper than the player
        // can, a normal 0.7 up, not traced in vampire.dll).
        bool lands = false;
        if (!over.start_solid && over.fraction > t.fraction) {
            const sim::Trace landing = world.trace(over.end, {over.end[0], over.end[1], over.end[2] - kStepSize - 1.0f - 8.0f},
                                                   hull.mins, hull.maxs, mask, e.id(), passes);
            lands = !landing.start_solid && (landing.fraction >= 1.0f || landing.normal[2] >= kFloorNormal);
        }
        if (lands) {
            to = over.end;
        } else {
            // Slide along what it hit: along the side's level line, so by
            // the level part of its normal at full length. (Until 2026-12-28
            // the normal was used as it came: a side that leans, a prop set
            // down at a tilt, has a level part shorter than 1, the slide
            // kept a little of the move into the side, the sweep along it
            // was stopped at once, and the NPC stood against the prop for
            // as long as its way led into it.)
            const float flat = std::hypot(t.normal[0], t.normal[1]);
            const float nx = flat > 1e-3f ? t.normal[0] / flat : 0.0f, ny = flat > 1e-3f ? t.normal[1] / flat : 0.0f;
            const float into = dx * nx + dy * ny;
            const float sx = dx - into * nx, sy = dy - into * ny;
            const sim::Trace slide = world.trace(t.end, {t.end[0] + sx * (1 - t.fraction), t.end[1] + sy * (1 - t.fraction), t.end[2]},
                                                 hull.mins, hull.maxs, mask, e.id(), passes);
            if (!slide.start_solid) {
                to = slide.end;
            }
        }
    }
    // Down to the floor (a step down, or off a ledge): where the hull rests
    // on it, as it is (taking the lift off that too would set it a unit
    // into the floor at every step, and a rat under a sewer's curving wall
    // could then find no way out at all); else the lift taken off.
    const sim::Trace down = world.trace(to, {to[0], to[1], to[2] - kStepSize - 1.0f - 8.0f}, hull.mins,
                                        hull.maxs, mask, e.id(), passes);
    if (!down.start_solid && down.fraction < 1.0f) {
        // Against a side too steep to stand on, higher than it was: that is
        // the lift, which such a side does not carry. Back down to where it
        // was, out from the side by as much as it leans, if there is room.
        // (OpenBL's. Until 2026-12-30 it stayed up there: against a side
        // that leans, a bench's front, it rose a unit with every step, and
        // from near the seat stepped up onto it.)
        const float flat = std::hypot(down.normal[0], down.normal[1]);
        if (down.end[2] > p[2] && down.normal[2] < kFloorNormal && flat > 1e-3f) {
            const float out = (down.end[2] - p[2]) * std::max(down.normal[2], 0.0f) / flat + 0.05f;
            const formats::Vec3 low{down.end[0] + down.normal[0] / flat * out, down.end[1] + down.normal[1] / flat * out,
                                    p[2]};
            if (!world.trace(low, low, hull.mins, hull.maxs, mask, e.id(), passes).start_solid) {
                e.place(world, low, e.yaw());
                return;
            }
        }
        e.place(world, down.end, e.yaw());
        return;
    }
    if (!down.start_solid) {
        to = down.end;
    }
    e.place(world, {to[0], to[1], to[2] - 1.0f}, e.yaw());
}

namespace {

// Whether an NPC's way to the player is clear (0x102a11d0, before it runs
// up in a melee): a box twice its hull across and 12 units tall, from its
// eyes to the player's, meets nothing on the way but them.
bool way_clear(sim::World& world, sim::EntityId id, const Foe& player) {
    const formats::Vec3 eye = sim::npc_eye(world, *world.entity(id));
    const formats::Vec3 lo{sim::kNpcHullMins[0] * 2.0f, sim::kNpcHullMins[1] * 2.0f, -6.0f};
    const formats::Vec3 hi{sim::kNpcHullMaxs[0] * 2.0f, sim::kNpcHullMaxs[1] * 2.0f, 6.0f};
    const sim::Trace t = world.trace(eye, player.eye(), lo, hi, kMask, id);
    return t.fraction >= 1.0f || t.entity == static_cast<std::int32_t>(player.id());
}

constexpr float kKickLook = 2.0f;     // Seconds between its looks for a prop to kick (RandomFloat(2, 2)).
constexpr float kKickBehind = 64.0f;  // Its spot behind the prop, from the player (TASK_GET_PATH_TO_KICK_PROP).
constexpr float kKickReach = 4.0f;    // Within this of the spot it kicks (OpenBL's: the task's tolerance is 0).
constexpr float kKickGiveUp = 6.0f;   // OpenBL's: seconds it tries to get behind it.

} // namespace

sim::EntityId kick_prop_for(const sim::World& world, sim::EntityId npc, const formats::Vec3& at, const Foe& player) {
    sim::EntityId best = sim::kNoEntity;
    float nearest = 3.4e38f;
    const formats::Vec3 target = player.feet();
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->hidden() || e->removed() || e->number("npc_kickable") == 0.0f || !world.physics().body(id)) {
            continue;
        }
        const formats::Vec3 p = e->position();
        if (std::abs(p[0] - at[0]) > 512.0f || std::abs(p[1] - at[1]) > 512.0f || std::abs(p[2] - at[2]) > 64.0f) {
            continue;
        }
        const float d = (p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]);
        if (d >= nearest) {
            continue;
        }
        // In the way: the two ways (normalized in three dimensions, compared
        // in the ground plane) within 10 degrees.
        formats::Vec3 a{p[0] - at[0], p[1] - at[1], p[2] - at[2]}, b{target[0] - p[0], target[1] - p[1], target[2] - p[2]};
        const float la = std::max(std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), 1e-3f);
        const float lb = std::max(std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]), 1e-3f);
        if ((a[0] * b[0] + a[1] * b[1]) / (la * lb) <= 0.98480775f) {
            continue;
        }
        // A clear line from just over it to the player's eyes (the line
        // starts inside the prop, which a Source ray does not meet).
        const formats::Vec3 from{p[0], p[1], p[2] + 8.0f};
        const sim::Trace t = world.trace(from, player.eye(), {0, 0, 0}, {0, 0, 0},
                                         sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                             sim::contents::Moveable,
                                         id, npc);
        if (t.start_solid || (t.fraction < 1.0f && t.entity != static_cast<std::int32_t>(player.id()))) {
            continue;
        }
        nearest = d;
        best = id;
    }
    return best;
}

void kick_prop(sim::World& world, const sim::Entity& kicker, sim::EntityId prop, const formats::Vec3& target) {
    const sim::PhysicsProps::Body* b = world.physics().body(prop);
    if (!b) {
        return;
    }
    // At the player's feet raised 16, from the prop's middle (its
    // WorldSpaceCenter: its mass centre here).
    formats::Vec3 dir{target[0] - b->x[0], target[1] - b->x[1], target[2] + 16.0f - b->x[2]};
    // Within 20 degrees of the kicker's facing (UTIL_AngleDiff): beyond, the
    // way along the nearer edge, its rise kept.
    const float off = std::remainder(std::atan2(dir[1], dir[0]) * kDegrees - kicker.yaw(), 360.0f);
    if (std::abs(off) >= 20.0f) {
        const float yaw = (kicker.yaw() + (off > 0 ? 20.0f : -20.0f)) / kDegrees;
        dir[0] = std::cos(yaw);
        dir[1] = std::sin(yaw);
    }
    const float len = std::max(std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]), 1e-3f);
    const float speed = std::min(b->mass * 100.0f, 1000.0f);
    world.physics().set_velocity(prop, {dir[0] / len * speed, dir[1] / len * speed, dir[2] / len * speed + 150.0f},
                                 {0, 0, 0});
    world.physics().note_pushed(world, prop, kicker.id()); // It does not hurt its kicker.
    if (b->mass >= sim::kShovedLightest && b->mass <= sim::kShovedHeaviest) {
        world.physics().hurl(world, prop, kicker.id(), true); // OpenBL's: docs/scripting/loose_things.md#shoving.
    }
}

bool NpcCombat::kick_think(sim::World& world, NpcActions& actions, const Foe& player, sim::EntityId id,
                           Fighter& f, sim::Entity& e, float time, float dt, bool may_look) {
    // The prop it went for, gone (COND_KICK_PROP_INVALID), or too long a way.
    if (f.kick_prop != sim::kNoEntity) {
        const sim::Entity* p = world.entity(f.kick_prop);
        if (!p || p->hidden() || p->removed() || !world.physics().body(f.kick_prop) || time >= f.kick_until) {
            f.kick_prop = sim::kNoEntity;
        }
    }
    const formats::Vec3 at = e.position();
    if (f.kick_prop == sim::kNoEntity) {
        // Every 2 s (0x102b7690): one that may (allow_kick_hint_use, off
        // unless the map says so; not dodging, nor at a hint).
        if (!may_look || time < f.next_kick_look || e.value("allow_kick_hint_use") != "1") {
            return false;
        }
        f.next_kick_look = time + kKickLook;
        f.kick_prop = kick_prop_for(world, id, at, player);
        if (f.kick_prop == sim::kNoEntity) {
            return false;
        }
        // Its spot: behind the prop from the player.
        const formats::Vec3 p = world.entity(f.kick_prop)->position(), target = player.feet();
        formats::Vec3 back{p[0] - target[0], p[1] - target[1], p[2] - target[2]};
        const float len = std::max(std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]), 1e-3f);
        f.kick_spot = {p[0] + back[0] / len * kKickBehind, p[1] + back[1] / len * kKickBehind, at[2]};
        f.kick_walk = {};
        f.kick_until = time + kKickGiveUp;
        brawl_leave(id, f);
        log_.push_back(name_of(e) + " goes to kick a prop at " + (player.player ? std::string("the player") : name_of(*world.entity(player.id()))));
    }
    // Running there (its relaxed run: FORCE_RELAXED_ANIMS).
    const auto there = npc_walk_to(world, actions, graph_ ? &*graph_ : nullptr, e, f.kick_walk, f.kick_spot, "ACT_RUN",
                                   kKickReach, time, dt);
    if (!there) {
        f.kick_prop = sim::kNoEntity; // No way there.
        return false;
    }
    if (!*there) {
        return true;
    }
    // The kick (TASK_KICK_PROP): ACT_KICK, and the prop flies at once.
    // (The first of the chain the model has: play() would play them all in turn.)
    for (const std::string& kick : activity_chain("ACT_KICK", f.suffix)) {
        if (actions.has(world, id, kick)) {
            actions.play(world, id, {kick}, time, std::nullopt, false);
            break;
        }
    }
    kick_prop(world, e, f.kick_prop, player.feet());
    log_.push_back(name_of(e) + " kicks a prop at " + (player.player ? std::string("the player") : name_of(*world.entity(player.id()))));
    f.kick_prop = sim::kNoEntity;
    return true;
}

std::vector<NpcBlow> NpcCombat::update(sim::World& world, NpcActions& actions, const sim::Player& player, float time,
                                       std::mt19937& rng) {
    std::vector<NpcBlow> blows;
    const float dt = last_ ? std::clamp(time - *last_, 0.0f, 0.1f) : 0.0f;
    last_ = time;
    const formats::Vec3 player_feet = player.feet();
    const formats::Vec3 box_lo{player_feet[0] - 16, player_feet[1] - 16, player_feet[2]}, box_hi{player_feet[0] + 16, player_feet[1] + 16, player_feet[2] + 72};
    // Bullets in flight: on along their line; the first character one meets
    // before the world is struck, whomever it was fired at (a projectile's
    // touch, 0x101eec30).
    for (auto it = bullets_.begin(); it != bullets_.end();) {
        Bullet& b = *it;
        const float step = std::min(b.speed * dt, b.left);
        const formats::Vec3 to{b.position[0] + b.direction[0] * step, b.position[1] + b.direction[1] * step,
                               b.position[2] + b.direction[2] * step};
        const ShotLine shot = b.through_shield
                                  ? ShotLine{world.trace(b.position, to, {0, 0, 0}, {0, 0, 0},
                                                         kBulletMask, b.attacker,
                                                         world.physics().carried() ? world.physics().carried()->body
                                                                                   : sim::kNoEntity),
                                             std::nullopt, false}
                                  : shot_line(world, b.position, to, b.attacker);
        const sim::Trace& wall = shot.line;
        const auto impact_sound = [&](const formats::Vec3& at) {
            if (const sim::Entity* shooter = world.entity(b.attacker)) {
                sim::play_projectile_impact(world, shooter->value("additionalequipment"), at);
            }
        };
        if (shot.shield) {
            if (shot.through) { // Half of it goes on.
                b.through_shield = true;
                b.share *= 0.5f;
                world_hits_.push_back({b.attacker, *shot.shield});
            }
            world.physics().wear_shield(world, gun_points(world, b.attacker, b.share), b.position);
        }
        const auto met = first_body(world, b.attacker, b.victim, b.position, b.direction, step);
        if (met && met->at <= wall.fraction * step) {
            blows.push_back({b.attacker, nullptr, nullptr, std::nullopt, std::array<formats::Vec3, 2>{b.position, to},
                             met->who, {}, b.share, b.flown});
            blows.back().stray = met->who != b.victim;
            impact_sound({b.position[0] + b.direction[0] * met->at, b.position[1] + b.direction[1] * met->at,
                          b.position[2] + b.direction[2] * met->at});
            it = bullets_.erase(it);
            continue;
        }
        b.left -= step;
        b.flown += step;
        if (wall.fraction < 1.0f || b.left <= 0) {
            if (wall.fraction < 1.0f && !wall.start_solid) {
                world_hits_.push_back({b.attacker, wall});
                impact_sound(wall.end);
                if (b.stays) {
                    landed_.push_back({b.number, b.attacker,
                                       wall.entity > 0 ? static_cast<sim::EntityId>(wall.entity) : sim::kNoEntity,
                                       wall.end, b.direction, b.model, b.particles});
                }
                // A pellet's share, as each projectile carries.
                if (!shot.shield) {
                    shoot_thing(world, b.attacker, static_cast<sim::EntityId>(std::max(wall.entity, 0)), b.share,
                                {b.position, wall.end});
                }
            }
            it = bullets_.erase(it);
            continue;
        }
        b.position = to;
        ++it;
    }
    // Energy balls in flight (the ball's Think, 0x103efa30, every 0.1 s):
    // for its first 0.65 s each is steered toward the player's waist, 5000
    // units/s^2 times the time since its last think, then flies straight;
    // its speed held between 800 and 1400. Touching the world or the
    // player it stops (its touch, 0x103f00c0), breaking the relief nearest
    // (break_relief), and detonates at its next think (0x103ef780:
    // grenade_frag_emitter, a light, the botch sound, a screen shake, and
    // the game rules' RadiusDamage over 256 units with the ball's dice, no
    // class spared: sim::World::radius_damage). It hurts the NPCs and props
    // in reach, either brother too, and the player by the blow it gives,
    // which the program resolves.
    for (auto it = balls_.begin(); it != balls_.end();) {
        EnergyBall& b = *it;
        if (b.removed_at >= 0) {
            it = time >= b.removed_at ? balls_.erase(it) : std::next(it);
            continue;
        }
        if (b.touched || time - b.launched > kBallLife) {
            if (!b.touched || time >= b.next_think) {
                bursts_.push_back(b.position);
                // WeaponSound(13): the ball's "botch", weapons/grenade/explode.wav.
                sim::play_item_sound_at(world, "item_w_chang_energy_ball", "botch", b.position);
                sim::World::Blast blast;
                blast.origin = b.position;
                blast.radius = kBallRadius;
                blast.dice = static_cast<float>(b.damage.dice);
                blast.kind = b.damage.kind;
                blast.bits = b.damage.bits;
                blast.attacker = b.attacker;
                if (const auto dice = world.radius_damage(blast, false)) {
                    blows.push_back({b.attacker, nullptr, nullptr, sim::DiceDamage{b.damage.kind, *dice, b.damage.bits}});
                }
                b.touched = true;
                b.removed_at = time + kBallLinger;
            }
            ++it;
            continue;
        }
        if (time >= b.next_think) {
            const float since = time - b.last_think;
            b.last_think = time;
            b.next_think = time + kBallThink;
            if (time - b.launched <= kBallSteerFor) {
                const formats::Vec3 to{player_feet[0] - b.position[0], player_feet[1] - b.position[1],
                                       player_feet[2] + kBallAimUp - b.position[2]};
                const float len = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
                if (len > 1e-6f) {
                    for (int k = 0; k < 3; ++k) {
                        b.velocity[k] += to[k] / len * kBallSteer * since;
                    }
                }
            }
            const float speed = std::sqrt(b.velocity[0] * b.velocity[0] + b.velocity[1] * b.velocity[1] +
                                          b.velocity[2] * b.velocity[2]);
            if (speed > 1e-6f) {
                const float wanted = std::clamp(speed, kBallSpeed, kBallMaxSpeed);
                for (int k = 0; k < 3; ++k) {
                    b.velocity[k] *= wanted / speed;
                }
            }
        }
        const float speed = std::sqrt(b.velocity[0] * b.velocity[0] + b.velocity[1] * b.velocity[1] +
                                      b.velocity[2] * b.velocity[2]);
        const float step = speed * dt;
        const formats::Vec3 dir = speed > 1e-3f ? formats::Vec3{b.velocity[0] / speed, b.velocity[1] / speed,
                                                                b.velocity[2] / speed}
                                                : formats::Vec3{1, 0, 0};
        const formats::Vec3 to{b.position[0] + dir[0] * step, b.position[1] + dir[1] * step,
                               b.position[2] + dir[2] * step};
        const sim::Trace wall = world.trace(b.position, to, {0, 0, 0}, {0, 0, 0},
                                            kBulletMask, b.attacker);
        const auto t = segment_box(b.position, dir, step, box_lo, box_hi);
        if (t && *t <= wall.fraction * step) {
            b.touched = true;
            b.position = {b.position[0] + dir[0] * *t, b.position[1] + dir[1] * *t, b.position[2] + dir[2] * *t};
        } else if (wall.fraction < 1.0f) {
            // Stopped a unit short of the surface, so its blast's line starts in the open.
            const float back = std::max(wall.fraction * step - 1.0f, 0.0f);
            b.touched = true;
            b.position = {b.position[0] + dir[0] * back, b.position[1] + dir[1] * back, b.position[2] + dir[2] * back};
        } else {
            b.position = to;
        }
        if (b.touched) {
            if (const sim::EntityId relief = break_relief(world, b.position, rng); relief != sim::kNoEntity) {
                log_.push_back("an energy ball breaks a relief: " + std::string(world.entity(relief)->value("model")));
            }
        }
        ++it;
    }
    // Haters within sight of the player join the fight; none once the
    // player is dead (each would stop again at once: choose_foe).
    for (sim::EntityId id = 0; id < world.entity_count() && !player.dead(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (const auto it = fighters_.find(id); it != fighters_.end() && it->second.hostile) {
            continue;
        }
        if (!e || e->hidden() || e->removed() || e->think_disabled() || unarmed_.count(id) ||
            !sim::npc_character_class(e->classname()) || !e->hates_player() || scripts_own(world, id)) {
            continue;
        }
        // (However far, when its squad remembers the player: below.)
        const formats::Vec3 at = e->position();
        if (std::hypot(at[0] - player_feet[0], at[1] - player_feet[1]) > kSight &&
            !world.squads().recall(id, player.id())) {
            continue;
        }
        // Armed or not, it is looked at once; armed, it fights once it sees
        // the player.
        if (Fighter* f = fighter(world, id)) {
            f->hostile = true;
        }
    }
    join_followers_fights(world, time);
    updating_ = true;
    for (auto& [id, f] : fighters_) {
        sim::Entity* e = world.entity(id);
        const sim::Character* c = world.character(id);
        if (!e || e->hidden() || e->removed() || e->think_disabled() || !c || sim::dead(*c)) {
            brawl_leave(id, f); // The dead give up their place,
            f.cover = {};       // and their hint.
            continue;
        }
        if (!f.hostile || (busy_ && busy_(id))) {
            f.brain.doing = Brawl::None; // A move of its own: it chooses anew after.
            f.brain.dodge_due = f.brain.block_due = false; // (Its schedule clears them.)
            continue;
        }
        // Each step of a hunt begun is a schedule begun, which clears its
        // conditions (SetSchedule, 0x10280e50): the notice's dodge and
        // block too. A hunt over as it sees the player again goes to the
        // melee's choice, which reads them first (brawl).
        struct HuntStep {
            Fighter& f;
            Fighter::Hunt was;
            ~HuntStep() {
                if (f.hunt != was && f.hunt != Fighter::Hunt::None) {
                    f.brain.dodge_due = f.brain.block_due = false;
                }
            }
        } hunt_step{f, f.hunt};
        // A script that cannot be interrupted takes it out of its fight
        // (MakeOblivious clears its enemy, 0x1026d130), and plays it.
        const bool scripted = scripts_own(world, id);
        if (scripted || !choose_foe(world, id, f, *e, time)) {
            // No one left it hates: it stops (a follower follows again).
            log_.push_back(name_of(*e) + " stops fighting");
            brawl_leave(id, f);
            f.cover = {};
            f.brain.dodge_due = f.brain.block_due = false; // No enemy: its conditions cleared (0x1027be60).
            f.hostile = false;
            f.foe = sim::kNoEntity;
            f.next_look = 0;
            f.lost_at = -1;
            f.hunt = Fighter::Hunt::None;
            f.occluded = {};
            f.fighter.stop();
            if (!scripted) {
                actions.stop(world, id);
            }
            world.perception().set_fighting(id, false);
            continue;
        }
        const Foe foe = f.foe == sim::kNoEntity ? Foe::of(player) : Foe::of(world, *world.entity(f.foe));
        const formats::Vec3 target = foe.feet();
        const std::string foe_name = foe.player ? std::string("the player") : name_of(*world.entity(f.foe));
        const formats::Vec3 at = e->position();
        // A hater fights once it sees the player (struck, it fights at once):
        // as its senses have it (docs/scripting/perception.md), within its
        // sight and view cone, in clear sight, not Obfuscated from it. One
        // that hears the player turns to where the noise was.
        // In a squad, the squad's memory is its own (GetEnemies): once a
        // squadmate has seen the player, it has them for its enemy too
        // (BestEnemy takes any it hates there), wherever it is.
        if (f.next_look >= 0 && foe.player) {
            if (time < f.next_look) {
                continue;
            }
            const sim::Awareness* a = world.perception().awareness(id);
            const sim::SquadEnemy* told = world.squads().recall(id, player.id());
            if ((!a || !a->sees) && !(told && told->seen_at > f.gave_up_at)) {
                if (a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5 &&
                    !(handled_ && handled_(id))) {
                    const float yaw = std::atan2(a->heard_from[1] - at[1], a->heard_from[0] - at[0]) * 57.29578f;
                    e->face(world, yaw);
                }
                f.next_look = time + 0.1f;
                continue;
            }
            f.next_look = -1; // Seen: no more looking.
            world.perception().set_fighting(id, true);
            cues_.push_back({id, Cue::Spotted});
            found_enemy(world, id, sim::kNoEntity);
        }
        // Its memory of the player: seen, it knows where they are; lost, it
        // keeps the place it last saw or heard them (their true place 2.5 s
        // longer), hunts there, and a minute unseen gives up: it hates them
        // still, and fights again on sight.
        const sim::Awareness* a = world.perception().awareness(id);
        // (One touching the player knows where they are, whichever way it
        // faces: an attack's own movement can carry it past them.)
        const bool touching = std::hypot(at[0] - target[0], at[1] - target[1]) < 48.0f && std::abs(at[2] - target[2]) < 72.0f;
        const bool sees = (foe.player ? !a || a->sees : sees_npc(world, id, *e, foe)) || touching ||
                          (f.struck_at >= 0 && world.time() - f.struck_at < kStruckKnowledge);
        if (sees) {
            // What it sees, its squad knows (openbl/sim/squads.hpp).
            world.squads().report_seen(id, foe.id(), target,
                                       foe.player ? player.velocity() : formats::Vec3{0, 0, 0}, world.time());
            f.known = target;
            f.known_velocity = foe.player ? player.velocity() : formats::Vec3{0, 0, 0};
            if (f.lost_at >= 0) {
                log_.push_back(name_of(*e) + " sees " + foe_name + " again");
                cues_.push_back({id, Cue::Reacquired});
            }
            f.lost_at = -1;
            f.hunt = Fighter::Hunt::None;
            f.hunt_walks = f.hunt_settles = false;
            if (f.occluded.plan != Fighter::Occluded::Plan::TakeCover) {
                f.occluded = {};
            }
        } else {
            if (f.lost_at < 0) {
                f.lost_at = time;
                f.known = target;
                f.hunt = Fighter::Hunt::Chase;
                // (Its way to where they are is kept: seen and lost by
                // turns through a gap beside the stairs, a way found afresh
                // each time sent it back to the node behind it.)
                if (time >= f.next_plan || std::hypot(target[0] - f.planned[0], target[1] - f.planned[1]) > 64.0f) {
                    f.path.clear();
                }
                f.stood = at;
                f.moved_at = time;
                log_.push_back(name_of(*e) + " loses sight of " + foe_name);
                // GatherEnemyConditions (0x10270c15), once for a sight had:
                // OnLostPlayerLOS for the player, OnLostEnemyLOS for any.
                if (sim::Entity* self = world.entity(id)) {
                    if (foe.player) {
                        self->fire_output(world, "OnLostPlayerLOS", id);
                    }
                    self->fire_output(world, "OnLostEnemyLOS", id);
                }
                // A gunman chooses what it does then (npc_occluded.cpp); a
                // fighter hand to hand runs to where it last knew them
                // (CNPC_VHuman's melee choice, 0x102b6fe0 from 0x10385e40:
                // SCHED_TROIKA_MELEE_ADVANCE_NR_LKP; the shares are not
                // asked) once its cover from a player out of reach, which
                // sight lost does not cut short, is over.
                if (f.ranged) {
                    occluded_choose(world, id, f, *e, world.squads().others_see(id, foe.id(), world.time()), time, rng);
                }
            } else if (time - f.lost_at < kFreeKnowledge) {
                f.known = target;
            } else if (foe.player && a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5) {
                f.known = a->heard_from; // A noise of theirs places them anew.
                if (f.hunt != Fighter::Hunt::Chase && f.occluded.plan == Fighter::Occluded::Plan::None) {
                    f.hunt = Fighter::Hunt::Chase;
                    f.path.clear();
                    f.stood = at;
                    f.moved_at = time;
                }
            }
            // Its squad's memory: seen by a squadmate since it last knew,
            // where and when are the squad's (their true place for 2.5 s
            // after). While its squad sees them (COND_SQUAD_SEE_ENEMY) a
            // lone hunt is broken off: a gunman chooses anew, by its squad's
            // variants (npc_occluded.cpp); a fighter hand to hand runs at
            // them (its ..._MELEE_ADVANCE_NR_LKP again, to where its squad
            // now knows them).
            if (const sim::SquadEnemy* told = world.squads().recall(id, foe.id())) {
                const float told_at = time - static_cast<float>(world.time() - told->seen_at);
                if (told_at > f.lost_at) {
                    f.lost_at = told_at;
                    f.known = told->known;
                    if (f.ranged && !f.occluded.squad && world.squads().others_see(id, foe.id(), world.time())) {
                        occluded_choose(world, id, f, *e, true, time, rng);
                    } else if (!f.ranged && f.hunt != Fighter::Hunt::Chase &&
                               world.squads().sees(id, foe.id(), world.time())) {
                        f.hunt = Fighter::Hunt::Chase;
                        f.path.clear();
                        f.stood = at;
                        f.moved_at = time;
                        log_.push_back(name_of(*e) + " runs at " + foe_name + ", seen by its squad");
                    }
                }
            }
            if (time - f.lost_at >= kDiscard) {
                f.gave_up_at = world.time();
                f.cover = {};
                log_.push_back(name_of(*e) + " gives up the hunt");
                // The enemy gone from its mind (0x1027a0bf): OnLostPlayer if
                // it was the player, else OnLostEnemy.
                if (sim::Entity* self = world.entity(id)) {
                    self->fire_output(world, foe.player ? "OnLostPlayer" : "OnLostEnemy", id);
                }
                f.brain.dodge_due = f.brain.block_due = false; // (Its idle schedule clears them.)
                if (!foe.player) {
                    // An NPC forgotten: the next choice finds another, or it stops.
                    f.foe = sim::kNoEntity;
                    f.next_choose = 0;
                    f.lost_at = -1;
                    brawl_leave(id, f);
                }
                cues_.push_back({id, Cue::Lost});
                f.next_look = time;
                f.hunt = Fighter::Hunt::None;
                f.occluded = {};
                f.fighter.stop();
                actions.stop(world, id);
                world.perception().set_fighting(id, false);
                if (foe.player && formats::iequals(e->classname(), "npc_VCop")) {
                    stop_hating(world, actions, id); // Out of combat, a cop is neutral again.
                }
                continue;
            }
        }
        // COND_SHOULD_BLOCK cuts its attack short (SCHED_TROIKA_MELEE_ATTACK1's
        // interrupts), at its next gathering of conditions; not a counter
        // (SCHED_TROIKA_MELEE_DODGE, _BLOCK_HEAVY) nor a blocked recoil.
        if (f.fighter.current() && f.brain.block_due && !f.brain.countering && f.brain.doing == Brawl::Attack &&
            time >= f.brain.next_think) {
            f.fighter.stop();
            actions.stop(world, id);
            f.brain.doing = Brawl::None;
        }
        // An attack under way: its strikes on the player. It turns to
        // keep facing them through it (the attack task's run, 0x102ab2b2).
        if (f.fighter.current()) {
            note_swing(id, f.fighter, time);
            if (sees && !f.ranged) {
                const float want = std::atan2(target[1] - at[1], target[0] - at[0]) * kDegrees;
                const float turn = std::clamp(std::remainder(want - e->yaw(), 360.0f), -kTurnRate * dt, kTurnRate * dt);
                if (turn != 0.0f) {
                    e->face(world, e->yaw() + turn);
                }
            }
            // Its points' rays through the player's hull (their collision
            // box), each record striking once a stretch
            // (docs/scripting/melee.md#what-a-swing-strikes).
            const formats::Vec3 lo{target[0] + foe.mins()[0], target[1] + foe.mins()[1], target[2] + foe.mins()[2]};
            const formats::Vec3 hi{target[0] + foe.maxs()[0], target[1] + foe.maxs()[1], target[2] + foe.maxs()[2]};
            for (const MeleeStrike& s : f.fighter.update(f.moves, time, at, e->yaw())) {
                if (!f.fighter.struck(s, foe.id()) && strike_meets_box(s, lo, hi)) {
                    f.fighter.mark_struck(s, foe.id());
                    if (sim::hengeyokai_class(e->classname()) && time - f.landed_at < kZygaenaBlowApart) {
                        continue;
                    }
                    f.landed_at = time;
                    blows.push_back({id, f.fighter.current(), s.hit, std::nullopt, std::nullopt,
                                     foe.player ? sim::kNoEntity : foe.id()});
                }
                swing_at_things(world, id, f.fighter, f.weapon, s);
            }
            continue;
        }
        // Its dodge under way (npc_brawl.cpp), and its counter.
        if (dodge_think(world, actions, foe, id, f, *e, time, dt)) {
            continue;
        }
        if (actions.reacting(id)) {
            // Firing, he keeps turning to whom he shoots at (the attack
            // task's run, 0x102ab1e5): they may have walked past him since.
            const NpcActions::Playing* shot = f.ranged && f.cover.hint == sim::kNoEntity ? actions.playing(id) : nullptr;
            if (shot && formats::iequals(shot->activity, "ACT_RANGE_ATTACK_" + f.suffix) && (sees || f.shoots_at)) {
                const formats::Vec3& to = f.shoots_at ? *f.shoots_at : target;
                const float off = std::remainder(std::atan2(to[1] - at[1], to[0] - at[0]) * kDegrees - e->yaw(), 360.0f);
                const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
                if (turn != 0.0f) {
                    e->face(world, e->yaw() + turn);
                }
            }
            // Knocked back, blocking, dodging, firing: what it did in the
            // melee is over (but a step back or an attack's last frames,
            // which are its own).
            if (f.brain.doing != Brawl::Stepback && f.brain.doing != Brawl::Attack) {
                f.brain.doing = Brawl::None;
            }
            continue;
        }
        f.shoots_at.reset();
        // Its progress: stuck a while, the way is looked for again; a hunt's
        // chase stuck longer hunts where it stands.
        if (std::hypot(at[0] - f.stood[0], at[1] - f.stood[1]) > 1.0f) {
            f.stood = at;
            f.moved_at = time;
        }
        // Running on the spot is no progress either: stepping aside before
        // one in its way and sliding back, for ever. Held up so by another
        // NPC it goes through them, as the other walkers that get on all
        // the same (NpcWalk::reroute, OpenBL's), but where they stand at
        // what it runs to.
        npc_through(world, *e, f.pass, time, f.through_until);
        const bool running = time - f.ran_at < kStillRuns;
        bool held = running && time - f.got_on_at > kStuck;
        if (held && f.pass.through == sim::kNoEntity) {
            const sim::Entity* by = npc_held_by(world, *e, f.goal);
            const formats::Vec3 to = sees ? target : f.known;
            const float wide = by ? sim::npc_hull(*e).maxs[0] + sim::npc_hull(*by).maxs[0] : 0.0f;
            if (by && by->id() != foe.id() && !(world.player() && world.player()->id() == by->id()) &&
                (std::abs(to[0] - by->position()[0]) >= wide || std::abs(to[1] - by->position()[1]) >= wide)) {
                f.pass.through = by->id();
                f.through_until = time + kNpcThroughSeconds;
                f.got_on_at = time;
                held = false;
            }
        }
        const bool stuck = held || time - f.moved_at > kStuck;
        if (!sees && f.hunt == Fighter::Hunt::Chase &&
            (time - f.moved_at > kStall || (running && time - f.got_on_at > kStall))) {
            f.known = at;
        }
        const formats::Vec3 aim = sees ? target : f.known;
        const float distance = std::hypot(aim[0] - at[0], aim[1] - at[1]);
        // A gunman stands where he sees the player within his gun's range;
        // others close in to reach.
        bool shooting = false;
        if (sees && f.ranged && distance <= f.range) {
            const sim::Trace line = world.trace({at[0], at[1], at[2] + 56.0f}, foe.eye(), {0, 0, 0}, {0, 0, 0},
                                                kBulletMask, id);
            const auto& carried = world.physics().carried(); // (He fires at a shield too.)
            shooting = line.fraction >= 1.0f ||
                       (sim::kLooseThings && carried && line.entity == static_cast<std::int32_t>(carried->body)) || (!foe.player && line.entity == static_cast<std::int32_t>(foe.id()));
        }
        // A friend in his line of fire (CheckAttacks, 0x1026dfd0: looked at
        // with his enemy in his gun's range and within 60 degrees of his
        // facing).
        if (f.ranged) {
            const float yaw = e->yaw() / kDegrees;
            const bool faces = (target[0] - at[0]) * std::cos(yaw) + (target[1] - at[1]) * std::sin(yaw) >= 0.5f * distance;
            look_along_line(world, id, f, *e, foe, sees && distance <= f.range && faces, time);
        }
        // A thrower stands to throw from afar (and through the throw).
        const bool throwing = f.throws && f.throw_started >= 0;
        const bool may_throw = f.throws && foe.player && !throws_elsewhere_ && sees && distance > kThrowRange && time >= f.next_throw &&
                               !actions.reacting(id);
        // Hand to hand with the player in sight: the melee
        // (npc_brawl.cpp), which runs it up to some distance or does
        // something else itself.
        // (A friend passing before its eyes does not end it: for as long
        // as it knows where the player is.)
        // A prop kicked at the player (SCHED_TROIKA_KICK_PROP_AT_ENEMY): one
        // that cannot get at them, a gunman without a clear shot or a
        // fighter out of reach whose way to them is blocked, looks for one
        // in the way.
        const bool kick_may_look =
            f.kick_prop == sim::kNoEntity && f.cover.hint == sim::kNoEntity && time >= f.next_kick_look &&
            sees && !throwing && !may_throw && !(f.ranged && (f.reload_due || f.reload.kind != Fighter::Reload::Kind::None ||
                                                       (f.fake_reload_count && *f.fake_reload_count <= 0))) &&
            e->value("allow_kick_hint_use") == "1" &&
            !sim::gargoyle_class(e->classname()) && // (COND_SHOULD_KICK is cleared, 0x10378df0.)
            (f.ranged ? !shooting : distance > kReach + 8.0f && !way_clear(world, id, foe));
        if (kick_think(world, actions, foe, id, f, *e, time, dt, kick_may_look)) {
            continue;
        }
        // A gunman's shoot-at hint, before the rest of the ranged choice
        // (CNPC_VHuman's, 0x1038658c).
        if (shoot_hint_think(world, actions, foe, id, f, *e, time, dt, rng, blows)) {
            continue;
        }
        // One with a melee weapon besides its gun turns to it when its enemy
        // comes too close (the ranged choice, 0x103865d7:
        // COND_TOO_CLOSE_FOR_RANGED, HasMeleeWeapon and CanEnterMelee,
        // 0x10385ab0), its gun loaded and no reload under way: it must get a
        // place in the melee, and not have left one just now
        // (docs/scripting/melee.md#the-second-weapon).
        if (f.ranged && sees && !f.reload_due && f.reload.kind == Fighter::Reload::Kind::None) {
            const float up = target[2] - at[2];
            const bool yukie = e->classname() == "npc_VYukie";
            if (std::sqrt(distance * distance + up * up) < kTooCloseForRanged && (yukie || time >= f.no_melee_until) &&
                !(std::abs(up) > 64.0f && unreachable(f, target, time)) && spare(world, id) == Spare::Melee) {
                const auto distance_of = [&](sim::EntityId m) {
                    const sim::Entity* o = world.entity(m);
                    if (!o) {
                        return 20000.0f;
                    }
                    const formats::Vec3 p = o->position();
                    return std::hypot(p[0] - target[0], p[1] - target[1], p[2] - target[2]);
                };
                if (places_of(f).add(id, distance_of) || yukie) {
                    f.melee_until = time + std::uniform_real_distribution<float>(yukie ? kYukieForMin : kMeleeForMin,
                                                                                 yukie ? kYukieForMax : kMeleeForMax)(rng);
                    f.brain.placed = true;
                    changing_.push_back(id);
                    continue;
                }
            }
        }
        // A gunman's reload, faked or not (npc_cover.cpp).
        if (f.ranged && reload_think(world, actions, foe, id, f, *e, sees, time, dt, rng)) {
            continue;
        }
        const bool knows = sees || (f.lost_at >= 0 && time - f.lost_at < kFreeKnowledge);
        // A gunman takes cover (npc_cover.cpp).
        if (f.ranged && cover_think(world, actions, foe, id, f, *e, sees, knows, shooting, aim, time, dt, rng, blows)) {
            continue;
        }
        // A gunman's hunt is cut short by the player out of reach
        // (COND_ENEMY_UNREACHABLE): it chooses anew, which is the wait.
        if (f.ranged && !sees && f.occluded.plan == Fighter::Occluded::Plan::None &&
            f.hunt != Fighter::Hunt::None && unreachable(f, target, time)) {
            occluded_choose(world, id, f, *e, world.squads().others_see(id, foe.id(), world.time()), time, rng);
        }
        // One with a gun besides its melee weapon goes back to it when it
        // has lost its enemy (the melee's choice, 0x102b6fe0:
        // COND_ENEMY_OCCLUDED), or cannot get at them (0x103861dc's
        // COND_ENEMY_UNREACHABLE before it), and looks for them as a gunman.
        if (!f.ranged && !throwing && !may_throw && (!knows || (sees && unreachable(f, target, time))) &&
            spare(world, id) == Spare::Ranged) {
            to_gun(id, f, time, rng);
            continue;
        }
        // A fighter hand to hand that sees the player and holds them out of
        // reach (no way led there), as its next choice comes or its run up
        // fails, leaves the melee and takes cover (CNPC_VHuman's melee
        // choice, 0x103861dc: LeaveMelee, schedule 0x17,
        // TAKE_COVER_FROM_ENEMY). *OpenBL's:* a run up whose way is not
        // found ends at once (the original's falls to its fail schedule,
        // the idle's combat moves, first). The runners take it too (their
        // melee choice, 0x103c3310, without leaving the melee). Not the
        // Chang brothers, whose choice (0x1036d800) has no such line, nor
        // Andrei's beast, whose class's was not read.
        const bool covers = !std::string_view(e->classname()).starts_with("npc_VChangBros") &&
                            e->classname() != "npc_VSabbatLeader";
        if (!f.ranged && covers && sees && !throwing && !may_throw &&
            f.occluded.plan == Fighter::Occluded::Plan::None &&
            (f.brain.doing == Brawl::None || f.brain.doing == Brawl::Advance ||
             f.brain.doing == Brawl::AdvanceSlow || f.brain.doing == Brawl::WaitAdvance) &&
            unreachable(f, target, time)) {
            brawl_leave(id, f);
            f.brain.doing = Brawl::None;
            f.occluded.plan = Fighter::Occluded::Plan::TakeCover;
            f.occluded.until = time + 0.2f;
            log_.push_back(name_of(*e) + " cannot reach " + foe_name + ": takes cover");
        }
        // The player out of sight or reach (npc_occluded.cpp): a gunman's
        // plan, a fighter's cover.
        if (occluded_think(world, actions, foe, id, f, *e, sees, time, dt, rng)) {
            brawl_leave(id, f);
            continue;
        }
        // The hunt's way on, its look about and its wait, wherever it has
        // got to: on along the way they were going (TASK_WALK_PATH_HUNT,
        // walking), looking about 3 to 6 s, idling up to a second and
        // waiting 10 to 30 s; then the schedule again (a gunman chooses
        // anew). *OpenBL's:* a way on it cannot walk ends where it is.
        if (!sees && (f.hunt == Fighter::Hunt::On || f.hunt == Fighter::Hunt::Look || f.hunt == Fighter::Hunt::Wait)) {
            brawl_leave(id, f);
            if (f.hunt == Fighter::Hunt::On) {
                const std::string gait = actions.has(world, id, "ACT_WALK_" + f.suffix) ? "ACT_WALK_" + f.suffix : "ACT_WALK";
                const auto there =
                    f.hunt_on ? npc_walk_to(world, actions, graph_ ? &*graph_ : nullptr, *e, f.hunt_walk, *f.hunt_on,
                                            gait, kKnownReach, time, dt)
                              : std::optional<bool>(true);
                if (!there || *there || time >= f.hunt_until) {
                    f.hunt = Fighter::Hunt::Look;
                    f.hunt_until = time + kLookMin + std::uniform_real_distribution<float>(0, kLookRandom)(rng);
                    log_.push_back(name_of(*e) + " looks about where " + foe_name + " was");
                }
                continue;
            }
            if (f.hunt == Fighter::Hunt::Look) {
                if (!actions.loop(world, id, "ACT_ALERT_FIDGET_AGRO_LOOKAROUND_" + f.suffix, time) &&
                    !actions.loop(world, id, "ACT_ALERT_FIDGET_AGRO_LOOKAROUND", time) &&
                    !actions.loop(world, id, "ACT_ALERT_FIDGET_LOOKAROUND", time)) {
                    actions.loop(world, id, "ACT_IDLE", time);
                }
                if (time >= f.hunt_until) {
                    f.hunt = Fighter::Hunt::Wait;
                    f.hunt_until = time + std::uniform_real_distribution<float>(0, 1)(rng) + kWaitMin +
                                   std::uniform_real_distribution<float>(0, kWaitRandom)(rng);
                }
            } else {
                if (!actions.loop(world, id, "ACT_IDLE_" + f.suffix, time)) {
                    actions.loop(world, id, "ACT_IDLE", time);
                }
                if (time >= f.hunt_until) {
                    if (f.ranged) {
                        occluded_choose(world, id, f, *e, world.squads().others_see(id, foe.id(), world.time()), time, rng);
                    } else {
                        f.hunt = Fighter::Hunt::Chase;
                        f.stood = at;
                        f.moved_at = time;
                    }
                }
            }
            continue;
        }
        // (Out of sight, a player it holds out of reach is not run at for
        // the free knowledge's 2.5 s: its run to where it last knew them
        // finds no way, ..._MELEE_ADVANCE_NR_LKP_FAILED.)
        const bool harmless = harmless_ && harmless_(id);
        const bool brawls = knows && !f.ranged && !throwing && !may_throw && !harmless &&
                            (sees || !unreachable(f, target, time));
        std::optional<float> run_to;
        if (brawls) {
            run_to = brawl_think(world, actions, foe, id, f, *e, time, rng);
            if (busy_ && busy_(id)) {
                f.brain.doing = Brawl::None; // Its own move began at the choice (set_chooser).
                continue;
            }
        } else {
            brawl_leave(id, f);
        }
        const float reach = shooting || throwing || may_throw ? distance
                            : brawls ? run_to.value_or(distance)
                            : sees ? (harmless ? kStandsBy : kReach)
                            : kKnownReach;
        // Where it heads: the aim, or the next node on its way to it (the
        // way kept while it makes progress and the aim stays, else looked
        // for again; nodes passed once reached or once the one after is in
        // a straight line).
        formats::Vec3 goal = aim;
        if (graph_ && distance > reach + 8.0f && !NavGraph::clear(world, id, at, aim)) {
            const bool moved = std::hypot(aim[0] - f.planned[0], aim[1] - f.planned[1]) > 64.0f;
            if (f.path.empty() || time >= f.next_plan || moved || stuck) {
                if (stuck && f.path.size() > 1) {
                    // The node ahead it could not walk to (a link the graph
                    // has that its stepping cannot take): kept off its ways
                    // for a while, and another way looked for.
                    if (f.passed) {
                        f.avoid.links.emplace_back(*f.passed, f.path.front());
                    } else {
                        f.avoid.starts.push_back(f.path.front());
                    }
                    f.avoid_until = time + kAvoidSeconds;
                } else if (time >= f.avoid_until) {
                    f.avoid = {};
                }
                const std::optional<formats::Vec3> heading =
                    !stuck && f.path.size() > 1 ? std::optional(f.path.front()) : std::nullopt;
                f.path = graph_->path(world, id, at, aim, f.avoid.empty() ? nullptr : &f.avoid);
                // The new way begins at the node nearest it, which may be
                // the one it has just come by: not back to that, if the way
                // goes on by the node it was heading for (npc_walk.cpp).
                const bool on = f.passed && heading && f.path.size() > 2 && f.path[0] == *f.passed && f.path[1] == *heading;
                if (on) {
                    f.path.erase(f.path.begin());
                }
                if (f.path.empty()) {
                    // No way there: the player out of reach (RememberUnreachable),
                    // where they are now.
                    f.unreachable_at = target;
                    f.unreachable_until = time + kUnreachableTime;
                    if (!sees && !f.ranged && f.hunt == Fighter::Hunt::Chase) {
                        // A fighter's run to where it last knew them fails:
                        // it looks about where it stands
                        // (..._MELEE_ADVANCE_NR_LKP_FAILED).
                        f.hunt = Fighter::Hunt::Look;
                        f.hunt_until = time + kLookMin + std::uniform_real_distribution<float>(0, kLookRandom)(rng);
                        log_.push_back(name_of(*e) + " finds no way to where " + foe_name + " was");
                    }
                }
                if (!on) {
                    f.passed.reset();
                }
                f.next_plan = time + kReplan;
                f.planned = aim;
                f.moved_at = time;
                if (held) {
                    f.got_on_at = time;
                }
            }
            for (int tries = 0; tries < kLinkTries; ++tries) {
                // (By a node it goes to the node itself, unless the next one
                // is straight ahead from beside it, or it has not got on for
                // half a second: as the other walkers since 2026-12-28,
                // npc_walk.cpp. Until
                // 2026-12-31 a node counted as come by from 16 units: the
                // link on was then judged from beside it, and a good one
                // that passes a corner closely kept off its ways, with no
                // other: the thug stood on sm_warehouse_1's landing.)
                while (f.path.size() > 1) {
                    const float to_node = std::hypot(f.path[0][0] - at[0], f.path[0][1] - at[1]);
                    if (to_node >= 2.0f && !NavGraph::clear(world, id, at, f.path[1]) &&
                        (to_node >= 16.0f || time - f.moved_at < 0.5f)) {
                        break;
                    }
                    f.passed = f.path.front();
                    f.path.erase(f.path.begin());
                }
                // At a node, the link on to the next one looked along once:
                // one its hull cannot walk straight, and that nothing but
                // the world stops (a door is opened below), is kept off its
                // ways at once and another way looked for. The shipped
                // graphs link across what a human cannot walk: by
                // sm_warehouse_1's stairs three links cut across the
                // stairs' side, and walked into, each held the thug until
                // he was stuck (1.5 s), some 12 s in all. OpenBL's, after
                // Source's navigator, which marks a link it fails to move
                // along stale at once (not traced in vampire.dll).
                if (!f.passed || f.path.size() < 2 ||
                    std::hypot((*f.passed)[0] - at[0], (*f.passed)[1] - at[1]) > 24.0f) {
                    break;
                }
                const std::pair link{*f.passed, f.path.front()};
                if (f.tried == link) {
                    break;
                }
                if (NavGraph::clear(world, id, at, link.second)) {
                    f.tried = link;
                    break;
                }
                // (Judged from the node, not from beside it, where a corner
                // may be between: to the node first, unless he is held up.)
                if (std::hypot(link.first[0] - at[0], link.first[1] - at[1]) >= 2.0f && time - f.moved_at < 0.5f) {
                    f.path.insert(f.path.begin(), link.first);
                    break;
                }
                f.tried = link;
                const sim::NpcHull hull = sim::npc_hull(*e);
                const sim::Trace in_way =
                    world.trace({at[0], at[1], at[2] + 18.0f}, {link.second[0], link.second[1], link.second[2] + 18.0f},
                                hull.mins, hull.maxs, kMask & ~sim::contents::Monster, id);
                if (in_way.entity >= 0) {
                    break;
                }
                f.avoid.links.push_back(link);
                f.avoid_until = time + kAvoidSeconds;
                f.path = graph_->path(world, id, at, aim, &f.avoid);
                f.passed.reset();
                f.next_plan = time + kReplan;
                f.planned = aim;
                f.moved_at = time;
            }
            if (!f.path.empty()) {
                goal = f.path.front();
                // A closed door in the way: it opens it.
                const sim::NpcHull hull = sim::npc_hull(*e);
                const sim::Trace door =
                    world.trace({at[0], at[1], at[2] + 18.0f}, {goal[0], goal[1], goal[2] + 18.0f}, hull.mins,
                                hull.maxs, kMask & ~sim::contents::Monster, id);
                if (door.fraction < 1.0f && door.entity >= 0) {
                    if (sim::Entity* d = world.entity(static_cast<sim::EntityId>(door.entity))) {
                        d->open_for(world, id);
                    }
                }
            }
        } else {
            f.path.clear();
        }
        f.goal = goal;
        // Turn to face it.
        const float dx = goal[0] - at[0], dy = goal[1] - at[1];
        const float ahead = std::max(std::hypot(dx, dy), 1e-3f);
        const float want = std::atan2(dy, dx) * kDegrees;
        const float off = std::remainder(want - e->yaw(), 360.0f);
        const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
        if (turn != 0.0f) {
            e->face(world, e->yaw() + turn);
        }
        // The throw (ACT_CHANG_RANGE_ATTACK, 1.5 s, standing): the ball
        // leaves the hand at the sequence's 0.591 (RunTask, 0x104ada38),
        // then the next throw waits 3 to 6 s; a thrower that sees the player
        // farther than 180 units throws once it faces them.
        if (throwing) {
            if (!f.thrown && time - f.throw_started >= kThrowRelease * kThrowSeconds) {
                f.thrown = true;
                launch_ball(*e, id, f.ball_damage, time);
                log_.push_back(name_of(*e) + " throws an energy ball");
            }
            if (time - f.throw_started >= kThrowSeconds) {
                f.throw_started = -1;
                f.next_attack = std::max(f.next_attack, time + 0.5f);
            }
            continue;
        }
        if (may_throw && std::abs(off) < 20.0f) {
            if (actions.play(world, id, {"ACT_CHANG_RANGE_ATTACK"}, time, std::nullopt, false)) {
                f.throw_started = time;
                f.thrown = false;
                f.next_throw = time + kThrowSeconds +
                               std::uniform_real_distribution<float>(kThrowPauseMin, kThrowPauseMax)(rng);
                log_.push_back(name_of(*e) + " charges an energy ball");
                continue;
            }
            f.throws = false; // Its model has no throw.
        }
        if (brawls && !run_to) {
            brawl_act(world, actions, foe, id, f, *e, time, dt);
            continue;
        }
        if (distance > reach + 8.0f) {
            // Running at the player, up to reach (walking, on a gunman's
            // walk to where it last knew them, TASK_WALK_PATH).
            const char* gait = !sees && f.hunt_walks ? "ACT_WALK" : "ACT_RUN";
            std::string move = std::string(gait) + "_" + f.suffix;
            if (!actions.loop(world, id, move, time)) {
                move = gait;
                actions.loop(world, id, move, time);
            }
            const float speed = std::max(actions.ground_speed(world, id, move), 20.0f);
            // (Nor past a node it has to come by. Until 2027-01-02 a step
            // longer than the way left to one went over it, the next one
            // back, and so on for good, moving all the while and so never
            // stuck: at 30 frames a second a szlachta's step is 14 units,
            // a running man's 6, and a node is come by within 2.)
            const float step = std::min({speed * dt, distance - reach, f.path.empty() ? distance : ahead});
            // Arriving, it stands ready a moment before its first swing.
            f.next_attack = std::max(f.next_attack, time + std::uniform_real_distribution<float>(0.5f, 1.0f)(rng));
            if (time - f.ran_at >= kStillRuns || std::hypot(at[0] - f.got_on[0], at[1] - f.got_on[1]) > kGotOn) {
                f.got_on = at;
                f.got_on_at = time;
            }
            f.ran_at = time;
            if (step > 0.0f && std::abs(off) < 90.0f) {
                f.pass.met = false;
                npc_step(world, *e, dx / ahead * step, dy / ahead * step, true, &f.pass);
                if (f.pass.met) {
                    f.pass_until = time + 1.0f;
                } else if (time >= f.pass_until) {
                    f.pass.whom = sim::kNoEntity;
                    f.pass.way = f.pass.turned = 0;
                }
            }
            continue;
        }
        if (brawls) {
            continue; // Arrived: its next choice is the melee's.
        }
        if (!sees) {
            // At where it last knew them (within 24 units). A walk at them
            // while its squad saw them (..._CHASE_ENEMY_WALK_SQUAD) ends
            // there: it chooses anew. Else it goes on along the way they
            // were going (TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP_RND 2.5 for a
            // gunman's chase: 1.25 to 2.5 s at their speed when last seen;
            // _LKP 1.0 for a fighter's, ..._MELEE_ADVANCE_NR_LKP_EXTRAPOLATE),
            // then looks about.
            if (f.hunt_settles) {
                occluded_choose(world, id, f, *e, world.squads().others_see(id, foe.id(), world.time()), time, rng);
                continue;
            }
            const float seconds = f.ranged ? std::uniform_real_distribution<float>(1.25f, 2.5f)(rng) : 1.0f;
            f.hunt_on = graph_ ? graph_->directed_point(world, id, f.known, f.known_velocity, seconds)
                               : std::optional(f.known);
            f.hunt_walk = {};
            f.hunt = Fighter::Hunt::On;
            f.hunt_until = time + kPlanGiveUp;
            continue;
        }
        if (harmless) {
            actions.loop(world, id, "ACT_IDLE", time); // Up to them: it stands by.
            continue;
        }
        if (f.ranged && clear_shot_think(world, actions, foe, id, f, *e, time, dt, rng)) {
            continue; // Held by a friend in the way, or going round them.
        }
        if (f.ranged) {
            // Aiming, the gun up (TASK_WAIT_ATTACK_TIME1's ACT_AIM,
            // 0x102a33e3), then firing every while: the NPC_Attack_Rate's
            // pause at its base range, by the distance (npc_shot_pause).
            stand_aiming(world, actions, id, f.suffix, time);
            if (!f.aiming) {
                f.aiming = true;
                f.next_attack = std::max(f.next_attack, time + std::uniform_real_distribution<float>(0.5f, 1.0f)(rng));
            }
            if (!shooting || time < f.next_attack || std::abs(off) > 10.0f) {
                continue;
            }
            shoot(world, actions, foe, id, f, *e, {"ACT_RANGE_ATTACK_" + f.suffix}, time, rng, blows);
            continue;
        }
    }
    aim_dials(world, actions, player, dt);
    // The weapons changed (each makes its fighter anew).
    updating_ = false;
    for (const sim::EntityId id : std::exchange(rearm_due_, {})) {
        rearm(world, id);
    }
    for (const sim::EntityId id : std::exchange(changing_, {})) {
        change_weapon(world, id, time, rng);
    }
    return blows;
}

void NpcCombat::aim_dials(sim::World& world, NpcActions& actions, const sim::Player& player, float dt) {
    for (auto& [id, f] : fighters_) {
        if (!f.ranged || !actions.playing(id)) {
            continue;
        }
        const sim::Entity* e = world.entity(id);
        const sim::Entity* other = f.foe == sim::kNoEntity ? nullptr : world.entity(f.foe);
        float pitch = 0, yaw = 0;
        // (Not before he has seen them, nor with his fight over.)
        if (e && f.hostile && f.next_look < 0 && (f.foe == sim::kNoEntity || other)) {
            const Foe foe = other ? Foe::of(world, *other) : Foe::of(player);
            const formats::Vec3 feet = f.lost_at < 0 ? foe.feet() : f.known;
            const formats::Vec3 to = f.shoots_at ? *f.shoots_at
                                                 : formats::Vec3{feet[0] + foe.lean[0], feet[1] + foe.lean[1], feet[2] + foe.middle()};
            const formats::Vec3 eyes = sim::npc_eye(world, *e);
            const float dx = to[0] - eyes[0], dy = to[1] - eyes[1];
            pitch = std::clamp(-std::atan2(to[2] - eyes[2], std::hypot(dx, dy)) * kDegrees, -kAimMost, kAimMost);
            yaw = std::clamp(std::remainder(std::atan2(dy, dx) * kDegrees + kAimAside - e->yaw(), 360.0f), -kAimMost, kAimMost);
        }
        // (*OpenBL's:* eased, as the original's clients ease what the server sends.)
        const float step = kAimRate * dt;
        const float up = std::clamp(pitch - f.aim_pitch, -step, step), aside = std::clamp(yaw - f.aim_yaw, -step, step);
        f.aim_pitch += up;
        f.aim_yaw += aside;
        actions.set_pose(id, "aim_pitch", f.aim_pitch);
        actions.set_pose(id, "aim_yaw", f.aim_yaw);
        if (up != 0.0f || aside != 0.0f) {
            world.touch();
        }
    }
}

void NpcCombat::stray_shot(sim::World& world, sim::EntityId id, const formats::Vec3& muzzle, const formats::Vec3& dir) {
    const sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    sim::play_item_sound(world, e->value("additionalequipment"), "attack_npc", id);
    shooters_.push_back(id);
    constexpr float kFar = kShotReach;
    const sim::Trace line = world.trace(muzzle, {muzzle[0] + dir[0] * kFar, muzzle[1] + dir[1] * kFar, muzzle[2] + dir[2] * kFar},
                                        {0, 0, 0}, {0, 0, 0}, kBulletMask, id);
    const float reach = line.fraction * kFar;
    tracers_.push_back({id, muzzle, formats::Vec3{muzzle[0] + dir[0] * reach, muzzle[1] + dir[1] * reach, muzzle[2] + dir[2] * reach}});
    if (line.fraction < 1.0f && !line.start_solid) {
        world_hits_.push_back({id, line});
    }
}

void NpcCombat::swing_at_things(sim::World& world, sim::EntityId id, const MeleeStrike& s) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        swing_at_things(world, id, it->second.fighter, it->second.weapon, s);
    }
}

void NpcCombat::swing_at_things(sim::World& world, sim::EntityId id, MeleeFighter& fighter, const MeleeStrike& s) {
    if (const auto it = fighters_.find(id); it != fighters_.end()) {
        swing_at_things(world, id, fighter, it->second.weapon, s);
    }
}

void NpcCombat::swing_at_things(sim::World& world, sim::EntityId id, MeleeFighter& fighter,
                                const sim::MeleeWeapon& weapon, const MeleeStrike& s) {
    const sim::Entity* me = world.entity(id);
    if (!me) {
        return;
    }
    const sim::NpcHull hull = sim::npc_hull(*me);
    const formats::Vec3 at = me->position();
    const formats::Vec3 middle{at[0] + (hull.mins[0] + hull.maxs[0]) * 0.5f, at[1] + (hull.mins[1] + hull.maxs[1]) * 0.5f,
                               at[2] + (hull.mins[2] + hull.maxs[2]) * 0.5f};
    for (sim::EntityId i = 0; i < world.entity_count(); ++i) {
        const sim::Entity* e = world.entity(i);
        if (i == id || !e || e->hidden() || e->removed() || world.character(i) || fighter.struck(s, i)) {
            continue;
        }
        // A physics body by its points' box; the rest that breaks by the
        // box about its shape.
        std::optional<std::pair<formats::Vec3, formats::Vec3>> box;
        if (const sim::PhysicsProps::Body* b = world.physics().body(i)) {
            formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (std::size_t c = 0; c < b->points.size(); ++c) {
                const formats::Vec3 v = sim::PhysicsProps::corner(*b, c);
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], v[k]);
                    hi[k] = std::max(hi[k], v[k]);
                }
            }
            box = std::pair{lo, hi};
        } else if (e->breakable()) {
            box = world.prop_box(i);
        }
        if (!box || !strike_overlaps(s, box->first, box->second)) {
            continue;
        }
        fighter.mark_struck(s, i, true);
        const formats::Vec3 mid{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                                (box->first[2] + box->second[2]) * 0.5f};
        const float points = sim::blow_points(world.character(id), weapon, sim::breakable_class(e->classname()));
        // TraceAttack pushes it by the dice alone (Entity::Damage::trace_push).
        const float push = static_cast<float>(sim::blow_dice(world.character(id), weapon));
        if (world.damage(i,
                         {points, weapon.damage.bits, middle, id, std::array<formats::Vec3, 2>{middle, mid}, push})) {
            log_.push_back(name_of(*me) + " strikes " + std::string(e->classname()) + " for " +
                           std::to_string(static_cast<int>(points)));
        }
    }
}

float NpcCombat::gun_points(sim::World& world, sim::EntityId attacker, float share) const {
    const sim::MeleeWeapon* gun = weapon(attacker);
    const sim::Character* sheet = world.character(attacker);
    return !gun ? 0.0f : sheet ? sim::ranged_damage(*sheet, *gun, share) : static_cast<float>(gun->damage.dice) * share;
}

bool NpcCombat::shoot_thing(sim::World& world, sim::EntityId attacker, sim::EntityId thing, float share,
                            const std::array<formats::Vec3, 2>& line) const {
    const sim::Entity* e = world.entity(attacker);
    const sim::MeleeWeapon* gun = weapon(attacker);
    if (thing == 0 || !e || !gun || world.character(thing)) {
        return false; // The world, or a character (its own blow).
    }
    const sim::Character* sheet = world.character(attacker);
    const float points = sheet ? sim::ranged_damage(*sheet, *gun, share) : static_cast<float>(gun->damage.dice) * share;
    // Its TraceAttack's push goes by the lethality alone, once a thing.
    const float lethality = sheet ? static_cast<float>(sim::ranged_lethality(*sheet, *gun)) : 1.0f;
    const sim::NpcHull hull = sim::npc_hull(*e);
    const formats::Vec3 at = e->position();
    const formats::Vec3 middle{at[0] + (hull.mins[0] + hull.maxs[0]) * 0.5f, at[1] + (hull.mins[1] + hull.maxs[1]) * 0.5f,
                               at[2] + (hull.mins[2] + hull.maxs[2]) * 0.5f};
    return world.damage(thing, {points, gun->damage.bits, middle, attacker, line, lethality});
}

const sim::ShootAtHint* NpcCombat::shoot_hint_of(sim::World& world, const Foe& foe, sim::EntityId id, Fighter& f,
                                                 const sim::Entity& e, float time, std::mt19937& rng) {
    if (!f.ranged) {
        return nullptr;
    }
    const formats::Vec3 at = e.position();
    const formats::Vec3 eye{at[0], at[1], at[2] + 56.0f};
    // IsValidShootAtHint (0x102961a0): the hint's own test, and for one it
    // does not shoot at yet a clear line from its eyes to it.
    const auto open = [&](sim::EntityId h, bool current) -> const sim::ShootAtHint* {
        const auto* hint = dynamic_cast<const sim::ShootAtHint*>(world.entity(h));
        if (!hint || !hint->open_to(e.targetname(), foe.feet(), current)) {
            return nullptr;
        }
        if (!current) {
            const sim::Trace line = world.trace(eye, hint->position(), {0, 0, 0}, {0, 0, 0},
                                                sim::contents::Solid | sim::contents::Moveable | sim::contents::Monster, id);
            if (line.fraction < 1.0f || line.start_solid) {
                return nullptr;
            }
        }
        return hint;
    };
    // (Checked as its conditions are gathered, 0x10293177.)
    if (const sim::ShootAtHint* hint = f.shoot_hint != sim::kNoEntity ? open(f.shoot_hint, true) : nullptr) {
        return hint;
    }
    f.shoot_hint = sim::kNoEntity;
    // COND_NO_PRIMARY_AMMO: none looked for while it must reload.
    const bool loaded = !f.reload_due && f.reload.kind == Fighter::Reload::Kind::None &&
                        !(f.fake_reload_count && *f.fake_reload_count <= 0);
    if (!loaded || time < f.next_shoot_hint_look) {
        return nullptr;
    }
    // FindShootAtHint (0x102b6b50): the nearest within its gun's range,
    // looked for again 2 to 2.5 s on. (All of a map's have one rating: the
    // original's score is the distance times it.)
    f.next_shoot_hint_look = time + std::uniform_real_distribution<float>(2.0f, 2.5f)(rng);
    const sim::ShootAtHint* hint = nullptr;
    float best = f.range > 0.0f ? f.range : 1024.0f;
    for (const char* cls : {"info_node_shoot_at", "info_node_hint"}) {
        for (const sim::EntityId h : world.find_by_class(cls)) {
            const sim::Entity* o = world.entity(h);
            if (!o || o->removed()) {
                continue;
            }
            const formats::Vec3 p = o->position();
            const float d = std::hypot(p[0] - at[0], p[1] - at[1], p[2] - at[2]);
            if (d >= best) {
                continue;
            }
            if (const sim::ShootAtHint* found = open(h, false)) {
                best = d;
                hint = found;
                f.shoot_hint = h;
            }
        }
    }
    if (hint) {
        log_.push_back(name_of(e) + " shoots at " + std::string(hint->targetname()));
    }
    return hint;
}

bool NpcCombat::shoot_hint_think(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                                 sim::Entity& e, float time, float dt, std::mt19937& rng,
                                 std::vector<NpcBlow>& blows) {
    // One at a cover hint, or on its way to it, shoots from there (the
    // hint schedule's choice comes first: cover_think).
    if (f.cover.hint != sim::kNoEntity) {
        return false;
    }
    const sim::ShootAtHint* hint = shoot_hint_of(world, foe, id, f, e, time, rng);
    // (Its reload first; the hint is kept.)
    if (!hint || f.reload_due || f.reload.kind != Fighter::Reload::Kind::None ||
        (f.fake_reload_count && *f.fake_reload_count <= 0)) {
        return false;
    }
    const formats::Vec3 at = e.position();
    // It stands, faces the hint and fires at it as it would at its enemy.
    const formats::Vec3 p = hint->position();
    const float want = std::atan2(p[1] - at[1], p[0] - at[0]) * kDegrees;
    const float off = std::remainder(want - e.yaw(), 360.0f);
    const float turn = std::clamp(off, -kTurnRate * dt, kTurnRate * dt);
    if (turn != 0.0f) {
        e.face(world, e.yaw() + turn);
    }
    f.path.clear();
    f.shoots_at = p;
    stand_aiming(world, actions, id, f.suffix, time);
    if (!f.aiming) {
        f.aiming = true;
        f.next_attack = std::max(f.next_attack, time + std::uniform_real_distribution<float>(0.5f, 1.0f)(rng));
    }
    if (time >= f.next_attack && std::abs(off) <= 10.0f) {
        shoot(world, actions, foe, id, f, e, {"ACT_RANGE_ATTACK_" + f.suffix}, time, rng, blows, &p);
    }
    return true;
}

void NpcCombat::shoot(sim::World& world, NpcActions& actions, const Foe& foe, sim::EntityId id, Fighter& f,
                      sim::Entity& e, const std::vector<std::string>& activities, float time, std::mt19937& rng,
                      std::vector<NpcBlow>& blows, const formats::Vec3* aim_at) {
    const formats::Vec3 at = e.position(), target = foe.feet();
    const sim::EntityId victim = foe.player ? sim::kNoEntity : foe.id();
    const formats::Vec3 chest = aim_at ? *aim_at : formats::Vec3{target[0] + foe.lean[0], target[1] + foe.lean[1], target[2] + foe.middle()};
    const float distance = std::hypot(chest[0] - at[0], chest[1] - at[1]);
    actions.play(world, id, activities, time, std::nullopt, false);
    sim::play_item_sound(world, e.value("additionalequipment"), "attack_npc", id);
    shooters_.push_back(id);
    if (f.magazine_size > 0 && --f.magazine <= 0) {
        f.reload_due = true;
    }
    if (f.fake_reload_count) {
        --*f.fake_reload_count; // A shot, not a pellet (FireBullets, 0x10268919).
    }
    const float pause = std::uniform_real_distribution<float>(f.npc_rate_min, f.npc_rate_max)(rng);
    // (*OpenBL's:* sooner by a Celerity it uses itself, sim::Npc::quickness.)
    const auto* npc = dynamic_cast<const sim::Npc*>(&e);
    // (And later under the player's Presence, Character::presence_pace.)
    const sim::Character* c = world.character(id);
    f.next_attack = time + npc_shot_pause(f.attack_rate, pause, distance, f.npc_rate_range) *
                               (c ? c->presence_pace : 1.0f) / (npc ? npc->quickness() : 1.0f);
    // The shot: at the player's chest (or the point given), each of its
    // Ammo_Fired pellets off by up to half the spread.
    const formats::Vec3 muzzle{at[0], at[1], at[2] + 56.0f};
    formats::Vec3 aim{chest[0] - muzzle[0], chest[1] - muzzle[1], chest[2] - muzzle[2]};
    const float len = std::max(std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]), 1e-3f);
    aim = {aim[0] / len, aim[1] / len, aim[2] / len};
    formats::Vec3 side{-aim[1], aim[0], 0};
    const float sl = std::max(std::hypot(side[0], side[1]), 1e-3f);
    side = {side[0] / sl, side[1] / sl, 0};
    const formats::Vec3 up{aim[1] * side[2] - aim[2] * side[1], aim[2] * side[0] - aim[0] * side[2],
                           aim[0] * side[1] - aim[1] * side[0]};
    const float share = 1.0f / static_cast<float>(f.pellets);
    // The pellets that reach a character, by whom (kNoEntity: the player).
    std::map<sim::EntityId, std::vector<std::array<formats::Vec3, 2>>> struck;
    // The things not characters that pellets met: how many, and the last one's line.
    std::map<sim::EntityId, std::pair<int, std::array<formats::Vec3, 2>>> things;
    float stopped = 0;                         // How many of them the player's shield stopped,
    std::map<sim::EntityId, float> slowed;     // and how many it took from each struck.
    for (int n = 0; n < f.pellets; ++n) {
        const float cone = f.spread * 0.5f / kDegrees * std::sqrt(std::uniform_real_distribution<float>(0, 1)(rng));
        const float around = std::uniform_real_distribution<float>(0, 6.2831853f)(rng);
        const float cc = std::cos(cone), sc = std::sin(cone);
        formats::Vec3 dir{};
        for (int k = 0; k < 3; ++k) {
            dir[k] = cc * aim[k] + sc * (std::cos(around) * side[k] + std::sin(around) * up[k]);
        }
        // A projectile: it flies, and hits what it meets on the way (each
        // pellet its own, with its share: FireBullets' projectiles). Its
        // speed over the player's Celerity's divisor (0x10268b23: 1 below
        // level 3), the projectile weapons' too.
        // (Only with a projectile_model: FireBullets, 0x10268b52.)
        if ((f.fires_projectile || slow_bullets_ > 0) && !f.projectile_model.empty()) {
            const float divisor = std::max(slow_bullets_, 1.0f);
            bullets_.push_back({++bullet_number_, id, muzzle, dir, f.projectile_velocity / divisor,
                                std::max(f.range, len * 2 + 64), f.projectile_particles, victim, share,
                                f.projectile_model,
                                f.fires_projectile && projectile_stays(f.projectile_sticks, f.pellets)});
            continue;
        }
        // It stops at the first thing on its line (the pellet trace,
        // 0x10267b60, past the shooter alone): the world and its things, or a
        // character, whoever they are. Its tracer goes that far.
        const ShotLine shot = shot_line(world, muzzle, {muzzle[0] + dir[0] * kShotReach, muzzle[1] + dir[1] * kShotReach,
                                                        muzzle[2] + dir[2] * kShotReach}, id);
        const sim::Trace& line = shot.line;
        const float wall = line.fraction * kShotReach;
        // (A foe that is itself a thing on the line is no wall before itself.)
        const bool itself = victim != sim::kNoEntity && line.entity == static_cast<std::int32_t>(victim);
        const auto met = first_body(world, id, victim, muzzle, dir, itself ? kShotReach : wall);
        const float reach = met ? met->at : wall;
        tracers_.push_back({id, muzzle, formats::Vec3{muzzle[0] + dir[0] * reach, muzzle[1] + dir[1] * reach,
                                                      muzzle[2] + dir[2] * reach}});
        // (Whoever stands before the shield is met before it.)
        const bool shielded = shot.shield && (!met || met->at > shot.shield->fraction * kShotReach);
        if (shielded) {
            stopped += shot.through ? 0.5f : 1.0f;
            if (shot.through) {
                world_hits_.push_back({id, *shot.shield});
                if (met) {
                    slowed[met->who] += 0.5f;
                }
            }
        }
        if (met) {
            const float far = std::max(len * 2, met->at) + 64;
            struck[met->who].push_back({muzzle, formats::Vec3{muzzle[0] + dir[0] * far, muzzle[1] + dir[1] * far,
                                                              muzzle[2] + dir[2] * far}});
        } else if (line.fraction < 1.0f && !line.start_solid) {
            world_hits_.push_back({id, line});
            if (line.entity > 0 && !(shielded && !shot.through)) {
                auto& [count, last] = things[static_cast<sim::EntityId>(line.entity)];
                ++count;
                last = {muzzle, line.end};
            }
        }
    }
    if (stopped > 0) {
        world.physics().wear_shield(world, gun_points(world, id, share * stopped), muzzle);
    }
    for (const auto& [thing, hit] : things) {
        shoot_thing(world, id, thing, share * static_cast<float>(hit.first), hit.second);
    }
    for (const auto& [who, lines] : struck) {
        // One blow for each the volley met: struck once, by the share of the
        // pellets that strike them (RangedDamage with hits / pellets).
        NpcBlow blow{id, nullptr, nullptr, std::nullopt, lines.front(), who};
        blow.pellets.assign(lines.begin() + 1, lines.end());
        const auto less = slowed.find(who);
        blow.share = less == slowed.end() ? share : share * (1.0f - less->second / static_cast<float>(lines.size()));
        blow.stray = who != victim;
        blows.push_back(std::move(blow));
    }
}

} // namespace openbl::game
