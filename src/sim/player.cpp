#include "openbl/sim/player.hpp"
#include "openbl/sim/disciplines.hpp"

#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace openbl::sim {
namespace {

// What the player's own traces pass: what they carry with the physics hand
// (Source lets the held object through its holder), or a moving brush that
// pinned them (World::push_characters).
EntityId carried(const World& world) {
    if (const Player* p = world.player(); p && p->passing_through() != kNoEntity) {
        return p->passing_through();
    }
    const auto& c = world.physics().carried();
    return c ? c->body : kNoEntity;
}

} // namespace

namespace {

using formats::Vec3;

float dot(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// Walkable ground: surfaces facing up at least this much (Source's 0.7).
constexpr float kFloorNormal = 0.7f;

formats::BspEntityPairs player_keyvalues() {
    return {{"classname", "player"}};
}

} // namespace

Player::Player(EntityId id, const Vec3& feet) : Entity(id, player_keyvalues()), feet_(feet) {}

namespace {

std::string vec_text(const Vec3& v) {
    char text[80];
    std::snprintf(text, sizeof(text), "%.9g %.9g %.9g", v[0], v[1], v[2]);
    return text;
}

Vec3 vec_of(std::string_view text) {
    Vec3 v{};
    std::sscanf(std::string(text).c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
    return v;
}

// Sneak mode (vampire.dll's Duck, 0x10126fd0): the seconds going down
// (0x1044a2bc) and standing up (0x10449198), and half the two hulls'
// difference in height, which the feet move by in the air.
constexpr float kTimeToDuck = 0.4f;
constexpr float kTimeToStand = 0.2f;
constexpr float kDuckLift = 18.0f;

// Source's SimpleSpline: the eyes' ease between the two heights.
float spline(float x) {
    return 3.0f * x * x - 2.0f * x * x * x;
}

} // namespace

void Player::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "feet", vec_text(feet_));
    formats::add_value(out, "velocity", vec_text(velocity_));
    formats::add_value(out, "on_ground", on_ground_ ? "1" : "0");
    formats::add_value(out, "crouched", crouched_ ? "1" : "0");
    if (ducking_) {
        formats::add_value(out, "stance_time", std::to_string(duck_time_));
    }
    formats::add_value(out, "unkillable", unkillable ? "1" : "0");
    // The cheats (only those on, so saves without them read the same).
    for (const auto& [name, on] : {std::pair{"god", god}, std::pair{"buddha", buddha},
                                   std::pair{"notarget", notarget}, std::pair{"noclip", noclip_}}) {
        if (on) {
            formats::add_value(out, name, "1");
        }
    }
    if (immobile) {
        formats::add_value(out, "immobile", "1"); // (m_bIsImmobilized is saved.)
    }
    if (character_) {
        character_->save_state(formats::add_block(out, "character"));
    }
}

void Player::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    feet_ = vec_of(formats::value_of(in, "feet"));
    velocity_ = vec_of(formats::value_of(in, "velocity"));
    on_ground_ = formats::value_of(in, "on_ground") == "1";
    crouched_ = formats::value_of(in, "crouched") == "1";
    ducking_ = !formats::value_of(in, "stance_time").empty();
    duck_time_ = ducking_ ? std::strtof(std::string(formats::value_of(in, "stance_time")).c_str(), nullptr) : 0.0f;
    duck_fraction_ = !ducking_   ? (crouched_ ? 1.0f : 0.0f)
                     : crouched_ ? spline(1.0f - std::min(duck_time_ / kTimeToStand, 1.0f))
                                 : spline(std::min(duck_time_ / kTimeToDuck, 1.0f));
    duck_held_ = false;
    unkillable = formats::value_of(in, "unkillable") == "1";
    god = formats::value_of(in, "god") == "1";
    buddha = formats::value_of(in, "buddha") == "1";
    notarget = formats::value_of(in, "notarget") == "1";
    noclip_ = formats::value_of(in, "noclip") == "1";
    immobile = formats::value_of(in, "immobile") == "1";
    if (const formats::KvNode* c = formats::block_of(in, "character"); c && character_) {
        character_->load_state(*c);
        // (Until 2026-12-29 a loaded player had a blank sheet's: it did not
        // burn as it died, and a mod's mortal soaked as a vampire.)
        character_->take_clan_flags();
    }
    // The form it is found in, without a change shown.
    wolf_known_ = false;
    wolf_morph_start_ = -1;
}

void Player::wolf_tick(World& world) {
    const Character* c = character();
    const bool want = c && c->fx("Fx_Model_Wolf") > 0;
    const double now = world.time();
    if (!wolf_known_) {
        wolf_known_ = true;
        wolf_ = wolf_body_ = wolf_want_ = want;
        return;
    }
    if (dead()) {
        // The body is the corpse, which keeps the form it died in (the
        // original's is a copy made at death, CreateCorpse): Protean
        // running out on the dead starts no change back.
        return;
    }
    const auto tell = [&](const char* output) {
        for (const EntityId e : world.player_events()) {
            world.entity(e)->fire_output(world, output, id());
        }
    };
    if (want != wolf_want_) {
        // Either way a change starts over from the body it has now: one
        // taken back half way changes the body into itself (the double
        // takes the model kept as m_szWolfBackupName, 0x101f919e).
        wolf_want_ = want;
        wolf_morph_start_ = now;
        wolf_ = true;
        tell("OnWolfMorphBegin");
    }
    if (wolf_morph_start_ >= 0 && now - wolf_morph_start_ > kWolfMorph) {
        wolf_morph_start_ = -1;
        wolf_body_ = wolf_want_;
        wolf_ = wolf_want_;
        tell("OnWolfMorphEnd");
    }
}

bool Player::teleport(World& world, const Vec3& feet) {
    feet_ = feet;
    velocity_ = {};
    bool room = false;
    const auto stands = [&](const Vec3& p) {
        if (!room && !world.trace(p, p, mins(), maxs(), contents::PlayerSolid, id(), carried(world)).start_solid) {
            feet_ = p;
            room = true;
        }
    };
    stands(feet);
    // Against a wall: a hair off it (Source's CheckStuck tries small steps
    // so; bp_hospital_1's start in Bloodlines Prelude II touches one).
    for (const float d : {0.125f, 1.0f}) {
        for (const auto& [x, y] : {std::pair{0.0f, -d}, {0.0f, d}, {-d, 0.0f}, {d, 0.0f}, {-d, -d}, {d, -d}, {-d, d}, {d, d}}) {
            stands({feet[0] + x, feet[1] + y, feet[2]});
        }
    }
    for (int lift = 1; lift <= 64 && !room; ++lift) {
        stands({feet[0], feet[1], feet[2] + static_cast<float>(lift)});
    }
    categorize(world);
    return room;
}

void Player::enter_grapple(World& world, const Vec3& feet) {
    feet_ = feet;
    velocity_ = {};
    categorize(world);
}

void Player::leave_grapple(World& world, const Vec3& stood, EntityId partner) {
    const auto fits = [&](const Vec3& p) {
        return !world.trace(p, p, mins(), maxs(), contents::PlayerSolid, id(), partner).start_solid;
    };
    // The original sweeps from the stand-in it left there (npc_VPlaceholder,
    // 0x10161d20), and puts the player back on its place if the height
    // changes on the way. OpenBL's: swept a step up, then set down, so that a
    // slope or a kerb between the two does not count for a wall.
    constexpr float kLift = 18.0f;
    const float lift = fits({stood[0], stood[1], stood[2] + kLift}) ? kLift : 0.0f;
    const Vec3 from{stood[0], stood[1], stood[2] + lift}, to{feet_[0], feet_[1], feet_[2] + lift};
    const Trace t = world.trace(from, to, mins(), maxs(), contents::PlayerSolid, id(), partner);
    const Trace down = world.trace(t.end, {t.end[0], t.end[1], t.end[2] - lift - kLift}, mins(), maxs(),
                                   contents::PlayerSolid, id(), partner);
    const Vec3 place = down.fraction < 1.0f ? down.end : Vec3{t.end[0], t.end[1], t.end[2] - lift};
    feet_ = !t.start_solid && !down.start_solid && fits(place) ? place : stood;
    velocity_ = {};
    categorize(world);
}

void Player::categorize(World& world) {
    const Trace t = world.trace(feet_, {feet_[0], feet_[1], feet_[2] - 2.0f}, mins(), maxs(), contents::PlayerSolid, id(), carried(world));
    on_ground_ = velocity_[2] <= 140.0f && t.fraction < 1 && t.normal[2] >= kFloorNormal;
    ground_texinfo_ = on_ground_ ? t.texinfo : -1;
    ground_entity_ = on_ground_ && t.entity >= 0 ? static_cast<EntityId>(t.entity) : kNoEntity;
}

void Player::categorize_moving(World& world) {
    // vampire.dll's CategorizePosition (0x101257b0): rising faster than
    // three quarters of BaseJumpVelocity (138.75), or at all on a ladder,
    // is off the ground.
    // Otherwise the hull is traced down from a little above the feet, by
    // the air state: on the ground or falling outside a jump (state None)
    // from 3 above to 9 below; rising in a jump from vz/25 above (at most
    // 12) to 1 below; else from 6 above to 2 below. Starting in something,
    // it is traced again from the feet. A floor (normal z 0.7 or more) is
    // the ground, and out of deep water the player is set down on it.
    check_water(world);
    if (velocity_[2] > 138.75f || (on_ladder_ && velocity_[2] > 0)) {
        on_ground_ = false;
        ground_texinfo_ = -1;
        ground_entity_ = kNoEntity;
        return;
    }
    float up = 3.0f, down = -9.0f;
    if (jumping_) {
        up = 6.0f;
        down = -2.0f;
        if (velocity_[2] > 50.0f) {
            up = std::min(velocity_[2] * 0.04f, 12.0f);
            down = -1.0f;
        }
    }
    const Vec3 below{feet_[0], feet_[1], feet_[2] + down};
    Trace t = world.trace({feet_[0], feet_[1], feet_[2] + up}, below, mins(), maxs(), contents::PlayerSolid, id(), carried(world));
    if (t.start_solid) {
        t = world.trace(feet_, below, mins(), maxs(), contents::PlayerSolid, id(), carried(world));
    }
    on_ground_ = t.fraction < 1 && t.normal[2] >= kFloorNormal;
    ground_texinfo_ = on_ground_ ? t.texinfo : -1;
    ground_entity_ = on_ground_ && t.entity >= 0 ? static_cast<EntityId>(t.entity) : kNoEntity;
    if (on_ground_ && water_level_ < 2 && !t.start_solid && !t.all_solid && t.fraction > 0) {
        feet_ = t.end;
    }
}

// Source's CheckWater (docs/scripting/movement.md#water): a point an inch
// above the feet in a water brush is level 1, the hull's middle level 2,
// the eyes level 3. The leaf's water gives the surface's material, which
// the wading steps sound of.
void Player::check_water(World& world) {
    const auto in_water = [&](const Vec3& p) {
        return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, contents::Water, id()).start_solid;
    };
    water_level_ = 0;
    water_texinfo_ = -1;
    if (!in_water({feet_[0], feet_[1], feet_[2] + 1.0f})) {
        return;
    }
    water_level_ = 1;
    const float waist = (mins()[2] + maxs()[2]) * 0.5f;
    if (in_water({feet_[0], feet_[1], feet_[2] + waist})) {
        water_level_ = in_water(eye()) ? 3 : 2;
    }
    const formats::BspFile& bsp = world.bsp();
    if (bsp.leafs.empty()) {
        return;
    }
    const formats::BspLeaf& leaf = bsp.leafs[bsp.leaf_at({feet_[0], feet_[1], feet_[2] + 1.0f})];
    if (leaf.water_data >= 0 && static_cast<std::size_t>(leaf.water_data) < bsp.leaf_water.size()) {
        water_texinfo_ = bsp.leaf_water[static_cast<std::size_t>(leaf.water_data)].texinfo;
    }
}

// Ladders (vampire.dll's CGameMovement::LadderMove, 0x10123540; docs/scripting/movement.md#ladders):
// the player's hull is traced two units the way the controls push (the
// way into the ladder once on one); a ladder brush (CONTENTS_LADDER) hit
// takes the controls. Forward and back give rules.txt's vertical climb
// speed along the view (pitched: AngleVectors of the view angles,
// 0x10127552), left and right its horizontal one along the view's right;
// the part of that into the ladder's face is turned up the face (perp =
// up x normal, climb = normal x perp), the rest kept. So the view picks
// the way: forward climbs looking level or up, and descends looking down
// past 45 degrees; back the other way round. Solid just under the feet
// and pushing away, the vertical speed more away from it; no gravity.
// Jump leaps off at 270 along the face's normal.
bool Player::ladder_move(World& world, const UserCommand& cmd, float dt) {
    constexpr float kReach = 2.0f, kLeap = 270.0f;
    const float climb_speed = settings.ladder_climb, strafe_speed = settings.ladder_strafe;
    const float yaw = cmd.yaw * 3.14159265f / 180.0f, pitch = cmd.pitch * 3.14159265f / 180.0f;
    const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
    const Vec3 right{std::sin(yaw), -std::cos(yaw), 0};
    Vec3 wish{};
    if (on_ladder_) {
        wish = {-ladder_normal_[0], -ladder_normal_[1], -ladder_normal_[2]};
    } else if (cmd.forward != 0 || cmd.side != 0) {
        wish = {forward[0] * cmd.forward + right[0] * cmd.side, forward[1] * cmd.forward + right[1] * cmd.side,
                forward[2] * cmd.forward};
        const float len = std::sqrt(dot(wish, wish));
        wish = {wish[0] / len, wish[1] / len, wish[2] / len};
    } else {
        return false;
    }
    const Vec3 end{feet_[0] + wish[0] * kReach, feet_[1] + wish[1] * kReach, feet_[2] + wish[2] * kReach};
    const Trace t = world.trace(feet_, end, mins(), maxs(), contents::PlayerSolid, id(), carried(world));
    if (t.fraction >= 1.0f || !world.climbs(t)) {
        on_ladder_ = false;
        ladder_key_ = 0;
        return false;
    }
    on_ladder_ = true;
    ladder_normal_ = t.normal;
    const Vec3& n = ladder_normal_;
    // The original asks the map's contents one unit under the feet, solid
    // and nothing else (GetPointContents == CONTENTS_SOLID, 0x1012376f).
    const Vec3 below{feet_[0], feet_[1], feet_[2] + mins()[2] - 1.0f};
    const bool on_floor = world.trace(below, below, {0, 0, 0}, {0, 0, 0}, contents::Solid | contents::SkipProps, id())
                              .start_solid;
    float climb = 0, lateral = 0;
    if (cmd.forward > 0) {
        climb += climb_speed;
    } else if (cmd.forward < 0) {
        climb -= climb_speed;
    }
    if (cmd.side > 0) {
        lateral += strafe_speed;
    } else if (cmd.side < 0) {
        lateral -= strafe_speed;
    }
    if (cmd.jump && !jump_held_) {
        on_ladder_ = false;
        velocity_ = {n[0] * kLeap, n[1] * kLeap, n[2] * kLeap};
    } else if (climb != 0 || lateral != 0) {
        const Vec3 v{forward[0] * climb + right[0] * lateral, forward[1] * climb + right[1] * lateral,
                     forward[2] * climb};
        constexpr Vec3 up{0, 0, 1};
        Vec3 perp{up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0]};
        const float plen = std::sqrt(dot(perp, perp));
        if (plen > 1e-4f) {
            perp = {perp[0] / plen, perp[1] / plen, perp[2] / plen};
        }
        const float into = dot(v, n);
        const Vec3 along{v[0] - n[0] * into, v[1] - n[1] * into, v[2] - n[2] * into};
        const Vec3 rise{n[1] * perp[2] - n[2] * perp[1], n[2] * perp[0] - n[0] * perp[2], n[0] * perp[1] - n[1] * perp[0]};
        velocity_ = {along[0] - rise[0] * into, along[1] - rise[1] * into, along[2] - rise[2] * into};
        // OpenBL's: forward and back climb at the full speed, the way the
        // original's fold gives. Its own speed up the face falls to nothing
        // as the view nears 45 degrees down (forward descends past it, back
        // climbs), so there it crawls and turns about with a twitch of the
        // mouse. Within a quarter of the speed of that (about 35 to 55
        // degrees down on an upright ladder) the way already taken is
        // kept, the original's way when there is none yet.
        if (climb != 0) {
            const float r = dot(velocity_, rise);
            const int key = climb > 0 ? 1 : -1;
            if (ladder_key_ != key) {
                ladder_key_ = key;
                ladder_way_ = 0;
            }
            if (std::abs(r) >= 0.25f * climb_speed || ladder_way_ == 0) {
                ladder_way_ = r > 0 ? 1 : r < 0 ? -1 : 0;
            }
            const float want = static_cast<float>(ladder_way_) * climb_speed;
            for (int k = 0; k < 3; ++k) {
                velocity_[k] += rise[k] * (want - r);
            }
        } else {
            ladder_key_ = 0;
        }
        // OpenBL's: the sides stop at the ladder's edge. The original keeps
        // the climber on while any of the hull touches the ladder brush, so
        // the side keys carry the body up to half its width past the edge,
        // hanging beside the rungs, and then off (its first person shows
        // only the drop). Here a point a hand's width (8) beyond the hull's
        // leading side must still be before the brush, at the feet or at
        // the head: the ladders' brushes are their models widened by half
        // the hull each side (hw_warrens_4's shaft: rungs 32 wide, brush
        // 64), so the body stays over the rungs; on a ladder no wider than
        // the hull it does not slide at all.
        if (const float sideways = dot(velocity_, perp); sideways != 0.0f && plen > 1e-4f) {
            const float half = std::abs(perp[0]) * maxs()[0] + std::abs(perp[1]) * maxs()[1] + 8.0f;
            const float reach = std::abs(n[0]) * maxs()[0] + std::abs(n[1]) * maxs()[1] + kReach + 2.0f;
            const float ahead = sideways * dt + (sideways > 0 ? half : -half);
            bool over = false;
            for (const float z : {mins()[2] + 8.0f, maxs()[2] - 8.0f}) {
                const Vec3 from{feet_[0] + perp[0] * ahead, feet_[1] + perp[1] * ahead, feet_[2] + z};
                const Vec3 to{from[0] - n[0] * reach, from[1] - n[1] * reach, from[2] - n[2] * reach};
                const Trace edge = world.trace(from, to, {0, 0, 0}, {0, 0, 0}, contents::PlayerSolid, id());
                over = over || (edge.fraction < 1.0f && world.climbs(edge));
            }
            if (!over) {
                for (int k = 0; k < 3; ++k) {
                    velocity_[k] -= perp[k] * sideways;
                }
            }
        }
        if (on_floor && into > 0) {
            for (int k = 0; k < 3; ++k) {
                velocity_[k] += n[k] * climb_speed;
            }
        }
    } else {
        velocity_ = {0, 0, 0};
        ladder_key_ = 0;
    }
    on_ground_ = false;
    jumping_ = false;
    jump_sustain_ = false;
    slide(world, dt);
    return true;
}

// The water jump (vampire.dll's CheckWaterJump, 0x1011fb50; docs/scripting/movement.md#water):
// waist-deep, not sinking fast, moving (if at all) the way the view looks,
// with something solid on a line 24 units ahead from 8 above the hull's
// middle, and nothing on one the hull's height less 8 above that: the player
// is pushed up at 260 and 50 a second into the edge for at most two seconds.
// Until 2026-12-30 it was Source's as remembered: the hull traced and not a
// line, 8 above the eyes the second time, and a floor to land on asked for.
void Player::check_water_jump(World& world, const UserCommand& cmd) {
    if (velocity_[2] < -180.0f) {
        return;
    }
    const float yaw = cmd.yaw * 3.14159265f / 180.0f;
    const Vec3 flat_forward{std::cos(yaw), std::sin(yaw), 0};
    const float flat_speed = std::sqrt(velocity_[0] * velocity_[0] + velocity_[1] * velocity_[1]);
    if (flat_speed > 0 && (velocity_[0] * flat_forward[0] + velocity_[1] * flat_forward[1]) < 0) {
        return; // Backing into it.
    }
    const auto ahead = [&](float up) {
        const Vec3 start{feet_[0], feet_[1], feet_[2] + up};
        const Vec3 end{start[0] + 24.0f * flat_forward[0], start[1] + 24.0f * flat_forward[1], start[2]};
        return world.trace(start, end, {0, 0, 0}, {0, 0, 0}, contents::PlayerSolid, id(), carried(world));
    };
    const float waist = (mins()[2] + maxs()[2]) * 0.5f + 8.0f;
    const Trace wall = ahead(waist);
    if (wall.fraction >= 1.0f) {
        return;
    }
    const Trace above = ahead(waist + maxs()[2] - 8.0f);
    if (above.fraction < 1.0f || above.start_solid) {
        return;
    }
    water_jump_velocity_ = {-50.0f * wall.normal[0], -50.0f * wall.normal[1], 0};
    water_jump_time_ = 2.0f;
    velocity_[2] = 260.0f;
    jump_held_ = true;
}

// Swimming (vampire.dll's CGameMovement::WaterMove, 0x101200c0;
// docs/scripting/movement.md#water): the keys move along the view, forward by
// its pitch too, and the jump key adds the fastest pace upwards. Bloodlines'
// own is what it does by the neck, a point half-way between the eyes and
// three quarters of the hull: with it under water and no key down the
// swimmer rises at 40, until it is within 3 units of the surface, where they
// float; with it out of the water they settle back at 40, and looking up
// does not swim them out into the air. The speed wanted is 0.8 of the keys';
// the water takes speed times sv_friction each second; no gravity. Until
// 2026-12-30 it was Source's, which sinks an idle swimmer at 60.
void Player::swim(World& world, const UserCommand& cmd, const Vec3& base, float dt) {
    const MoveSettings& s = settings;
    const float yaw = cmd.yaw * 3.14159265f / 180.0f, pitch = cmd.pitch * 3.14159265f / 180.0f;
    const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
    const Vec3 right{std::sin(yaw), -std::cos(yaw), 0};
    const bool slow = cmd.walk || world.physics().slows_carrier();
    // The command's forward and side moves: the pace of the way the keys
    // point, as on the ground.
    float ahead = 0, aside = 0;
    if (const int column = s.paces ? PlayerPaces::column(cmd.forward, cmd.side) : -1; column >= 0) {
        const Pace& pace = slow ? s.paces->walk : s.paces->run;
        const float amount = std::min(std::hypot(cmd.forward, cmd.side), 1.0f);
        ahead = pace.forward[static_cast<std::size_t>(column)] * amount;
        aside = pace.side[static_cast<std::size_t>(column)] * amount;
    } else if (!s.paces) {
        const float speed = slow ? s.walk_speed : s.run_speed;
        ahead = (cmd.forward < 0 ? cmd.forward * s.back_scale : cmd.forward) * speed;
        aside = cmd.side * speed;
    }
    const float weight = move_divisor(world);
    ahead /= weight;
    aside /= weight;
    const float max_speed = s.paces ? s.paces->max : s.run_speed;
    Vec3 wish{};
    for (int k = 0; k < 3; ++k) {
        wish[k] = forward[k] * ahead + right[k] * aside;
    }
    const float neck = (eye()[2] + feet_[2] + (mins()[2] + maxs()[2]) * 0.75f) * 0.5f;
    const auto in_water = [&](float z) {
        const Vec3 p{feet_[0], feet_[1], z};
        return world.trace(p, p, {0, 0, 0}, {0, 0, 0}, contents::Water, id()).start_solid;
    };
    const bool under = in_water(neck);
    const bool afloat = under && !in_water(neck + 3.0f);
    if (!under && !cmd.jump) {
        // *OpenBL's:* they settle back with a key down too. The original
        // only takes the upward part away, so that whoever came up and swam
        // on went along with the waist out of the water (the owner's report).
        // Not against a shore: they climb out there.
        const float flat = std::hypot(wish[0], wish[1]);
        constexpr float kShoreAhead = 32.0f; // A little past check_water_jump's reach.
        bool shore = false;
        if (flat > 1.0f) {
            const Vec3 ahead_of{feet_[0] + wish[0] / flat * kShoreAhead, feet_[1] + wish[1] / flat * kShoreAhead, feet_[2]};
            shore = world.trace(feet_, ahead_of, mins(), maxs(), contents::Solid | contents::PlayerClip, id()).fraction < 1.0f;
        }
        // Gentler the nearer the neck is to the surface, none in the last
        // two units, so that they do not sink past where they float.
        float out = 0;
        while (out < 12.0f && !in_water(neck - out - 2.0f)) {
            out += 2.0f;
        }
        wish[2] = std::min(wish[2], shore ? 0.0f : -s.water_drift * out / 12.0f);
    }
    if (cmd.jump) {
        wish[2] += max_speed;
    } else if (cmd.forward == 0 && cmd.side == 0 && cmd.up == 0) {
        if (!under) {
            wish[2] = -s.water_drift;
        } else if (!afloat) {
            wish[2] += s.water_drift;
        }
    } else {
        wish[2] += cmd.up * 320.0f; // cl_upspeed.
    }
    float wish_speed = std::sqrt(dot(wish, wish));
    const Vec3 dir = wish_speed > 0 ? Vec3{wish[0] / wish_speed, wish[1] / wish_speed, wish[2] / wish_speed} : Vec3{};
    wish_speed = std::min(wish_speed, max_speed) * s.swim_scale;
    const float speed = std::sqrt(dot(velocity_, velocity_));
    float slowed = 0;
    if (speed > 0) {
        slowed = std::max(speed - dt * speed * s.friction, 0.0f);
        if (slowed < 0.1f) {
            slowed = 0;
        }
        for (float& v : velocity_) {
            v *= slowed / speed;
        }
    }
    // What is missing is reckoned from the speed itself, not from its part
    // along the wish, as Source does everywhere else.
    if (const float add = wish_speed - slowed; add > 0 && wish_speed >= 0.1f) {
        const float gain = std::min(s.accelerate * wish_speed * dt, add);
        for (int k = 0; k < 3; ++k) {
            velocity_[k] += gain * dir[k];
        }
    }
    for (int k = 0; k < 3; ++k) {
        velocity_[k] += base[k];
    }
    slide(world, dt);
    for (int k = 0; k < 3; ++k) {
        velocity_[k] -= base[k];
    }
}

float Player::move_divisor(const World& world) const {
    // Carrying something heavy slows the player (rules.txt's encumbranceMod).
    if (const auto& c = world.physics().carried(); c && c->encumbrance > 1.0f) {
        return c->encumbrance;
    }
    // Slowed (the stat Encumbrance, which the second Tzimisce creation's
    // bolt adds to, BeginSlowEntity): CPlayerMove::SetupMove (vampire.dll
    // 0x10186120) divides the move by the stat over the encumbranceMod of
    // the player's Strength, a whole number (0: no slow). Not while the
    // physics hand holds something, which has its own.
    if (const Character* me = character(); me && me->current("Encumbrance") > 0 && world.rules()) {
        const int mod = static_cast<int>(world.rules()->hand.row(me->current("Strength")).encumbrance);
        if (const int n = mod > 0 ? me->current("Encumbrance") / mod : 0; n > 0) {
            return static_cast<float>(n);
        }
    }
    return 1.0f;
}

void Player::water_sound(World& world) {
    // 0x10122590: going into water, coming out of it, and with each second
    // of swimming up by the jump key: one of the wading steps, at the
    // footsteps' volume.
    static constexpr std::array<const char*, 4> kSounds{"surfaces/wade/stepleft1.wav", "surfaces/wade/stepleft2.wav",
                                                        "surfaces/wade/stepright1.wav", "surfaces/wade/stepright2.wav"};
    Sound s;
    s.path = kSounds[static_cast<std::size_t>(std::uniform_int_distribution<int>(0, 3)(world.sound_rng()))];
    s.source = id();
    s.volume = 0.5f; // footstep_pc_vol.
    s.soundlevel = 75;
    s.pitch = static_cast<float>(std::uniform_int_distribution<int>(95, 105)(world.sound_rng())) / 100.0f;
    world.start_sound(std::move(s));
}

void Player::step_sounds(World& world, const UserCommand& cmd, float dt) {
    // vampire.dll's step sound update (0x1011e940): Source's, with
    // Bloodlines' speeds, volumes and surfaces. The timer counts down every
    // move, on the ground or not (0x1011f520).
    step_time_ = std::max(step_time_ - dt * 1000.0f, 0.0f);
    if (step_time_ > 0) {
        return;
    }
    const float speed = std::sqrt(dot(velocity_, velocity_));
    const float ground_speed = std::sqrt(velocity_[0] * velocity_[0] + velocity_[1] * velocity_[1]);
    // Crouched, on a ladder or in water the steps come 100 ms slower, and
    // are a walk's below 60 units a second and a run's from 80.
    const bool slow = crouched_ || on_ladder_ || water_level_ > 0;
    const float walk_speed = slow ? 60.0f : 120.0f;
    const float run_speed = slow ? 80.0f : 220.0f;
    if (on_ladder_) {
        // Climbing (move type 10): the "ladder" surface's steps, 0.35 loud,
        // every 350 ms, whatever the keys. Held still on the rungs the speed
        // is nothing and no step comes; moving again, the next one comes as
        // soon as its timer allows. The original asks for speed across the
        // ground here too (0x1011ea82), which on an upright ladder is only
        // the view's slant off the rungs' normal: OpenBL asks for any speed.
        if (speed <= 0) {
            return;
        }
        step_time_ = 350.0f + 100.0f;
        play_step(world, world.surface_properties().find("ladder"), std::min(0.35f * (crouched_ ? 0.35f : 1.0f) * 0.5f, 1.0f));
        return;
    }
    // Off the ground only in water: wading and swimming step on.
    if ((!on_ground_ && water_level_ == 0) || ground_speed <= 0) {
        return;
    }
    const bool walking = speed < run_speed;
    const formats::SurfaceProperty* surface = nullptr;
    float volume = 0;
    if (water_level_ > 1) {
        // Waist-deep or more: the "wade" surface every 600 ms, at full
        // volume; of four tries one is skipped (a counter the original
        // keeps for all, 0x1011eb42), which puts that step off a move.
        if (wade_count_ == 0) {
            wade_count_ = 1;
            return;
        }
        wade_count_ = wade_count_ == 3 ? 0 : wade_count_ + 1;
        surface = &world.surface_properties().find("wade");
        volume = 1.0f;
        step_time_ = 600.0f;
    } else if (water_level_ == 1) {
        // Ankle-deep: the "water" surface at full volume, whatever is under.
        surface = &world.surface_properties().find("water");
        volume = 1.0f;
        step_time_ = walking ? 400.0f : 300.0f;
    } else {
        surface = &ground_surface(world);
        step_time_ = walking ? 400.0f : 300.0f;
        if (ground_speed <= 100.0f) {
            step_time_ = 800.0f;
        }
        volume = walking ? 0.2f : 0.5f;
        if (surface->game_material == 'D') { // Dirt.
            volume = walking ? 0.25f : 0.55f;
        } else if (surface->game_material == 'V') { // Vents.
            volume = walking ? 0.4f : 0.7f;
        }
    }
    if (slow) {
        step_time_ += 100.0f;
    }
    if (crouched_) {
        volume *= 0.35f;
    }
    volume = std::min(volume * 0.5f, 1.0f); // footstep_pc_vol.
    // On dry ground, only moving under the controls, or faster than a walk
    // (sliding); in water the steps come whatever moves the player.
    if (water_level_ == 0 && cmd.forward == 0 && cmd.side == 0 && ground_speed <= walk_speed) {
        return;
    }
    play_step(world, *surface, volume);
}

void Player::play_step(World& world, const formats::SurfaceProperty& surface, float volume) {
    // PlayStepSound (0x1011e430): a left step, then a right one, one of the
    // surface's files at random, at pitch 95 to 105.
    step_left_ = !step_left_;
    ++steps_taken_;
    Sound s;
    s.path = world.pick_sound(surface.all(step_left_ ? "stepleft" : "stepright"));
    if (s.path.empty()) {
        return;
    }
    s.source = id();
    s.volume = volume;
    s.soundlevel = 75; // SNDLVL_NORM.
    s.pitch = static_cast<float>(std::uniform_int_distribution<int>(95, 105)(world.sound_rng())) / 100.0f;
    world.start_sound(std::move(s));
}

const formats::SurfaceProperty& Player::ground_surface(const World& world) const {
    return world.surface(ground_texinfo_);
}

float Player::body_yaw() const {
    if (stand_yaw_) {
        return *stand_yaw_;
    }
    if (on_ladder_ && (ladder_normal_[0] != 0.0f || ladder_normal_[1] != 0.0f)) {
        return std::atan2(-ladder_normal_[1], -ladder_normal_[0]) * 180.0f / 3.14159265f;
    }
    return facing_;
}

formats::Vec3 Player::angles() const {
    return {std::clamp(std::remainder(view_pitch_, 360.0f), -90.0f, 90.0f) + 0.0f,
            std::remainder(facing_, 360.0f) + 0.0f, 0.0f}; // (No -0: scripts print them.)
}

formats::Vec3 Player::view_direction() const {
    const float p = view_pitch_ * 3.14159265f / 180.0f, y = facing_ * 3.14159265f / 180.0f;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

void Player::shove(World& world, const Vec3& feet) {
    feet_ = feet;
    categorize(world);
}

void Player::follow(World& world, const Vec3& feet, float yaw) {
    feet_ = feet;
    velocity_ = {};
    facing_ = yaw;
    jumping_ = false;
    categorize(world);
}

int PlayerPaces::column(float forward, float side) {
    // client.dll's table (0x102352c0), by forward/neutral/back and left/none/right.
    static constexpr int kColumns[3][3] = {{3, 4, 5}, {2, -1, 6}, {1, 0, 7}};
    constexpr float kHeld = 0.1f;
    const int fb = forward > kHeld ? 0 : forward < -kHeld ? 2 : 1;
    const int lr = side < -kHeld ? 0 : side > kHeld ? 2 : 1;
    return kColumns[fb][lr];
}

namespace {

// The first sequence of `activity` in a model or the models it includes
// (depth first, as the renderer and NPC actions find them).
const formats::MdlSequence* find_activity(const World& world, const std::string& path, std::string_view activity,
                                          std::vector<std::shared_ptr<const formats::MdlFile>>& keep, int depth,
                                          const formats::MdlFile*& in) {
    const vfs::GameFileSystem* files = world.files();
    std::shared_ptr<const formats::MdlFile> mdl = files && depth < 8 ? files->model(path) : nullptr;
    if (!mdl) {
        return nullptr;
    }
    keep.push_back(mdl);
    for (const formats::MdlSequence& s : mdl->sequences) {
        if (formats::iequals(s.activity_name, activity)) {
            in = mdl.get();
            return &s;
        }
    }
    for (const std::string& include : mdl->include_models) {
        if (const auto* s = find_activity(world, formats::normalize_game_path(include), activity, keep, depth + 1, in)) {
            return s;
        }
    }
    return nullptr;
}

// A pace from a nine-column move blend: each column's root motion over its
// pass, by its seconds (0x10350620: the movement over the cycle, times the
// fps over the frames less one), times `scale`.
std::optional<Pace> read_pace(const World& world, const std::string& model, const std::vector<std::string>& activities,
                              float scale) {
    std::vector<std::shared_ptr<const formats::MdlFile>> keep;
    const formats::MdlFile* file = nullptr;
    const formats::MdlSequence* seq = nullptr;
    for (const std::string& activity : activities) {
        seq = find_activity(world, model, activity, keep, 0, file);
        if (seq && seq->grid[0] == 9 && !seq->blend_animations.empty()) {
            break;
        }
        seq = nullptr;
    }
    if (!seq) {
        return std::nullopt;
    }
    Pace pace;
    for (int c = 0; c < 8; ++c) {
        const std::int32_t a = seq->blend(c, 0);
        if (a < 0 || static_cast<std::size_t>(a) >= file->animations.size()) {
            return std::nullopt;
        }
        const auto& anim = file->animations[static_cast<std::size_t>(a)];
        if (anim.movements.empty() || anim.frame_count < 2 || anim.fps <= 0) {
            continue;
        }
        const auto& d = anim.movements.back().displacement;
        const float per_second = anim.fps / static_cast<float>(anim.frame_count - 1) * scale;
        pace.forward[static_cast<std::size_t>(c)] = d[0] * per_second;
        pace.side[static_cast<std::size_t>(c)] = -d[1] * per_second; // The models' y is to the left.
    }
    return pace;
}

} // namespace

std::optional<PlayerPaces> read_paces(const World& world, std::string_view model, const PaceActivities& activities,
                                      const PaceScales& scales) {
    const std::string path = formats::normalize_game_path(model);
    if (path.empty()) {
        return std::nullopt;
    }
    const auto walk = read_pace(world, path, activities.walk, scales.walk);
    const auto run = read_pace(world, path, activities.run, scales.run);
    const auto sneak = read_pace(world, path, activities.sneak, scales.sneak);
    if (!walk || !run || !sneak) {
        return std::nullopt;
    }
    PlayerPaces out{*walk, *run, *sneak, 0.0f};
    for (const Pace* p : {&out.walk, &out.run, &out.sneak}) {
        for (std::size_t c = 0; c < 8; ++c) {
            out.max = std::max(out.max, std::hypot(p->forward[c], p->side[c]));
        }
    }
    return out;
}

bool Player::room_to_stand(World& world) const {
    // On the ground the standing hull rises from the feet; in the air it
    // grows both ways about the middle (CanUnduck, 0x101265d0).
    Vec3 at = feet_;
    if (!on_ground_) {
        at[2] -= kDuckLift;
    }
    return !world.trace(at, at, {-16, -16, 0}, {16, 16, 72}, contents::PlayerSolid, id(), carried(world)).start_solid;
}

void Player::take_stance(bool crouched) {
    crouched_ = crouched;
    ducking_ = false;
    duck_time_ = 0;
    duck_fraction_ = crouched ? 1.0f : 0.0f;
}

void Player::finish_duck() {
    // FinishDuck (0x10126cb0): in the air the legs are drawn up.
    if (!on_ground_) {
        feet_[2] += kDuckLift;
    }
    crouched_ = true;
    ducking_ = false;
    duck_fraction_ = 1;
}

void Player::finish_stand() {
    // FinishUnDuck (0x101269e0): in the air the legs go back down.
    if (!on_ground_) {
        feet_[2] -= kDuckLift;
    }
    crouched_ = false;
    ducking_ = false;
    duck_fraction_ = 0;
}

void Player::update_stance(World& world, bool key, float dt) {
    // The key's press, not its hold, changes the stance.
    const bool pressed = key && !duck_held_;
    duck_held_ = key;
    if (ducking_) {
        duck_time_ += dt;
    }
    // Under water, or afloat in it outside a jump: up at once where there
    // is room, and the key does nothing (0x10126fe7).
    if ((water_level_ == 3 || (water_level_ > 0 && !on_ground_ && !jumping_)) && room_to_stand(world)) {
        if (crouched_) {
            finish_stand();
        }
        return;
    }
    // A press while the stance changes is dropped; so is one to stand up
    // where there is no room.
    if (pressed && !ducking_ && (!crouched_ || room_to_stand(world))) {
        ducking_ = true;
        duck_time_ = 0;
    }
    if (!ducking_) {
        return;
    }
    if (!crouched_) {
        // Going down: the hull and the pace change at the end. In the air
        // there is no wait.
        if (duck_time_ > kTimeToDuck || !on_ground_) {
            finish_duck();
        } else {
            duck_fraction_ = spline(duck_time_ / kTimeToDuck);
        }
    } else if (!room_to_stand(world)) {
        duck_time_ = 0; // Under something by now: it starts over once clear.
    } else if (duck_time_ > kTimeToStand || !on_ground_) {
        finish_stand();
    } else {
        duck_fraction_ = spline(1.0f - duck_time_ / kTimeToStand);
    }
}

void Player::update_paces(World& world) {
    const std::string model(value("model"));
    if (model == paces_model_ && pace_activities_ == paces_read_for_ && pace_scales == paces_scaled_by_) {
        return;
    }
    paces_model_ = model;
    paces_read_for_ = pace_activities_;
    paces_scaled_by_ = pace_scales;
    settings.paces = read_paces(world, model, pace_activities_, pace_scales);
    if (settings.paces) {
        constexpr std::size_t kForward = 4;
        settings.walk_speed = settings.paces->walk.forward[kForward];
        settings.run_speed = settings.paces->run.forward[kForward];
        settings.crouch_speed = settings.paces->sneak.forward[kForward];
    }
}

void Player::move(World& world, const UserCommand& given, float dt) {
    // A controller NPC stands in for the player: its commands are dropped
    // whole (0x10351090), and it is where the NPC is (World::follow_controller),
    // touching what it stands in (below).
    if (dead() && (crouched_ || ducking_)) {
        // Dead: out of sneak mode at once, room or not (0x1012709f).
        crouched_ = ducking_ = false;
        duck_fraction_ = 0;
    }
    if (dt <= 0 || dead()) {
        return;
    }
    // What trigger_pushes pushed it by since the last move, for this one
    // (none while a controller holds it: taken all the same).
    const Vec3 base = base_set_ ? base_velocity_ : Vec3{};
    base_set_ = false;
    base_velocity_ = {};
    water_pushed_ = false;
    if (world.player_controller() != kNoEntity) {
        // Its commands dropped, the player still touches what it stands in
        // at each step: CBasePlayer::PhysicsSimulate (0x10155fb0) runs every
        // tick, whatever the commands hold, and ends in PhysicsTouchTriggers
        // (0x10156286). So a trigger shown round a player held still is
        // touched: sp_theatre's change to the tutorial is a map-wide
        // trigger_changelevel that the trial's last camera key unhides
        // (ScriptUnhide touches nothing itself: 0x100a8990), the trial's
        // controller still holding the player.
        world.update_touches();
        return;
    }
    if (pass_through_ != kNoEntity) {
        const Trace inside = world.trace(feet_, feet_, mins(), maxs(), contents::PlayerSolid, id(), world.physics().carried() ? world.physics().carried()->body : kNoEntity);
        if (!inside.start_solid || inside.entity < 0 ||
            world.family(static_cast<EntityId>(inside.entity)) != world.family(pass_through_)) {
            pass_through_ = kNoEntity; // Clear of it.
        }
    }
    slip_props(world);
    UserCommand cmd = given;
    if (immobile) {
        // Held (vampire.dll's +0x19f7): the jump and sneak keys are dropped
        // from the command with the attacks (0x10186201, mask 0x807).
        cmd.forward = cmd.side = 0;
        cmd.jump = cmd.crouch = false;
    }
    if (wolf_morph_start_ >= 0) {
        // The war form's change, either way: the player stands still while
        // it lasts, looking about (as the original plays; the code that
        // holds it there was not found: docs/scripting/disciplines.md#the-war-form).
        cmd.forward = cmd.side = 0;
        cmd.jump = cmd.crouch = false;
        cmd.driven.reset();
    }
    if (grab_ || feeding_) {
        // In a zombie's hold, or feeding: the player stands where the pair
        // was put, however fast they came (MOVETYPE_NONE from the grapple's
        // start to its end: EnterGrappleState, vampire.dll 0x10329760, at
        // 0x10329936). Until 2026-12-29 the run that brought them went on
        // under a feed, which left the victim behind the Beast.
        cmd.forward = cmd.side = 0;
        cmd.jump = cmd.crouch = false;
        cmd.driven.reset();
        velocity_[0] = velocity_[1] = 0;
    }
    if (cmd.guard && on_ground_ && water_level_ < 2) {
        // Guarding: each frame's SetAnimation (0xd, ACT_PREBLOCK) takes the
        // speed over the ground away, and leaves the one up (vampire.dll
        // 0x10165091), so a jump still leaves the ground.
        cmd.forward = cmd.side = 0;
        cmd.driven.reset();
        velocity_[0] = velocity_[1] = 0;
    }
    dt = std::min(dt, 0.1f);
    facing_ = cmd.yaw;
    view_pitch_ = cmd.pitch;
    if (noclip_) {
        // Flying (PlayerMove: MOVETYPE_NOCLIP takes FullNoClipMove alone),
        // touching what it passes through (PhysicsTouchTriggers).
        noclip_move(cmd, dt);
        on_ground_ = jumping_ = jump_sustain_ = false;
        fall_speed_ = 0;
        ground_entity_ = kNoEntity;
        ground_texinfo_ = -1;
        world.update_touches();
        return;
    }
    update_paces(world);
    const MoveSettings& s = settings;

    update_stance(world, cmd.crouch, dt);

    const bool was_wet = water_level_ > 0;
    categorize_moving(world);
    if (water_level_ == 3) {
        // Under water nothing is stood on (FullWalkMove, 0x10121ce0).
        on_ground_ = false;
        ground_texinfo_ = -1;
        ground_entity_ = kNoEntity;
    }
    swim_sound_time_ = std::max(swim_sound_time_ - dt, 0.0f);
    // FullWalkMove (0x10127633): off the ground, the speed down as the move
    // starts is what a landing at its end is reckoned by.
    if (!on_ground_) {
        fall_speed_ = -velocity_[2];
    }

    // A ladder (a ladder brush within two units the way the controls push,
    // or the one being climbed) takes the controls.
    if (water_level_ < 2 && ladder_move(world, cmd, dt)) {
        jump_held_ = cmd.jump;
        fall_speed_ = 0; // Climbing is no fall.
        categorize(world);
        step_sounds(world, cmd, dt); // The rungs' steps, while on them.
        world.update_touches();
        return;
    }

    if (water_level_ == 2 && water_jump_time_ <= 0) {
        check_water_jump(world, cmd);
    }
    if (water_jump_time_ > 0) {
        // No jump while climbing out.
    } else if (cmd.jump && water_level_ >= 2 && !on_ground_) {
        // Swimming up (CheckJumpButton, 0x10122747): the jump's speed each
        // move while the key is down, with a splash a second.
        velocity_[2] = s.jump_speed;
        jumping_ = true;
        jump_sustain_ = false;
        if (swim_sound_time_ <= 0) {
            swim_sound_time_ = 1.0f;
            water_sound(world);
        }
    } else if (cmd.jump && !jump_held_ && on_ground_) {
        // The take-off steps on what the player stood on, half loud
        // (CheckJumpButton, 0x10122853).
        play_step(world, ground_surface(world), 0.5f);
        velocity_[2] = s.jump_speed;
        jump_time_ = 0;
        jump_sustain_ = true;
        on_ground_ = false;
        jumping_ = true;
    }
    jump_held_ = cmd.jump;

    // Driven by an animation: its velocity over the ground, no friction or
    // acceleration. In the air a sequence's motion does not set the speed:
    // the original's walk alone takes it outright, and AirMove (0x10121120)
    // makes of it a wish as of the controls, so what the player left the
    // ground with is kept.
    std::optional<std::array<float, 2>> driven_wish;
    if (cmd.driven) {
        float scale = 1.0f;
        if (cmd.driven_up) {
            // A sequence's root motion: within the fastest pace (maxspeed).
            const float max = s.paces ? s.paces->max : s.run_speed;
            const float speed = std::sqrt((*cmd.driven)[0] * (*cmd.driven)[0] + (*cmd.driven)[1] * (*cmd.driven)[1] +
                                          *cmd.driven_up * *cmd.driven_up);
            if (max > 0 && speed > max) {
                scale = max / speed;
            }
        }
        const std::array<float, 2> way{(*cmd.driven)[0] * scale, (*cmd.driven)[1] * scale};
        if (cmd.driven_up && !on_ground_ && water_level_ < 2) {
            driven_wish = way;
        } else {
            velocity_[0] = way[0];
            velocity_[1] = way[1];
        }
    }
    // Friction on the ground.
    if (on_ground_ && !cmd.driven && water_level_ < 2) {
        const float speed = std::sqrt(dot(velocity_, velocity_));
        if (speed > 0.1f) {
            const float control = std::max(speed, s.stop_speed);
            const float slowed = std::max(speed - control * s.friction * dt, 0.0f);
            for (float& v : velocity_) {
                v *= slowed / speed;
            }
        }
    }

    // Where the controls point, on the ground plane.
    const float yaw = cmd.yaw * 3.14159265f / 180.0f;
    const Vec3 forward{std::cos(yaw), std::sin(yaw), 0};
    const Vec3 right{std::sin(yaw), -std::cos(yaw), 0};
    Vec3 wish{};
    float amount = 0, wish_speed = 0;
    // Nor do they run in a fight with something heavy held up (OpenBL's:
    // docs/scripting/loose_things.md#shields).
    const bool slow = cmd.walk || world.physics().slows_carrier();
    if (const int column = s.paces ? PlayerPaces::column(cmd.forward, cmd.side) : -1; s.paces && column >= 0) {
        // The way the keys move takes its animation's velocity (the
        // command's forwardmove and sidemove in the original), as far as the
        // controls are pushed; no faster than the fastest pace (maxspeed).
        const Pace& pace = crouched_ ? s.paces->sneak : slow ? s.paces->walk : s.paces->run;
        amount = std::min(std::hypot(cmd.forward, cmd.side), 1.0f);
        const float fm = pace.forward[static_cast<std::size_t>(column)] * amount;
        const float sm = pace.side[static_cast<std::size_t>(column)] * amount;
        wish = {forward[0] * fm + right[0] * sm, forward[1] * fm + right[1] * sm, 0};
        wish_speed = std::min(std::sqrt(dot(wish, wish)), s.paces->max);
        wish_speed_ = std::hypot(fm, sm);
        if (const float len = std::sqrt(dot(wish, wish)); len > 0) {
            wish = {wish[0] / len, wish[1] / len, 0};
        } else {
            amount = 0;
        }
    } else if (!s.paces) {
        const float f = cmd.forward < 0 ? cmd.forward * s.back_scale : cmd.forward;
        wish = {forward[0] * f + right[0] * cmd.side, forward[1] * f + right[1] * cmd.side, 0};
        amount = std::min(std::sqrt(dot(wish, wish)), 1.0f);
        if (amount > 0) {
            const float len = std::sqrt(dot(wish, wish));
            wish = {wish[0] / len, wish[1] / len, 0};
        }
        const float max_speed = crouched_ ? s.crouch_speed : slow ? s.walk_speed : s.run_speed;
        wish_speed = max_speed * amount;
        wish_speed_ = wish_speed;
    } else {
        wish_speed_ = 0.0f;
    }

    wish_speed /= move_divisor(world);
    if (driven_wish) {
        wish_speed = std::hypot((*driven_wish)[0], (*driven_wish)[1]);
        amount = wish_speed > 0 ? 1.0f : 0.0f;
        wish = amount > 0 ? Vec3{(*driven_wish)[0] / wish_speed, (*driven_wish)[1] / wish_speed, 0} : Vec3{};
    }

    // Accelerate towards it (in the air only a little).
    const float accel = cmd.driven && !driven_wish ? 0.0f : on_ground_ ? s.accelerate : s.air_accelerate;
    const float capped = on_ground_ ? wish_speed : std::min(wish_speed, s.air_speed_cap);
    const float add = capped - dot(velocity_, wish);
    if (add > 0 && amount > 0 && water_level_ < 2) {
        const float gain = std::min(accel * dt * wish_speed, add);
        velocity_[0] += gain * wish[0];
        velocity_[1] += gain * wish[1];
    }

    const bool grounded = on_ground_;
    // The base velocity's upward part (StartGravity: out of the water).
    if (water_level_ < 2) {
        velocity_[2] += base[2] * dt;
    }
    if (water_jump_time_ > 0) {
        // Climbing out (WaterJump, 0x1011ffe0): pushed over the edge for up
        // to two seconds or until out of the water. The rise is kept while
        // the waist is under, and falls under half the gravity from there
        // (the move's first half of it alone).
        water_jump_time_ -= dt;
        velocity_[0] = water_jump_velocity_[0];
        velocity_[1] = water_jump_velocity_[1];
        if (water_level_ < 2) {
            velocity_[2] -= 0.5f * s.gravity * s.gravity_scale * dt;
        }
        on_ground_ = jumping_ = jump_sustain_ = false;
        slide(world, dt);
        if (water_jump_time_ <= 0 || water_level_ == 0) {
            water_jump_time_ = 0;
        }
    } else if (water_level_ >= 2) {
        jumping_ = jumping_ && cmd.jump;
        swim(world, cmd, base, dt);
    } else if (on_ground_) {
        velocity_[2] = 0;
        velocity_[0] += base[0];
        velocity_[1] += base[1];
        walk(world, dt);
        velocity_[0] -= base[0];
        velocity_[1] -= base[1];
        stay_on_ground(world);
    } else {
        // Held, the jump keeps rising at its speed for jump_hold seconds;
        // let go, it is over.
        jump_sustain_ = jump_sustain_ && jumping_ && cmd.jump && jump_time_ < s.jump_hold;
        jump_time_ += dt;
        if (jump_sustain_) {
            velocity_[2] = s.jump_speed;
        } else {
            velocity_[2] -= s.gravity * s.gravity_scale * dt;
        }
        velocity_[0] += base[0];
        velocity_[1] += base[1];
        slide(world, dt);
        velocity_[0] -= base[0];
        velocity_[1] -= base[1];
    }
    categorize_moving(world);
    if (was_wet != (water_level_ > 0)) {
        water_sound(world); // In or out (0x10122590).
    }
    if (on_ground_) {
        velocity_[2] = 0;
        jumping_ = false;
    }
    if (grounded && !on_ground_) {
        // Off the ground rising, not by a jump: walking into a steep face
        // (a kerb's bevel, a wall's foot) turns the speed up it.
        popped_ = !jumping_ && velocity_[2] > 0;
    }
    // Swimming (waist-deep) has no landing check, as in Source. OpenBL's:
    // back down from such a pop slower than 100 units a second is no
    // landing, which would step every few frames along the face.
    if (on_ground_ && fall_speed_ > 0 && water_level_ < 2 && !(popped_ && fall_speed_ < 100.0f)) {
        land(world, cmd, dt);
    } else {
        step_sounds(world, cmd, dt);
    }
    if (on_ground_) {
        fall_speed_ = 0;
        popped_ = false;
    }
    push_props(world, cmd);
    // What it ran into starts to be touched (a ghoul croucher wakes:
    // docs/scripting/ghoul_crouchers.md#waking); the rest stop.
    for (const EntityId e : touching_) {
        if (std::find(touched_.begin(), touched_.end(), e) == touched_.end()) {
            if (auto* npc = dynamic_cast<Npc*>(world.entity(e)); npc && !npc->removed()) {
                npc->start_touch(world, id());
            }
        }
    }
    // Each thing it ran into is touched, at the velocity it struck with
    // (ProcessImpacts' Touch, each move; touching_velocity_), and what it
    // stands on (Source's CategorizePosition adds its ground entity to the
    // touched; *OpenBL's reading*, not read in vampire.dll).
    std::vector<std::pair<EntityId, Vec3>> touches;
    for (std::size_t i = 0; i < touching_.size() && i < touching_velocity_.size(); ++i) {
        touches.emplace_back(touching_[i], touching_velocity_[i]);
    }
    if (on_ground_ && ground_entity_ != kNoEntity &&
        std::find(touching_.begin(), touching_.end(), ground_entity_) == touching_.end()) {
        touches.emplace_back(ground_entity_, velocity_);
    }
    touched_ = std::exchange(touching_, {});
    touching_velocity_.clear();
    for (const auto& [e, v] : touches) {
        if (Entity* other = world.entity(e); other && !other->removed()) {
            other->player_touch(world, id(), v);
        }
    }
    world.update_touches();
}

void Player::slip_props(World& world) {
    // OpenBL's: a loose prop that came to be inside the player (the pieces of
    // a security camera broken overhead) would hold every move, each starting
    // in something solid. It is passed through until clear, and a light one
    // shoved away, as NPCs do with those in their way.
    constexpr float kSlack = 0.25f;
    const Vec3 lo{mins()[0] + kSlack, mins()[1] + kSlack, mins()[2] + kSlack};
    const Vec3 hi{maxs()[0] - kSlack, maxs()[1] - kSlack, maxs()[2] - kSlack};
    overlapped_ = world.props_overlapping(feet_, lo, hi);
    if (std::find(overlapped_.begin(), overlapped_.end(), ground_entity_) != overlapped_.end()) {
        // What the player stands on, risen a little into their feet, still
        // carries them.
        const auto deep = world.props_overlapping(feet_, {lo[0], lo[1], mins()[2] + 4.0f}, hi);
        if (std::find(deep.begin(), deep.end(), ground_entity_) == deep.end()) {
            std::erase(overlapped_, ground_entity_);
        }
    }
    for (const EntityId id : overlapped_) {
        world.physics().shove_out(world, id, feet_, this->id());
    }
}

void Player::push_props(World& world, const UserCommand& cmd) {
    // Walking into a physics prop shoves it the way the player goes, at
    // their speed, less for one heavier than a man (OpenBL's: the
    // original's player pushes with Ipion's shadow object, not read).
    constexpr float kPushMass = 85.0f; // Kilograms.
    constexpr float kReach = 4.0f;
    if (cmd.forward == 0 && cmd.side == 0) {
        return;
    }
    const float yaw = cmd.yaw * 3.14159265f / 180.0f;
    const Vec3 forward{std::cos(yaw), std::sin(yaw), 0}, right{std::sin(yaw), -std::cos(yaw), 0};
    Vec3 dir{forward[0] * cmd.forward + right[0] * cmd.side, forward[1] * cmd.forward + right[1] * cmd.side, 0};
    const float l = std::sqrt(dot(dir, dir));
    if (l <= 0) {
        return;
    }
    dir = {dir[0] / l, dir[1] / l, 0};
    const Vec3 from{feet_[0], feet_[1], feet_[2] + settings.step_size};
    const Vec3 to{from[0] + dir[0] * kReach, from[1] + dir[1] * kReach, from[2]};
    Trace t = world.trace(from, to, mins(), {maxs()[0], maxs()[1], maxs()[2] - settings.step_size},
                          contents::PlayerSolid, id(), carried(world));
    PhysicsProps& physics = world.physics();
    bool low = false;
    if (t.fraction >= 1.0f && on_ground_ &&
        velocity_[0] * dir[0] + velocity_[1] * dir[1] < settings.walk_speed * 0.5f) {
        // Nothing above a step's height, yet held back: by a light thing at
        // the feet that could not be stepped onto (a broken camera's pieces,
        // all slants).
        const Vec3 there{feet_[0] + dir[0] * kReach, feet_[1] + dir[1] * kReach, feet_[2]};
        const Trace foot = world.trace(feet_, there, mins(), maxs(), contents::PlayerSolid, id(), carried(world));
        if (foot.fraction < 1.0f && foot.entity >= 0) {
            const PhysicsProps::Body* f = physics.body(static_cast<EntityId>(foot.entity));
            if (f && f->mass < PhysicsProps::kShoveMass) {
                t = foot;
                low = true;
            }
        }
    }
    if (t.fraction >= 1.0f || t.entity < 0) {
        return;
    }
    if (const EntityId whole = world.family(static_cast<EntityId>(t.entity)); whole != static_cast<EntityId>(t.entity)) {
        if (const PhysicsProps::Body* f = physics.body(whole); f && f->family == whole) {
            t.entity = static_cast<int>(whole); // The vase on a func_pushable.
        }
    }
    if (!physics.has(static_cast<EntityId>(t.entity))) {
        return;
    }
    const PhysicsProps::Body& b = *physics.body(static_cast<EntityId>(t.entity));
    // A func_pushable goes at a steady speed, through its middle: theirs, as
    // they run into it again and again, would hang on the frame rate.
    constexpr float kPushableSpeed = 90.0f;
    const bool pushable = b.family != kNoEntity;
    low = low || pushable;
    const float want = pushable ? kPushableSpeed
                                : std::max(settings.walk_speed, std::sqrt(velocity_[0] * velocity_[0] + velocity_[1] * velocity_[1]));
    const float have = b.v[0] * dir[0] + b.v[1] * dir[1];
    const float change = (want - have) * std::min(1.0f, kPushMass / b.mass);
    if (change <= 0) {
        return;
    }
    // At the height of the player's middle, where the hull meets it.
    // A low one through its middle: it slides, it is not tipped over.
    const Vec3 at = low ? Vec3{b.x[0], b.x[1], b.x[2]}
                        : Vec3{t.end[0] + dir[0] * 16.0f, t.end[1] + dir[1] * 16.0f, feet_[2] + 36.0f};
    physics.push(static_cast<EntityId>(t.entity), at, {dir[0] * change * b.mass, dir[1] * change * b.mass, 0});
    physics.note_pushed(world, static_cast<EntityId>(t.entity), id());
    if (!cmd.walk && !crouched_) {
        physics.note_ran_into(world, static_cast<EntityId>(t.entity), id()); // (It moves no differently.)
    }
}

void Player::land(World& world, const UserCommand& cmd, float dt) {
    // CheckFalling (0x10125db0), landing faster than nothing. Slower than a
    // jump's own landing (sqrt(2 sv_gravity sv_jump_boost), 200, plus the
    // jump skill's vertical part, which SetupMove zeroes, 0x1018660e; at
    // least fall_threshold, 200) it steps a quarter loud. Faster, in water
    // as loud as the speed is of the safe fall's (sqrt(2 sv_gravity
    // SafeFallDist), 620), no damage; on land past the safe fall the game
    // rules' FlPlayerFallDamage and full volume, past half of it 0.85,
    // past 200 0.65 (else 0.5, which only a floating floor's 173 off the
    // speed reaches; not built). Then the step timer starts over, the
    // regular step comes if it would, and the landing's own step at its
    // volume on the floor (not the water) whatever the keys.
    const float speed = fall_speed_;
    const float safe = std::sqrt(2.0f * settings.gravity * (character() ? character()->rules().health.safe_fall_dist : 240.0f));
    float volume = 0.25f;
    if (speed >= 200.0f) {
        if (water_level_ > 0) {
            volume = std::clamp(speed / safe, 0.0f, 1.0f);
        } else if (speed > safe) {
            volume = 1.0f;
            if (const Character* c = character()) {
                if (const int dice = fall_dice(c->rules().health, speed, settings.gravity); dice > 0) {
                    hurt(world, fall_damage(dice));
                }
            }
        } else {
            volume = speed > safe * 0.5f ? 0.85f : 0.65f;
        }
    }
    step_time_ = 0;
    step_sounds(world, cmd, dt);
    play_step(world, ground_surface(world), volume);
}

bool Player::dead() const {
    const Character* c = character();
    return c && sim::dead(*c);
}

int Player::hurt(World& world, float amount, int bits, EntityId attacker) {
    Character* c = character();
    if (!c || dead() || god) {
        return 0; // god: OnTakeDamage returns first (0x1016307e).
    }
    if (amount > 0) {
        note_blast(world, amount, bits, attacker, {});
    }
    amount = world.change_damage(id(), attacker, amount, bits);
    if (amount > 0) {
        world.note_struck(id());
        world.note_damage({id(), amount, bits, attacker});
        struck_while_feeding(world);
    }
    if (buddha_spares(amount)) {
        return 0;
    }
    const int taken = sim::take_damage(*c, amount, bits, unkillable);
    if (amount > 0) {
        damage_fade(world);
    }
    hurt_events(world, taken);
    world.frenzy().on_damage(world, taken, bits);
    return taken;
}

void Player::end_disciplines(World& world) {
    if (Character* c = character()) {
        end_all_disciplines(*c);
        world.discipline_hits().end_all_on(world, id());
        world.touch();
    }
}

int Player::braced(const World& world) const {
    const Character* c = character();
    return c && world.discipline_hits().fortitude_beyond ? std::max(0, c->current("Active_Fortitude")) : 0;
}

int Player::hurt_unsoaked(World& world, float amount, int bits, EntityId attacker) {
    const Character* c = character();
    const int level = braced(world);
    if (!c || level <= 0 || amount < 1.0f || amount >= static_cast<float>(c->current("Max_Health"))) {
        return hurt(world, amount, bits, attacker);
    }
    // Damage is whole points: what is left of one is kept for the next, or a
    // bite of one point would do nothing at all.
    const float left = std::floor(amount) * unsoaked_share(level) + unsoaked_rest_;
    const float points = std::floor(left + 1e-3f);
    unsoaked_rest_ = std::max(0.0f, left - points);
    if (points < 1.0f) {
        if (!dead() && !god) {
            world.note_struck(id()); // It shows and sounds all the same.
        }
        return 0;
    }
    return hurt(world, points, bits, attacker);
}

// A blast throws them, soaked whole or not (World::BlastThrow): away from
// `from`, else from the middle of whoever it is by.
void Player::note_blast(World& world, float points, int bits, EntityId attacker,
                        const std::optional<formats::Vec3>& from) {
    if (bits & damage_bits::Blast) {
        const bool by = !from && attacker != kNoEntity && world.entity(attacker);
        world.note_blast_throw({id(), by ? std::optional(world.world_center(attacker)) : from, points});
    }
}

int Player::hurt(World& world, const DiceDamage& damage, EntityId attacker, const std::optional<formats::Vec3>& from) {
    Character* c = character();
    if (!c || dead() || god) {
        return 0;
    }
    if (damage.dice > 0) {
        note_blast(world, static_cast<float>(damage.dice), damage.bits, attacker, from);
    }
    // The dice's points go on as plain damage (OnTakeDamage_Alive), with the
    // damage's bits. Fortitude shows and sounds before they are rolled,
    // whatever they come to (the soak sounds are for blows soaked whole too).
    // (OpenBL's: soaked whole by Fortitude a blow does not end a feed; a
    // blast does.)
    const bool stands = braced(world) > 0 && !(damage.bits & damage_bits::Blast);
    if (damage.dice > 0) {
        world.note_struck(id());
        if (!stands) {
            struck_while_feeding(world);
        }
    }
    const int points =
        static_cast<int>(std::lround(world.change_damage(id(), attacker, static_cast<float>(roll_damage(*c, damage, rng_)), damage.bits)));
    if (points > 0) {
        world.note_damage({id(), static_cast<float>(points), damage.bits, attacker});
        if (stands) {
            struck_while_feeding(world);
        }
    }
    // buddha after the dice (OpenBL's: the original compares the blow's
    // amount as OnTakeDamage has it, before OnTakeDamage_Alive rolls).
    if (buddha_spares(static_cast<float>(points))) {
        return 0;
    }
    const int taken = points > 0 ? sim::take_damage(*c, static_cast<float>(points), damage.bits, unkillable) : 0;
    if (points > 0) {
        damage_fade(world);
    }
    hurt_events(world, taken);
    world.frenzy().on_damage(world, taken, damage.bits);
    return taken;
}

bool Player::buddha_spares(float amount) {
    // OnTakeDamage (0x10163164): health less the blow at 0 or under leaves
    // one point (m_iHealth 1) and returns, nothing taken.
    Character* c = character();
    if (!buddha || !c || !(amount > 0) || static_cast<float>(hit_points(*c)) - amount > 0.0f) {
        return false;
    }
    const int max = c->current("Max_Health");
    if (c->current("Health") < max - 1) {
        c->set("Health", max - 1);
        c->set("Health_Aggravated_Dmg", std::min(c->current("Health_Aggravated_Dmg"), max - 1));
    }
    return true;
}

void Player::noclip_move(const UserCommand& cmd, float dt) {
    // FullNoClipMove (0x10122190) with sv_noclipspeed and
    // sv_noclipaccelerate: the command's moves as the client makes them
    // (cl_forwardspeed, cl_backspeed and cl_sidespeed 400, cl_upspeed 320),
    // which CheckParameters leaves whole for noclip (0x1011f168), along the
    // view, forward by its pitch too.
    const float yaw = cmd.yaw * 3.14159265f / 180.0f, pitch = cmd.pitch * 3.14159265f / 180.0f;
    const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
    const Vec3 right{std::sin(yaw), -std::cos(yaw), 0};
    const float fmove = cmd.forward * 400.0f, smove = cmd.side * 400.0f;
    Vec3 wish{forward[0] * fmove + right[0] * smove, forward[1] * fmove + right[1] * smove,
              forward[2] * fmove + cmd.up * 320.0f};
    float wish_speed = std::sqrt(dot(wish, wish));
    const Vec3 dir = wish_speed > 0 ? Vec3{wish[0] / wish_speed, wish[1] / wish_speed, wish[2] / wish_speed} : Vec3{};
    wish_speed = std::min(wish_speed, kNoclipSpeed);
    // Accelerate, then a friction that bleeds at least a quarter of the
    // top speed's worth; under a unit a second it stops where it is.
    const float add = wish_speed - dot(velocity_, dir);
    if (add > 0) {
        const float gain = std::min(kNoclipAccelerate * dt * wish_speed, add);
        for (int k = 0; k < 3; ++k) {
            velocity_[k] += gain * dir[k];
        }
    }
    const float speed = std::sqrt(dot(velocity_, velocity_));
    if (speed < 1.0f) {
        velocity_ = {};
        return;
    }
    const float control = std::max(speed, kNoclipSpeed * 0.25f);
    const float scale = std::max(speed - control * settings.friction * dt, 0.0f) / speed;
    for (int k = 0; k < 3; ++k) {
        velocity_[k] *= scale;
        feet_[k] += velocity_[k] * dt;
    }
}

void Player::set_cheats(const Cheats& c) {
    god = c.god;
    buddha = c.buddha;
    notarget = c.notarget;
    noclip_ = c.noclip;
}

bool Player::set_noclip(World& world, bool on) {
    if (on == noclip_) {
        return true;
    }
    noclip_ = on;
    velocity_ = {};
    if (on) {
        crouched_ = ducking_ = false; // OpenBL's: it flies standing.
        duck_fraction_ = 0;
        return true;
    }
    const auto room_here = [&] {
        return !world.trace(feet_, feet_, mins(), maxs(), contents::PlayerSolid, id(), carried(world)).start_solid;
    };
    bool found = room_here();
    if (!found) {
        const float yaw = facing_ * 3.14159265f / 180.0f, pitch = view_pitch_ * 3.14159265f / 180.0f;
        const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
        const Vec3 right{std::sin(yaw), -std::cos(yaw), 0};
        const Vec3 up{std::sin(pitch) * std::cos(yaw), std::sin(pitch) * std::sin(yaw), std::cos(pitch)};
        const Vec3 start = feet_;
        Vec3 place = start;
        const std::pair<const Vec3*, float> tries[] = {{&forward, 1.0f}, {&right, 1.0f}, {&right, -1.0f},
                                                       {&up, 1.0f},      {&up, -1.0f},   {&forward, -1.0f}};
        for (const auto& [dir, step] : tries) {
            for (int i = 0; i < 100 && !found; ++i) {
                for (int k = 0; k < 3; ++k) {
                    feet_[k] += step * (*dir)[k];
                }
                if (room_here()) {
                    found = true;
                    place = feet_;
                }
            }
            if (found) {
                break;
            }
        }
        feet_ = place;
    }
    categorize(world);
    return found;
}

bool Player::kill(World& world) {
    Character* c = character();
    if (!c || dead() || world.time() < next_suicide_) {
        return false;
    }
    next_suicide_ = world.time() + 5.0;
    // m_iHealth 0 and Event_Killed (10 points of DMG_NEVERGIB from the
    // player itself), with no OnTakeDamage between: god, buddha and
    // MakePlayerUnkillable do not stop it.
    c->set("Health", c->current("Max_Health"));
    for (const EntityId e : world.player_events()) {
        world.entity(e)->fire_output(world, "OnPlayerKilled", id());
    }
    if (wolf_morph_start_ >= 0) {
        wolf_morph_start_ = -1;
        wolf_body_ = wolf_ = wolf_want_;
    }
    world.burn_body(id(), *c);
    return true;
}

void Player::struck_while_feeding(World& world) {
    // CBasePlayer::OnTakeDamage (0x10163020, at 0x10163094): a blow that
    // reaches the player in a feed or the seductive embrace (grapple types 0
    // and 2) ends it before its dice are rolled: FeedInterrupt (vt+0x584,
    // 0x1033a9e0), then EndGrapple (0x10329560). Not a rat's (type 6), nor a
    // zombie's grab (8); nor the frenzy's feed's flag (m_bCantBreakGrapple)
    // stops it, which only keeps the keys from letting go.
    if (feeding_ && !feeding_->rat) {
        stop_feeding(world);
    }
}

void Player::damage_fade(World& world) {
    // CBasePlayer::OnTakeDamage (0x10163020, the fades at 0x1016330e to
    // 0x1016347a): any damage more than 0, whatever its kind, unless a
    // cutscene camera has the view (the player's view mode 6). A fade "in"
    // (UTIL_ScreenFade, 0x101ce290): its colour held, then gone. Shield of
    // Faith's pale blue, else Fortitude's grey, else red; red and blue
    // modulate (drawn added, engine/modulatesinglecolor).
    if (world.camera_override()) {
        return;
    }
    const Character* c = character();
    World::Fade f;
    f.kind = World::Fade::Kind::In;
    if (c && c->current("Active_Shield_of_Faith") >= 1) {
        f.color = {180 / 255.0f, 240 / 255.0f, 1.0f};
        f.alpha = 120 / 255.0f;
        f.duration = 0.05f;
        f.hold = 0.1f;
        f.modulate = true;
    } else if (c && c->current("Active_Fortitude") >= 1) {
        f.color = {180 / 255.0f, 180 / 255.0f, 180 / 255.0f};
        f.alpha = 60 / 255.0f;
        f.duration = 0.2f;
        f.hold = 0.0f;
        f.modulate = false;
    } else {
        f.color = {1.0f, 120 / 255.0f, 120 / 255.0f};
        f.alpha = 120 / 255.0f;
        f.duration = 0.1f;
        f.hold = 0.3f;
        f.modulate = true;
    }
    world.screen_fade(f);
}

void Player::hurt_events(World& world, int taken) {
    // OnTakeDamage: the healing starts over (BeginVampHeal_HOT) even when
    // nothing went through; dying is Event_Killed.
    // *OpenBL's:* never later than it was due, so that blows do not stop
    // the healing Blood Healing hurries.
    const Character& c = *character();
    const double due = world.time() + heal_delay(c);
    set_next_think(healing_with_blood(c) && next_think() ? std::min(*next_think(), due) : due);
    if (taken <= 0) {
        return;
    }
    for (const EntityId e : world.player_events()) {
        world.entity(e)->fire_output(world, "OnPlayerTookDamage", id());
        if (dead()) {
            world.entity(e)->fire_output(world, "OnPlayerKilled", id());
        }
    }
    if (dead()) {
        // Event_Killed (0x10163af0) first removes the controller NPC
        // (RemoveControllerNPC(1, 1), 0x101618e0), the war form's double
        // among them, taking its model: a change under way is over, the
        // body what it was changing into. The corpse is made of that.
        if (wolf_morph_start_ >= 0) {
            wolf_morph_start_ = -1;
            wolf_body_ = wolf_ = wolf_want_;
        }
        world.burn_body(id(), *character()); // Event_Killed's corpse (docs/scripting/damage.md#burning-death).
    }
}

bool Player::begin_zombie_grab(World& world, EntityId zombie) {
    const Entity* z = world.entity(zombie);
    const Character* zc = world.character(zombie);
    if (!z || z->removed() || !zc || sim::dead(*zc) || dead() || feeding_ || grab_) {
        return false;
    }
    const ZombieGrabRules r = world.rules() ? world.rules()->zombie_grab : ZombieGrabRules{};
    if (crouched_) {
        const Trace up = world.trace(feet_, feet_, {-16, -16, 0}, {16, 16, 72}, contents::PlayerSolid, id());
        if (up.start_solid) {
            return false;
        }
    }
    const Vec3 at = z->position();
    if (std::hypot(at[0] - feet_[0], at[1] - feet_[1]) > r.reach) {
        return false;
    }
    grab_ = Grab{zombie, true, world.time() + r.break_time, world.time() + r.damage_first, r.break_time};
    return true;
}

std::optional<float> Player::grab_left(const World& world) const {
    // Broken free, the bar is hidden at once ("Escaped!"). (The original
    // hides it there too, but its per-frame update shows it again at 0 for
    // as long as the release plays: OpenBL leaves that out;
    // docs/scripting/zombies.md#original-bugs-openbl-leaves-out.)
    if (!grab_ || !grab_->held || grab_->break_time <= 0) {
        return std::nullopt;
    }
    return std::clamp(static_cast<float>((grab_->break_at - world.time()) / grab_->break_time), 0.0f, 1.0f);
}

void Player::grab_tick(World& world, bool pressed) {
    if (!grab_ || !grab_->held) {
        return;
    }
    // The zombie gone or dead lets go (the grapple's update, 0x10165f20).
    const Entity* z = world.entity(grab_->zombie);
    const Character* zc = world.character(grab_->zombie);
    if (!z || z->removed() || !zc || sim::dead(*zc) || dead()) {
        grab_->held = false;
        return;
    }
    const ZombieGrabRules r = world.rules() ? world.rules()->zombie_grab : ZombieGrabRules{};
    // *OpenBL's:* nor does it hold from afar. The two stand in one place for
    // as long as the hold lasts; something that moves either away (a
    // script's SetOrigin, a teleport) ends it, farther apart than the hold's
    // reach (GrappleDistanceMax) over the ground or a body's height up or
    // down. The original's goes on wherever they are (Prelude I's oil rig
    // moves its ghouls as they "explode", and kills a player close by for
    // it: bp_oilrig.py's FireInTheHole_PartTwo).
    const Vec3 at = z->position();
    if (std::hypot(at[0] - feet_[0], at[1] - feet_[1]) > r.reach || std::abs(at[2] - feet_[2]) > 72.0f) {
        grab_->held = false;
        return;
    }
    if (pressed) {
        grab_->break_at -= r.break_press;
    }
    if (world.time() >= grab_->break_at) {
        grab_->held = false; // Broken free: the release plays as the round of the loop ends.
    } else if (world.time() >= grab_->damage_at) {
        grab_->damage_at += r.damage_step;
        hurt_unsoaked(world, static_cast<float>(r.damage), damage_bits::ClawBite, grab_->zombie);
    }
}

void Player::play_held_whisper(World& world, std::optional<double> line_seconds) {
    if (held_whisper_.empty()) {
        return;
    }
    queued_whisper_ = std::exchange(held_whisper_, {});
    whisper_at_ = world.time() - 0.5 + (line_seconds ? *line_seconds : 0.6);
}

SoundId Player::whisper(World& world, std::string_view category) {
    const vfs::GameFileSystem* files = world.files();
    if (!files || category.empty()) {
        return 0;
    }
    // The folder's .wav files (FindFirst on sound/whispers/<category>/*.wav),
    // one at random.
    const std::string folder = "sound/whispers/" + formats::normalize_game_path(category) + "/";
    std::vector<std::string> found;
    for (const std::string& path : files->list_files()) {
        if (path.starts_with(folder) && path.ends_with(".wav") && path.find('/', folder.size()) == std::string::npos) {
            found.push_back(path.substr(6)); // Under sound/.
        }
    }
    if (found.empty()) {
        return 0;
    }
    const std::size_t pick = std::uniform_int_distribution<std::size_t>(0, found.size() - 1)(world.sound_rng());
    // From the player, to the player alone (a single-user filter), at full
    // volume and normal pitch.
    Sound s;
    s.path = found[pick];
    s.source = id();
    s.soundlevel = 0;
    return world.start_sound(std::move(s));
}

void Player::whisper_tick(World& world) {
    if (!queued_whisper_.empty() && world.time() >= whisper_at_) {
        whisper(world, std::exchange(queued_whisper_, {}));
    }
}

void Player::think(World& world) {
    Character* c = character();
    if (!c || dead()) {
        return;
    }
    // The next point's delay is the damage's before this one heals.
    const double delay = heal_delay(*c);
    if (c->current("Health") > 0) {
        heal(*c, heal_amount(*c));
    }
    set_next_think(world.time() + delay);
}

void Player::slide(World& world, float dt) {
    std::array<Vec3, 5> planes{};
    int count = 0;
    // The velocity it came with, and the one the planes are clipped from:
    // the velocity it last got anywhere with (CGameMovement::TryPlayerMove,
    // vampire.dll 0x10122cd0: a trace that covers some distance takes its
    // end as the origin, forgets the planes and makes the velocity of the
    // moment the one to clip, 0x10122f72). Until 2026-12-13 every bump was
    // clipped from the velocity it came with, so past a first surface the
    // next one sent it back into the first, and it stuck in the crease.
    const Vec3 primal = velocity_;
    Vec3 original = velocity_;
    float time = dt;
    for (int bump = 0; bump < 4 && time > 0; ++bump) {
        const Vec3 end{feet_[0] + velocity_[0] * time, feet_[1] + velocity_[1] * time, feet_[2] + velocity_[2] * time};
        const Trace t = world.trace(feet_, end, mins(), maxs(), contents::PlayerSolid, id(), carried(world));
        if (t.all_solid) {
            velocity_ = {};
            return;
        }
        if (t.fraction > 0) {
            feet_ = t.end;
            original = velocity_;
            count = 0;
        }
        if (t.fraction == 1) {
            return;
        }
        if (t.entity >= 0 && std::find(touching_.begin(), touching_.end(), static_cast<EntityId>(t.entity)) ==
                                 touching_.end()) {
            touching_.push_back(static_cast<EntityId>(t.entity));
            touching_velocity_.push_back(velocity_); // (AddToTouched's: before ClipVelocity.)
        }
        time -= time * t.fraction;
        if (count >= static_cast<int>(planes.size())) {
            velocity_ = {};
            return;
        }
        // Stopped at once by a surface it already slides along (only rounding:
        // a step nearly along a slanted face uses up the last 1/32 unit left
        // before it, and each move along it then ends a hair on either side):
        // a unit a second away from it. OpenBL's, as Quake 3's PM_SlideMove
        // (docs/scripting/movement.md#along-what-is-in-the-way).
        if (std::any_of(planes.begin(), planes.begin() + count, [&](const Vec3& p) { return dot(p, t.normal) > 0.999f; })) {
            for (int k = 0; k < 3; ++k) {
                velocity_[k] += t.normal[k];
            }
            continue;
        }
        planes[static_cast<std::size_t>(count++)] = t.normal;
        // A velocity that slides along every plane hit so far, or along the
        // crease of two of them; none: stop.
        int i = 0;
        for (; i < count; ++i) {
            Vec3 v = original;
            const float back = dot(v, planes[static_cast<std::size_t>(i)]);
            for (int k = 0; k < 3; ++k) {
                v[k] -= planes[static_cast<std::size_t>(i)][k] * back;
            }
            bool ok = true;
            for (int j = 0; j < count; ++j) {
                if (j != i && dot(v, planes[static_cast<std::size_t>(j)]) < 0) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                velocity_ = v;
                break;
            }
        }
        if (i == count) {
            if (count != 2) {
                velocity_ = {};
                return;
            }
            Vec3 dir = cross(planes[0], planes[1]);
            const float len = std::sqrt(dot(dir, dir));
            if (len < 1e-6f) {
                velocity_ = {};
                return;
            }
            dir = {dir[0] / len, dir[1] / len, dir[2] / len};
            const float along = dot(dir, velocity_);
            velocity_ = {dir[0] * along, dir[1] * along, dir[2] * along};
        }
        // Never bounce back against where it was going.
        if (dot(velocity_, primal) <= 0) {
            velocity_ = {};
            return;
        }
    }
}

void Player::walk(World& world, float dt) {
    const Vec3 start = feet_;
    const Vec3 start_velocity = velocity_;
    // Along the ground.
    slide(world, dt);
    const Vec3 down = feet_;
    const Vec3 down_velocity = velocity_;
    // A step up, across, and back down.
    feet_ = start;
    velocity_ = start_velocity;
    const Trace up = world.trace(feet_, {feet_[0], feet_[1], feet_[2] + settings.step_size}, mins(), maxs(),
                                 contents::PlayerSolid, id(), carried(world));
    feet_ = up.end;
    slide(world, dt);
    const Trace land = world.trace(feet_, {feet_[0], feet_[1], feet_[2] - settings.step_size - 1.0f}, mins(), maxs(),
                                   contents::PlayerSolid, id(), carried(world));
    feet_ = land.end;
    const bool stepped = land.fraction < 1 && land.normal[2] >= kFloorNormal && !land.all_solid;
    const float down_dist = (down[0] - start[0]) * (down[0] - start[0]) + (down[1] - start[1]) * (down[1] - start[1]);
    const float up_dist = (feet_[0] - start[0]) * (feet_[0] - start[0]) + (feet_[1] - start[1]) * (feet_[1] - start[1]);
    if (!stepped || down_dist >= up_dist) {
        feet_ = down;
        velocity_ = down_velocity;
    } else {
        velocity_[2] = down_velocity[2];
    }
}

void Player::set_room_type(const World& world, int room) {
    room_type_ = room;
    room_frame_ = world.frames();
}

int Player::room_dsp(const World& world) const {
    const int room = world.frames() > room_frame_ + 5 ? -1 : room_type_;
    return room > 0 ? room : world.sound_schemes().room_dsp(world);
}

int Player::player_dsp(const World& world) const {
    if (world.frenzy().frenzying()) {
        return 140;
    }
    if (deafened_) {
        return 16; // (0x10175233: the bat's screech, the player's +0x2454 bit 1.)
    }
    if (character_ && character_->current("Active_Obfuscate") >= 1 && world.perception().cover()) {
        return 40;
    }
    return water_level_ >= 3 ? 15 : 0;
}

void Player::push_in_water(const Vec3& push) {
    Vec3 v = push;
    if (water_pushed_) {
        for (int k = 0; k < 3; ++k) {
            if (std::abs(velocity_[k]) > std::abs(push[k])) {
                v[k] = velocity_[k];
            }
        }
    }
    velocity_ = v;
    water_pushed_ = true;
}

void Player::add_base_velocity(World& world, const Vec3& push) {
    Vec3 v = push;
    if (base_set_) {
        for (int k = 0; k < 3; ++k) {
            v[k] += base_velocity_[k];
        }
    }
    if (v[2] > 0 && on_ground_) {
        // Off the ground, a unit up (where there is room).
        on_ground_ = false;
        ground_entity_ = kNoEntity;
        const Trace up = world.trace(feet_, {feet_[0], feet_[1], feet_[2] + 1.0f}, mins(), maxs(),
                                     contents::PlayerSolid, id(), carried(world));
        feet_ = up.end;
    }
    base_velocity_ = v;
    base_set_ = true;
}

void Player::stay_on_ground(World& world) {
    // Down stairs and slopes: if ground is within a step below, stand on it.
    const Vec3 above{feet_[0], feet_[1], feet_[2] + 2.0f};
    const Trace t = world.trace(above, {feet_[0], feet_[1], feet_[2] - settings.step_size}, mins(), maxs(),
                                contents::PlayerSolid, id(), carried(world));
    if (t.fraction > 0 && t.fraction < 1 && !t.start_solid && t.normal[2] >= kFloorNormal) {
        feet_ = t.end;
    }
}

void Player::discipline_sounds(World& world) {
    Character* c = character();
    if (!c) {
        return;
    }
    if (std::exchange(c->heal_at_once, false)) {
        set_next_think(world.time()); // Blood Healing's first point.
    }
    // The stats' functions: BloodPoolEmptyFunc (vampire.dll 0x1022ead0), the
    // blood pool emptied, has events_world fire OnPlayerHasNoBlood, the
    // player the activator (the tutorial's logic_noblood). The original
    // skips it while a global flag (0x1074f028) is set, which is not read.
    for (const std::string& f : std::exchange(c->stat_functions, {})) {
        if (iequals(f, "BloodPoolEmptyFunc")) {
            for (const EntityId e : world.find_by_class("events_world")) {
                world.entity(e)->fire_output(world, "OnPlayerHasNoBlood", id());
            }
        }
    }
    // The keys are on the discipline's own stat ("Celerity"), not its
    // active one ("Active_Celerity").
    auto sound = [&](std::string_view power, std::string_view key) {
        if (power.starts_with("Active_")) {
            power.remove_prefix(7);
        }
        const formats::StatDef* def = c->rules().stat(power);
        return def ? std::string(formats::vdata_field(def->fields, key)) : std::string();
    };
    // events_player's OnActivate<X> (PostRaise, vampire.dll 0x100d9321,
    // a table by the discipline's id, 1 to 11): only these eight have one,
    // Presence's spelt "Presense".
    auto on_activate = [&](std::string_view power) {
        if (power.starts_with("Active_")) {
            power.remove_prefix(7);
        }
        static constexpr std::pair<std::string_view, std::string_view> kOutputs[] = {
            {"Auspex", "OnActivateAuspex"},       {"Celerity", "OnActivateCelerity"},
            {"Corpus_Vampirus", "OnActivateCorpusVampirus"}, {"Fortitude", "OnActivateFortitude"},
            {"Obfuscate", "OnActivateObfuscate"}, {"Potence", "OnActivatePotence"},
            {"Presence", "OnActivatePresense"},   {"Protean", "OnActivateProtean"},
        };
        for (const auto& [discipline, output] : kOutputs) {
            if (iequals(power, discipline)) {
                for (const EntityId e : world.player_events()) {
                    world.entity(e)->fire_output(world, output, id());
                }
            }
        }
    };
    // A mod's own discipline: its output and its script.
    const auto added = [&](std::string_view power, bool ended) {
        added_discipline_event(world, *this, power.starts_with("Active_") ? power.substr(7) : power, c->current(power), ended);
    };
    for (const std::string& power : std::exchange(c->discipline_restarts, {})) {
        on_activate(power);
        added(power, false);
    }
    // Turned on: its output, the message line's "Celerity ( 3 )"
    // (Discipline_Activated, 0x100d8cd7), its activation sound, then its
    // loop while it lasts.
    for (const std::string& power : std::exchange(c->discipline_activations, {})) {
        on_activate(power);
        added(power, false);
        world.tell({World::Happening::Kind::Power, kNoEntity, id(), static_cast<float>(c->current(power)), 0,
                    power.starts_with("Active_") ? power.substr(7) : power});
        world.infobar("Discipline_Activated", discipline_feedback(*c, power, c->current(power), false));
        world.play_sound(id(), sound(power, "Snd_ActivateUI"), 1.0f, 0);
    }
    // Every one in force has its loop, one a save was made under too: its
    // end is told by it. Obfuscate's is heard only while its cover holds
    // (OpenBL's: docs/AUDIO.md#effects).
    for (const auto& [power, time] : c->discipline_time) {
        const bool obfuscate = iequals(power, "Active_Obfuscate"), sounds = !obfuscate || world.perception().cover();
        const auto [loop, begun] = maintain_sounds_.try_emplace(power, 0);
        if (!begun && (!obfuscate || sounds == obfuscate_loop_)) {
            continue;
        }
        if (obfuscate) {
            obfuscate_loop_ = sounds;
        }
        if (!sounds) {
            world.stop_sound(std::exchange(loop->second, 0));
        } else {
            Sound s;
            s.path = sound(power, "Snd_MaintainUI");
            s.source = id();
            s.loop = true;
            loop->second = s.path.empty() ? 0 : world.start_sound(std::move(s));
        }
    }
    // Ended: the loop stops, its deactivation sound plays.
    for (auto it = maintain_sounds_.begin(); it != maintain_sounds_.end();) {
        if (c->discipline_time.contains(it->first)) {
            ++it;
            continue;
        }
        world.stop_sound(it->second);
        world.play_sound(id(), sound(it->first, "Snd_DeactivateUI"), 1.0f, 0);
        added(it->first, true);
        // "-Celerity ( 0 )" (Discipline_Deactivated: run out, turned off or
        // ended, 0x10230910).
        world.infobar("Discipline_Deactivated", discipline_feedback(*c, it->first, c->current(it->first), true));
        it = maintain_sounds_.erase(it);
    }
}

void Player::infobar(World& world, std::string_view name, std::string_view detail) {
    world.infobar(name, detail);
}

bool Player::input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) {
    if (iequals(name, "Whisper")) {
        // InputWhisper (0x10171da0): only a Malkavian hears them (the
        // original compares the player's template with Player_Malkavian). In
        // a conversation the dialogue holds it for the NPC line being given
        // (all six of the shipped ones are NPC lines' actions: Cal, Chunk and
        // the Santa Monica killer); otherwise it plays at once.
        const Character* c = character();
        if (c && c->current("Clan") == *clan_number("Malkavian")) {
            if (talking_) {
                held_whisper_ = std::string(parameter);
            } else {
                whisper(world, parameter);
            }
        }
        return true;
    }
    if (iequals(name, "Holster")) {
        holster_requested_ = true;
        return true;
    }
    if (iequals(name, "RemoveCamera")) {
        // The conversation's camera back to its own shot (pc.RemoveCamera(),
        // 0x10171f10): an empty request.
        world.request_camera({});
        return true;
    }
    Character* c = character();
    if (!c) {
        return false;
    }
    if (iequals(name, "RemoveDisciplinesNow") || iequals(name, "ClearActiveDisciplines")) {
        // pc.RemoveDisciplinesNow(): the disciplines in force end at once
        // (events_player's input, sent to the player by scripts).
        // pc.ClearActiveDisciplines() (InputClearActiveDisciplines,
        // 0x1033d8a0) calls the same 0x10147a60 (sp_soc_4's logic_auto).
        end_disciplines(world);
        return true;
    }
    const int amount = std::atoi(std::string(parameter).c_str());
    if (iequals(name, "MoneyAdd")) {
        c->money += amount;
        infobar(world, "money_gained", std::to_string(amount));
    } else if (iequals(name, "MoneyRemove")) {
        c->money = std::max(0, c->money - amount);
        infobar(world, "money_lost", std::to_string(amount));
    } else if (iequals(name, "ChangeMasqueradeLevel")) {
        // The input (vampire.dll 0x10341a2f) takes the amount a step at a
        // time, and each step (0x1022dea0) has its message and tells the map:
        // up one, Masquerade_Violation; down one unless there is none,
        // Masquerade_Enforced either way.
        for (int i = 0; i < std::abs(amount); ++i) {
            const bool violation = amount > 0;
            if (violation || c->current("Masquerade") > 0) {
                c->add("Masquerade", violation ? 1 : -1);
            }
            infobar(world, violation ? "Masquerade_Violation" : "Masquerade_Enforced");
            world.masquerade_changed(c->current("Masquerade"), violation);
        }
    } else if (iequals(name, "HumanityAdd")) {
        humanity_add(world, amount); // Its message with it (reactions.md#humanity).
    } else if (iequals(name, "Bloodgain")) {
        c->add("BloodPool", amount);
    } else if (iequals(name, "Bloodloss")) {
        c->add("BloodPool", -amount);
    } else if (iequals(name, "AwardExperience")) {
        if (const auto hundredths = award_experience(parameter, &world)) {
            infobar(world, "experience_rewarded", std::to_string(*hundredths / 100));
        }
    } else if (iequals(name, "FrenzyCheck")) {
        world.frenzy().check(world, amount); // Frenzy (docs/scripting/frenzy.md).
    } else if (iequals(name, "HungerCheck")) {
        world.frenzy().hunger_check(world, amount);
    } else if (iequals(name, "FrenzyTrigger")) {
        world.frenzy().trigger(world);
    } else if (iequals(name, "FrenzyUpdate")) {
        // The sim counts the frenzy's seconds itself.
    } else {
        return false;
    }
    return true;
}

bool Player::set_quest(World& world, std::string_view title, int state) {
    Character* c = character();
    const formats::Quest* quest = c ? c->rules().quest(title) : nullptr;
    if (!quest) {
        return false;
    }
    // CBasePlayer::SetQuest (vampire.dll 0x1017cc20): a state the quest has
    // not is let be (0x1017cc5a; Skelter gives Junky a 6th of its 4), and the
    // one it is in is not given again, nor told of (0x1018245b).
    const auto was = c->quests.find(quest->title);
    if (std::none_of(quest->states.begin(), quest->states.end(), [&](const auto& s) { return s.id == state; }) ||
        (was != c->quests.end() && was->second == state)) {
        return true;
    }
    c->quests_new.insert(quest->title); // Green in the journal until seen.
    c->quest_region = quest->region;
    c->quests[quest->title] = state;
    c->order_quest(quest->title);
    bool done = false;
    for (const formats::QuestState& s : quest->states) {
        done = done || (s.id == state && formats::iequals(s.type, "success"));
    }
    for (const formats::QuestState& s : quest->states) {
        if (s.id != state || !c->awarded.insert(quest->title + "/" + std::to_string(state)).second) {
            continue;
        }
        if (!s.award_xp.empty()) {
            // Usually an award's name in the experience table; once a number,
            // in the table's hundredths ("401": 4). The award is announced
            // before the quest ("Experience Rewarded: 2", then "Quest Log
            // Updated": footage of the original, sp_giovanni_5).
            int xp = std::atoi(s.award_xp.c_str());
            if (xp > 0) {
                c->award_experience(xp);
            } else {
                xp = award_experience(s.award_xp, &world).value_or(0);
            }
            if (xp >= 100) {
                infobar(world, "experience_rewarded", std::to_string(xp / 100));
            }
        }
        c->money += s.award_money;
        if (!s.event.empty()) {
            world.queue_script(s.event, 0.0, {id(), id()});
        }
    }
    // The infobar: the log updated, and the quest done when it is (footage
    // of the original: "Quest Log Updated", then "Quest Complete").
    infobar(world, "quest_log_updated");
    if (done) {
        infobar(world, "quest_complete");
    }
    return true;
}

int Player::quest_state(std::string_view title) const {
    const Character* c = character();
    if (!c) {
        return 0;
    }
    const auto it = c->quests.find(title);
    return it == c->quests.end() ? 0 : it->second;
}

std::optional<int> Player::award_experience(std::string_view title, World* world) {
    Character* c = character();
    const auto xp = c ? c->rules().experience_award(title) : std::nullopt;
    if (!xp || !c->awarded.insert(std::string(title)).second) {
        return std::nullopt;
    }
    // vampire.dll: an award of 3 points or more is moved by the
    // character's Experience_Modifier (whole points), down to 1 at least.
    int hundredths = *xp;
    if (hundredths >= 300) {
        hundredths = std::max(hundredths + c->current("Experience_Modifier") * 100, 100);
    }
    c->award_experience(hundredths);
    // The award's description as a line of the HUD ("Found the Sarcophagus
    // room": footage of the original).
    for (const formats::ExperienceRow& row : c->rules().experience.rows) {
        if (iequals(row.title, title) && !row.description.empty()) {
            if (world) {
                world->infobar("award_table_experience", row.description);
            }
            break;
        }
    }
    return hundredths;
}

} // namespace openbl::sim
