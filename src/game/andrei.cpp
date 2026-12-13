#include "openbl/game/andrei.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
// What stops his leaps: the world and its props, not characters (a leap
// at the player lands by them; CheckStuck then moves him out of them).
constexpr std::int32_t kFlightMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                     sim::contents::Moveable | sim::contents::MonsterClip;
constexpr std::string_view kBeastModel = "models/character/monster/andrei/andrei.mdl";
constexpr std::string_view kSounds = "character/monster/andrei_transformed/";

float yaw_to(const formats::Vec3& from, const formats::Vec3& to) {
    return std::atan2(to[1] - from[1], to[0] - from[0]) * kDegrees;
}

float flat(const formats::Vec3& a, const formats::Vec3& b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// UTIL_AngleDiff(dest, src): dest less src, within 180 either way.
float angle_diff(float dest, float src) { return std::remainder(dest - src, 360.0f); }

bool alive(sim::World& world, sim::EntityId id) {
    const sim::Entity* e = world.entity(id);
    const sim::Character* c = world.character(id);
    return e && !e->removed() && !(c && sim::dead(*c));
}

// GetCurrHealthPercent (0x103c6830): stat 15 over stat 17, the share of
// his health lost.
float damage_of(sim::World& world, sim::EntityId id) {
    const sim::Character* c = world.character(id);
    const int max = c ? c->current("Max_Health") : 0;
    return max > 0 ? static_cast<float>(c->current("Health")) / static_cast<float>(max) : 0.0f;
}

// The player's stat 15, the damage they have taken (RecordPlayerHealth, 0x103aaa80).
float player_damage(const sim::Player& player) {
    const sim::Character* c = player.character();
    return c ? static_cast<float>(c->current("Health")) : 0.0f;
}

// Turns `e` toward `yaw` at `rate` degrees a second (the motor's
// UpdateYaw: its yaw speed times 10); true once it faces it.
bool turn(sim::World& world, sim::Entity& e, float yaw, float rate, float dt) {
    const float off = angle_diff(yaw, e.yaw());
    const float step = std::clamp(off, -rate * dt, rate * dt);
    if (step != 0.0f) {
        e.face(world, e.yaw() + step);
    }
    return std::abs(off - step) < 1.0f;
}

bool in_water(const sim::World& world, const formats::Vec3& p, sim::EntityId id) {
    return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, sim::contents::Water, id).start_solid;
}

// UTIL_WaterLevel (0x101d08e0): the water's surface over `p` between its
// height and `top`, by halving.
float water_surface(const sim::World& world, formats::Vec3 p, float top, sim::EntityId id) {
    float lo = p[2], hi = top;
    if (!in_water(world, p, id)) {
        return lo;
    }
    p[2] = hi;
    if (in_water(world, p, id)) {
        return hi;
    }
    while (hi - lo > 1.0f) {
        p[2] = lo + (hi - lo) * 0.5f;
        (in_water(world, p, id) ? lo : hi) = p[2];
    }
    return p[2];
}

const char* sched_name(Andrei::Sched s) {
    switch (s) {
    case Andrei::Sched::None: return "the melee";
    case Andrei::Sched::Transform: return "TRANSFORM_TO_BEAST";
    case Andrei::Sched::Idle: return "IDLE";
    case Andrei::Sched::RunToBottom: return "RUN_TO_BOTTOM";
    case Andrei::Sched::RunToBottomRandom: return "RUN_TO_BOTTOM_RANDOM";
    case Andrei::Sched::RunToArch: return "RUN_TO_ARCH";
    case Andrei::Sched::RunToHide: return "RUN_TO_HIDE";
    case Andrei::Sched::RunToTop: return "RUN_TO_TOP";
    case Andrei::Sched::JumpUp: return "JUMP_UP";
    case Andrei::Sched::JumpDown: return "JUMP_DOWN";
    case Andrei::Sched::Teleport: return "TELEPORT";
    case Andrei::Sched::DiveIn: return "DIVE_IN";
    case Andrei::Sched::Roar: return "ROAR";
    case Andrei::Sched::Charge: return "CHARGE_ATTACK";
    }
    return "?";
}

} // namespace

// --- The selectors ------------------------------------------------------------

std::optional<std::size_t> Andrei::teleport_arch(const std::vector<formats::Vec3>& arches, const formats::Vec3& player,
                                                 float player_yaw) {
    std::optional<std::size_t> best;
    float best_diff = 1e30f;
    for (std::size_t i = 0; i < arches.size(); ++i) {
        if (flat(arches[i], player) < kArchClear) {
            continue;
        }
        const float diff = std::abs(angle_diff(player_yaw, yaw_to(arches[i], player)));
        if (diff < best_diff) {
            best_diff = diff;
            best = i;
        }
    }
    return best;
}

namespace {

// The dive nodes' score (SelectDiveInPoint, SelectDiveOutPoint): degrees off
// the player's facing of the way from the node to them, plus units from them.
float dive_score(const formats::Vec3& node, const formats::Vec3& player, float player_yaw) {
    return std::abs(angle_diff(player_yaw, yaw_to(node, player))) + flat(node, player);
}

} // namespace

std::optional<std::size_t> Andrei::dive_in_point(const std::vector<formats::Vec3>& dives, const formats::Vec3& self,
                                                 const formats::Vec3& player, float player_yaw) {
    const float apart = flat(self, player);
    if (apart < kDiveSelf) {
        return std::nullopt;
    }
    const float px = (player[0] - self[0]) / apart, py = (player[1] - self[1]) / apart;
    std::optional<std::size_t> best;
    float best_score = 1e30f;
    for (std::size_t i = 0; i < dives.size(); ++i) {
        const formats::Vec3& n = dives[i];
        if (flat(n, player) < kDiveFromPlayer) {
            continue;
        }
        // On his side away from the player: the way to it (3D, normalised)
        // against the way to them across the ground.
        const float d = std::max(distance(n, self), 1e-6f);
        if (!((n[0] - self[0]) / d * px + (n[1] - self[1]) / d * py < 0.0f)) {
            continue;
        }
        const float score = dive_score(n, player, player_yaw);
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

std::optional<std::size_t> Andrei::dive_out_point(const std::vector<formats::Vec3>& dives, const formats::Vec3& player,
                                                  float player_yaw) {
    std::optional<std::size_t> best;
    float best_score = 1e30f;
    for (std::size_t i = 0; i < dives.size(); ++i) {
        if (flat(dives[i], player) < kDiveFromPlayer) {
            continue;
        }
        const float score = dive_score(dives[i], player, player_yaw);
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

bool Andrei::in_no_jump_zone(const std::vector<NoJump>& lines, const formats::Vec3& self, const formats::Vec3& player) {
    // DistToHintCenterLine2D (0x103c6570): across the ground from the line
    // through the node along its facing.
    const auto off = [](const NoJump& l, const formats::Vec3& p) {
        const float a = l.yaw / kDegrees;
        return std::abs((p[0] - l.at[0]) * std::sin(a) - (p[1] - l.at[1]) * std::cos(a));
    };
    for (const NoJump& l : lines) {
        if (off(l, player) <= kNoJumpWidth && off(l, self) <= kNoJumpWidth) {
            return true;
        }
    }
    return false;
}

formats::Vec3 Andrei::jump_target(const formats::Vec3& self, const formats::Vec3& player) {
    const float d = flat(self, player);
    if (d < kJumpShort) {
        return player;
    }
    return {player[0] - (player[0] - self[0]) / d * kJumpShort, player[1] - (player[1] - self[1]) / d * kJumpShort,
            player[2]};
}

std::array<float, 2> Andrei::across_velocity(const formats::Vec3& from, const formats::Vec3& to, float vz,
                                             float gravity) {
    const float dz = to[2] - from[2];
    const float disc = std::max(vz * vz - 2.0f * gravity * dz, 0.0f);
    const float t = (vz + std::sqrt(disc)) / gravity;
    const float d = flat(from, to);
    if (t <= 1e-4f || d < 1e-6f) {
        return {0.0f, 0.0f};
    }
    return {(to[0] - from[0]) / d * (d / t), (to[1] - from[1]) / d * (d / t)};
}

formats::Vec3 Andrei::jump_velocity(const formats::Vec3& from, const formats::Vec3& to, float apex, float gravity) {
    const float vz = std::sqrt(2.0f * gravity * apex);
    const auto across = across_velocity(from, to, vz, gravity);
    return {across[0], across[1], vz};
}

std::string Andrei::blast_knockback(const formats::Vec3& player, float player_yaw, const formats::Vec3& centre) {
    const float dx = player[0] - centre[0], dy = player[1] - centre[1];
    int side = 0;
    if (std::hypot(dx, dy) >= 1e-7f) {
        float a = std::fmod(player_yaw - std::atan2(dy, dx) * kDegrees, 360.0f);
        if (a < 0.0f) {
            a += 360.0f;
        }
        side = a > 316.0f || a <= 45.0f ? 2 : a <= 135.0f ? 3 : a <= 225.0f ? 0 : 1;
    }
    return side == 1   ? "ACT_KNOCKBACK_BIGUPPERCUTLEFT"
           : side == 3 ? "ACT_KNOCKBACK_BIGUPPERCUTRIGHT"
                       : "ACT_KNOCKBACK_BIGUPPERCUT";
}

bool Andrei::faced(const formats::Vec3& player, float player_yaw, const formats::Vec3& self) {
    const float d = distance(self, player);
    if (d <= 1e-4f) {
        return true;
    }
    const float a = player_yaw / kDegrees;
    return (std::cos(a) * (self[0] - player[0]) + std::sin(a) * (self[1] - player[1])) / d > kFacedCos;
}

// --- The fight ------------------------------------------------------------------

void Andrei::reset() {
    looked_ = false;
    beasts_.clear();
    bottoms_.clear();
    tops_.clear();
    arches_.clear();
    hides_.clear();
    dives_.clear();
    no_jumps_.clear();
    effects_.clear();
    log_.clear();
}

void Andrei::find(sim::World& world) {
    looked_ = true;
    const sim::Player* player = world.player();
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        if (formats::iequals(e->classname(), "npc_VSabbatLeader")) {
            const auto* npc = dynamic_cast<const sim::Npc*>(e);
            if (npc && npc->transform_double()) {
                continue;
            }
            Beast b;
            b.id = id;
            // NPCInit's records: his health lost, the player's (0x103a6d40).
            b.health_mark = damage_of(world, id);
            b.player_mark = player ? player_damage(*player) : 0.0f;
            beasts_.push_back(std::move(b));
            continue;
        }
        const std::string_view type = e->value("hinttype");
        if (type.empty()) {
            continue;
        }
        switch (std::atoi(std::string(type).c_str())) {
        case 16000: bottoms_.push_back(e->origin()); break;
        case 16001: tops_.push_back(e->origin()); break;
        case 16002: arches_.push_back(e->origin()); break;
        case 16003: hides_.push_back(e->origin()); break;
        case 16004: {
            // The node's facing: its "angles" yaw (CAI_Hint's SetAbsAngles).
            float pitch = 0, yaw = 0, roll = 0;
            const std::string angles(e->value("angles"));
            std::sscanf(angles.c_str(), "%f %f %f", &pitch, &yaw, &roll);
            no_jumps_.push_back({e->origin(), yaw});
            break;
        }
        case 16005: dives_.push_back(e->origin()); break;
        default: break;
        }
    }
}

Andrei::Beast* Andrei::beast(sim::EntityId id) {
    for (Beast& b : beasts_) {
        if (b.id == id) {
            return &b;
        }
    }
    return nullptr;
}

bool Andrei::busy(sim::EntityId id) const {
    for (const Beast& b : beasts_) {
        if (b.id == id) {
            return b.sched != Sched::None;
        }
    }
    return false;
}

bool Andrei::charging(sim::EntityId id) const {
    for (const Beast& b : beasts_) {
        if (b.id == id) {
            return b.charging;
        }
    }
    return false;
}

Andrei::Sched Andrei::schedule(sim::EntityId id) const {
    for (const Beast& b : beasts_) {
        if (b.id == id) {
            return b.sched;
        }
    }
    return Sched::None;
}

void Andrei::landed(sim::EntityId attacker) {
    if (Beast* b = beast(attacker)) {
        b->roar_count = std::max(b->roar_count - 1, 0);
    }
}

void Andrei::say(const sim::World& world, const Beast& b, std::string_view what) {
    const sim::Entity* e = world.entity(b.id);
    const std::string name = e && !e->targetname().empty() ? std::string(e->targetname()) : std::string("Andrei");
    log_.push_back(name + " " + std::string(what));
}

void Andrei::voice(sim::World& world, Beast& b, std::string_view file) {
    // His tasks' sounds: one at a time on his voice channel (CHAN_VOICE),
    // each cutting the last; volume 1, attenuation 0.8 (75 dB), pitch 100.
    sim::Sound s;
    s.path = std::string(kSounds) + std::string(file);
    s.source = b.id;
    s.soundlevel = 75;
    const sim::SoundId id = world.say(b.id, std::move(s));
    if (file == "ambient_run.wav") {
        b.ambient_sound = id;
    }
}

void Andrei::stop_ambient(sim::World& world, Beast& b) {
    // STOP_FOOTSTEP_SOUND: StopSound of ambient_run on his voice channel, if
    // that is what it plays.
    if (b.ambient_sound != 0 && world.voice(b.id) == b.ambient_sound) {
        world.stop_sound(b.ambient_sound);
    }
    b.ambient_sound = 0;
}

std::optional<formats::Vec3> Andrei::nearest(const std::vector<formats::Vec3>& nodes, const formats::Vec3& at) const {
    // FindHint, nearest (flag 2): the least distance (3D) within 5000 units;
    // of equals the later.
    std::optional<formats::Vec3> best;
    float best_d = kHintSearch * kHintSearch;
    for (const formats::Vec3& n : nodes) {
        const float dx = n[0] - at[0], dy = n[1] - at[1], dz = n[2] - at[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < kHintSearch * kHintSearch && d <= best_d) {
            best_d = d;
            best = n;
        }
    }
    return best;
}

bool Andrei::time_to_jump(sim::World& world, const Beast& b, const sim::Player& player, float time) const {
    // CheckForJumpCondition (0x103a9d90): 8 s since his last attack began,
    // or a fifteenth more of his health lost since the last record, or the
    // player 2 more points hurt.
    return time - b.last_attack > kJumpTimer || damage_of(world, b.id) - b.health_mark >= kJumpHealth ||
           player_damage(player) - b.player_mark >= kJumpPlayerDamage;
}

void Andrei::mark(sim::World& world, Beast& b, const sim::Player& player, float time) {
    // A landing, the end of a dive out: the timer and both records anew.
    b.last_attack = time;
    b.health_mark = damage_of(world, b.id);
    b.player_mark = player_damage(player);
}

bool Andrei::player_reachable(sim::World& world, NpcCombat& combat, const Beast& b, const sim::Player& player) const {
    const sim::Entity* e = world.entity(b.id);
    const NavGraph* graph = combat.graph();
    if (!e || !graph) {
        return true;
    }
    const formats::Vec3 at = e->position();
    return NavGraph::clear(world, b.id, at, player.feet()) || !graph->path(world, b.id, at, player.feet()).empty();
}

void Andrei::activate(sim::World& world, NpcActions& actions, NpcCombat& combat, Beast& b, float time) {
    // SET_AS_MONSTER (0x103c5dac and Andrei's 0x14e case): the beast,
    // activated, his attack timer set; then ACT_IDLE for 0.1 s and
    // SCHED_VSABBATLEADER_RUN_TO_TOP.
    b.activated = true;
    b.transforming = false;
    b.last_attack = time;
    combat.refit(world, b.id);
    if (!b.moves_read) {
        b.moves = MeleeMoves::load(files_, std::string(kBeastModel), "");
        b.moves_read = true;
    }
    combat.provoke(world, b.id);
    b.sched = Sched::Transform;
    b.step = 1;
    b.until = time + kIdle;
    actions.loop(world, b.id, "ACT_IDLE", time);
    say(world, b, "is the beast");
}

void Andrei::wade(sim::World& world, Beast& b, float time) {
    // UpdateBloodSplash (0x103aa960), each think but in a dive: in the pool,
    // a splash every quarter second, a big one as he steps in.
    if (b.diving) {
        return;
    }
    const sim::Entity* e = world.entity(b.id);
    if (!e || e->hidden()) {
        return;
    }
    const formats::Vec3 at = e->position();
    const bool wading = in_water(world, {at[0], at[1], at[2] + 1.0f}, b.id);
    if (wading && (!b.was_wading || b.last_splash + kSplashEvery < time)) {
        const formats::Vec3 surface{at[0], at[1], water_surface(world, at, at[2] + 1024.0f, b.id)};
        effects_.push_back({"bloodsplash_emitter", surface, 2.0f});
        if (!b.was_wading) {
            effects_.push_back({"bloodbigsplash_emitter", surface, 2.0f});
        }
        b.last_splash = time;
    }
    b.was_wading = wading;
}

bool Andrei::choose(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                    sim::EntityId id, float time, std::mt19937& rng) {
    Beast* b = beast(id);
    if (!b || !b->activated || b->sched != Sched::None || !alive(world, id)) {
        return false;
    }
    return select(world, actions, combat, player, *b, time, rng, b->unreachable);
}

bool Andrei::select(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                    float time, std::mt19937& rng, bool unreachable) {
    sim::Entity* e = world.entity(b.id);
    if (!e) {
        return false;
    }
    // CheckStuck (0x103ab580): in the player, he is put beside them. (His
    // own heights are the player's: the original's slip, kept.)
    {
        const formats::Vec3 p = player.feet(), pmin = player.mins(), pmax = player.maxs();
        const sim::NpcHull hull = sim::npc_hull(*e);
        const formats::Vec3 s = e->position();
        const float rp = 0.5f * std::hypot(pmax[0] - pmin[0], pmax[1] - pmin[1]);
        const float rs = 0.5f * std::hypot(hull.maxs[0] - hull.mins[0], hull.maxs[1] - hull.mins[1]);
        const float ptop = p[2] + pmax[2], pbot = p[2] + pmin[2];
        const float stop = s[2] + pmax[2], sbot = s[2] + pmin[2];
        const formats::Vec3 pc{p[0] + 0.5f * (pmin[0] + pmax[0]), p[1] + 0.5f * (pmin[1] + pmax[1]),
                               p[2] + 0.5f * (pmin[2] + pmax[2])};
        const formats::Vec3 sc{s[0] + 0.5f * (hull.mins[0] + hull.maxs[0]), s[1] + 0.5f * (hull.mins[1] + hull.maxs[1]),
                               s[2]};
        float dx = sc[0] - pc[0], dy = sc[1] - pc[1];
        const float len = std::hypot(dx, dy);
        if (!(ptop < sbot) && !(pbot > stop) && len < rs + rp) {
            if (len < 1e-6f) {
                dx = 1.0f;
                dy = 0.0f;
            } else {
                dx /= len;
                dy /= len;
            }
            const float k = rs + rp + kStuckPush;
            e->place(world, {pc[0] + dx * k, pc[1] + dy * k, std::max(pc[2] + 5.0f, sbot)}, e->yaw());
            if (auto* npc = dynamic_cast<sim::Npc*>(e)) {
                npc->land(world);
            }
            say(world, b, "steps out of the player");
        }
    }
    // SelectSchedule (0x103a70c0): the roar after every third blow landed.
    if (b.roar_count <= 0) {
        b.roar_count = kRoarHits;
        begin(world, actions, combat, player, b, Sched::Roar, time, rng);
        return true;
    }
    if (!b.activated) {
        return false;
    }
    // COND_VSABBATLEADER_TIME_TO_JUMP: out of the melee. After a charge, a
    // dive or the run to the bottom, half and half; else a third each,
    // the charge the third.
    if (time_to_jump(world, b, player, time)) {
        Sched s = Sched::None;
        if (b.nova) {
            s = std::uniform_int_distribution<int>(0, 1)(rng) != 0 ? Sched::RunToBottom : Sched::DiveIn;
        } else {
            const int r = std::uniform_int_distribution<int>(0, 2)(rng);
            s = r == 0 ? Sched::DiveIn : r == 1 ? Sched::RunToBottom : Sched::Charge;
        }
        begin(world, actions, combat, player, b, s, time, rng);
        return true;
    }
    // His melee choice (SelectScheduleMeleeCombat, 0x103aa060): a player he
    // has no way to (COND_ENEMY_UNREACHABLE), the run to the bottom.
    if (unreachable) {
        begin(world, actions, combat, player, b, Sched::RunToBottom, time, rng);
        return true;
    }
    return false;
}

void Andrei::begin(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                   Sched s, float time, std::mt19937& rng) {
    sim::Entity* e = world.entity(b.id);
    if (!e) {
        return;
    }
    if (b.sched == Sched::None) {
        combat.interrupt(b.id); // The melee's swing under way, if any, ends.
    }
    // StartTask's prologue: the hands' glow ends with any task but the charge's own.
    if (s != Sched::Charge) {
        b.charging = false;
    }
    b.fighter.stop();
    b.sched = s;
    b.step = 0;
    b.sched_start = time;
    b.walk = {};
    b.last_move = time;
    b.last_at = e->position();
    say(world, b, std::string("starts ") + sched_name(s));
    const formats::Vec3 at = e->position();
    switch (s) {
    case Sched::None:
    case Sched::Transform:
        return;
    case Sched::Idle:
        actions.loop(world, b.id, "ACT_IDLE", time);
        b.until = time + kIdle;
        b.damage_seen = damage_of(world, b.id);
        return;
    case Sched::RunToBottom:
    case Sched::RunToBottomRandom:
    case Sched::RunToArch:
    case Sched::RunToHide:
    case Sched::RunToTop: {
        // FIND_*: the nearest node of the kind (the bottom's at random).
        std::optional<formats::Vec3> node;
        if (s == Sched::RunToBottomRandom) {
            if (!bottoms_.empty()) {
                node = bottoms_[std::uniform_int_distribution<std::size_t>(0, bottoms_.size() - 1)(rng)];
            }
        } else {
            const auto& nodes = s == Sched::RunToBottom ? bottoms_
                                : s == Sched::RunToArch ? arches_
                                : s == Sched::RunToHide ? hides_
                                                        : tops_;
            node = nearest(nodes, at);
        }
        if (!node) {
            fail(world, actions, combat, player, b, false, time, rng); // No hint node.
            return;
        }
        b.hint = node;
        // GET_PATH_TO_HINTNODE: no way there, no route.
        const NavGraph* graph = combat.graph();
        if (!NavGraph::clear(world, b.id, at, *node) && (!graph || graph->path(world, b.id, at, *node).empty())) {
            fail(world, actions, combat, player, b, true, time, rng);
            return;
        }
        if (s == Sched::RunToArch) {
            voice(world, b, "ambient_run.wav"); // PLAY_FOOTSTEP_SOUND.
        }
        b.damage_seen = damage_of(world, b.id);
        return;
    }
    case Sched::JumpUp: {
        const auto node = nearest(tops_, at);
        if (!node) {
            fail(world, actions, combat, player, b, false, time, rng);
            return;
        }
        b.hint = node;
        return; // FACE_HINTNODE first.
    }
    case Sched::JumpDown:
        return; // FACE_PLAYER first.
    case Sched::Teleport:
        // ACT_IDLE; TELEPORT_OUT: with no hint, a failure; else gone at once
        // (no animation), still solid with a small hull (here: gone).
        actions.loop(world, b.id, "ACT_IDLE", time);
        if (!b.hint) {
            fail(world, actions, combat, player, b, false, time, rng);
            return;
        }
        world.fire_input(b.id, "ScriptHide", "", b.id, b.id);
        b.until = time + kTeleportWait + std::uniform_real_distribution<float>(0.0f, kTeleportWait)(rng);
        say(world, b, "vanishes");
        return;
    case Sched::DiveIn: {
        // FIND_DIVE: none, no target.
        const auto i = dive_in_point(dives_, at, player.feet(), player.facing());
        if (!i) {
            fail(world, actions, combat, player, b, false, time, rng);
            return;
        }
        b.hint = dives_[*i];
        return; // FACE_HINTNODE first.
    }
    case Sched::Roar:
        // ROAR: roar_1 and ACT_ANDREI_ROAR, turning to the player meanwhile.
        voice(world, b, "roar_1.wav");
        actions.play(world, b.id, {"ACT_ANDREI_ROAR"}, time, 1.0f);
        if (const auto info = actions.sequence(world, b.id, "ACT_ANDREI_ROAR")) {
            b.until = time + info->duration;
        } else {
            b.until = time;
        }
        say(world, b, "roars");
        return;
    case Sched::Charge:
        // CHARGE_INTO: the hands glow; ACT_ANDREI_CHARGE_INTO.
        b.nova = true;
        b.charging = true;
        actions.play(world, b.id, {"ACT_ANDREI_CHARGE_INTO"}, time, 1.0f);
        if (const auto info = actions.sequence(world, b.id, "ACT_ANDREI_CHARGE_INTO")) {
            b.until = time + info->duration;
        } else {
            b.until = time;
        }
        say(world, b, "gathers his power");
        return;
    }
}

void Andrei::fail(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                  bool route, float time, std::mt19937& rng) {
    // TaskFail (0x103a9400): a failure of the no-route family counts; from
    // the sixth since the last jump or dive set up, every failure (of any
    // kind) is a jump instead, down and up in turn. Else the schedule's
    // fail schedule.
    if (route) {
        ++b.route_failures;
    }
    say(world, b, std::string("fails ") + sched_name(b.sched) + (route ? " (no route)" : ""));
    if (b.route_failures >= kRouteFailures) {
        b.failure_type = !b.failure_type;
        begin(world, actions, combat, player, b, b.failure_type ? Sched::JumpDown : Sched::JumpUp, time, rng);
        return;
    }
    Sched next = Sched::None;
    switch (b.sched) {
    case Sched::RunToBottom:
    case Sched::RunToBottomRandom: next = Sched::RunToArch; break;
    case Sched::RunToArch: next = Sched::RunToHide; break;
    case Sched::RunToHide: next = Sched::RunToTop; break;
    case Sched::RunToTop: next = Sched::RunToBottomRandom; break;
    case Sched::JumpUp: next = Sched::RunToBottomRandom; break;
    case Sched::JumpDown: next = Sched::RunToHide; break;
    case Sched::Teleport: next = Sched::RunToTop; break;
    case Sched::DiveIn: next = Sched::RunToBottomRandom; break;
    case Sched::Roar: next = Sched::RunToBottomRandom; break;
    case Sched::Charge: next = Sched::RunToBottomRandom; break;
    default: break;
    }
    if (next == Sched::None) {
        b.sched = Sched::None;
        actions.stop(world, b.id);
        return;
    }
    begin(world, actions, combat, player, b, next, time, rng);
}

void Andrei::finish(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                    float time, std::mt19937& rng) {
    // TASK_SET_SCHEDULE: the next the schedule names; with none, his choice
    // at once where he stands, and the melee's if he makes none.
    Sched next = Sched::None;
    switch (b.sched) {
    case Sched::Transform: next = Sched::RunToTop; break;
    case Sched::RunToBottom:
    case Sched::RunToBottomRandom: next = Sched::JumpUp; break;
    case Sched::RunToArch: next = Sched::RunToHide; break;
    case Sched::RunToHide: next = Sched::Teleport; break;
    case Sched::RunToTop: next = Sched::JumpDown; break;
    case Sched::JumpUp: next = Sched::RunToArch; break;
    case Sched::JumpDown: next = Sched::Idle; break;
    case Sched::Teleport: next = Sched::RunToTop; break;
    case Sched::DiveIn: next = Sched::Idle; break;
    default: break;
    }
    if (next != Sched::None) {
        begin(world, actions, combat, player, b, next, time, rng);
        return;
    }
    b.sched = Sched::None;
    b.charging = false;
    if (!select(world, actions, combat, player, b, time, rng, false)) {
        actions.stop(world, b.id);
    }
}

bool Andrei::fly(sim::World& world, Beast& b, const sim::Player& player, float time, float dt) {
    sim::Entity& e = *world.entity(b.id);
    const float g = b.flight_gravity;
    const formats::Vec3 at = e.position();
    float s = time - b.flight_start;
    // The leap down homes in on the player while they do not face him
    // (TASK_JUMP's SetJumpVelocityTowardPlayer, 0x103aad40): its rest aimed
    // anew at 25 units short of them, as fast up as it is now.
    if (b.track && time >= b.next_aim && !faced(player.feet(), player.facing(), at)) {
        b.next_aim = time + kThink;
        const float vz = b.flight_v[2] - g * s;
        const auto across = across_velocity(at, jump_target(at, player.feet()), vz, g);
        b.flight_from = at;
        b.flight_v = {across[0], across[1], vz};
        b.flight_start = time;
        s = 0.0f;
    }
    const formats::Vec3 next{b.flight_from[0] + b.flight_v[0] * s, b.flight_from[1] + b.flight_v[1] * s,
                             b.flight_from[2] + b.flight_v[2] * s - 0.5f * g * s * s};
    const float vz = b.flight_v[2] - g * s;
    // He faces the way he flies (TASK_JUMP: SetIdealYawAndUpdate(VecToYaw(vel))).
    if (std::hypot(b.flight_v[0], b.flight_v[1]) > 1.0f) {
        npc_turn_to(world, e, std::atan2(b.flight_v[1], b.flight_v[0]) * kDegrees, dt);
    }
    const sim::NpcHull hull = sim::npc_hull(e);
    const sim::Trace t = world.trace(at, next, hull.mins, hull.maxs, kFlightMask, b.id);
    if (t.start_solid) {
        e.place(world, next, e.yaw());
        return false;
    }
    if (t.fraction < 1.0f) {
        if (vz <= 0.0f && t.normal[2] > 0.7f) {
            e.place(world, t.end, e.yaw()); // Down on a floor: landed.
            return true;
        }
        // A wall (or a ceiling): no further across, and no higher.
        b.flight_from = t.end;
        b.flight_v = {0.0f, 0.0f, t.normal[2] < -0.7f ? std::min(vz, 0.0f) : vz};
        b.flight_start = time;
        e.place(world, t.end, e.yaw());
        return false;
    }
    e.place(world, next, e.yaw());
    // OpenBL's: a flight that never comes down ends where it is.
    return time - b.sched_start > 6.0f;
}

void Andrei::strike(sim::World& world, Beast& b, const sim::Player& player, float time, std::vector<NpcBlow>& blows) {
    sim::Entity& e = *world.entity(b.id);
    if (!b.fighter.current()) {
        return;
    }
    const formats::Vec3 p = player.feet();
    const formats::Vec3 lo{p[0] + player.mins()[0], p[1] + player.mins()[1], p[2] + player.mins()[2]};
    const formats::Vec3 hi{p[0] + player.maxs()[0], p[1] + player.maxs()[1], p[2] + player.maxs()[2]};
    for (const MeleeStrike& s : b.fighter.update(b.moves, time, e.position(), e.yaw())) {
        if (!player.dead() && !b.fighter.struck(s, player.id()) && strike_meets_box(s, lo, hi)) {
            b.fighter.mark_struck(s, player.id());
            blows.push_back({b.id, b.fighter.current(), s.hit});
        }
    }
}

std::vector<NpcBlow> Andrei::update(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player,
                                    float time, float dt, std::mt19937& rng) {
    if (!looked_) {
        find(world);
    }
    std::vector<NpcBlow> blows;
    for (Beast& b : beasts_) {
        sim::Entity* e = world.entity(b.id);
        if (!alive(world, b.id)) {
            if (b.sched != Sched::None) {
                b.sched = Sched::None;
                b.charging = false;
                b.fighter.stop();
            }
            continue;
        }
        if (!b.activated) {
            const auto* npc = dynamic_cast<const sim::Npc*>(e);
            if (npc && npc->transform_start() >= 0) {
                b.transforming = true; // TRANSFORM_TO_BEAST: the change (sim::Npc runs it).
                continue;
            }
            if (!b.transforming && !formats::iequals(formats::normalize_game_path(e->value("model")), kBeastModel)) {
                continue;
            }
            activate(world, actions, combat, b, time);
        }
        if (time >= b.next_think) {
            b.next_think = time + kThink;
            wade(world, b, time);
        }
        // His melee swings: AttackSound (exert_heavy_1 to 3 on his body's
        // channel) as each begins, and the jump's timer from then
        // (m_flLastAttackTime, stamped as an ordinary swing starts).
        const float swung = combat.last_attack(b.id);
        if (swung != b.combat_attack) {
            b.combat_attack = swung;
            if (swung > -1e8f) {
                b.last_attack = swung;
                const int n = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
                world.play_sound(b.id, std::string(kSounds) + "exert_heavy_" + std::to_string(n) + ".wav", 1.0f, 75);
            }
        }
        if (b.sched != Sched::None) {
            run(world, actions, combat, player, b, time, dt, rng, blows);
            continue;
        }
        // The melee has him; he hates the player for good (SelectIdealState).
        if (!combat.fighting(b.id)) {
            combat.provoke(world, b.id);
        }
        // A player he has no way to (COND_ENEMY_UNREACHABLE): his melee
        // choice's run to the bottom, at the next look, since the melee's
        // own schedules do not end while he cannot reach them. Out of the
        // melee (hunting, where no schedule of its ends), his own choice at
        // each look too.
        if (time >= b.next_reach_look) {
            b.next_reach_look = time + kUnreachableLook;
            b.unreachable = !player_reachable(world, combat, b, player);
            if (b.unreachable || combat.brawl(b.id) == NpcCombat::Brawl::None) {
                select(world, actions, combat, player, b, time, rng, b.unreachable);
            }
        }
    }
    return blows;
}

void Andrei::run(sim::World& world, NpcActions& actions, NpcCombat& combat, const sim::Player& player, Beast& b,
                 float time, float dt, std::mt19937& rng, std::vector<NpcBlow>& blows) {
    sim::Entity& e = *world.entity(b.id);
    const formats::Vec3 at = e.position();
    const formats::Vec3 feet = player.feet();
    const auto seconds_of = [&](std::string_view activity, float fallback) {
        const auto info = actions.sequence(world, b.id, activity);
        return info && info->duration > 0 ? info->duration : fallback;
    };
    const auto start_flight = [&](const formats::Vec3& v, float gravity) {
        b.flight_from = at;
        b.flight_v = v;
        b.flight_start = time;
        b.flight_gravity = gravity;
        b.next_aim = time;
    };
    // The interrupts of IDLE and the runs to the bottom: damage (COND_LIGHT_DAMAGE, _HEAVY_DAMAGE).
    const auto hurt = [&] {
        const float d = damage_of(world, b.id);
        const bool more = d > b.damage_seen;
        b.damage_seen = d;
        return more;
    };
    switch (b.sched) {
    case Sched::None:
        return;
    case Sched::Transform:
        if (time >= b.until) {
            finish(world, actions, combat, player, b, time, rng);
        }
        return;
    case Sched::Idle:
        if (hurt() || time >= b.until) {
            finish(world, actions, combat, player, b, time, rng);
        }
        return;
    case Sched::RunToBottom:
    case Sched::RunToBottomRandom:
    case Sched::RunToArch:
    case Sched::RunToHide:
    case Sched::RunToTop: {
        if ((b.sched == Sched::RunToBottom || b.sched == Sched::RunToBottomRandom) && hurt()) {
            b.sched = Sched::None; // Interrupted: he chooses anew.
            finish(world, actions, combat, player, b, time, rng);
            return;
        }
        // RUN_PATH, WAIT_FOR_MOVEMENT: ACT_RUN by the graph's way.
        const auto there = npc_walk_to(world, actions, combat.graph(), e, b.walk, *b.hint, "ACT_RUN", kNodeReach, time, dt);
        if (!there) {
            fail(world, actions, combat, player, b, true, time, rng);
            return;
        }
        if (*there) {
            actions.stop(world, b.id);
            if (b.sched == Sched::RunToTop) {
                stop_ambient(world, b); // STOP_FOOTSTEP_SOUND.
            }
            finish(world, actions, combat, player, b, time, rng);
            return;
        }
        // Getting nowhere: blocked.
        if (flat(at, b.last_at) > 4.0f) {
            b.last_at = at;
            b.last_move = time;
        } else if (time - b.last_move > kStuck) {
            fail(world, actions, combat, player, b, true, time, rng);
        }
        return;
    }
    case Sched::JumpUp:
        switch (b.step) {
        case 0: // FACE_HINTNODE.
            actions.loop(world, b.id, "ACT_IDLE", time);
            if (npc_turn_to(world, e, yaw_to(at, *b.hint), dt)) {
                actions.play(world, b.id, {"ACT_PRE_JUMP"}, time, 1.0f, false);
                b.until = time + seconds_of("ACT_PRE_JUMP", 0.37f);
                b.step = 1;
            }
            return;
        case 1: // PRE_JUMP, jump_retreat as it ends; SETUP_JUMP_UP; TASK_JUMP.
            if (time < b.until) {
                return;
            }
            voice(world, b, "jump_retreat.wav");
            b.nova = false;
            b.route_failures = 0;
            b.track = false;
            b.diving = false;
            start_flight(jump_velocity(at, *b.hint, kJumpUpApex, kGravity), kGravity);
            actions.loop(world, b.id, "ACT_LEAP", time);
            say(world, b, "leaps up to the walkway");
            b.step = 2;
            return;
        case 2:
            if (fly(world, b, player, time, dt)) {
                mark(world, b, player, time);
                actions.play(world, b.id, {"ACT_LAND"}, time, 1.0f, false);
                b.until = time + seconds_of("ACT_LAND", 0.23f);
                b.step = 3;
            }
            return;
        default: // TASK_LAND.
            if (time >= b.until) {
                finish(world, actions, combat, player, b, time, rng);
            }
            return;
        }
    case Sched::JumpDown:
        switch (b.step) {
        case 0: // FACE_PLAYER, then SETUP_JUMP_DOWN.
            actions.loop(world, b.id, "ACT_IDLE", time);
            if (!npc_turn_to(world, e, yaw_to(at, feet), dt)) {
                return;
            }
            b.route_failures = 0;
            if (player.dead() || in_no_jump_zone(no_jumps_, at, feet)) {
                fail(world, actions, combat, player, b, false, time, rng); // No target.
                return;
            }
            start_flight(jump_velocity(at, jump_target(at, feet), kJumpDownApex, kGravity), kGravity);
            voice(world, b, "leap_down_attack_1.wav");
            b.track = true;
            b.diving = false;
            actions.loop(world, b.id, "ACT_LEAP", time);
            say(world, b, "leaps at the player");
            b.step = 2;
            return;
        case 2:
            if (fly(world, b, player, time, dt)) {
                mark(world, b, player, time);
                // LAND_HARD: andrei_LandingAttack, its strikes; he turns to
                // the player and slides at them.
                actions.play(world, b.id, {"ACT_LAND_HARD"}, time, 1.0f, true);
                b.until = time + seconds_of("ACT_LAND_HARD", 0.53f);
                if (const MeleeAttack* a = b.moves.find("andrei_LandingAttack")) {
                    b.fighter.start(*a, time);
                }
                b.step = 3;
            }
            return;
        default:
            if (b.track) {
                turn(world, e, yaw_to(at, feet), kStrikeTurn, dt);
                const float dx = feet[0] - at[0], dy = feet[1] - at[1], dz = feet[2] - at[2];
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d > 1e-4f) {
                    npc_step(world, e, dx / d * kLandingSlide * dt, dy / d * kLandingSlide * dt);
                }
            }
            strike(world, b, player, time, blows);
            if (time >= b.until) {
                b.fighter.stop();
                finish(world, actions, combat, player, b, time, rng);
            }
            return;
        }
    case Sched::Teleport:
        switch (b.step) {
        case 0: { // The wait gone; SELECT_TELEPORT_ARCH; TELEPORT_IN.
            if (time < b.until) {
                return;
            }
            const auto i = teleport_arch(arches_, feet, player.facing());
            if (!i) {
                fail(world, actions, combat, player, b, false, time, rng);
                return;
            }
            // There, facing as he did, back in sight.
            e.place(world, arches_[*i], e.yaw());
            if (auto* npc = dynamic_cast<sim::Npc*>(&e)) {
                npc->land(world);
            }
            world.fire_input(b.id, "ScriptUnhide", "", b.id, b.id);
            actions.loop(world, b.id, "ACT_IDLE", time);
            b.until = time + kTeleportIdle;
            say(world, b, "appears behind the player");
            b.step = 1;
            return;
        }
        default:
            if (time >= b.until) {
                finish(world, actions, combat, player, b, time, rng);
            }
            return;
        }
    case Sched::DiveIn:
        switch (b.step) {
        case 0: { // FACE_HINTNODE; GET_PATH_TO_HINTNODE; DIVE_IN.
            actions.loop(world, b.id, "ACT_IDLE", time);
            if (!npc_turn_to(world, e, yaw_to(at, *b.hint), dt)) {
                return;
            }
            const NavGraph* graph = combat.graph();
            if (!NavGraph::clear(world, b.id, at, *b.hint) && (!graph || graph->path(world, b.id, at, *b.hint).empty())) {
                fail(world, actions, combat, player, b, true, time, rng);
                return;
            }
            // A low leap at a tenth of the gravity, 1.1 s across to the node.
            b.nova = false;
            b.route_failures = 0;
            b.track = false;
            b.diving = true;
            b.splashed = false;
            const float g = kGravity * kDiveGravity;
            start_flight({((*b.hint)[0] - at[0]) / kDiveFlight, ((*b.hint)[1] - at[1]) / kDiveFlight,
                          0.5f * g * kDiveFlight},
                         g);
            actions.play(world, b.id, {"ACT_ANDREI_DIVE_IN"}, time, 1.0f, false);
            b.phase_start = time;
            b.phase_length = seconds_of("ACT_ANDREI_DIVE_IN", 2.03f);
            b.until = time + b.phase_length;
            say(world, b, "dives into the blood");
            b.step = 1;
            return;
        }
        case 1: {
            if (b.flight_gravity > 0.0f && fly(world, b, player, time, dt)) {
                b.flight_gravity = 0.0f; // Down: he stays there.
            }
            if ((time - b.phase_start) / std::max(b.phase_length, 1e-3f) >= kDiveSplash && !b.splashed) {
                // At his place, at the node's height: the splashes.
                b.splashed = true;
                const formats::Vec3 p = e.position();
                effects_.push_back({"bloodsplash_emitter", {p[0], p[1], (*b.hint)[2]}, 2.0f});
                effects_.push_back({"andrei_splash_huge-emitter", {p[0], p[1], (*b.hint)[2]}, 3.0f});
                voice(world, b, "dive_in_splash.wav");
            }
            if (time >= b.until) {
                world.fire_input(b.id, "ScriptHide", "", b.id, b.id);
                b.until = time + kDiveWait;
                b.step = 2;
            }
            return;
        }
        case 2: { // WAIT; SELECT_DIVE_OUT; DIVE_OUT_WARNING.
            if (time < b.until) {
                return;
            }
            // *OpenBL's:* with no node to come out at (the player within 40
            // units of every one) the original reads a null hint and fails;
            // he comes out where he went in.
            if (const auto i = dive_out_point(dives_, feet, player.facing())) {
                b.hint = dives_[*i];
            }
            e.place(world, *b.hint, e.yaw());
            if (auto* npc = dynamic_cast<sim::Npc*>(&e)) {
                npc->land(world);
            }
            b.diving = false;
            voice(world, b, "splash_warning.wav");
            b.until = time + kDiveWarning;
            b.step = 3;
            return;
        }
        case 3: { // DIVE_OUT: back in sight, at the player.
            if (!(time > b.until)) {
                return;
            }
            world.fire_input(b.id, "ScriptUnhide", "", b.id, b.id);
            b.diving = false;
            // He turns to where the player is as he comes out (the ideal
            // yaw set once: a think's turn at 500 degrees a second, then on
            // at his own speed).
            const formats::Vec3 p = e.position();
            b.face_at = feet;
            turn(world, e, yaw_to(p, feet), kStrikeTurn, kThink);
            voice(world, b, "dive_out_splash.wav");
            effects_.push_back({"andrei_splash_dive_out-emitter", {p[0], p[1], (*b.hint)[2]}, 3.0f});
            actions.play(world, b.id, {"ACT_ANDREI_DIVE_OUT"}, time, 1.0f, true);
            b.until = time + seconds_of("ACT_ANDREI_DIVE_OUT", 1.03f);
            if (const MeleeAttack* a = b.moves.find("JumpFromBlood_Attack")) {
                b.fighter.start(*a, time);
            }
            say(world, b, "bursts out of the blood");
            b.step = 4;
            return;
        }
        default:
            npc_turn_to(world, e, yaw_to(at, b.face_at), dt);
            strike(world, b, player, time, blows);
            if (time >= b.until) {
                b.fighter.stop();
                mark(world, b, player, time);
                finish(world, actions, combat, player, b, time, rng);
            }
            return;
        }
    case Sched::Roar:
        turn(world, e, yaw_to(at, feet), kRoarTurn, dt);
        if (time >= b.until) {
            finish(world, actions, combat, player, b, time, rng);
        }
        return;
    case Sched::Charge:
        switch (b.step) {
        case 0: // CHARGE_INTO over: CHARGE_IDLE.
            if (time < b.until) {
                return;
            }
            actions.loop(world, b.id, "ACT_ANDREI_CHARGE_IDLE", time);
            b.step = 1;
            [[fallthrough]];
        case 1: {
            // Until a second from the schedule's start (m_fTaskStartTime is
            // the last task the boss's StartTask ran: SET_FAIL_SCHEDULE), at
            // a think. Then CHARGE_RELEASE: the glow out, the blast.
            if (!(time - b.sched_start > kChargeHold)) {
                return;
            }
            b.charging = false;
            const formats::Vec3 centre{at[0], at[1], at[2] + kBlastHeight};
            effects_.push_back({"Andrei_blast_emitter", centre, 3.0f});
            if (!player.dead() && distance(feet, centre) <= kBlastRadius) {
                // SpecialMoveADamage dice, lethal, DMG_BLAST: no wall stops it.
                NpcBlow blow;
                blow.attacker = b.id;
                float dice = 17.0f;
                if (const sim::Rules* rules = world.rules()) {
                    const auto t = formats::resolve_char_template(rules->templates, e.value("stattemplate"));
                    const std::string_view v = formats::vdata_field(t.general, "SpecialMoveADamage");
                    if (!v.empty()) {
                        dice = static_cast<float>(std::atof(std::string(v).c_str()));
                    }
                }
                blow.blast = sim::DiceDamage{sim::DamageKind::Lethal, static_cast<int>(dice), sim::damage_bits::Blast};
                blow.knockback = blast_knockback(feet, player.facing(), centre);
                blows.push_back(std::move(blow));
                say(world, b, "releases his power: the blast catches the player");
            } else {
                say(world, b, "releases his power: the blast misses the player");
            }
            actions.play(world, b.id, {"ACT_ANDREI_CHARGE_RELEASE"}, time, 1.0f);
            b.until = time + seconds_of("ACT_ANDREI_CHARGE_RELEASE", 1.23f);
            b.last_attack = time;
            b.step = 2;
            return;
        }
        default:
            if (time >= b.until) {
                finish(world, actions, combat, player, b, time, rng);
            }
            return;
        }
    }
}

} // namespace openbl::game
