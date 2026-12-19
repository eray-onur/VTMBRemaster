#include "openbl/game/ming_xiao.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/ming_xiao_tentacle.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::game {

namespace {

constexpr float kDegrees = 57.29577951308232f;
// What stops a body moved about (the world and its clips; characters are
// looked at apart).
constexpr std::int32_t kWorld = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                sim::contents::Moveable | sim::contents::MonsterClip;
// What stops sight (CAI_Senses' FVisible, as sim::Perception's).
constexpr std::int32_t kSight = 0x2804091;
// MASK_SHOT (0x46004003) as OpenBL's traces have it (its hitbox bit is
// OpenBL's SkipProps).
constexpr std::int32_t kShot = sim::contents::Solid | sim::contents::Window | sim::contents::Moveable |
                               sim::contents::Monster | sim::contents::Debris;
// Below a combat move's way, a floor must be this near (as game::NpcCombat's).
constexpr float kFloorBelow = 24.0f;
constexpr const char* kMovementSound = "character/monster/ming xiao/movement.wav";

std::string name_of(const sim::Entity& e) {
    return std::string(e.targetname().empty() ? e.classname() : e.targetname());
}

// Her middle: her place, raised to the middle of her hull.
formats::Vec3 middle_of(const sim::Entity& e) {
    formats::Vec3 at = e.position();
    const sim::NpcHull hull = sim::npc_hull(e);
    for (int k = 0; k < 3; ++k) {
        at[k] += (hull.mins[k] + hull.maxs[k]) * 0.5f;
    }
    return at;
}

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float uniform(std::mt19937& rng, float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(rng);
}

// Turns `e` toward `yaw` at `rate` degrees a second; true once it faces it.
bool turn(sim::World& world, sim::Entity& e, float yaw, float rate, float dt) {
    const float off = std::remainder(yaw - e.yaw(), 360.0f);
    const float step = std::clamp(off, -rate * dt, rate * dt);
    if (step != 0.0f) {
        e.face(world, e.yaw() + step);
    }
    return std::abs(off - step) < 1.0f;
}

bool hates_player(const sim::Entity& e) {
    return std::string_view(e.value("player_reaction")).starts_with("D_HT");
}

bool movement_activity(std::string_view activity) {
    return activity == "ACT_WALK" || activity == "ACT_RUN";
}

// The weapons of her template's starting kit (items.txt's StartingEquip
// MingXiao: item_w_mingxiao_melee, item_w_mingxiao_spit): her melee weapon
// (her Spawn's, 0x10336f20) and the other, her ranged one.
std::pair<std::string, std::string> kit_weapons(const sim::Rules& rules, const sim::Entity& e) {
    std::pair<std::string, std::string> out{"item_w_mingxiao_melee", "item_w_mingxiao_spit"};
    const std::string name(e.value("stattemplate"));
    const formats::CharTemplate t = formats::resolve_char_template(rules.templates, name);
    const std::string_view kit = formats::vdata_field(t.attributes, "Starting_Equipment");
    for (const formats::StartingEquipment& s : rules.items.starting_equipment) {
        if (kit.empty() || !formats::iequals(s.internal_name, kit)) {
            continue;
        }
        bool melee = false, ranged = false;
        for (const std::string& item : s.items) {
            const auto def = rules.item_defs.find(item);
            if (def == rules.item_defs.end()) {
                continue;
            }
            if (sim::melee_item(def->second) && !melee) {
                out.first = item;
                melee = true;
            } else if (!sim::melee_item(def->second) && !ranged) {
                out.second = item;
                ranged = true;
            }
        }
    }
    return out;
}

std::optional<sim::MeleeWeapon> weapon_of(const sim::Rules& rules, const std::string& item) {
    const auto def = rules.item_defs.find(item);
    if (def == rules.item_defs.end() || def->second.activations.empty()) {
        return std::nullopt;
    }
    return sim::MeleeWeapon::from_activation(def->second.activations[def->second.primary()]);
}

} // namespace

float ming_xiao_rate(const sim::MingXiaoRules& rules, const sim::MingXiaoState& state,
                     std::string_view activity) {
    // A proxy's (0x103947b8): its own, as they are.
    if (state.proxy()) {
        return movement_activity(activity)      ? rules.proxy_speed_movement
               : activity == "ACT_MELEE_ATTACK" ? rules.proxy_speed_attack
                                                : rules.proxy_speed_general;
    }
    const sim::MingXiaoRules::Scaled& s = movement_activity(activity)      ? rules.speed_movement
                                          : activity == "ACT_MELEE_ATTACK" ? rules.speed_attack
                                                                           : rules.speed_general;
    return std::max(s.at(state.connected), 0.1f);
}

std::string_view ming_xiao_attack_activity(int tentacle) {
    switch (tentacle) {
    case 0:
        return "ACT_MELEE_ATTACK_FRONT_RIGHT";
    case 1:
        return "ACT_MELEE_ATTACK_FRONT_LEFT";
    case 2:
        return "ACT_MELEE_ATTACK_MIDDLE_RIGHT";
    case 3:
        return "ACT_MELEE_ATTACK_MIDDLE_LEFT";
    default:
        return {};
    }
}

bool ming_xiao_tentacle_range(int tentacle, float d) {
    switch (tentacle) {
    case 0:
    case 1:
        return d >= 100.0f && d < 300.0f;
    case 2:
    case 3:
        return d >= 100.0f && d < 200.0f;
    case 4:
    case 5:
        return d >= 150.0f;
    default:
        return false;
    }
}

formats::Vec3 ming_xiao_severed_spot(const sim::World& world, sim::EntityId ming, const formats::Vec3& bone) {
    // MASK_NPCSOLID_BRUSHONLY (0x2400b): the NPCs' solids but the NPCs.
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    const auto clear = [&](const formats::Vec3& at) {
        const sim::Trace t =
            world.trace(at, at, sim::kMingTentacleHullMins, sim::kMingTentacleHullMaxs, kMask, ming);
        return t.fraction >= 1.0f && !t.start_solid && !t.all_solid;
    };
    if (clear(bone)) {
        return bone;
    }
    static constexpr float kWays[8][2] = {{1, 1},   {1, 0},  {1, -1}, {0, -1},
                                          {-1, -1}, {-1, 0}, {-1, 1}, {0, 1}};
    float ring = 20.0f;
    for (int tries = 0, way = 0; tries < 1024; ++tries) {
        const formats::Vec3 at{bone[0] + kWays[way][0] * ring, bone[1] + kWays[way][1] * ring, bone[2]};
        if (clear(at)) {
            return at;
        }
        if (++way > 7) {
            way = 0;
            ring += 20.0f;
        }
    }
    return bone;
}

void MingXiao::reset(std::string_view map) {
    reset(NavGraph::load(files_, map, sim::kMingXiaoHull));
}

void MingXiao::reset(std::optional<NavGraph> graph) {
    graph_ = std::move(graph);
    changes_.clear();
    fights_.clear();
    handed_.clear();
    locked_nodes_.clear();
    melee_.reset();
    spit_.reset();
    melee_item_.clear();
    spit_item_.clear();
    spit_speed_ = 750.0f;
    spit_rate_ = 0.25f;
    spit_particles_.clear();
    weapons_read_ = false;
    spits_.clear();
    world_hits_.clear();
    fresh_ = true;
    effects_.clear();
    log_.clear();
}

void MingXiao::provoke(sim::EntityId id) {
    if (const auto it = fights_.find(id); it != fights_.end()) {
        it->second.provoked = true;
    }
}

bool MingXiao::driving(sim::EntityId id) const {
    const auto it = fights_.find(id);
    return it != fights_.end() && !it->second.dead_seen && it->second.sched != Sched::None;
}

bool MingXiao::fighting(sim::EntityId id) const {
    const auto it = fights_.find(id);
    return it != fights_.end() && !it->second.dead_seen && it->second.state == State::Combat;
}

bool MingXiao::fighting_anyone() const {
    return std::any_of(fights_.begin(), fights_.end(),
                       [](const auto& f) { return !f.second.dead_seen && f.second.state == State::Combat; });
}

const sim::MeleeWeapon* MingXiao::weapon(sim::EntityId id) const {
    const auto it = fights_.find(id);
    const bool melee = it != fights_.end() && it->second.melee_up;
    const std::optional<sim::MeleeWeapon>& w = melee ? melee_ : spit_;
    return w ? &*w : nullptr;
}

const std::string& MingXiao::item(sim::EntityId id) const {
    const auto it = fights_.find(id);
    return it != fights_.end() && it->second.melee_up ? melee_item_ : spit_item_;
}

bool MingXiao::blocks(sim::World& world, sim::EntityId id, const formats::Vec3& from) const {
    const auto it = fights_.find(id);
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    if (it == fights_.end() || !it->second.melee_up || !e || !c || sim::dead(*c)) {
        return false;
    }
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() / kDegrees;
    return (from[0] - at[0]) * std::cos(yaw) + (from[1] - at[1]) * std::sin(yaw) > 0;
}

MingXiao::State MingXiao::state(sim::EntityId id) const {
    const auto it = fights_.find(id);
    return it == fights_.end() ? State::Idle : it->second.state;
}

MingXiao::Sched MingXiao::schedule(sim::EntityId id) const {
    const auto it = fights_.find(id);
    return it == fights_.end() ? Sched::None : it->second.sched;
}

int MingXiao::tentacle(sim::EntityId id) const {
    const auto it = fights_.find(id);
    return it == fights_.end() ? -1 : it->second.tentacle;
}

void MingXiao::say(const sim::World& world, sim::EntityId id, std::string_view what) {
    const sim::Entity* e = world.entity(id);
    log_.push_back((e ? name_of(*e) : std::string("Ming Xiao")) + " " + std::string(what));
}

void MingXiao::update(sim::World& world, const BonePosition& bone_position) {
    const std::vector<sim::EntityId> npcs = world.ids_of<sim::Npc>();
    for (std::size_t i = 0; i < npcs.size(); ++i) {
        auto* npc = static_cast<sim::Npc*>(world.entity(npcs[i]));
        if (npc->removed() || npc->transform_double() ||
            !formats::iequals(npc->classname(), "npc_VMingXiao")) {
            continue;
        }
        events(world, *npc, bone_position);
        // Her change's start (0x1039a750) plays two effects on her, through
        // the troika's particle call (0x102c4310: the effect, her, 1 or 0,
        // -1, 0; the third read as the attach type). Neither definition is
        // in the shipped particles/, so the original shows nothing.
        const double start = npc->transform_start();
        if (start < 0) {
            continue;
        }
        if (auto [it, fresh] = changes_.try_emplace(npc->id(), start); fresh || it->second != start) {
            it->second = start;
            effects_.push_back({"Ming_xiao_transform_emitter", npc->id(), true});
            effects_.push_back({"Ming_xiao_transform_emitter2", npc->id(), false});
            log_.push_back(name_of(*npc) + " changes into the monster");
        }
    }
}

void MingXiao::events(sim::World& world, sim::Npc& npc, const BonePosition& bone_position) {
    // What her damage did (sim::ming_xiao_take_damage), in its order.
    sim::MingXiaoState* state = npc.ming_xiao();
    if (!state || state->events.empty()) {
        return;
    }
    const auto fight = fights_.find(npc.id());
    const std::vector<sim::MingXiaoState::Event> events = std::exchange(state->events, {});
    for (const sim::MingXiaoState::Event& ev : events) {
        switch (ev.kind) {
        case sim::MingXiaoState::Event::Kind::TentacleStruck:
            // 0x10395847: at the damage position, with her angles (the
            // definition throws its children every way).
            effects_.push_back({"Ming_xiao_tentacle_damage_emitter", npc.id(), false, 5.0f, {}, ev.at});
            break;
        case sim::MingXiaoState::Event::Kind::Severed:
            severed(world, npc, ev.tentacle, ev.made, bone_position);
            // SetSchedule(SCHED_VMING_XIAO_HIT_IN_TENTACLE), whatever she
            // was doing (the prop the tentacle carries dropped: her throws,
            // not built yet).
            if (fight != fights_.end()) {
                fight->second.forced = Sched::HitInTentacle;
            }
            break;
        case sim::MingXiaoState::Event::Kind::HeadStruck:
            // SetSchedule(SCHED_VMING_XIAO_HIT_IN_HEAD), whose first task
            // drops the prop she carries (her throws, not built yet).
            log_.push_back(name_of(npc) + " is struck in the head");
            if (fight != fights_.end()) {
                fight->second.forced = Sched::HitInHead;
            }
            break;
        }
    }
}

void MingXiao::severed(sim::World& world, sim::Npc& ming, int tentacle, bool made,
                       const BonePosition& bone_position) {
    // Its burst at its bone (0x102c42a0, attach type 2: the bone as one
    // point).
    const std::string bone(sim::ming_xiao_tentacle_bone(tentacle));
    effects_.push_back({"Ming_xiao_tentacle_burst_emitter", ming.id(), false, 5.0f, bone, std::nullopt});
    // The bone where it is now (0x10398630: GetBonePosition).
    std::optional<formats::Vec3> at = bone_position ? bone_position(ming.id(), bone) : std::nullopt;
    const formats::Vec3 spot = ming_xiao_severed_spot(world, ming.id(), at ? *at : middle_of(ming));
    // TentacleGenerator makes it, forced (0x10310cf0: MakeNPC(true)), put
    // at the spot facing as she does. *OpenBL's:* it stands on the floor
    // under the spot at once, as OpenBL's NPCs put somewhere do (Npc::land);
    // the original's is set falling from there, tossed away from her middle
    // at a tenth of 100 units a second plus -10 to 10 across and 5 to 20 up.
    sim::EntityId child = sim::kNoEntity;
    if (made) {
        for (const sim::EntityId maker : world.find_by_name(sim::kMingTentacleMaker)) {
            child = sim::spawn_from_maker(world, maker, true);
            if (child != sim::kNoEntity) {
                break;
            }
        }
    }
    auto* severed = child != sim::kNoEntity ? dynamic_cast<sim::Npc*>(world.entity(child)) : nullptr;
    if (!severed) {
        log_.push_back(name_of(ming) + "'s tentacle " + std::to_string(tentacle) +
                       " is severed, but nothing is made of it");
        return;
    }
    severed->place(world, spot, ming.yaw());
    severed->land(world);
    // Its tentacle and its Ming, and hers; then her enemy handed over
    // (0x10397380, at 0x1039777e: UpdateEnemyMemory, SetEnemy,
    // COND_NEW_ENEMY; SquadNewEnemy tells its squad, MingXiao, the
    // severed tentacles, each of which was handed it as it was made).
    if (sim::MingXiaoTentacleState* own = severed->ming_xiao_tentacle()) {
        own->mother = ming.id();
        own->tentacle_id = tentacle;
    }
    if (sim::MingXiaoState* state = ming.ming_xiao()) {
        state->severed[static_cast<std::size_t>(tentacle)] = child;
    }
    if (const auto fight = fights_.find(ming.id());
        tentacles_ && fight != fights_.end() && fight->second.enemy && world.player()) {
        tentacles_->hand_enemy(child, world.player()->feet());
    }
    log_.push_back(name_of(ming) + "'s tentacle " + std::to_string(tentacle) + " is severed");
}

void MingXiao::regrow(sim::World& world, NpcActions& actions, sim::Npc& ming) {
    sim::MingXiaoState* state = ming.ming_xiao();
    if (!state) {
        return;
    }
    // NPCThink (0x10394bd8), before CoordinateTroops: a tentacle whose
    // regrowth time has passed is on again.
    const std::uint32_t before = state->severed_mask;
    if (sim::ming_xiao_regrow(world, ming)) {
        for (int i = 0; i < sim::kMingTentacles; ++i) {
            if ((before & ~state->severed_mask & (1u << i)) != 0) {
                log_.push_back(name_of(ming) + "'s tentacle " + std::to_string(i) + " grows back");
            }
        }
    }
    // Its regrowth gesture, autokilled at its end (a layer the model has no
    // sequence for is never added): forgotten then.
    for (int i = 0; i < sim::kMingTentacles; ++i) {
        double& start = state->regrow_gestures[static_cast<std::size_t>(i)];
        if (start == sim::MingXiaoState::kNever) {
            continue;
        }
        const auto seq = actions.sequence(world, ming.id(), sim::ming_xiao_regrow_activity(i));
        if (!seq || world.time() - start >= seq->duration) {
            start = sim::MingXiaoState::kNever;
        }
    }
}

void MingXiao::coordinate(sim::World& world, sim::Npc& ming, const Fight& f, const sim::Player& player) {
    // CoordinateTroops (0x10399610, her think's, not a proxy's): this
    // think's tentacle (m_iCoordinateTentacleID): its severed tentacle, if
    // there is one, looked at (0x103998d0: game::MingXiaoTentacle), then its
    // proxy (0x103999f0); then the next tentacle's turn.
    sim::MingXiaoState* state = ming.ming_xiao();
    if (!state || state->proxy()) {
        return;
    }
    const int i = std::clamp(state->coordinate_id, 0, sim::kMingTentacles - 1);
    const auto slot = static_cast<std::size_t>(i);
    const sim::EntityId severed = state->severed[slot];
    if (const sim::Entity* t = world.entity(severed); tentacles_ && t && !t->removed()) {
        tentacles_->coordinate(world, ming.id(), severed);
    }
    // Its proxy, she having an enemy (GetEnemy): neither she nor it blocked
    // by a friend (SetBlockedByFriend, 0x1039aaf0); then by their places
    // (origins; the player's, their feet): she is when it is nearer her than
    // the player is and within the cone of her way to them (the cosine over
    // 0.965), it is when it is nearer her than the player is to it and its
    // way from her turns back along its way to them (under -0.965). Nothing
    // else clears the flag (docs/ORIGINAL_ISSUES.md).
    auto* proxy = dynamic_cast<sim::Npc*>(world.entity(state->proxies[slot]));
    if (proxy && !proxy->removed() && proxy->ming_xiao() && f.enemy && !player.dead()) {
        sim::MingXiaoState* its = proxy->ming_xiao();
        const bool was = state->blocked_by_friend;
        const auto way = [](const formats::Vec3& from, const formats::Vec3& to, float& length) {
            formats::Vec3 v{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
            length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (length > 0.0f) {
                v = {v[0] / length, v[1] / length, v[2] / length};
            }
            return v;
        };
        const auto dot = [](const formats::Vec3& a, const formats::Vec3& b) {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        };
        float to_proxy = 0, to_enemy = 0, proxy_to_enemy = 0;
        const formats::Vec3 d1 = way(ming.position(), proxy->position(), to_proxy);
        const formats::Vec3 d2 = way(ming.position(), player.feet(), to_enemy);
        const formats::Vec3 d3 = way(proxy->position(), player.feet(), proxy_to_enemy);
        state->blocked_by_friend = to_proxy < to_enemy && dot(d1, d2) > kBlockedCone;
        its->blocked_by_friend = to_proxy < proxy_to_enemy && dot(d1, d3) < -kBlockedCone;
        if (state->blocked_by_friend != was) {
            say(world, ming.id(),
                state->blocked_by_friend ? "is blocked by her proxy" : "is no longer blocked");
        }
        world.touch();
    }
    state->coordinate_id = i + 1 >= sim::kMingTentacles ? 0 : i + 1;
}

sim::EntityId MingXiao::spawn_proxy(sim::World& world, sim::Npc& ming, sim::Npc& grub) {
    // SpawnProxy (0x10397c70): the proxy made (sim::ming_xiao_spawn_proxy),
    // then her enemy handed over as she has one (0x10397380, as to a
    // severed tentacle: UpdateEnemyMemory, SetEnemy, COND_NEW_ENEMY).
    const sim::EntityId proxy = sim::ming_xiao_spawn_proxy(world, ming, grub);
    if (proxy == sim::kNoEntity) {
        return proxy;
    }
    if (const auto fight = fights_.find(ming.id());
        fight != fights_.end() && fight->second.enemy && world.player()) {
        handed_[proxy] = world.player()->feet();
    }
    const sim::MingXiaoTentacleState* own = grub.ming_xiao_tentacle();
    log_.push_back(name_of(ming) + "'s tentacle " + std::to_string(own ? own->tentacle_id : -1) +
                   " rises as a proxy");
    return proxy;
}

void MingXiao::ensure_moves(const sim::Entity& e, Fight& f) {
    if (!f.moves_read) {
        // Every sequence of her model with hit records: her tentacles' blows
        // by their activities, the charge by its label.
        f.moves = MeleeMoves::load(files_, formats::normalize_game_path(e.value("model")), "");
        f.moves_read = true;
    }
}

const MeleeAttack* MingXiao::pick_attack(const sim::World& world, sim::EntityId id, const Fight& f,
                                         const sim::Entity& e, std::string_view activity,
                                         const formats::Vec3& target, std::mt19937& rng) const {
    // The troika melee's choice (ChooseMeleeAttackSequence, 0x10347180; as
    // game::NpcCombat makes it) of the activity's attacks: those made from
    // this distance (origin to the victim's feet, over the ground), whose
    // own movement nothing but the victim stops, and whose swing passes
    // through where the victim stands straight ahead; one by their weights.
    const formats::Vec3 at = e.position();
    const float d = flat(at, target);
    const float dz = target[2] - at[2];
    const float yaw = e.yaw() / kDegrees;
    const sim::NpcHull hull = sim::npc_hull(e);
    std::vector<const MeleeAttack*> fit;
    int total = 0;
    for (const MeleeAttack* a : f.moves.of_activity(activity)) {
        if (d < a->range[0] || d > a->range[1]) {
            continue;
        }
        const float way = std::min(a->travel, std::max(d - hull.maxs[0] - 16.0f, 0.0f));
        if (way > 8.0f) {
            const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
            const formats::Vec3 to{from[0] + std::cos(yaw) * way, from[1] + std::sin(yaw) * way, from[2]};
            const sim::Trace t = world.trace(from, to, hull.mins, hull.maxs, kWorld, id);
            if (t.start_solid || (1.0f - t.fraction) * way > 8.0f) {
                continue;
            }
        }
        bool swept = a->sweep.empty();
        for (const auto& box : a->sweep) {
            if (box[0] < d + 16.0f && box[3] > d - 16.0f && box[1] < 16.0f && box[4] > -16.0f &&
                box[2] < dz + 72.0f && box[5] > dz) {
                swept = true;
                break;
            }
        }
        if (swept) {
            fit.push_back(a);
            total += std::max(a->weight, 0);
        }
    }
    if (fit.empty()) {
        return nullptr;
    }
    if (fit.size() == 1 || total < 1) {
        return fit[std::uniform_int_distribution<std::size_t>(0, fit.size() - 1)(rng)];
    }
    int r = std::uniform_int_distribution<int>(0, total - 1)(rng);
    for (const MeleeAttack* a : fit) {
        r -= std::max(a->weight, 0);
        if (r < 0) {
            return a;
        }
    }
    return fit.back();
}

bool MingXiao::can_attack(const sim::World& world, sim::EntityId id, Fight& f, const sim::Player& player,
                          int tentacle, bool full) const {
    // CanTentacleAttack (0x10398030): the tentacle on and its time come
    // (m_rflAttackTimers), no proxy of hers in the way (m_bBlockedByFriend,
    // for all six), the player as far as the tentacle strikes from
    // (m_flPlayerDistance: origin to origin). The back two also want a prop
    // held to throw and to be the one throwing (her throws: not built yet,
    // so never). `full`: one of its blows is made from where she stands, the
    // melee weapon's choice of its activity (ChooseMeleeAttackSequence).
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
    if (!state || !state->connected_tentacle(tentacle) ||
        world.time() < state->attack_timers[static_cast<std::size_t>(tentacle)] || state->blocked_by_friend) {
        return false;
    }
    if (!ming_xiao_tentacle_range(tentacle, distance(npc->position(), player.feet())) || tentacle >= 4) {
        return false;
    }
    if (!full) {
        return true;
    }
    std::mt19937 rng(0); // (Whether one fits; the choice is the blow's.)
    return pick_attack(world, id, f, *npc, ming_xiao_attack_activity(tentacle), player.feet(), rng) !=
           nullptr;
}

float MingXiao::set_activity(sim::World& world, sim::EntityId id, Fight& f, std::string_view activity) {
    // Her SetActivity hook (0x103947b0), as SetActivity runs it (the
    // activity changed, or asked for again by a task's ResetIdealActivity):
    // the rate first, then movement.wav (0x1039ab30: CHAN_BODY, volume 1,
    // attenuation 0.8) for the gaits and the charge, stopped (0x1039aca0,
    // SND_STOP) by any other.
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
    const sim::MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : sim::MingXiaoRules{};
    const float rate = state ? ming_xiao_rate(rules, *state, activity) : 1.0f;
    if (movement_activity(activity) || activity == "ACT_CHARGE_ATTACK") {
        f.movement = world.play_on_channel(id, 4, kMovementSound, 1.0f, kMovementLevel);
    } else if (f.movement != 0) {
        world.stop_sound(f.movement);
        f.movement = 0;
    }
    f.activity = std::string(activity);
    f.rate = rate;
    return rate;
}

void MingXiao::loop(sim::World& world, NpcActions& actions, sim::EntityId id, Fight& f,
                    std::string_view activity, float time) {
    // An activity she keeps (TASK_SET_ACTIVITY, a gait): set once, at its
    // rate then.
    if (f.activity == activity && actions.playing(id)) {
        return;
    }
    const float rate = set_activity(world, id, f, activity);
    actions.loop(world, id, activity, time, rate);
}

void MingXiao::gather(sim::World& world, sim::Player& player, sim::EntityId id, Fight& f, float time,
                      std::mt19937& rng) {
    const sim::Entity* e = world.entity(id);
    const auto* npc = dynamic_cast<const sim::Npc*>(e);
    if (!npc) {
        return;
    }
    const formats::Vec3 at = e->position(), feet = player.feet();
    // The player for her enemy: hated since her change, or having struck her.
    const sim::Awareness* a = world.perception().awareness(id);
    const bool touching =
        flat(at, feet) < sim::npc_hull(*e).maxs[0] + 32.0f && std::abs(at[2] - feet[2]) < 72.0f;
    const bool sees = !player.dead() && (hates_player(*e) || f.provoked) && ((a && a->sees) || touching);
    f.new_enemy = false;
    // Her enemy handed to a proxy as it was made.
    if (const auto h = handed_.find(id); h != handed_.end()) {
        if (!f.enemy && !player.dead()) {
            f.new_enemy = true;
            f.enemy = true;
            f.known = h->second;
            say(world, id, "is handed the player as its enemy");
        }
        handed_.erase(h);
    }
    if (sees) {
        if (!f.enemy) {
            f.new_enemy = true; // COND_NEW_ENEMY.
            say(world, id, "sees the player");
        }
        f.enemy = true;
        f.known = feet;
        f.known_velocity = player.velocity();
        f.lost_at = -1;
        f.lost = false;
    } else if (f.enemy) {
        // Her memory of the player (game::Tzimisce's): their true place
        // 2.5 s after sight, then where she last heard them; a minute unseen
        // and she has lost them.
        if (f.lost_at < 0) {
            f.lost_at = time;
        }
        if (time - f.lost_at < kFreeKnowledge) {
            f.known = feet;
            f.known_velocity = player.velocity();
        } else if (a && a->heard_player_at >= 0 && world.time() - a->heard_player_at < 0.5) {
            f.known = a->heard_from;
            f.known_velocity = {0, 0, 0};
        }
        if (!f.lost && time - f.lost_at >= kDiscard) {
            f.lost = true;
            say(world, id, "has lost the player");
        }
    }
    if (player.dead()) {
        f.enemy = false;
    }
    f.sees = sees;
    // Struck by the player: they are her enemy.
    if (npc->hits() != f.hits) {
        f.hits = npc->hits();
        if (npc->last_attacker() == player.id() && !player.dead()) {
            f.provoked = true;
            if (!f.enemy) {
                f.enemy = true;
                f.new_enemy = true;
                f.known = feet;
            }
        }
    }
    // COND_ENEMY_OCCLUDED: her enemy out of her eyes' clear line
    // (FVisible: whatever the facing).
    f.occluded = false;
    if (f.enemy && !player.dead()) {
        const sim::Trace t =
            world.trace(sim::npc_eye(world, *e), player.eye(), {0, 0, 0}, {0, 0, 0}, kSight, id);
        f.occluded =
            t.fraction < 1.0f && !t.start_solid && t.entity != static_cast<std::int32_t>(player.id());
    }
    // Her own conditions (GatherConditions, 0x10394e40): CAN_ATTACK_* and
    // the spit's cleared each think; outside the idle state, each tentacle
    // that could strike at all and does from where she stands,
    // MELEE_HELPLESS when none could at all, then her spit.
    f.can_attack.fill(false);
    f.can_spit = false;
    if (f.state == State::Idle) {
        return;
    }
    bool any = false;
    for (int i = 0; i < sim::kMingTentacles; ++i) {
        if (can_attack(world, id, f, player, i, false)) {
            any = true;
            f.can_attack[static_cast<std::size_t>(i)] = can_attack(world, id, f, player, i, true);
        }
    }
    if (!any && !f.helpless) {
        f.helpless = true;
        say(world, id, "is helpless (no tentacle can strike)");
    }
    f.can_spit = can_spit(world, id, f, player, time, rng);
}

bool MingXiao::can_spit(const sim::World& world, sim::EntityId id, const Fight& f, const sim::Player& player,
                        float time, std::mt19937& rng) const {
    // COND_VMING_XIAO_CAN_ATTACK_SPIT (0x10394ef5): the player farther than
    // 200 units (m_flPlayerDistance, origin to origin), no proxy of hers in
    // the way (m_bBlockedByFriend), her ranged weapon and an enemy, its next
    // shot due (0x10252450), her spit's time come (m_flSpitAttackTimer), and
    // her weapon's two lines from her place (WeaponLOSCondition) to the
    // player's body target moved 0.3 of their width to either side, across
    // the way from her.
    const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
    const sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
    if (!state || !spit_ || !f.enemy || player.dead()) {
        return false;
    }
    const formats::Vec3 at = npc->position(), feet = player.feet();
    if (distance(at, feet) <= kSpitReach || state->blocked_by_friend || time < f.weapon_next ||
        world.time() < state->spit_timer) {
        return false;
    }
    const formats::Vec3 target = body_target(player, feet, rng);
    formats::Vec3 side{target[1] - at[1], at[0] - target[0], 0};
    const float across = std::hypot(side[0], side[1]);
    if (across > 0.0f) {
        side = {side[0] / across, side[1] / across, 0};
    }
    const float off = (player.maxs()[0] - player.mins()[0]) * kSpitSide;
    for (const float way : {1.0f, -1.0f}) {
        const formats::Vec3 to{target[0] + side[0] * off * way, target[1] + side[1] * off * way, target[2]};
        if (!shot_clear(world, id, player, at, to)) {
            return false;
        }
    }
    return true;
}

formats::Vec3 MingXiao::body_target(const sim::Player& player, const formats::Vec3& at,
                                    std::mt19937& rng) const {
    const float view = player.eye()[2] - player.feet()[2];
    return {at[0], at[1], at[2] + view * uniform(rng, 0.5f, 1.0f)};
}

bool MingXiao::interrupted(const Fight& f) const {
    // The schedules' interrupts (scheds.txt): her tentacles' blows and the
    // spit cut the chase, the circling and the waits short; the chase also
    // the sight of the player. The blows, the charge, the spit and the hits
    // run to their end.
    const bool attack =
        f.can_spit || std::any_of(f.can_attack.begin(), f.can_attack.end(), [](bool b) { return b; });
    switch (f.sched) {
    case Sched::None:
        return true;
    case Sched::IdleStand:
        return f.new_enemy;
    case Sched::ChaseLkp:
        return f.sees || attack;
    case Sched::ChaseLkpFailed:
    case Sched::HoldDistance:
    case Sched::HoldDistanceFailed:
    case Sched::CloseDistance:
    case Sched::CloseDistanceDirect:
    case Sched::CloseDistanceFailed:
        return attack;
    case Sched::TentacleAttack:
    case Sched::Charge:
    case Sched::HitInHead:
    case Sched::HitInTentacle:
    case Sched::Spit:
    case Sched::DieProxy:
        return false;
    }
    return false;
}

MingXiao::Sched MingXiao::select(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f,
                                 std::mt19937& rng) {
    (void)rng;
    // SelectSchedule (0x103941e0): idle, SCHED_IDLE_STAND.
    if (f.state != State::Combat) {
        return Sched::IdleStand;
    }
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
    if (!state) {
        return Sched::IdleStand;
    }
    // (First a back tentacle's throw of what she carries: not built yet.)
    // A tentacle that can strike, the first of them.
    for (int i = 0; i < sim::kMingTentacles; ++i) {
        if (f.can_attack[static_cast<std::size_t>(i)]) {
            f.tentacle = i;
            return Sched::TentacleAttack;
        }
    }
    // Then her spit; the player out of sight: after them.
    if (f.can_spit) {
        return Sched::Spit;
    }
    if (f.occluded) {
        return Sched::ChaseLkp;
    }
    // (Then a prop to pick up: her throws, not built yet.) A proxy closes in
    // on the player (0x103942b9), neither charging nor keeping its distance.
    if (state->proxy()) {
        return Sched::CloseDistance;
    }
    // Cornered (ming_xiao_charge, 1): the enemy within 120 units, the
    // charge when it is due again (m_flChargeReadyTime: ChargeResetTimeNormal
    // on, Desperate with fewer than three tentacles); not due and helpless,
    // due at once, and whichever of the middle right, middle left, front
    // right, front left could strike at all.
    if (distance(npc->position(), player.feet()) < kChargeReach) {
        const double now = world.time();
        const sim::MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : sim::MingXiaoRules{};
        if (now >= state->charge_ready) {
            state->charge_ready =
                now + (state->connected < 3 ? rules.charge_reset_desperate : rules.charge_reset_normal);
            return Sched::Charge;
        }
        if (f.helpless) {
            state->charge_ready = now;
            for (const int i : {2, 3, 0, 1}) {
                if (can_attack(world, id, f, player, i, false)) {
                    f.tentacle = i;
                    return Sched::TentacleAttack;
                }
            }
        }
    }
    return Sched::HoldDistance;
}

std::optional<formats::Vec3> MingXiao::los_place(const sim::World& world, sim::EntityId id, const Fight& f,
                                                 const sim::Player& player, float time) {
    // TASK_GET_PATH_TO_ENEMY_LKP_LOS (the base's StartTask, 0x102844d1):
    // FindLos from where she last knew the player, their eyes over it, her
    // spit's ranges, the node held a second.
    const sim::Entity* e = world.entity(id);
    if (!graph_ || !e) {
        return std::nullopt;
    }
    for (auto it = locked_nodes_.begin(); it != locked_nodes_.end();) {
        it = it->second <= time ? locked_nodes_.erase(it) : std::next(it);
    }
    const formats::Vec3 view{player.eye()[0] - player.feet()[0], player.eye()[1] - player.feet()[1],
                             player.eye()[2] - player.feet()[2]};
    const formats::Vec3 threat_eye{f.known[0] + view[0], f.known[1] + view[1], f.known[2] + view[2]};
    // IsValidShootPosition (0x1028b0b0): she holds no hint, so any node.
    // TestShootPosition (0x1026fbe0): her weapon's line as if she stood on
    // the node (its place for her hull, 0x102fb0d0).
    const auto node = graph_->los_node(
        world, id, f.known, kLosMin, kLosMax, [&](std::size_t n) { return locked_nodes_.contains(n); },
        [&](const formats::Vec3& place) { return shot_clear(world, id, player, place, threat_eye); });
    if (!node) {
        return std::nullopt;
    }
    locked_nodes_[*node] = time + kLosBlock;
    return graph_->nodes()[*node];
}

bool MingXiao::shot_clear(const sim::World& world, sim::EntityId id, const sim::Player& player,
                          const formats::Vec3& place, const formats::Vec3& to) const {
    // CWeaponRanged's WeaponLOSCondition (0x1024f330): from her shoot
    // position at `place` (Weapon_ShootPosition, 0x103338c0: 55 units up),
    // a line through what stops a shot (0x1024f3d0: MASK_SHOT, 0x46004003),
    // past herself: clear, or meeting her enemy (or a character she hates:
    // OpenBL's NPCs hate only the player).
    const formats::Vec3 from{place[0], place[1], place[2] + kShootHeight};
    const sim::Trace t = world.trace(from, to, {0, 0, 0}, {0, 0, 0}, kShot, id);
    return t.fraction >= 1.0f || (t.entity >= 0 && static_cast<sim::EntityId>(t.entity) == player.id());
}

void MingXiao::begin(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Fight& f,
                     Sched s, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    static constexpr const char* kNames[] = {"none",
                                             "stands",
                                             "strikes with a tentacle",
                                             "charges",
                                             "goes where she can see the player",
                                             "waits, the way lost",
                                             "keeps her distance",
                                             "waits, with no room",
                                             "reels from a blow to the head",
                                             "reels from a lost tentacle",
                                             "spits",
                                             "closes in on the player",
                                             "closes in on the player directly",
                                             "waits, no way to the player",
                                             "is dying"};
    if (s != f.sched || s == Sched::TentacleAttack || s == Sched::HitInTentacle || s == Sched::HitInHead ||
        s == Sched::Spit) {
        say(world, id, kNames[static_cast<int>(s)]);
    }
    f.sched = s;
    f.step = 0;
    f.walk = {};
    f.goal.reset();
    f.moved_at = time;
    f.moved_from = e->position();
    f.fighter.stop();
    f.melee_up = false;
    if (s != Sched::TentacleAttack) {
        f.tentacle = -1;
    }
    ensure_moves(*e, f);
    switch (s) {
    case Sched::None:
        return;
    case Sched::IdleStand:
        // TASK_STOP_MOVING, TASK_SET_ACTIVITY ACT_IDLE, TASK_WAIT 5.
        loop(world, actions, id, f, "ACT_IDLE", time);
        f.until = time + 5.0f;
        return;
    case Sched::TentacleAttack:
    case Sched::Charge:
    case Sched::Spit:
        // TASK_FACE_ENEMY first.
        loop(world, actions, id, f, "ACT_IDLE", time);
        return;
    case Sched::ChaseLkp: {
        // TASK_SET_TOLERANCE_DISTANCE 24, FORCE_RELAXED_ANIMS (the run),
        // TASK_GET_PATH_TO_ENEMY_LKP_LOS: none, and it fails.
        f.goal = los_place(world, id, f, player, time);
        if (!f.goal) {
            say(world, id, "finds no place to see the player from");
            fail(world, actions, player, id, f, time, rng);
        }
        return;
    }
    case Sched::ChaseLkpFailed:
    case Sched::HoldDistanceFailed:
    case Sched::CloseDistanceFailed:
        // TASKS_FACE_ENEMY, ACT_IDLE, TASK_WAIT 0.5, TASK_WAIT_RANDOM 0.5.
        loop(world, actions, id, f, "ACT_IDLE", time);
        f.until = time + 0.5f + uniform(rng, 0.0f, 0.5f);
        return;
    case Sched::CloseDistance:
    case Sched::CloseDistanceDirect:
        // TASK_SET_TOLERANCE_DISTANCE 30, FORCE_RELAXED_ANIMS (the run);
        // CLOSE_DISTANCE's TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP 1.0 (where the
        // player was going), _DIRECT's TASK_GET_PATH_TO_ENEMY_LKP (where
        // they were); TASK_RUN_PATH, TASK_WAIT_FOR_MOVEMENT.
        f.goal = f.known;
        if (s == Sched::CloseDistance && graph_) {
            f.goal = graph_->directed_point(world, id, f.known, f.known_velocity, kCloseAhead);
        }
        if (!f.goal) {
            say(world, id, "finds no way toward the player");
            fail(world, actions, player, id, f, time, rng);
        }
        return;
    case Sched::DieProxy: {
        // DONT_INVESTIGATE, NO_DIALOG, TASK_SET_DYING; then
        // TASK_VMING_XIAO_PARTICLE_DEATH_PROXY (her StartTask's case 0x15f):
        // Ming_xiao_death_proxy_emitter over its body (0x102c4310, attach
        // type 1) and Ming_xiao_death_proxy_emitter2 at Bip01 Spine6
        // (0x102c42a0; its definition is not in the shipped particles/);
        // TASK_PLAY_SEQUENCE ACT_DIESIMPLE at its rate, held at its end
        // until TASK_DIE (OpenBL's, as the severed tentacle's).
        effects_.push_back({"Ming_xiao_death_proxy_emitter", id, true, kProxyDeathSeconds});
        effects_.push_back(
            {"Ming_xiao_death_proxy_emitter2", id, false, kProxyDeathSeconds, "Bip01 Spine6", std::nullopt});
        const float rate = set_activity(world, id, f, "ACT_DIESIMPLE");
        const auto info = actions.sequence(world, id, "ACT_DIESIMPLE");
        f.until = time;
        if (info && actions.play(world, id, {"ACT_DIESIMPLE"}, time, 1.0f, false, rate)) {
            f.until = time + info->duration / rate;
        }
        return;
    }
    case Sched::HoldDistance: {
        // TASK_WAIT_FINISH_SET 1, _ADD_RANDOM 2; her ideal range and up to
        // 50 more (DIST:MINGXIAO_IDEAL_RANGE, TASK_ADD_SPECIAL_DISTANCE_ACCUM_RND);
        // TASK_CIRCLE_ENEMY (0x102a6c6c): her walk (she has no
        // ACT_COMBATMOVE) its way against her facing (0x102b59e0), twice,
        // where there is room for it (0x102a1650: 40 units a second ahead
        // and 64 to the side, for the wait); none and it fails.
        const auto* npc = dynamic_cast<const sim::Npc*>(e);
        const float ideal = npc && npc->ming_xiao() ? npc->ming_xiao()->ideal_range : 300.0f;
        const float wait = kCircleWait + uniform(rng, 0.0f, kCircleWaitRandom);
        f.wanted = ideal + uniform(rng, 0.0f, kCircleRandom);
        const formats::Vec3 at = e->position();
        const float now = flat(at, f.known);
        const sim::NpcHull hull = sim::npc_hull(*e);
        const auto room = [&](float angle) {
            const float yaw = e->yaw() / kDegrees, a = angle / kDegrees;
            const float ahead = std::cos(a) * 40.0f * wait, side = std::sin(a) * 64.0f * wait;
            const formats::Vec3 from{at[0], at[1], at[2] + 2.0f};
            const formats::Vec3 to{from[0] + std::cos(yaw) * ahead + std::sin(yaw) * side,
                                   from[1] + std::sin(yaw) * ahead - std::cos(yaw) * side, from[2]};
            const sim::Trace t =
                world.trace(from, to, hull.mins, hull.maxs, kWorld | sim::contents::Monster, id);
            if (t.start_solid || t.fraction < 1.0f) {
                return false;
            }
            const sim::Trace floor =
                world.trace(to, {to[0], to[1], to[2] - kFloorBelow}, hull.mins, hull.maxs, kWorld, id);
            return floor.fraction < 1.0f;
        };
        for (int attempt = 0; attempt < 2; ++attempt) {
            const float side = std::uniform_int_distribution<int>(0, 1)(rng) ? 1.0f : -1.0f;
            float angle = side * uniform(rng, 80.0f, 120.0f);
            if (f.wanted + 32.0f < now) {
                angle = side * uniform(rng, 30.0f, 45.0f);
            } else if (f.wanted - 32.0f > now) {
                angle = side * uniform(rng, 170.0f, 179.0f);
            }
            if (room(angle)) {
                f.angle = angle;
                f.going = angle;
                f.until = time + wait;
                loop(world, actions, id, f, "ACT_WALK", time);
                actions.set_move_yaw(id, f.going);
                return;
            }
        }
        say(world, id, "finds no room to circle");
        fail(world, actions, player, id, f, time, rng);
        return;
    }
    case Sched::HitInHead:
    case Sched::HitInTentacle: {
        // TASK_VMING_XIAO_PLAY_HEAD_HIT (0x103932e9): hit_yaw at random from
        // -90 to 90, ACT_HIT_HEAD. _PLAY_TENTACLE_HIT (0x1039332c): hit_yaw
        // the yaw from the lost tentacle's bone to her origin (in the
        // world, UTIL_VecToYaw's 0 to 360), turned negative, -15 to 15 off,
        // ACT_HIT_TORSO (docs/ORIGINAL_ISSUES.md: not against her facing).
        float hit_yaw = uniform(rng, -90.0f, 90.0f);
        if (s == Sched::HitInTentacle) {
            hit_yaw = -f.hit_yaw + uniform(rng, -15.0f, 15.0f);
        }
        const char* act = s == Sched::HitInHead ? "ACT_HIT_HEAD" : "ACT_HIT_TORSO";
        const float rate = set_activity(world, id, f, act);
        const auto info = actions.sequence(world, id, act);
        if (!info || !actions.play(world, id, {act}, time, std::nullopt, false, rate)) {
            fail(world, actions, player, id, f, time, rng);
            return;
        }
        actions.set_pose(id, "hit_yaw", hit_yaw);
        f.until = time + info->duration / rate;
        return;
    }
    }
}

void MingXiao::fail(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Fight& f,
                    float time, std::mt19937& rng) {
    // TaskFail (0x10394090: the throw's mode cleared, then the base's): the
    // schedule's fail schedule.
    switch (f.sched) {
    case Sched::ChaseLkp:
        if (f.step == 0) {
            begin(world, actions, player, id, f, Sched::ChaseLkpFailed, time, rng);
            return;
        }
        // (Its second part's SCHED_TROIKA_IGNORE_FAILURE: the schedule ends.)
        f.sched = Sched::None;
        return;
    case Sched::HoldDistance:
        begin(world, actions, player, id, f, Sched::HoldDistanceFailed, time, rng);
        return;
    case Sched::CloseDistance:
        begin(world, actions, player, id, f, Sched::CloseDistanceDirect, time, rng);
        return;
    case Sched::CloseDistanceDirect:
        begin(world, actions, player, id, f, Sched::CloseDistanceFailed, time, rng);
        return;
    default:
        // (The base's SCHED_FAIL: OpenBL's, a choice again.)
        f.sched = Sched::None;
        return;
    }
}

void MingXiao::attack(sim::World& world, NpcActions& actions, const sim::Player& player, sim::EntityId id,
                      Fight& f, float time, std::mt19937& rng) {
    // TASK_VMING_XIAO_ATTACK_* (0x103937d0): her melee weapon made active;
    // its choice of the tentacle's blows from where she stands, played; no
    // fit, the activity (one of its sequences by weight). The tentacle's
    // next blow not before GetAttackDelay from now.
    sim::Entity* e = world.entity(id);
    auto* npc = dynamic_cast<sim::Npc*>(e);
    sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
    if (!state || f.tentacle < 0 || f.tentacle >= 4) {
        f.sched = Sched::None;
        return;
    }
    const std::string act(ming_xiao_attack_activity(f.tentacle));
    f.melee_up = true;
    const MeleeAttack* blow = pick_attack(world, id, f, *e, act, player.feet(), rng);
    if (!blow) {
        if (const auto info = actions.weighted(world, id, act, rng)) {
            blow = f.moves.find(info->label);
        }
    }
    const float rate = set_activity(world, id, f, act);
    if (blow) {
        f.fighter.start(*blow, time, rate);
        actions.play(world, id, {blow->label}, time, std::nullopt, false, rate);
        say(world, id,
            "strikes with tentacle " + std::to_string(f.tentacle) + " from " +
                std::to_string(static_cast<int>(distance(e->position(), player.feet()))) + " units (" +
                blow->label + ")");
    }
    const sim::MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : sim::MingXiaoRules{};
    state->attack_timers[static_cast<std::size_t>(f.tentacle)] =
        world.time() +
        ming_xiao_attack_delay(rules, *state, f.tentacle, distance(e->position(), player.feet()));
    if (!blow) {
        f.sched = Sched::None; // (Nothing of the activity to play.)
    }
}

void MingXiao::strike(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f, float time,
                      float dt, std::vector<NpcBlow>& blows) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const auto v = f.fighter.root_velocity(time, e->yaw());
    if (v[0] != 0.0f || v[1] != 0.0f) {
        npc_step(world, *e, v[0] * dt, v[1] * dt);
    }
    const formats::Vec3 target = player.feet();
    const formats::Vec3 lo{target[0] + player.mins()[0], target[1] + player.mins()[1],
                           target[2] + player.mins()[2]};
    const formats::Vec3 hi{target[0] + player.maxs()[0], target[1] + player.maxs()[1],
                           target[2] + player.maxs()[2]};
    for (const MeleeStrike& s : f.fighter.update(f.moves, time, e->position(), e->yaw())) {
        if (!player.dead() && !f.fighter.struck(s, player.id()) && strike_meets_box(s, lo, hi)) {
            f.fighter.mark_struck(s, player.id());
            blows.push_back({id, f.fighter.current(), s.hit});
        }
    }
}

std::optional<bool> MingXiao::run_to(sim::World& world, NpcActions& actions, sim::EntityId id, Fight& f,
                                     const formats::Vec3& goal, float tolerance, float time, float dt) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    // TASK_RUN_PATH: ACT_RUN at her movement rate (set as the run starts),
    // turning at her yaw speed.
    if (f.activity != "ACT_RUN") {
        set_activity(world, id, f, "ACT_RUN");
    }
    f.walk.rate = f.rate;
    const sim::MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : sim::MingXiaoRules{};
    f.walk.turn_rate = rules.turn_speed_normal * 10.0f;
    const auto there = npc_walk_to(world, actions, graph(), *e, f.walk, goal, "ACT_RUN", tolerance, time, dt);
    if (there && !*there) {
        // A run that gets nowhere fails (OpenBL's: the original's navigator
        // gives up on a blocked way).
        if (distance(e->position(), f.moved_from) > 16.0f) {
            f.moved_from = e->position();
            f.moved_at = time;
        } else if (time - f.moved_at > kStuck) {
            return std::nullopt;
        }
    }
    return there;
}

void MingXiao::run(sim::World& world, NpcActions& actions, sim::Player& player, sim::EntityId id, Fight& f,
                   float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows) {
    sim::Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    const sim::MingXiaoRules rules = world.rules() ? world.rules()->ming_xiao : sim::MingXiaoRules{};
    // MaxYawSpeed (0x10394930), degrees a second (Source's UpdateYaw turns
    // at the yaw speed times 10): TurnSpeedAttack while a tentacle's blow
    // plays, TurnSpeedNormal else.
    const bool striking = f.activity.starts_with("ACT_MELEE_ATTACK_");
    const float yaw_speed = (striking ? rules.turn_speed_attack : rules.turn_speed_normal) * 10.0f;
    const auto face = [&] { return turn(world, *e, yaw_to(e->position(), f.known), yaw_speed, dt); };
    const auto finish = [&] { f.sched = Sched::None; };
    switch (f.sched) {
    case Sched::None:
        return;
    case Sched::IdleStand:
        if (time >= f.until) {
            finish();
        }
        return;
    case Sched::TentacleAttack:
        if (f.step == 0) {
            // TASK_FACE_ENEMY, then the blow.
            if (face()) {
                attack(world, actions, player, id, f, time, rng);
                f.step = 1;
            }
            return;
        }
        // Its RunTask (0x10393930): turned to the enemy as it plays; done,
        // her ranged weapon is active again.
        face();
        strike(world, player, id, f, time, dt, blows);
        if (!f.fighter.current()) {
            f.melee_up = false;
            finish();
        }
        return;
    case Sched::Charge: {
        if (f.step == 0) {
            if (face()) {
                // TASK_PLAY_SEQUENCE ACT_ROAR_SHORT (moving as it plays:
                // its own movement).
                const float rate = set_activity(world, id, f, "ACT_ROAR_SHORT");
                const auto info = actions.sequence(world, id, "ACT_ROAR_SHORT");
                if (!info || !actions.play(world, id, {"ACT_ROAR_SHORT"}, time, std::nullopt, true, rate)) {
                    finish();
                    return;
                }
                f.until = time + info->duration / rate;
                f.step = 1;
            }
            return;
        }
        if (f.step == 1 && time < f.until) {
            return;
        }
        if (f.step >= 1 && f.step <= 4 && !f.fighter.current()) {
            if (f.step == 4) {
                finish();
                return;
            }
            // TASK_PLAY_SEQUENCE ACT_CHARGE_ATTACK, three times: each a
            // pass of charge_attack, carried by its movement, its strikes
            // with the weapon she holds (the spit's).
            const MeleeAttack* charge = nullptr;
            if (const auto info = actions.sequence(world, id, "ACT_CHARGE_ATTACK")) {
                charge = f.moves.find(info->label);
            }
            if (!charge) {
                finish();
                return;
            }
            const float rate = set_activity(world, id, f, "ACT_CHARGE_ATTACK");
            f.fighter.start(*charge, time, rate);
            actions.play(world, id, {charge->label}, time, std::nullopt, false, rate);
            ++f.step;
        }
        strike(world, player, id, f, time, dt, blows);
        return;
    }
    case Sched::Spit: {
        if (f.step == 0) {
            // TASK_FACE_ENEMY, then TASK_VMING_XIAO_ATTACK_SPIT's start: her
            // ranged weapon made active, ACT_RANGE_ATTACK1 played (its event
            // 3031 spits), her next spit not before her spit delay from now
            // (0x10397f70).
            if (!face()) {
                return;
            }
            auto* npc = dynamic_cast<sim::Npc*>(e);
            sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
            f.melee_up = false;
            const float rate = set_activity(world, id, f, "ACT_RANGE_ATTACK1");
            const auto info = actions.sequence(world, id, "ACT_RANGE_ATTACK1");
            if (!state || !info ||
                !actions.play(world, id, {"ACT_RANGE_ATTACK1"}, time, std::nullopt, false, rate)) {
                finish();
                return;
            }
            state->spit_timer = world.time() + sim::ming_xiao_spit_delay(rules, *state);
            f.until = time + info->duration / rate;
            f.step = 1;
            return;
        }
        // Its RunTask: turned to the enemy as it plays; done as it ends.
        face();
        if (time >= f.until) {
            finish();
        }
        return;
    }
    case Sched::ChaseLkp: {
        if (!f.goal) {
            // TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP 2.0: where they were going.
            f.goal = graph_ ? graph_->directed_point(world, id, f.known, f.known_velocity, kDirectedAhead)
                            : std::optional<formats::Vec3>(f.known);
            if (!f.goal) {
                finish();
                return;
            }
        }
        const auto there = run_to(world, actions, id, f, *f.goal, kChaseTolerance, time, dt);
        if (!there) {
            say(world, id,
                f.step == 0 ? "finds no way to where she could see the player"
                            : "finds no way on after the player");
            fail(world, actions, player, id, f, time, rng);
            return;
        }
        if (*there) {
            if (f.step == 0) {
                f.step = 1;
                f.goal.reset();
                f.walk = {};
                f.moved_at = time;
                f.moved_from = e->position();
                return;
            }
            loop(world, actions, id, f, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::ChaseLkpFailed:
    case Sched::HoldDistanceFailed:
    case Sched::CloseDistanceFailed:
        face();
        if (time >= f.until) {
            finish();
        }
        return;
    case Sched::CloseDistance:
    case Sched::CloseDistanceDirect: {
        if (!f.goal) {
            finish();
            return;
        }
        const auto there = run_to(world, actions, id, f, *f.goal, kCloseTolerance, time, dt);
        if (!there) {
            say(world, id, "finds no way on toward the player");
            fail(world, actions, player, id, f, time, rng);
            return;
        }
        if (*there) {
            loop(world, actions, id, f, "ACT_IDLE", time);
            finish();
        }
        return;
    }
    case Sched::DieProxy:
        // TASK_DIE: its second Event_Killed.
        if (time >= f.until) {
            die_proxy(world, id, f);
        }
        return;
    case Sched::HoldDistance: {
        // TASK_CIRCLE_ENEMY's run: her walk the way she picked (a new way
        // turned to, not jumped to: OpenBL's), turned to the player at her
        // yaw speed, at her walk's pace times her rate, until the wait is out.
        const float turn_by = std::remainder(f.angle - f.going, 360.0f);
        f.going = std::remainder(f.going + std::clamp(turn_by, -kVeer * dt, kVeer * dt), 360.0f);
        actions.set_move_yaw(id, f.going);
        const float speed = actions.ground_speed(world, id, "ACT_WALK", f.going) * f.rate;
        const float heading = (e->yaw() - f.going) / kDegrees;
        npc_step(world, *e, std::cos(heading) * speed * dt, std::sin(heading) * speed * dt);
        face();
        if (time >= f.until) {
            finish();
        }
        return;
    }
    case Sched::HitInHead:
    case Sched::HitInTentacle:
        if (f.step == 0) {
            if (time < f.until) {
                return;
            }
            // Played: SetIdealActivity(ACT_IDLE); then TASKS_FACE_ENEMY,
            // TASK_WAIT 0.5 (0.25), TASK_WAIT_RANDOM 1.0 (0.5).
            loop(world, actions, id, f, "ACT_IDLE", time);
            f.until = f.sched == Sched::HitInHead ? time + 0.5f + uniform(rng, 0.0f, 1.0f)
                                                  : time + 0.25f + uniform(rng, 0.0f, 0.5f);
            f.step = 1;
            return;
        }
        face();
        if (time >= f.until) {
            finish();
        }
        return;
    }
}

void MingXiao::die_proxy(sim::World& world, sim::EntityId id, Fight& f) {
    // Its second Event_Killed (0x10395ba0, its death begun): her
    // OnProxyKilled (0x10397a50: her next proxy not before ProxyRespawnTime
    // by her tentacles from now; the proxy she has for its tentacle this
    // one, that tentacle lost for good), then the base's.
    f.sched = Sched::None;
    f.dead_seen = true;
    f.fighter.stop();
    f.walk = {};
    if (f.movement != 0) {
        world.stop_sound(f.movement);
        f.movement = 0;
    }
    auto* npc = dynamic_cast<sim::Npc*>(world.entity(id));
    const sim::MingXiaoState* state = npc ? npc->ming_xiao() : nullptr;
    if (!state) {
        return;
    }
    if (auto* ming = dynamic_cast<sim::Npc*>(world.entity(state->parent));
        ming && !ming->removed() && ming->ming_xiao()) {
        const int i = state->tentacle_id;
        const bool its = i >= 0 && i < sim::kMingTentacles &&
                         ming->ming_xiao()->proxies[static_cast<std::size_t>(i)] == id;
        sim::ming_xiao_proxy_killed(world, *ming, id);
        if (its) {
            say(world, ming->id(), "has lost tentacle " + std::to_string(i) + " for good");
        }
    }
    world.kill_npc(id, state->killer);
    say(world, id, "dies");
}

void MingXiao::event(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f,
                     std::int32_t number, const std::string& options, float time, std::mt19937& rng) {
    // HandleAnimEvent (0x10392a70) passes the rest to the troika's. Her
    // Rear_Up's 1005 (SCRIPT_EVENT_SENTENCE): a sentence of the group named
    // (MX_CHARGE_ROAR: exert_heavy_1 to 3), as Source's base plays it
    // (SENTENCEG_PlayRndSz, volume 1, SNDLVL_TALKING 80; *inferred*: the
    // base's handler not read through).
    if (number == 1005 && !options.empty()) {
        sim::play_sentence(world, id, options, 1.0f, 80);
    }
    // Her Spit Attack's 3031: Ming_xiao_vomit_emitter at her mouth
    // (0x102c42a0 at Bip01 MouthRoot, attach type 2), then the base's, which
    // hands it to the weapon she holds: her spit's shot.
    if (number == 3031) {
        effects_.push_back({"Ming_xiao_vomit_emitter", id, false, 3.0f, "Bip01 MouthRoot", std::nullopt});
        if (!f.melee_up) {
            spit(world, player, id, f, time, rng);
        }
    }
}

void MingXiao::spit(sim::World& world, const sim::Player& player, sim::EntityId id, Fight& f, float time,
                    std::mt19937& rng) {
    // Her ranged weapon's shot (CWeaponRanged, 0x102387b0): its attack_npc
    // sound and one spit (FireBullets: its projectile,
    // vampireprojectile_mingxiaospit) from her shoot position, her place 55
    // units up (Weapon_ShootPosition), aimed by her own aim (0x10395d00):
    // the base's target (0x10278650: where she last knew the player, raised
    // as their body target is above their place) 20 units higher; off by
    // the spread each way. Its next shot not before Attack_Rate from now
    // (*inferred*: the weapon's write not read).
    const sim::Entity* e = world.entity(id);
    if (!e || !spit_) {
        return;
    }
    f.weapon_next = time + spit_rate_;
    sim::play_item_sound(world, spit_item_, "attack_npc", id);
    const formats::Vec3 at = e->position();
    const formats::Vec3 muzzle{at[0], at[1], at[2] + kShootHeight};
    formats::Vec3 target = body_target(player, f.known, rng);
    target[2] += kSpitAimUp;
    formats::Vec3 aim{target[0] - muzzle[0], target[1] - muzzle[1], target[2] - muzzle[2]};
    const float len = std::max(std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]), 1e-3f);
    aim = {aim[0] / len, aim[1] / len, aim[2] / len};
    formats::Vec3 right{aim[1], -aim[0], 0};
    const float rl = std::max(std::hypot(right[0], right[1]), 1e-3f);
    right = {right[0] / rl, right[1] / rl, 0};
    const formats::Vec3 up{right[1] * aim[2] - right[2] * aim[1], right[2] * aim[0] - right[0] * aim[2],
                           right[0] * aim[1] - right[1] * aim[0]};
    // Source's spread: two halves of a unit's worth each way, added.
    const float x = uniform(rng, -0.5f, 0.5f) + uniform(rng, -0.5f, 0.5f);
    const float y = uniform(rng, -0.5f, 0.5f) + uniform(rng, -0.5f, 0.5f);
    formats::Vec3 dir{};
    for (int k = 0; k < 3; ++k) {
        dir[k] = aim[k] + x * kSpitSpread * right[k] + y * kSpitSpread * up[k];
    }
    const float dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    dir = {dir[0] / dl, dir[1] / dl, dir[2] / dl};
    Spit s;
    s.number = ++spit_number_;
    s.attacker = id;
    s.position = muzzle;
    s.direction = dir;
    // Its speed, divided while the player's Celerity slows the shots.
    s.speed = spit_speed_ / std::max(slow_bullets_, 1.0f);
    s.left = kSpitReachMax;
    spits_.push_back(s);
    say(world, id, "spits at the player");
}

void MingXiao::fly(sim::World& world, sim::Player& player, float time, float dt,
                   std::vector<NpcBlow>& blows) {
    // Her spits (CVampireProjectile's flight, PerformCustomPhysics
    // 0x101ee850, as the second Tzimisce creation's bolts): on along their
    // lines at their speed. One that meets the player's box, or another
    // character's hull before it, strikes them (the player's hitboxes then
    // decide the damage: NpcBlow::shot) and sticks on them (its Touch). One
    // that meets the world first leaves its impact there (its Touch, not
    // having struck anyone: Ming_xiao_vomit_impact_emitter where it is) and
    // is gone (*OpenBL's*: the base's Touch leaves a sticking projectile in
    // the world a while, its removal not read; it draws nothing there).
    const formats::Vec3 feet = player.feet();
    const formats::Vec3 lo{feet[0] + player.mins()[0], feet[1] + player.mins()[1],
                           feet[2] + player.mins()[2]};
    const formats::Vec3 hi{feet[0] + player.maxs()[0], feet[1] + player.maxs()[1],
                           feet[2] + player.maxs()[2]};
    constexpr std::int32_t kSpitMask = sim::contents::Solid | sim::contents::Moveable;
    const auto shot_line = [](const Spit& s, float on) {
        return std::array<formats::Vec3, 2>{s.position, formats::Vec3{s.position[0] + s.direction[0] * on,
                                                                      s.position[1] + s.direction[1] * on,
                                                                      s.position[2] + s.direction[2] * on}};
    };
    for (auto it = spits_.begin(); it != spits_.end();) {
        Spit& s = *it;
        if (s.stuck_on != sim::kNoEntity) {
            // Its Think (0x103f1b60): at its time the slow is off whom it
            // holds, and it is gone. Till then it goes where they go.
            if (time >= s.until) {
                unstick(world, player, s);
                it = spits_.erase(it);
                continue;
            }
            const sim::Entity* on = world.entity(s.stuck_on);
            const std::optional<formats::Vec3> base =
                s.stuck_on == player.id() ? std::optional<formats::Vec3>(feet)
                : on && !on->removed()    ? std::optional<formats::Vec3>(on->position())
                                          : std::nullopt;
            if (base) {
                s.position = {(*base)[0] + s.offset[0], (*base)[1] + s.offset[1], (*base)[2] + s.offset[2]};
            }
            ++it;
            continue;
        }
        const float step = std::min(s.speed * dt, s.left);
        const formats::Vec3 to{s.position[0] + s.direction[0] * step, s.position[1] + s.direction[1] * step,
                               s.position[2] + s.direction[2] * step};
        const sim::Trace wall = world.trace(s.position, to, {0, 0, 0}, {0, 0, 0}, kSpitMask, s.attacker);
        const auto t = player.dead() ? std::nullopt : line_box(s.position, s.direction, step, lo, hi);
        const sim::Trace body =
            world.trace(s.position, to, {0, 0, 0}, {0, 0, 0}, sim::contents::Monster, s.attacker);
        const auto victim = static_cast<sim::EntityId>(body.entity);
        if (body.fraction < wall.fraction && body.entity >= 0 && victim != player.id() &&
            world.character(victim) && (!t || body.fraction * step < *t)) {
            blows.push_back({s.attacker, nullptr, nullptr, std::nullopt,
                             shot_line(s, body.fraction * step + 64.0f), victim});
            const float on = body.fraction * step;
            s.position = {s.position[0] + s.direction[0] * on, s.position[1] + s.direction[1] * on,
                          s.position[2] + s.direction[2] * on};
            stick(world, player, s, victim, time);
            ++it;
            continue;
        }
        if (t && *t <= wall.fraction * step) {
            // The line on through the player's box, for their hitboxes.
            blows.push_back({s.attacker, nullptr, nullptr, std::nullopt, shot_line(s, step + 64.0f)});
            s.position = {s.position[0] + s.direction[0] * *t, s.position[1] + s.direction[1] * *t,
                          s.position[2] + s.direction[2] * *t};
            stick(world, player, s, player.id(), time);
            ++it;
            continue;
        }
        s.left -= step;
        if (wall.fraction < 1.0f || s.left <= 0) {
            if (wall.fraction < 1.0f && !wall.start_solid) {
                effects_.push_back({"Ming_xiao_vomit_impact_emitter", s.attacker, false, 3.0f, {}, wall.end});
                world_hits_.push_back({s.attacker, wall});
                say(world, s.attacker, "misses: her spit meets the world");
            }
            it = spits_.erase(it);
            continue;
        }
        s.position = to;
        ++it;
    }
}

void MingXiao::stick(sim::World& world, sim::Player& player, Spit& s, sim::EntityId on, float time) {
    // Its Touch (0x103f1950) on a combat character, holding no one yet: its
    // Think in 7 s; them slowed (BeginSlowEntity, 0x103326b0: their
    // Encumbrance 500 more); Ming_xiao_vomit_player_emitter over their body
    // (0x101d26b0, attach type 1) and, the player, Ming_xiao_hud_vomit_emitter
    // in their view (0x101d2780, attach type 14); then the base's, which
    // sticks it on them (projectile_sticks).
    const bool me = on == player.id();
    const sim::Entity* e = world.entity(on);
    const formats::Vec3 base = me ? player.feet() : e ? e->position() : s.position;
    s.stuck_on = on;
    s.offset = {s.position[0] - base[0], s.position[1] - base[1], s.position[2] - base[2]};
    s.until = time + kSpitSlowSeconds;
    if (sim::Character* c = me ? player.character() : world.character(on)) {
        c->add("Encumbrance", static_cast<int>(kSpitSlow));
    }
    effects_.push_back({"Ming_xiao_vomit_player_emitter", on, true, kSpitEffectSeconds});
    if (me) {
        effects_.push_back(
            {"Ming_xiao_hud_vomit_emitter", on, false, kSpitEffectSeconds, {}, std::nullopt, true});
    }
    const std::string whom = me ? "the player" : e ? name_of(*e) : "someone";
    say(world, s.attacker, "slows " + whom + " with her spit");
}

void MingXiao::unstick(sim::World& world, sim::Player& player, const Spit& s) {
    // EndSlowEntity (0x103327f0): their Encumbrance 500 less.
    if (sim::Character* c = s.stuck_on == player.id() ? player.character() : world.character(s.stuck_on)) {
        c->add("Encumbrance", -static_cast<int>(kSpitSlow));
    }
}

std::vector<NpcBlow> MingXiao::update(sim::World& world, NpcActions& actions, sim::Player& player, float time,
                                      float dt, std::mt19937& rng,
                                      const std::function<bool(sim::EntityId)>& taken,
                                      const BonePosition& bone_position) {
    std::vector<NpcBlow> blows;
    if (std::exchange(fresh_, false)) {
        // OpenBL's (as game::TzimisceHeadClaw's): a new map or a loaded game
        // starts unslowed (her spits are not carried over nor saved).
        if (sim::Character* me = player.character(); me && me->current("Encumbrance") > 0) {
            me->set("Encumbrance", 0);
        }
    }
    // Her weapons, once.
    if (!weapons_read_ && world.rules()) {
        for (const sim::EntityId id : world.find_by_class("npc_VMingXiao")) {
            const sim::Entity* e = world.entity(id);
            if (!e) {
                continue;
            }
            const auto [melee, ranged] = kit_weapons(*world.rules(), *e);
            melee_ = weapon_of(*world.rules(), melee);
            spit_ = weapon_of(*world.rules(), ranged);
            melee_item_ = melee;
            spit_item_ = ranged;
            if (const auto def = world.rules()->item_defs.find(ranged);
                def != world.rules()->item_defs.end()) {
                spit_speed_ = def->second.projectile_velocity;
                spit_particles_ = def->second.projectile_particles;
                if (!def->second.activations.empty()) {
                    const std::string_view rate =
                        formats::vdata_field(def->second.activations[def->second.primary()], "Attack_Rate");
                    if (!rate.empty()) {
                        spit_rate_ = static_cast<float>(std::atof(std::string(rate).c_str()));
                    }
                }
            }
            weapons_read_ = true;
            break;
        }
    }
    // Hers once she is the monster (her own schedules run from her Spawn;
    // before her change OpenBL's conversation and scripts keep her).
    for (const sim::EntityId id : world.find_by_class("npc_VMingXiao")) {
        const auto* npc = dynamic_cast<const sim::Npc*>(world.entity(id));
        if (!npc || npc->removed() || npc->transform_double() || !npc->ming_transformed() ||
            fights_.contains(id) || !npc->ming_xiao()) {
            continue;
        }
        Fight f;
        f.hits = npc->hits();
        if (const sim::Character* ch = world.character(id)) {
            f.dead_seen = sim::dead(*ch);
        }
        actions.watch_events(id);
        fights_.emplace(id, std::move(f));
    }
    // Her change's and her damage's effects; the hits they force.
    update(world, bone_position);
    // Her model's events (HandleAnimEvent).
    for (const NpcActions::ModelEvent& ev :
         actions.take_model_events([this](sim::EntityId id) { return fights_.contains(id); })) {
        if (const auto it = fights_.find(ev.npc); it != fights_.end() && !it->second.dead_seen) {
            event(world, player, ev.npc, it->second, ev.id, ev.options, time, rng);
        }
    }
    for (auto it = fights_.begin(); it != fights_.end();) {
        const sim::EntityId id = it->first;
        Fight& f = it->second;
        sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            it = fights_.erase(it);
            continue;
        }
        ++it;
        const sim::Character* ch = world.character(id);
        if (!ch || f.dead_seen) {
            continue;
        }
        if (sim::dead(*ch)) {
            // (Her death, SCHED_VMING_XIAO_DIE: not built yet. OpenBL's
            // death of an NPC takes her.)
            f.dead_seen = true;
            f.sched = Sched::None;
            f.fighter.stop();
            f.walk = {};
            if (f.movement != 0) {
                world.stop_sound(f.movement);
                f.movement = 0;
            }
            say(world, id, "dies");
            continue;
        }
        // A proxy's death begun (Die, 0x10395c70: SetSchedule(DIE_PROXY)),
        // whatever it was doing; it plays out alone.
        if (const auto* own = dynamic_cast<const sim::Npc*>(e);
            own && own->ming_xiao() && own->ming_xiao()->dying) {
            if (f.sched != Sched::DieProxy) {
                f.forced = Sched::None;
                begin(world, actions, player, id, f, Sched::DieProxy, time, rng);
            }
            run(world, actions, player, id, f, time, dt, rng, blows);
            continue;
        }
        if (e->hidden() || e->think_disabled()) {
            continue;
        }
        if (taken && taken(id)) {
            if (f.sched != Sched::None) {
                f.sched = Sched::None;
                f.fighter.stop();
                f.walk = {};
                f.melee_up = false;
                f.activity.clear();
            }
            f.forced = Sched::None;
            if (const auto* npc = dynamic_cast<const sim::Npc*>(e)) {
                f.hits = npc->hits();
            }
            continue;
        }
        // A hit her damage forced: its schedule at once.
        if (f.forced != Sched::None) {
            const Sched s = std::exchange(f.forced, Sched::None);
            if (s == Sched::HitInTentacle) {
                // The lost tentacle's bone as it is drawn, from her origin
                // (UTIL_VecToYaw, 0x101d2c70); carried to the hit's start.
                const auto* npc = dynamic_cast<const sim::Npc*>(e);
                const int lost = npc && npc->ming_xiao() ? npc->ming_xiao()->last_lost : 0;
                const std::string bone(sim::ming_xiao_tentacle_bone(lost));
                const formats::Vec3 at = e->position();
                const auto b = bone_position ? bone_position(id, bone) : std::nullopt;
                const formats::Vec3 v = b ? formats::Vec3{at[0] - (*b)[0], at[1] - (*b)[1], at[2] - (*b)[2]}
                                          : formats::Vec3{0, 0, 0};
                float yaw = 0.0f;
                if (v[0] != 0.0f || v[1] != 0.0f) {
                    yaw = std::atan2(v[1], v[0]) * kDegrees;
                    if (yaw < 0.0f) {
                        yaw += 360.0f;
                    }
                }
                f.hit_yaw = yaw;
            }
            begin(world, actions, player, id, f, s, time, rng);
        }
        if (time >= f.next_think) {
            f.next_think = time + kThink;
            if (auto* npc = dynamic_cast<sim::Npc*>(e)) {
                regrow(world, actions, *npc);
                coordinate(world, *npc, f, player);
            }
            gather(world, player, id, f, time, rng);
            world.perception().set_fighting(id, f.state == State::Combat);
            // SelectIdealState (0x103945a0): combat with an enemy, else idle.
            const State ideal = f.enemy && !f.lost && !player.dead() ? State::Combat : State::Idle;
            if (ideal != f.state) {
                f.state = ideal;
                say(world, id, ideal == State::Combat ? "fights the player" : "stops fighting");
                begin(world, actions, player, id, f, select(world, player, id, f, rng), time, rng);
            } else if (interrupted(f)) {
                begin(world, actions, player, id, f, select(world, player, id, f, rng), time, rng);
            }
        }
        run(world, actions, player, id, f, time, dt, rng, blows);
        // A schedule over: the next at once (as the original's MaintainSchedule).
        if (f.sched == Sched::None && !f.dead_seen) {
            begin(world, actions, player, id, f, select(world, player, id, f, rng), time, rng);
        }
    }
    fly(world, player, time, dt, blows);
    return blows;
}

} // namespace openbl::game
