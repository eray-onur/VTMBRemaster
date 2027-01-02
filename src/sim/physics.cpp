#include "openbl/sim/physics.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/loose_things.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

namespace openbl::sim {
namespace {

using Vec3 = PhysicsProps::Vec3;
using Quat = PhysicsProps::Quat;

Vec3 vadd(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float length(const Vec3& a) { return std::sqrt(dot(a, a)); }

Quat mul(const Quat& a, const Quat& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
Quat conj(const Quat& q) { return {-q[0], -q[1], -q[2], q[3]}; }
Quat normalize(const Quat& q) {
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    return n > 0 ? Quat{q[0] / n, q[1] / n, q[2] / n, q[3] / n} : Quat{0, 0, 0, 1};
}
Vec3 rotate(const Quat& q, const Vec3& v) {
    const Vec3 u{q[0], q[1], q[2]};
    const Vec3 t = scale(cross(u, v), 2.0f);
    return vadd(vadd(v, scale(t, q[3])), cross(u, t));
}
// q turned by the small rotation `r` (a rotation vector in the world).
Quat turned(const Quat& q, const Vec3& r) {
    const Quat d = mul(Quat{r[0], r[1], r[2], 0}, q);
    return normalize({q[0] + 0.5f * d[0], q[1] + 0.5f * d[1], q[2] + 0.5f * d[2], q[3] + 0.5f * d[3]});
}
Vec3 rotation_vector(Quat q) {
    if (q[3] < 0) {
        q = {-q[0], -q[1], -q[2], -q[3]};
    }
    const Vec3 v{q[0], q[1], q[2]};
    const float s = length(v);
    if (s < 1e-6f) {
        return scale(v, 2.0f);
    }
    return scale(v, 2.0f * std::atan2(s, q[3]) / s);
}
Quat from_rotation(const std::array<float, 9>& m) { // Row-major.
    const float t = m[0] + m[4] + m[8];
    Quat q;
    if (t > 0) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q = {(m[7] - m[5]) / s, (m[2] - m[6]) / s, (m[3] - m[1]) / s, 0.25f * s};
    } else if (m[0] > m[4] && m[0] > m[8]) {
        const float s = std::sqrt(1.0f + m[0] - m[4] - m[8]) * 2.0f;
        q = {0.25f * s, (m[1] + m[3]) / s, (m[2] + m[6]) / s, (m[7] - m[5]) / s};
    } else if (m[4] > m[8]) {
        const float s = std::sqrt(1.0f + m[4] - m[0] - m[8]) * 2.0f;
        q = {(m[1] + m[3]) / s, 0.25f * s, (m[5] + m[7]) / s, (m[2] - m[6]) / s};
    } else {
        const float s = std::sqrt(1.0f + m[8] - m[0] - m[4]) * 2.0f;
        q = {(m[2] + m[6]) / s, (m[5] + m[7]) / s, 0.25f * s, (m[3] - m[1]) / s};
    }
    return normalize(q);
}
std::array<float, 9> to_rotation(const Quat& q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),
            2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
            2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y)};
}

// The world's inverse inertia applied to `v`: turned into the body, scaled, turned back.
Vec3 inv_inertia_world(const PhysicsProps::Body& b, const Vec3& v) {
    Vec3 local = rotate(conj(b.q), v);
    for (std::size_t k = 0; k < 3; ++k) {
        local[k] *= b.inv_inertia[k];
    }
    return rotate(b.q, local);
}

// OpenBL's (how Ipion, the original's physics, lets bodies come to rest
// is inside vphysics.dll and was not read): a body sleeps once its corners
// have stayed within kStillReach for half a second.
constexpr float kStillReach = 1.5f;
// A hanging body a thruster sways must stay there for this long: at the end
// of a swing it is within that reach for more than half a second, and would
// stop there askew (OpenBL's).
constexpr float kStillHanging = 2.5f;
// How deep an edge may lie in a body: resting on faces, its points already
// stop it a hair (0.03) off, and the edges in those faces are no matter.
constexpr float kEdgeSlop = 0.05f;
// How near a surface it touched a corner counts as resting on it.
constexpr float kSkin = 0.25f;
// A push on a body asleep smaller than this (units) treats it as fixed and
// lets it sleep on.
constexpr float kWakeDepth = 0.1f;
// How fast (units/s) an overlap a body began in is eased out.
constexpr float kEaseOut = 60.0f;
// Turning slowed this much each second while touching something (OpenBL's
// rolling resistance: the original's phys_rolling_drag calls an empty
// function, vampire.dll 0x10158550, and Ipion's own drag was not read), so
// a barrel set rolling comes to a stop.
constexpr float kRollDrag = 1.5f;
// The speed and spin a constrained body loses each second (OpenBL's).
constexpr float kConstraintDrag = 6.0f;
// The same for one a phys_thruster pushes: little, so that pushes in step
// with a hanging cage's swing build one up (sp_soc_3;
// docs/scripting/physics.md#thrusters).
constexpr float kThrustDrag = 0.25f;
// Below this closing speed nothing bounces (twice what gravity adds in a
// substep: resting contacts stay at rest).
constexpr float kBounceSpeed = 2.0f * PhysicsProps::kGravity * static_cast<float>(PhysicsProps::kTick) /
                               static_cast<float>(PhysicsProps::kSubsteps);

float number(const formats::SurfaceProperty& s, std::string_view key, float fallback) {
    const auto& v = s.all(key);
    return v.empty() ? fallback : std::strtof(v.front().c_str(), nullptr);
}
// What NPCs and props rest on: the world, brush entities, props (not NPCs).
// Source's impact damage tables (impactdamagetable_t; vampire.dll's
// 0x1057d268 for the player, 0x1057d360 for NPCs and all else).
struct ImpactEntry {
    float impulse, damage;
};
struct ImpactTable {
    std::vector<ImpactEntry> linear, angular;
    float min_speed_sqr, min_rot_speed_sqr, min_mass, small_mass_max, small_mass_cap, small_mass_min_speed_sqr,
        large_mass_min, large_mass_scale;
};
const ImpactTable kPlayerImpactTable{{{22500, 0}, {62500, 10}, {202500, 20}, {302500, 50}, {490000, 100}, {1000000, 500}},
                                     {{10000, 10}, {22500, 20}, {40000, 50}, {90000, 500}},
                                     576, 129600, 2, 5, 1, 1296, 0, 1};
const ImpactTable kNpcImpactTable{{{22500, 5}, {62500, 10}, {122500, 50}, {250000, 100}, {1000000, 500}},
                                  {{10000, 10}, {22500, 25}, {40000, 50}, {62500, 500}},
                                  576, 129600, 2, 5, 2, 1296, 500, 4};

constexpr float kSquareMetresPerSquareInch = 0.0254f * 0.0254f;

// ReadDamageTable: the damage of the last entry whose impulse it reaches.
float read_damage_table(const std::vector<ImpactEntry>& table, float impulse) {
    float damage = 0;
    for (const ImpactEntry& e : table) {
        if (impulse < e.impulse) {
            break;
        }
        damage = e.damage;
    }
    return damage;
}

// The player and NPCs (contents::Monster) stand in a body's way too.
constexpr std::int32_t kMask = contents::Solid | contents::Window | contents::Grate | contents::Moveable |
                               contents::Debris | contents::Monster;

// A body's model posed with its mass centre at `x`, turned by `q`.
Transform model_pose(const PhysicsProps::Body& b, const Vec3& x, const Quat& q) {
    Transform t;
    t.rotation = to_rotation(q);
    const Vec3 back = rotate(q, b.com);
    t.translation = {x[0] - back[0], x[1] - back[1], x[2] - back[2]};
    return t;
}

// The entity's pose now: its map pose, then its motion.
Transform pose_of(const World& world, EntityId id, const Transform& map_pose) {
    const auto moved = world.render_transform(id);
    return moved ? moved->after(map_pose) : map_pose;
}

} // namespace

const PhysicsHandRules::Strength& PhysicsHandRules::row(int strength) const {
    return strengths[static_cast<std::size_t>(std::clamp(strength, 1, 10) - 1)];
}

PhysicsHandRules PhysicsHandRules::from_rules_txt(const formats::KvDocument& doc) {
    PhysicsHandRules r;
    // KeyValues' GetInt and GetFloat: "45.36" read as a whole number is 45.
    const auto integer = [&](const std::string& path, int fallback) {
        const std::string_view v = formats::vdata_lookup(doc, path);
        return v.empty() ? fallback : std::atoi(std::string(v).c_str());
    };
    const std::string hand = "RuleData/Physics_Hand/";
    r.min_distance = integer(hand + "Hand_Min_Distance", r.min_distance);
    r.initial_distance = integer(hand + "Hand_Initial_Distance", r.initial_distance);
    r.hold_distance = integer(hand + "Hand_Hold_Distance", r.hold_distance);
    r.damping = integer(hand + "Hand_Damping", r.damping);
    for (std::size_t i = 0; i < r.strengths.size(); ++i) {
        const std::string row = hand + "Strength_" + std::to_string(i + 1) + "/";
        Strength& s = r.strengths[i];
        s.mass = integer(row + "mass", s.mass);
        s.vel = integer(row + "vel", s.vel);
        s.force = formats::vdata_number(doc, row + "force", s.force);
        s.torque = integer(row + "torque", s.torque);
        s.glue_radius = integer(row + "glueradius", s.glue_radius);
        s.encumbrance = static_cast<float>(integer(row + "encumbranceMod", static_cast<int>(s.encumbrance)));
    }
    return r;
}

std::optional<PhysicsShape> PhysicsShape::load(const vfs::GameFileSystem& files, std::string_view model) {
    std::string path = formats::normalize_game_path(model);
    if (path.size() < 4) {
        return std::nullopt;
    }
    path.replace(path.size() - 4, 4, ".phy");
    const auto data = files.read(path);
    if (!data) {
        return std::nullopt;
    }
    formats::PhyFile phy;
    try {
        phy = formats::parse_phy(*data);
    } catch (const formats::FormatError&) {
        return std::nullopt;
    }
    return from_phy(phy);
}

std::optional<PhysicsShape> PhysicsShape::from_brush(const formats::BspFile& bsp, std::size_t model) {
    for (const formats::BspCollisionModel& cm : bsp.collision) {
        if (cm.model != static_cast<std::int32_t>(model)) {
            continue;
        }
        formats::PhyFile phy;
        phy.solids = cm.solids;
        for (const formats::KvNode& block : cm.text.roots) {
            if (!block.is_block || !formats::iequals(block.key, "solid")) {
                continue;
            }
            formats::PhySolidInfo info;
            const auto text = [&](std::string_view key) {
                const formats::KvNode* n = block.find(key);
                return n && !n->is_block ? n->value : std::string();
            };
            info.index = std::atoi(text("index").c_str());
            info.mass = static_cast<float>(std::atof(text("mass").c_str()));
            info.surface_prop = text("surfaceprop");
            phy.solid_info.push_back(std::move(info));
        }
        return from_phy(phy);
    }
    return std::nullopt;
}

std::optional<PhysicsShape> PhysicsShape::from_phy(const formats::PhyFile& phy) {
    PhysicsShape out;
    // Candidates: the hull's corners, and the middles of its faces and
    // edges, so two boxes turned against each other, meeting edge to edge
    // with no corner in the other, still find each other.
    std::vector<formats::Vec3> all, surface;
    for (const auto& solid : phy.solids) {
        for (const auto& piece : solid.pieces) {
            all.insert(all.end(), piece.vertices.begin(), piece.vertices.end());
            for (const auto& tri : piece.triangles) {
                if (tri[0] >= piece.vertices.size() || tri[1] >= piece.vertices.size() || tri[2] >= piece.vertices.size()) {
                    continue;
                }
                const auto& a = piece.vertices[tri[0]];
                const auto& b = piece.vertices[tri[1]];
                const auto& c = piece.vertices[tri[2]];
                surface.push_back({(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3});
                for (const auto& [u, v] : {std::pair{&a, &b}, std::pair{&b, &c}, std::pair{&c, &a}}) {
                    surface.push_back({((*u)[0] + (*v)[0]) / 2, ((*u)[1] + (*v)[1]) / 2, ((*u)[2] + (*v)[2]) / 2});
                }
            }
        }
    }
    if (all.empty()) {
        return std::nullopt;
    }
    const std::size_t corners = all.size();
    all.insert(all.end(), surface.begin(), surface.end());
    // The mass centre: the solids', weighed by their masses.
    float total = 0;
    formats::Vec3 centre{};
    for (const auto& info : phy.solid_info) {
        if (info.index < 0 || static_cast<std::size_t>(info.index) >= phy.solids.size()) {
            continue;
        }
        const float m = std::max(info.mass, 0.0f);
        for (std::size_t k = 0; k < 3; ++k) {
            centre[k] += phy.solids[static_cast<std::size_t>(info.index)].mass_center[k] * std::max(m, 1e-3f);
        }
        total += m;
    }
    float weights = 0;
    for (const auto& info : phy.solid_info) {
        if (info.index >= 0 && static_cast<std::size_t>(info.index) < phy.solids.size()) {
            weights += std::max(std::max(info.mass, 0.0f), 1e-3f);
        }
    }
    if (weights > 0) {
        out.mass_center = {centre[0] / weights, centre[1] / weights, centre[2] / weights};
    } else {
        out.mass_center = phy.solids.front().mass_center;
    }
    out.mass = total > 0 ? total : std::max(phy.edit.total_mass, 1.0f);
    if (!phy.solid_info.empty()) {
        out.surface_prop = phy.solid_info.front().surface_prop;
        out.damping = phy.solid_info.front().damping;
        out.rot_damping = phy.solid_info.front().rotation_damping;
    }
    formats::Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto& p : all) {
        for (std::size_t k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
        }
    }
    out.extent = {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]};
    for (const auto& p : all) {
        out.reach = std::max(out.reach, length(sub(p, out.mass_center)));
    }
    out.breaks = phy.breaks;
    // The corners that stand out most: the farthest from the middle first,
    // then each time the one farthest from those taken.
    const formats::Vec3 mid{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    std::vector<float> nearest(all.size(), 1e30f);
    std::size_t pick = 0;
    float far = -1;
    for (std::size_t i = 0; i < corners; ++i) {
        const float d = length(sub(all[i], mid));
        if (d > far) {
            far = d;
            pick = i;
        }
    }
    while (out.points.size() < kMaxPoints) {
        out.points.push_back(all[pick]);
        float best = -1;
        std::size_t next = pick;
        for (std::size_t i = 0; i < all.size(); ++i) {
            nearest[i] = std::min(nearest[i], length(sub(all[i], all[pick])));
            if (nearest[i] > best) {
                best = nearest[i];
                next = i;
            }
        }
        if (best < 0.5f) {
            break; // The rest lie on top of those taken.
        }
        pick = next;
    }
    // A round one's other corners: lying on its side, it sank in between
    // those taken (until 2027-01-01).
    while (out.points.size() < kMaxCorners) {
        const auto last = nearest.begin() + static_cast<std::ptrdiff_t>(corners);
        const auto farthest = std::max_element(nearest.begin(), last);
        if (*farthest <= kCornerGap) {
            break;
        }
        const formats::Vec3 taken = all[static_cast<std::size_t>(farthest - nearest.begin())];
        out.points.push_back(taken);
        for (std::size_t i = 0; i < corners; ++i) {
            nearest[i] = std::min(nearest[i], length(sub(all[i], taken)));
        }
    }
    return out;
}

void PhysicsProps::add(World& world, EntityId id, const PhysicsShape& shape, bool held) {
    const Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    Body b;
    // A brush entity's model is placed by its origin alone (as World::trace
    // places it); a model's by its angles too.
    const bool brush = e->value("model").starts_with("*");
    formats::Vec3 angles{};
    if (!brush) {
        std::sscanf(std::string(e->value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    }
    b.map_pose = angle_pose(e->origin(), angles);
    b.com = shape.mass_center;
    b.mass = shape.mass;
    if (brush) {
        // CPhysBox's VPhysicsInitNormal (0x1004e500): times "massbias",
        // then "override_mass", within 1 to 1,000,000 kg.
        if (const float bias = e->number("massbias"); bias > 0) {
            b.mass *= bias;
        }
        if (const float m = e->number("override_mass"); m > 0) {
            b.mass = m;
        }
        b.mass = std::clamp(b.mass, 1.0f, 1000000.0f);
    } else {
        if (const float m = e->number("override_mass"); m > 0) {
            b.mass = m;
        }
        // As CPhysicsProp's CreateVPhysics clamps it (vampire.dll 0x10191602).
        b.mass = std::clamp(b.mass, 0.5f, 1000000.0f);
    }
    const formats::SurfaceProperty& material = world.surface_properties().find(shape.surface_prop);
    b.surface = shape.surface_prop;
    b.friction = number(material, "friction", 0.8f);
    b.elasticity = number(material, "elasticity", 0.25f);
    b.damping = shape.damping;
    b.rot_damping = shape.rot_damping;
    // A box's inertia, of the hull's size (at least a few units each way).
    const float x = std::max(shape.extent[0], 4.0f), y = std::max(shape.extent[1], 4.0f),
                z = std::max(shape.extent[2], 4.0f);
    b.inv_inertia = {12.0f / (b.mass * (y * y + z * z)), 12.0f / (b.mass * (x * x + z * z)),
                     12.0f / (b.mass * (x * x + y * y))};
    for (const auto& p : shape.points) {
        b.points.push_back(sub(p, b.com));
        b.radius = std::max(b.radius, length(b.points.back()));
    }
    b.reach = std::max(b.radius, shape.reach);
    b.buried.assign(b.points.size(), false);
    b.outside.assign(b.points.size(), {});
    b.touching.assign(b.points.size(), {});
    const Transform pose = pose_of(world, id, b.map_pose);
    b.q = from_rotation(pose.rotation);
    b.x = pose.apply(b.com);
    b.x_prev = b.x;
    b.q_prev = b.q;
    const int flags = e->spawnflags();
    b.held = held;
    if (e->classname() == "prop_physics") {
        // (Spawnflag 8 freezes nothing in Bloodlines: CPhysicsProp's Spawn,
        // 0x10191450, only withholds an AddFlag2(2) that Source's unused
        // gravity gun reads, 0x10411175.)
        b.frozen = held;
        // Spawnflag 4: debris (CPhysicsProp's Spawn, 0x10191450, sets its
        // collision group to COLLISION_GROUP_DEBRIS).
        b.debris = (flags & 4) != 0;
    } else if (e->classname() == "func_physbox") {
        // CPhysBox's Spawn (0x1004e260): spawnflag 16 debris.
        b.frozen = held;
        b.debris = (flags & 16) != 0;
    } else if (e->classname() == "func_pushable") {
        // CPushable's CreateVPhysics (0x1010f3d0): SetMass and SetDamping
        // with its own keys (their defaults, 0x1010f130).
        const auto key = [&](const char* name, float fallback) {
            return e->value(name).empty() ? fallback : e->number(name);
        };
        const float was = b.mass;
        b.mass = std::clamp(key("mass", 30.0f), 1.0f, 1000000.0f);
        for (float& i : b.inv_inertia) {
            i *= was / b.mass;
        }
        b.damping = key("speed_damp", 0.1f);
        b.rot_damping = key("rotate_damp", 0.1f);
        b.family = id;
        b.frozen = held;
    } else {
        b.frozen = held; // Made by phys_convert: as it says (World::convert_to_physics).
    }
    // Corners on (or a hair in) what they rest on are traced from a little
    // inside the body, which is outside that; those deep in something are
    // left be until they come out. (Traced against what is near it alone.)
    {
        Vec3 lo = b.x, hi = b.x;
        for (const Vec3& p : b.points) {
            const Vec3 c = vadd(b.x, rotate(b.q, p));
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], c[k]);
                hi[k] = std::max(hi[k], c[k]);
            }
        }
        const float pad = kSkin + 2.0f;
        world.focus_traces({lo[0] - pad, lo[1] - pad, lo[2] - pad}, {hi[0] + pad, hi[1] + pad, hi[2] + pad});
    }
    for (std::size_t i = 0; i < b.points.size(); ++i) {
        const Vec3 p = vadd(b.x, rotate(b.q, b.points[i]));
        const auto free = free_point(world, id, b, p);
        b.buried[i] = !free;
        b.outside[i] = free.value_or(p);
        b.began_buried = b.began_buried || !free;
    }
    if (!e->created()) {
        std::vector<World::SolidEdge> edges;
        world.solid_edges(id, {b.x[0] - b.reach, b.x[1] - b.reach, b.x[2] - b.reach},
                          {b.x[0] + b.reach, b.x[1] + b.reach, b.x[2] + b.reach}, mask_of(b), b.family, edges);
        const Transform at = model_pose(b, b.x, b.q);
        for (const World::SolidEdge& edge : edges) {
            if (const auto cut = world.cut_body(id, at, at, edge); cut && cut->depth > kEdgeSlop) {
                b.edges_from_start.emplace_back(edge.a, edge.b);
            }
        }
    }
    world.unfocus_traces();
    // Made asleep (spawnflag 1), else woken (vampire.dll's
    // VPhysicsInitNormal, 0x100a5ea0, wakes the body unless the prop asks
    // to start asleep; CPhysBox's CreateVPhysics, 0x1004e430, the same):
    // it falls or settles from the first tick.
    b.asleep = (flags & 1) != 0 && (e->classname() == "prop_physics" || e->classname() == "func_physbox");
    if (b.debris) {
        debris_.insert(id);
    } else {
        debris_.erase(id);
    }
    bodies_[id] = std::move(b);
}

void PhysicsProps::pair_overlaps(const World& world) {
    overlapping_.clear();
    for (const auto& [id, b] : bodies_) {
        for (const auto& [other, o] : bodies_) {
            if (other == id || length(sub(o.x, b.x)) > b.radius + o.radius) {
                continue;
            }
            for (std::size_t i = 0; i < b.points.size(); ++i) {
                // Deep in it, not a hair (a jar set a little into its
                // pedestal still stands on it): 2 units further into this
                // body is in the other too.
                const Vec3 c = corner(b, i);
                const Vec3 to = sub(b.x, c);
                const float l = length(to);
                const Vec3 deeper = l > 2.0f ? vadd(c, scale(to, 2.0f / l)) : b.x;
                if (world.trace_prop(other, c, c).start_solid && world.trace_prop(other, deeper, deeper).start_solid) {
                    overlapping_.insert({std::min(id, other), std::max(id, other)});
                    break;
                }
            }
        }
    }
}

const PhysicsProps::Body* PhysicsProps::body(EntityId id) const {
    const auto it = bodies_.find(id);
    return it == bodies_.end() ? nullptr : &it->second;
}

std::size_t PhysicsProps::awake(const World& world) const {
    return static_cast<std::size_t>(std::count_if(bodies_.begin(), bodies_.end(), [&](const auto& kv) {
        const Entity* e = world.entity(kv.first);
        return !kv.second.asleep && !kv.second.frozen && e && !e->removed() && !e->hidden();
    }));
}

void PhysicsProps::wake(EntityId id) {
    if (auto it = bodies_.find(id); it != bodies_.end() && !it->second.frozen) {
        it->second.asleep = false;
        it->second.still = 0;
    }
}

void PhysicsProps::set_thrust(EntityId id) {
    if (auto it = bodies_.find(id); it != bodies_.end()) {
        it->second.thrust = true;
    }
}

void PhysicsProps::sleep(EntityId id) {
    if (auto it = bodies_.find(id); it != bodies_.end()) {
        it->second.asleep = true;
        it->second.v = it->second.w = {};
    }
}

void PhysicsProps::set_frozen(EntityId id, bool frozen) {
    if (auto it = bodies_.find(id); it != bodies_.end() && !it->second.held) {
        it->second.frozen = frozen;
        it->second.v = it->second.w = {};
        if (!frozen) {
            wake(id);
        }
    }
}

bool PhysicsProps::add_constraint(const ConstraintSpec& spec) {
    const auto a = bodies_.find(spec.a);
    if (a == bodies_.end() || spec.a == spec.b) {
        return false;
    }
    remove_constraint(spec.entity);
    Constraint c;
    c.spec = spec;
    const Vec3 origin{spec.origin[0], spec.origin[1], spec.origin[2]};
    const Vec3 axis{spec.axis[0], spec.axis[1], spec.axis[2]};
    const Body& ba = a->second;
    c.local_a = rotate(conj(ba.q), sub(origin, ba.x));
    c.axis_a = rotate(conj(ba.q), axis);
    if (const auto b = bodies_.find(spec.b); b != bodies_.end()) {
        const Body& bb = b->second;
        c.local_b = rotate(conj(bb.q), sub(origin, bb.x));
        c.axis_b = rotate(conj(bb.q), axis);
        c.rel = mul(conj(ba.q), bb.q);
    } else {
        c.spec.b = kWorld;
        c.local_b = origin;
        c.axis_b = axis;
        c.rel = conj(ba.q);
    }
    if (spec.no_collide && c.spec.b != kWorld) {
        const auto pair = std::pair{std::min(spec.a, spec.b), std::max(spec.a, spec.b)};
        c.added_apart = overlapping_.insert(pair).second;
    }
    // A constrained body is held by the constraint now, not as placed.
    bodies_.at(spec.a).held = false;
    if (c.spec.b != kWorld) {
        bodies_.at(c.spec.b).held = false;
    }
    constraints_.push_back(c);
    tethers_dirty_ = true;
    return true;
}

void PhysicsProps::remove_constraint(EntityId entity) {
    for (auto it = constraints_.begin(); it != constraints_.end();) {
        if (it->spec.entity != entity) {
            ++it;
            continue;
        }
        if (it->added_apart) {
            overlapping_.erase({std::min(it->spec.a, it->spec.b), std::max(it->spec.a, it->spec.b)});
        }
        wake(it->spec.a);
        if (it->spec.b != kWorld) {
            wake(it->spec.b);
        }
        it = constraints_.erase(it);
        tethers_dirty_ = true;
    }
}

void PhysicsProps::set_constraint_active(EntityId entity, bool active) {
    for (Constraint& c : constraints_) {
        if (c.spec.entity == entity && c.spec.active != active) {
            c.spec.active = active;
            tethers_dirty_ = true;
            wake(c.spec.a);
            if (c.spec.b != kWorld) {
                wake(c.spec.b);
            }
        }
    }
}

bool PhysicsProps::held_by_constraint(EntityId body) const {
    return std::any_of(constraints_.begin(), constraints_.end(), [&](const Constraint& c) {
        return c.spec.active && (c.spec.a == body || c.spec.b == body);
    });
}

bool PhysicsProps::has_constraint(EntityId entity) const {
    return std::any_of(constraints_.begin(), constraints_.end(), [&](const Constraint& c) { return c.spec.entity == entity; });
}

void PhysicsProps::solve_constraints(float h) {
    // OpenBL's (Ipion's constraint solver not read): each substep, as a
    // position-based constraint, the two moved by their masses and turns,
    // half the way each pass, eight passes (a point held far from the mass
    // centre, a hook on a long chain, overshoots under whole steps).
    constexpr int kIterations = 8;
    for (int pass = 0; pass < kIterations; ++pass) {
    const float relax = pass + 1 < kIterations ? 0.5f : 1.0f; // The last pass whole.
    for (Constraint& c : constraints_) {
        if (!c.spec.active) {
            continue;
        }
        Body* a = &bodies_.at(c.spec.a);
        Body* b = c.spec.b != kWorld ? &bodies_.at(c.spec.b) : nullptr;
        const bool a_moves = !a->frozen && !a->asleep;
        const bool b_moves = b && !b->frozen && !b->asleep;
        if (!a_moves && !b_moves) {
            continue;
        }
        // The point: where each side holds it brought together.
        const Vec3 pa = vadd(a->x, rotate(a->q, c.local_a));
        const Vec3 pb = b ? vadd(b->x, rotate(b->q, c.local_b)) : c.local_b;
        const Vec3 d = sub(pb, pa);
        if (const float len = length(d); len > 1e-5f) {
            const Vec3 n = scale(d, 1.0f / len);
            const Vec3 ra = sub(pa, a->x);
            float w = 0;
            if (a_moves) {
                const Vec3 an = cross(ra, n);
                w += 1.0f / a->mass + dot(an, inv_inertia_world(*a, an));
            }
            Vec3 rb{};
            if (b_moves) {
                rb = sub(pb, b->x);
                const Vec3 bn = cross(rb, n);
                w += 1.0f / b->mass + dot(bn, inv_inertia_world(*b, bn));
            }
            // Half of it each pass (the turn a long lever gives overshoots).
            const float lambda = relax * len / w;
            if (a_moves) {
                a->x = vadd(a->x, scale(n, lambda / a->mass));
                a->q = turned(a->q, inv_inertia_world(*a, cross(ra, scale(n, lambda))));
            }
            if (b_moves) {
                b->x = sub(b->x, scale(n, lambda / b->mass));
                b->q = turned(b->q, inv_inertia_world(*b, cross(rb, scale(n, -lambda))));
            }
            c.force += lambda;
        }
        // The turn: welded, b keeps its turn in a's frame; hinged, the two
        // axes kept one.
        Vec3 r{};
        if (c.spec.kind == ConstraintKind::Fixed) {
            if (b) {
                // To turn b by (and a the other way).
                r = rotation_vector(mul(mul(a->q, c.rel), conj(b->q)));
            } else {
                // a's turn kept as it was (its conjugate stored): a turns by -r.
                r = scale(rotation_vector(mul(conj(c.rel), conj(a->q))), -1.0f);
            }
        } else if (c.spec.kind == ConstraintKind::Hinge) {
            const Vec3 aa = rotate(a->q, c.axis_a);
            const Vec3 ab = b ? rotate(b->q, c.axis_b) : c.axis_b;
            r = cross(ab, aa); // Turning b by +r (a by -r) brings them together.
        }
        if (const float angle = length(r); angle > 1e-6f) {
            const Vec3 n = scale(r, 1.0f / angle);
            float w = 0;
            if (a_moves) {
                w += dot(n, inv_inertia_world(*a, n));
            }
            if (b_moves) {
                w += dot(n, inv_inertia_world(*b, n));
            }
            if (w > 0) {
                const float lambda = relax * angle / w;
                if (a_moves) {
                    a->q = turned(a->q, inv_inertia_world(*a, scale(n, -lambda)));
                }
                if (b_moves) {
                    b->q = turned(b->q, inv_inertia_world(*b, scale(n, lambda)));
                }
                c.torque += lambda;
            }
        }
    }
    }
    (void)h;
    if (tethers_dirty_) {
        build_tethers();
    }
    solve_tethers();
}

void PhysicsProps::build_tethers() {
    tethers_.clear();
    tethers_dirty_ = false;
    // Each body's way to the world, fewest links first: the point it hangs
    // by, the world's point at the top, how far the rigid links between
    // reach (each from the point it hangs by to the point it holds the next
    // by), and those links.
    struct Reach {
        Vec3 local{}, anchor{};
        float length = 0;
        std::vector<std::size_t> links;
    };
    std::map<EntityId, Reach> reached;
    std::vector<EntityId> queue;
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        const Constraint& c = constraints_[i];
        if (c.spec.active && c.spec.b == kWorld && bodies_.count(c.spec.a) && !reached.count(c.spec.a)) {
            reached[c.spec.a] = {c.local_a, c.local_b, 0.0f, {i}};
            queue.push_back(c.spec.a);
        }
    }
    for (std::size_t next = 0; next < queue.size(); ++next) {
        const EntityId p = queue[next];
        for (std::size_t i = 0; i < constraints_.size(); ++i) {
            const Constraint& c = constraints_[i];
            if (!c.spec.active || c.spec.b == kWorld || (c.spec.a != p && c.spec.b != p)) {
                continue;
            }
            const EntityId other = c.spec.a == p ? c.spec.b : c.spec.a;
            if (reached.count(other) || !bodies_.count(other)) {
                continue;
            }
            const Reach& from = reached.at(p);
            Reach r;
            r.local = c.spec.a == p ? c.local_b : c.local_a;
            r.anchor = from.anchor;
            r.length = from.length + length(sub(c.spec.a == p ? c.local_a : c.local_b, from.local));
            r.links = from.links;
            r.links.push_back(i);
            reached[other] = std::move(r);
            queue.push_back(other);
        }
    }
    for (const auto& [id, r] : reached) {
        if (r.links.size() >= 2) { // (One link: the constraint itself holds it.)
            tethers_.push_back({id, r.local, r.anchor, r.length, r.links});
        }
    }
}

void PhysicsProps::solve_tethers() {
    for (const Tether& t : tethers_) {
        const auto it = bodies_.find(t.body);
        if (it == bodies_.end() || it->second.frozen || it->second.asleep) {
            continue;
        }
        Body& b = it->second;
        const Vec3 p = vadd(b.x, rotate(b.q, t.local));
        const Vec3 d = sub(t.anchor, p);
        const float len = length(d);
        if (len <= t.length || len < 1e-5f) {
            continue;
        }
        // Back to the length the links reach, at the point it hangs by: its
        // weight, through them all.
        const Vec3 n = scale(d, 1.0f / len);
        const Vec3 r = sub(p, b.x);
        const Vec3 rn = cross(r, n);
        const float lambda = (len - t.length) / (1.0f / b.mass + dot(rn, inv_inertia_world(b, rn)));
        b.x = vadd(b.x, scale(n, lambda / b.mass));
        b.q = turned(b.q, inv_inertia_world(b, cross(r, scale(n, lambda))));
        for (const std::size_t i : t.links) {
            constraints_[i].force += lambda;
        }
    }
}

void PhysicsProps::check_constraints() {
    // OpenBL's: the correction a tick asked for, as a force (kg·units/s²),
    // against the limit; the original's limits are pounds (lbs2kg), taken as
    // the weight the constraint holds (times sv_gravity).
    const float h = static_cast<float>(kTick / kSubsteps);
    for (auto it = constraints_.begin(); it != constraints_.end();) {
        Constraint& c = *it;
        const float force = c.force / (h * h * kSubsteps), torque = c.torque / (h * h * kSubsteps);
        c.force = c.torque = 0;
        if ((c.spec.force_limit > 0 && force > c.spec.force_limit) ||
            (c.spec.torque_limit > 0 && torque > c.spec.torque_limit)) {
            const EntityId entity = c.spec.entity;
            broken_.push_back(entity);
            remove_constraint(entity);
            it = constraints_.begin(); // (remove_constraint erased it.)
            continue;
        }
        ++it;
    }
}

std::optional<PhysicsProps::Body::Rest> PhysicsProps::rest_on(World& world, const Body& b, EntityId on) const {
    const Entity* e = world.entity(on);
    if (!e || e->removed() || e->hidden()) {
        return std::nullopt;
    }
    Body::Rest rest;
    rest.on = on;
    if (const Player* p = world.player(); p && p->id() == on) {
        if (p->dead()) {
            return std::nullopt;
        }
        const formats::Vec3 at = p->feet();
        rest.at = sub(b.x, Vec3{at[0], at[1], at[2]});
        rest.high = p->maxs()[2];
        return rest;
    }
    if (npc_solid_class(e->classname())) {
        if (const Character* c = world.character(on); c && dead(*c)) {
            return std::nullopt;
        }
        const formats::Vec3 at = e->position(); // (Not its turn: its hull stays square.)
        rest.at = sub(b.x, Vec3{at[0], at[1], at[2]});
        rest.high = npc_hull(*e).maxs[2];
        return rest;
    }
    const formats::Vec3 origin = e->origin();
    const Transform pose = world.render_transform(on).value_or(Transform{});
    // From its origin, and against its turn since the map placed it.
    const formats::Vec3 at = pose.apply(origin);
    const Vec3 away = sub(b.x, Vec3{at[0], at[1], at[2]});
    rest.at = rotate(conj(from_rotation(pose.rotation)), away);
    return rest;
}

void PhysicsProps::wake_unheld(World& world, std::uint64_t tick) {
    // Farther than this (units) it has left: more than the jostling of a
    // stack (hw_warrens_5's barrels, at 1, woke each other for ever), or an
    // NPC's swaying on the spot.
    constexpr float kLeft = 4.0f;
    for (auto& [id, b] : bodies_) {
        if (!b.asleep || b.frozen || b.rests.empty()) {
            continue;
        }
        // Another body that only moved rouses it twice in a row:
        // la_hospital_1's morgue trays, which the map places through one
        // another, creep and would rouse each other on and on.
        if (tick - b.slept_tick > static_cast<std::uint64_t>(5.0 / kTick)) {
            b.roused = 0;
        }
        bool wakes = false;
        bool by_body = false;
        for (const Body::Rest& r : b.rests) {
            const auto now = rest_on(world, b, r.on);
            if (now && length(sub(now->at, r.at)) < kLeft && std::abs(now->high - r.high) < kLeft) {
                continue;
            }
            (now && bodies_.count(r.on) ? by_body : wakes) = true;
        }
        if (wakes || (by_body && b.roused < 2)) {
            b.roused += wakes ? 0 : 1;
            b.rests.clear();
            b.anchor.clear();
            wake(id);
        }
    }
}

void PhysicsProps::note_riders(World& world, EntityId on) {
    for (auto& [id, b] : bodies_) {
        if (id == on || !b.asleep || b.frozen || b.stepped || apart(id, on)) {
            continue;
        }
        // (Bodies far from it are not traced; brush entities and other
        // props without a body have no size here.)
        if (const auto it = bodies_.find(on);
            it != bodies_.end() && length(sub(it->second.x, b.x)) > it->second.reach + b.radius + 2.0f) {
            continue;
        }
        if (std::any_of(b.rests.begin(), b.rests.end(), [&](const Body::Rest& r) { return r.on == on; })) {
            continue;
        }
        for (std::size_t i = 0; i < b.points.size(); ++i) {
            const Vec3 c = corner(b, i);
            if (c[2] > b.x[2]) {
                continue;
            }
            const Trace t = world.trace_prop(on, vadd(c, Vec3{0, 0, 1.0f}), vadd(c, Vec3{0, 0, -2.0f}));
            if (t.start_solid || (t.fraction < 1.0f && t.normal[2] > 0.5f)) {
                if (const auto rest = rest_on(world, b, on)) {
                    b.rests.push_back(*rest);
                }
                break;
            }
        }
    }
}

void PhysicsProps::remove(EntityId id) {
    if (carry_ && carry_->body == id) {
        carry_.reset();
    }
    links_.erase(id);
    ignores_.erase(id);
    // Its constraints go with it.
    std::vector<EntityId> held;
    for (const Constraint& c : constraints_) {
        if (c.spec.a == id || c.spec.b == id) {
            held.push_back(c.spec.entity);
        }
    }
    for (const EntityId e : held) {
        remove_constraint(e);
    }
    bodies_.erase(id);
    debris_.erase(id);
    for (auto it = overlapping_.begin(); it != overlapping_.end();) {
        it = it->first == id || it->second == id ? overlapping_.erase(it) : std::next(it);
    }
}

void PhysicsProps::set_debris(EntityId id, bool debris) {
    const auto it = bodies_.find(id);
    if (it == bodies_.end()) {
        return;
    }
    it->second.debris = debris;
    if (debris) {
        debris_.insert(id);
    } else {
        debris_.erase(id);
    }
}

formats::Vec3 PhysicsProps::velocity_at(EntityId id, const formats::Vec3& at) const {
    const auto it = bodies_.find(id);
    if (it == bodies_.end()) {
        return {};
    }
    const Body& b = it->second;
    return vadd(b.v, cross(b.w, sub(at, b.x)));
}

void PhysicsProps::note_pushed(World& world, EntityId id, EntityId who) {
    if (const auto it = bodies_.find(id); it != bodies_.end()) {
        it->second.pushed_by = who;
        it->second.pushed_at = world.time();
    }
}

void PhysicsProps::set_thrown(EntityId id, bool thrown) {
    if (const auto it = bodies_.find(id); it != bodies_.end()) {
        it->second.thrown = thrown;
    }
}

void PhysicsProps::set_velocity(EntityId id, const Vec3& v, const Vec3& w) {
    const auto it = bodies_.find(id);
    if (it == bodies_.end() || it->second.frozen) {
        return;
    }
    wake(id);
    it->second.v = v;
    it->second.w = w;
}

std::int32_t PhysicsProps::mask_of(const Body& b) {
    // Source's CGameRules::ShouldCollide: debris collides with the world
    // and with what is not in a group of its own (props), not with debris,
    // the player or NPCs.
    return b.debris ? kMask & ~(contents::Debris | contents::Monster) : kMask;
}

void PhysicsProps::push_by_damage(World& world, EntityId id, float points, int bits, const formats::Vec3& from,
                                  EntityId attacker) {
    constexpr float kDamageForce = 100.0f, kPushScale = 1.0f; // phys_pushscale.
    const auto it = bodies_.find(id);
    if (it == bodies_.end() || it->second.frozen || points <= 0) {
        return;
    }
    const float force = points * kDamageForce * kPushScale;
    const Vec3 centre = it->second.x;
    // (Debris in the mask: blows and blasts move gibs too.)
    const Trace t = world.trace(from, centre, {0, 0, 0}, {0, 0, 0}, contents::Solid | contents::Debris, attacker);
    if (t.fraction < 1.0f && !t.start_solid) {
        if (t.entity != static_cast<std::int32_t>(id)) {
            return; // Something else in the way.
        }
        push(id, t.end, {-t.normal[0] * force, -t.normal[1] * force, -t.normal[2] * force});
        return;
    }
    if (bits & (damage_bits::Bullet | damage_bits::Buckshot)) {
        return;
    }
    Vec3 dir = sub(centre, from);
    const float len = length(dir);
    if (len < 1e-3f) {
        return;
    }
    push(id, centre, scale(dir, force / len));
}

void PhysicsProps::push(EntityId id, const formats::Vec3& at, const formats::Vec3& impulse) {
    const auto it = bodies_.find(id);
    if (it == bodies_.end() || it->second.frozen) {
        return;
    }
    Body& b = it->second;
    wake(id);
    b.v = vadd(b.v, scale(impulse, 1.0f / b.mass));
    b.w = vadd(b.w, inv_inertia_world(b, cross(sub(at, b.x), impulse)));
}

void PhysicsProps::sync(const World& world, EntityId id) {
    const auto it = bodies_.find(id);
    if (it == bodies_.end()) {
        return;
    }
    Body& b = it->second;
    const Transform pose = pose_of(world, id, b.map_pose);
    b.q = from_rotation(pose.rotation);
    b.x = pose.apply(b.com);
    b.x_prev = b.x;
    b.q_prev = b.q;
    b.outside.resize(b.points.size());
    b.touching.assign(b.points.size(), {});
    for (std::size_t i = 0; i < b.points.size(); ++i) {
        b.outside[i] = corner(b, i);
    }
}

std::optional<formats::Vec3> PhysicsProps::free_point(const World& world, EntityId id, const Body& b,
                                                      const formats::Vec3& p) {
    // The corner itself, else points on the way to the mass centre: the
    // body's own inside is clear of what it touches.
    for (const float f : {0.0f, 0.03f, 0.1f, 0.25f, 0.5f}) {
        const Vec3 at = vadd(p, scale(sub(b.x, p), f));
        if (!world.trace(at, at, {0, 0, 0}, {0, 0, 0}, mask_of(b), id, b.family).start_solid) {
            return at;
        }
    }
    return std::nullopt;
}

formats::Vec3 PhysicsProps::point(const Body& b, const formats::Vec3& local) {
    return vadd(b.x, rotate(b.q, local));
}

formats::Vec3 PhysicsProps::corner(const Body& b, std::size_t i) {
    return vadd(b.x, rotate(b.q, b.points[i]));
}

void PhysicsProps::place_entity(World& world, EntityId id, const Body& b) const {
    Entity* e = world.entity(id);
    if (!e) {
        return;
    }
    Transform now;
    now.rotation = to_rotation(b.q);
    const Vec3 origin = sub(b.x, rotate(b.q, b.com));
    now.translation = origin;
    e->set_motion(world, now.after(inverse(b.map_pose)));
}

std::optional<Transform> PhysicsProps::drawn_motion(const World& world, EntityId id) const {
    const Entity* e = world.entity(id);
    if (!e) {
        return std::nullopt;
    }
    if (!drawn_between() || !std::binary_search(moved_.begin(), moved_.end(), id)) {
        return e->motion(); // (The last tick did not step it.)
    }
    const auto it = bodies_.find(id);
    const auto same = [](const std::optional<Transform>& a, const std::optional<Transform>& b) {
        return a.has_value() == b.has_value() &&
               (!a || (a->rotation == b->rotation && a->translation == b->translation));
    };
    if (it == bodies_.end() || it->second.tick == 0 || it->second.tick != ticks_ || !same(e->motion(), it->second.tick_to)) {
        return e->motion();
    }
    const Body& b = it->second;
    const float t = static_cast<float>(std::clamp(carry_time_ / kTick, 0.0, 1.0));
    const Transform from = b.tick_from.value_or(Transform{});
    const Transform to = b.tick_to.value_or(Transform{});
    // The mass centre where the map has it, carried by each; the turn
    // between them taken about it.
    const formats::Vec3 c = b.map_pose.apply(b.com);
    const formats::Vec3 c0 = from.apply(c), c1 = to.apply(c);
    const Quat q0 = from_rotation(from.rotation);
    Quat q1 = from_rotation(to.rotation);
    if (q0[0] * q1[0] + q0[1] * q1[1] + q0[2] * q1[2] + q0[3] * q1[3] < 0) {
        q1 = {-q1[0], -q1[1], -q1[2], -q1[3]};
    }
    Transform out;
    out.rotation = to_rotation(normalize({q0[0] + (q1[0] - q0[0]) * t, q0[1] + (q1[1] - q0[1]) * t,
                                          q0[2] + (q1[2] - q0[2]) * t, q0[3] + (q1[3] - q0[3]) * t}));
    const formats::Vec3 turned_c = out.apply(c); // (No translation yet.)
    for (int k = 0; k < 3; ++k) {
        out.translation[k] = c0[k] + (c1[k] - c0[k]) * t - turned_c[k];
    }
    return out;
}

std::pair<float, float> PhysicsProps::surface_of(const World& world, const Trace& t) const {
    if (t.entity >= 0) {
        if (const auto it = bodies_.find(static_cast<EntityId>(t.entity)); it != bodies_.end()) {
            return {it->second.friction, it->second.elasticity};
        }
    }
    const formats::SurfaceProperty& s = world.surface(t.texinfo);
    return {number(s, "friction", 0.8f), number(s, "elasticity", 0.25f)};
}

void PhysicsProps::collide(World& world, EntityId id, Body& b, float h, std::vector<EntityId>& woken,
                           std::vector<Contact>& contacts) {
    // Only the brushes and props near where its corners went this substep.
    {
        Vec3 lo = b.x, hi = b.x;
        for (std::size_t i = 0; i < b.points.size(); ++i) {
            for (const Vec3& p : {corner(b, i), vadd(b.x_prev, rotate(b.q_prev, b.points[i])), b.outside[i]}) {
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], p[k]);
                    hi[k] = std::max(hi[k], p[k]);
                }
            }
        }
        const float pad = kSkin + 2.0f;
        world.focus_traces({lo[0] - pad, lo[1] - pad, lo[2] - pad}, {hi[0] + pad, hi[1] + pad, hi[2] + pad});
        // Nothing at all in the box its corners swept (a gib in the air):
        // one test of the box instead of a trace for each corner. (Not with
        // a displacement or a character near: the box test does not find
        // itself in those.)
        const bool buried = std::any_of(b.buried.begin(), b.buried.end(), [](bool x) { return x; });
        if (!buried && !world.focus_has_surfaces()) {
            const float m = kSkin + 0.5f;
            const formats::Vec3 mid{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
            const formats::Vec3 half{(hi[0] - lo[0]) * 0.5f + m, (hi[1] - lo[1]) * 0.5f + m, (hi[2] - lo[2]) * 0.5f + m};
            const std::int32_t box_mask = carry_ && carry_->body == id ? mask_of(b) & ~contents::Monster : mask_of(b);
            if (!world.trace(mid, mid, {-half[0], -half[1], -half[2]}, half, box_mask, id, ignored_by(id)).start_solid) {
                world.unfocus_traces();
                for (std::size_t i = 0; i < b.points.size(); ++i) {
                    b.outside[i] = corner(b, i);
                    b.touching[i] = {};
                }
                b.on_edge = false;
                return;
            }
        }
    }
    struct Unfocus {
        World& w;
        ~Unfocus() { w.unfocus_traces(); }
    } unfocus{world};
    // (What the player carries does not strike the player.)
    const std::int32_t mask = carry_ && carry_->body == id ? mask_of(b) & ~contents::Monster : mask_of(b);
    const bool constrained = held_by_constraint(id);
    const EntityId ignored = ignored_by(id); // (A character it passes through.)
    for (std::size_t i = 0; i < b.points.size(); ++i) {
        const Vec3 r = rotate(b.q, b.points[i]);
        const Vec3 p = vadd(b.x, r);
        const Vec3 before = vadd(b.x_prev, rotate(b.q_prev, b.points[i]));
        Trace t;
        if (b.buried[i]) {
            // Begun deep inside something (a chair's leg in the hull of the
            // table it is pushed under): kept out of the map's brushes, from
            // its last substep, until it comes out of the rest.
            if (const auto free = free_point(world, id, b, p)) {
                b.buried[i] = false;
                b.outside[i] = *free;
                t = world.trace(b.outside[i], p, {0, 0, 0}, {0, 0, 0}, mask, id, ignored);
            } else {
                t = world.trace(before, p, {0, 0, 0}, {0, 0, 0}, mask | contents::SkipProps, id, ignored);
                if (t.start_solid) {
                    continue;
                }
            }
        } else {
            // From where the corner was last outside everything, so a corner
            // pushed a hair into a floor is caught there, not let fall through.
            t = world.trace(b.outside[i], p, {0, 0, 0}, {0, 0, 0}, mask, id, ignored);
        }
        if (t.start_solid && !b.buried[i]) {
            // Something moved into its last place (another prop, a door):
            // from a free point inside the body instead.
            const auto free = free_point(world, id, b, p);
            if (!free) {
                continue;
            }
            b.outside[i] = *free;
            t = world.trace(*free, p, {0, 0, 0}, {0, 0, 0}, mask, id, ignored);
            if (t.start_solid) {
                continue;
            }
        }
        if (t.fraction < 1.0f && t.entity >= 0 && apart(id, static_cast<EntityId>(t.entity))) {
            // Placed overlapping it: they pass through each other, and the
            // corner goes on to what lies beyond.
            t = world.trace(b.buried[i] ? before : b.outside[i], p, {0, 0, 0}, {0, 0, 0},
                            b.buried[i] ? mask | contents::SkipProps : mask, id, static_cast<EntityId>(t.entity));
        }
        if (t.fraction >= 1.0f) {
            b.outside[i] = p;
            // Resting on a surface it touched lately: traces stop a hair
            // short of it, so a corner at rest hovers and touches only now
            // and then. Within kSkin of it, friction still holds it, against
            // the load gravity puts on it (no push out: nothing to bounce).
            const Vec3 last = b.touching[i];
            if (dot(last, last) > 0) {
                const Trace near = world.trace(p, vadd(p, scale(last, -kSkin)), {0, 0, 0}, {0, 0, 0}, mask, id, ignored);
                if (near.start_solid || near.fraction >= 1.0f) {
                    b.touching[i] = {};
                    continue;
                }
                const float load = kGravity * h * h * std::max(near.normal[2], 0.0f);
                const Vec3 moved = sub(p, before);
                const Vec3 slide = sub(moved, scale(near.normal, dot(moved, near.normal)));
                const float along = length(slide);
                if (load <= 0 || along < 1e-6f) {
                    continue;
                }
                const float mu = b.friction * surface_of(world, near).first;
                const Vec3 fix = scale(slide, -std::min(1.0f, mu * load / along));
                const float d = length(fix);
                const Vec3 dir = scale(fix, 1.0f / d);
                const Vec3 a = cross(r, dir);
                const float lambda = d / (1.0f / b.mass + dot(a, inv_inertia_world(b, a)));
                b.x = vadd(b.x, scale(dir, lambda / b.mass));
                b.q = turned(b.q, inv_inertia_world(b, cross(r, scale(dir, lambda))));
            }
            continue;
        }
        const Vec3 n = t.normal;
        b.touching[i] = n;
        // (The trace stops a hair short of the surface: no slop added, or
        // each substep's push out would be a bounce and nothing would rest.)
        const float full = dot(sub(t.end, p), n);
        b.outside[i] = t.end;
        if (full <= 0) {
            continue;
        }
        const Vec3 moved = sub(p, before);
        // What this substep's motion put in is pushed out as a contact; what
        // was in already (a prop the map overlaps with another) is eased
        // out, no faster than kEaseOut and adding no speed, or the push
        // would fling it. Not a body a constraint holds: the constraint
        // pulls it back each substep (a shutter hinged a hair into its frame,
        // sp_soc_2's shutter11), and the two would chase each other for ever,
        // the pull a speed the easing never takes back; it stays where the
        // constraint holds it.
        const float depth = std::min(full, std::max(0.0f, -dot(moved, n)));
        if (const float eased = constrained ? 0.0f : std::min(full - depth, kEaseOut * h); eased > 0) {
            b.x = vadd(b.x, scale(n, eased));
            b.x_prev = vadd(b.x_prev, scale(n, eased));
        }
        if (depth <= 0) {
            continue;
        }
        // The two materials' friction and elasticity, multiplied (OpenBL's
        // mixing; Ipion's was not read).
        const auto [friction, elasticity] = surface_of(world, t);
        const float mu = b.friction * friction;
        // Out along the surface's normal, and friction (Coulomb's): its
        // slide along the surface taken back, by no more than the push out
        // times mu, so a prop rests on a floor or a gentle slope and
        // slides down a wall.
        Vec3 fix = scale(n, depth);
        const Vec3 slide = sub(moved, scale(n, dot(moved, n)));
        if (const float along = length(slide); along > 1e-6f) {
            fix = sub(fix, scale(slide, std::min(1.0f, mu * depth / along)));
        }
        {
            Contact c;
            c.body = id;
            c.other = kNoBody;
            if (t.entity >= 0 && bodies_.count(static_cast<EntityId>(t.entity)) && !bodies_.at(static_cast<EntityId>(t.entity)).frozen) {
                c.other = static_cast<EntityId>(t.entity);
            }
            if (t.entity >= 0 && bodies_.count(static_cast<EntityId>(t.entity))) {
                const auto o = static_cast<EntityId>(t.entity);
                touched_.insert({std::min(id, o), std::max(id, o)});
            } else if (t.entity >= 0 && (t.contents & contents::Monster)) {
                touched_characters_.insert({id, static_cast<EntityId>(t.entity)});
            } else if (t.entity > 0) {
                touched_statics_.insert({id, static_cast<EntityId>(t.entity)});
            }
            c.at = t.end;
            c.n = n;
            c.closing = -dot(moved, n) / h;
            c.elasticity = b.elasticity * elasticity;
            contacts.push_back(c);
        }
        const float d = length(fix);
        if (d < 1e-5f) {
            continue;
        }
        const Vec3 dir = scale(fix, 1.0f / d);
        const Vec3 a = cross(r, dir);
        float w = 1.0f / b.mass + dot(a, inv_inertia_world(b, a));
        // Another body struck shares the correction by its mass and turn
        // (woken if it slept), so the blow carries over as momentum.
        Body* other = nullptr;
        Vec3 r2{};
        if (t.entity >= 0 && static_cast<EntityId>(t.entity) != id) {
            // (A body asleep is woken by a knock, not by a corner settling on
            // it: else two at rest on each other wake each other for ever.)
            if (auto it = bodies_.find(static_cast<EntityId>(t.entity));
                it != bodies_.end() && !it->second.frozen && (!it->second.asleep || d > kWakeDepth)) {
                other = &it->second;
                if (other->asleep) {
                    wake(static_cast<EntityId>(t.entity));
                    woken.push_back(static_cast<EntityId>(t.entity));
                }
                r2 = sub(t.end, other->x);
                const Vec3 a2 = cross(r2, dir);
                w += 1.0f / other->mass + dot(a2, inv_inertia_world(*other, a2));
            }
        }
        const float lambda = d / w;
        b.x = vadd(b.x, scale(dir, lambda / b.mass));
        b.q = turned(b.q, inv_inertia_world(b, cross(r, scale(dir, lambda))));
        if (other) {
            other->x = sub(other->x, scale(dir, lambda / other->mass));
            other->q = turned(other->q, inv_inertia_world(*other, cross(r2, scale(dir, -lambda))));
        }
    }
    collide_edges(world, id, b, h, mask, ignored, contacts);
}

// What its points do not find: an edge of something that stands still, in
// through one of its faces between them (a step's nose under a rifle, the
// rim of a table under a plank). Until 2027-01-01 such a body sank in until
// a point of its own touched. Out by the face it came in through.
void PhysicsProps::collide_edges(World& world, EntityId id, Body& b, float h, std::int32_t mask, EntityId ignored,
                                 std::vector<Contact>& contacts) {
    b.on_edge = false;
    thread_local std::vector<World::SolidEdge> edges;
    edges.clear();
    world.solid_edges(id, {b.x[0] - b.reach, b.x[1] - b.reach, b.x[2] - b.reach},
                      {b.x[0] + b.reach, b.x[1] + b.reach, b.x[2] + b.reach}, mask, b.family, edges);
    for (const World::SolidEdge& e : edges) {
        if (ignored != kNoEntity && e.entity == static_cast<std::int32_t>(ignored)) {
            continue;
        }
        // Nowhere near it?
        const Vec3 way = sub(e.b, e.a), to = sub(b.x, e.a);
        const float f = std::clamp(dot(way, to) / std::max(dot(way, way), 1e-6f), 0.0f, 1.0f);
        const Vec3 off = sub(to, scale(way, f));
        if (dot(off, off) > b.reach * b.reach) {
            continue;
        }
        const auto cut = world.cut_body(id, model_pose(b, b.x, b.q), model_pose(b, b.x_prev, b.q_prev), e);
        const auto began = b.edges_from_start.empty()
                               ? b.edges_from_start.end()
                               : std::find(b.edges_from_start.begin(), b.edges_from_start.end(), std::pair{e.a, e.b});
        if (!cut || cut->depth <= kEdgeSlop) {
            if (began != b.edges_from_start.end()) {
                b.edges_from_start.erase(began); // Out of it at last.
            }
            continue;
        }
        if (began != b.edges_from_start.end()) {
            continue;
        }
        b.on_edge = true;
        const Vec3 n = scale(cut->normal, -1.0f); // The body's way off it.
        const Vec3 r = sub(cut->at, b.x);
        // Where that point of the body was a substep ago.
        const Vec3 before = vadd(b.x_prev, rotate(b.q_prev, rotate(conj(b.q), r)));
        const Vec3 moved = sub(cut->at, before);
        const float full = cut->depth - kEdgeSlop;
        const float depth = std::min(full, std::max(0.0f, -dot(moved, n)));
        if (const float eased = std::min(full - depth, kEaseOut * h); eased > 0) { // As collide's.
            b.x = vadd(b.x, scale(n, eased));
            b.x_prev = vadd(b.x_prev, scale(n, eased));
        }
        if (depth <= 0) {
            continue;
        }
        Trace t;
        t.entity = e.entity;
        t.texinfo = e.texinfo;
        const auto [friction, elasticity] = surface_of(world, t);
        Vec3 fix = scale(n, depth);
        const Vec3 slide = sub(moved, scale(n, dot(moved, n)));
        if (const float along = length(slide); along > 1e-6f) {
            fix = sub(fix, scale(slide, std::min(1.0f, b.friction * friction * depth / along)));
        }
        if (e.entity > 0) {
            const auto o = static_cast<EntityId>(e.entity);
            if (bodies_.count(o)) {
                touched_.insert({std::min(id, o), std::max(id, o)});
            } else {
                touched_statics_.insert({id, o});
            }
        }
        Contact c;
        c.body = id;
        c.other = kNoBody;
        c.at = cut->at;
        c.n = n;
        c.closing = -dot(moved, n) / h;
        c.elasticity = b.elasticity * elasticity;
        contacts.push_back(c);
        const float d = length(fix);
        if (d < 1e-5f) {
            continue;
        }
        const Vec3 dir = scale(fix, 1.0f / d);
        const Vec3 a = cross(r, dir);
        const float lambda = d / (1.0f / b.mass + dot(a, inv_inertia_world(b, a)));
        b.x = vadd(b.x, scale(dir, lambda / b.mass));
        b.q = turned(b.q, inv_inertia_world(b, cross(r, scale(dir, lambda))));
    }
}

namespace {

constexpr float kPounds = 2.2f;          // Per kilogram, as vampire.dll weighs (0x1046d038).
constexpr float kLiftHeight = 20.0f;     // debug_physics_lift_height: raised this far, it is seen lifted.
constexpr float kDragDistance = 64.0f;   // debug_physics_drag_dist: moved this far, dragged.
constexpr float kThrowSeen = 20.0f;      // debug_physics_throw_velocity: thrown this fast, a crime.
constexpr float kInchesPerMetre = 39.37f;
// OpenBL's: the carried body closes on the point in front of the eyes over
// this long, and its turning is damped this much a second.
constexpr float kHoldTime = 0.08f;
// OpenBL's: a shield's near side from the player's middle (past the corners of
// their box), and its top under their eyes.
constexpr float kShieldOut = 25.0f, kShieldBelowEyes = 6.0f;
constexpr float kThrowAim = 1000.0f; // How far off a throw from that stance looks for what it is aimed at.
constexpr float kShieldSlack = 24.0f; // How much farther than other things it is kept hold of, measured level.
constexpr double kHurledFor = 5.0, kShovedFor = 0.6; // Seconds one thrown, or shoved, hurts others.
constexpr float kLookAhead = 0.3f;                   // Seconds ahead whom a thrown one is about to meet is told.
constexpr float kHeldSpinDamping = 10.0f;

int player_strength(const World& world) {
    const Player* p = world.player();
    const Character* c = p ? p->character() : nullptr;
    return c ? c->current("Strength") : 1;
}

// The level a weight in pounds reaches in a rules_tables.txt table: the
// highest of 1 .. 5 whose value it is at least (the grab, 0x1014d86c).
int act_level(const World& world, std::string_view table, float pounds) {
    const Rules* rules = world.rules();
    if (!rules) {
        return 0;
    }
    for (int level = 5; level > 0; --level) {
        if (pounds >= rules->table(table, level, 1e30f)) {
            return level;
        }
    }
    return 0;
}

} // namespace

std::string PhysicsProps::why_not_grab(const World& world, EntityId id, const formats::Vec3& eye) const {
    const auto it = bodies_.find(id);
    if (it == bodies_.end()) {
        return "not a physics prop";
    }
    const Body& b = it->second;
    if (b.frozen) {
        return "its motion is disabled";
    }
    const Rules* rules = world.rules();
    const PhysicsHandRules hand = rules ? rules->hand : PhysicsHandRules{};
    if (length(sub(b.x, eye)) - b.radius > static_cast<float>(hand.initial_distance)) {
        return "out of reach";
    }
    if (b.mass > static_cast<float>(hand.row(player_strength(world)).mass)) {
        return "too heavy";
    }
    return {};
}

bool PhysicsProps::grab(World& world, EntityId id, const formats::Vec3& at) {
    const Player* player = world.player();
    if (!player || !why_not_grab(world, id, player->eye()).empty()) {
        return false;
    }
    drop(world);
    Body& b = bodies_.at(id);
    const Rules* rules = world.rules();
    const PhysicsHandRules hand = rules ? rules->hand : PhysicsHandRules{};
    const PhysicsHandRules::Strength& row = hand.row(player_strength(world));
    Carry c;
    c.body = id;
    c.grip = rotate(conj(b.q), sub(at, b.x));
    c.distance = std::clamp(length(sub(at, player->eye())), static_cast<float>(hand.min_distance),
                            static_cast<float>(hand.initial_distance));
    c.force = row.force;
    // rules.txt: "Mass of object divided by this encumbranceMod == divisor
    // to player velocity" (a 100 kg trash can at 50 halves it); never a
    // quickening.
    c.encumbrance = std::max(1.0f, b.mass / std::max(row.encumbrance, 1.0f));
    c.start = b.x;
    c.lowest = b.x[2];
    const float pounds = b.mass * kPounds;
    c.lift_level = act_level(world, "Physics_Lift_Supernatural_Value", pounds);
    c.drag_level = act_level(world, "Physics_Drag_Supernatural_Value", pounds);
    c.throw_level = act_level(world, "Physics_Throw_Criminal_Value", pounds);
    carry_ = c;
    b.hurled = {};
    if (b.damping * static_cast<float>(kTick) / kSubsteps >= 1.0f) {
        // OpenBL's: a thing damped so that nothing moves it (the bar across
        // ch_temple_2's doors) is free once the hand has taken it, or it
        // could not be lifted away, and would hang in the air let go.
        b.damping = 0;
    }
    wake(id);
    world.touch();
    return true;
}

namespace {

// The way the player looks, level.
Vec3 level_view(const Player& player) {
    const formats::Vec3 v = player.view_direction();
    const float flat = std::hypot(v[0], v[1]);
    if (flat > 0.05f) {
        return {v[0] / flat, v[1] / flat, 0};
    }
    const float yaw = player.facing() / 57.29577951308232f;
    return {std::cos(yaw), std::sin(yaw), 0};
}

// The way to throw from `from` at `speed` to come down on `to`, by the lower of
// the two arcs; out of its reach, along the line there raised by 15 degrees.
Vec3 lobbed(const Vec3& from, const Vec3& to, float speed) {
    constexpr float kGravity = PhysicsProps::kGravity;
    const Vec3 d = sub(to, from);
    const float flat = std::max(std::hypot(d[0], d[1]), 1.0f), ss = speed * speed;
    const float under = ss * ss - kGravity * (kGravity * flat * flat + 2.0f * d[2] * ss);
    const float rise = under >= 0 ? std::atan((ss - std::sqrt(under)) / (kGravity * flat))
                                  : std::min(std::atan2(d[2], flat) + 0.26f, 1.2f);
    return {d[0] / flat * std::cos(rise), d[1] / flat * std::cos(rise), std::sin(rise)};
}

} // namespace

void PhysicsProps::momentum_throw(World& world) {
    // The hand's letting go (0x1014d140, also on a throw before its push):
    // what it held moving fast, its speed over 18 at least
    // debug_physics_throw_velocity (20), is a throw all the same, a crime
    // by its weight ("PhysicsMomentumThrow").
    const auto it = carry_ ? bodies_.find(carry_->body) : bodies_.end();
    if (it == bodies_.end() || carry_->throw_level <= 0) {
        return;
    }
    if (length(it->second.v) / 18.0f >= kThrowSeen) {
        const Entity* e = world.entity(carry_->body);
        world.criminal_act(carry_->throw_level, -1,
                           "PhysicsMomentumThrow " + std::string(e ? e->value("model") : std::string_view()));
    }
}

void PhysicsProps::drop(World& world) {
    if (carry_) {
        momentum_throw(world);
        if (const Player* p = world.player()) {
            // The player is its physics attacker for 10 s (0x1014d214).
            Body& b = bodies_.at(carry_->body);
            b.attacker = p->id();
            b.attacker_until = world.time() + 10.0;
            if (length(b.v) / 18.0f >= kThrowSeen) {
                hurl(world, carry_->body, p->id(), false); // Let go moving fast: thrown.
            }
        }
        wake(carry_->body); // Let fall where it is.
        carry_.reset();
        world.touch();
    }
}

void PhysicsProps::throw_carried(World& world) {
    if (!carry_) {
        return;
    }
    const Player* player = world.player();
    const auto it = bodies_.find(carry_->body);
    if (!player || it == bodies_.end()) {
        carry_.reset();
        return;
    }
    Body& b = it->second;
    momentum_throw(world); // (Let go, as it was moving, before the throw's push.)
    b.attacker = player->id();
    b.attacker_until = world.time() + 10.0;
    // The row's force, not its vel (0x101e8640 asks the third of the row's
    // six getters, 0x101e89c0; nothing asks for vel). Until 2026-12-30 vel
    // was taken, and a can left the hand at a quarter of its speed.
    float speed = carry_->force * 0.01f / b.mass;
    speed = std::clamp(speed, 0.0f, b.mass < 10.0f ? 40.0f : 100.0f);
    formats::Vec3 forward = player->view_direction();
    if (shield(world) != Shield::None) {
        // OpenBL's: held low before the chest, a throw along the view would
        // scrape the ground. It goes to what the crosshair is on.
        const formats::Vec3 eye = player->eye();
        const Trace at = world.trace(eye, vadd(eye, scale(forward, kThrowAim)), {0, 0, 0}, {0, 0, 0},
                                     mask_of(b) | contents::Monster, player->id(), carry_->body);
        forward = lobbed(b.x, at.end, 18.0f * std::max(speed, 0.1f));
    }
    const formats::Vec3 carried_with = player->velocity();
    b.v = vadd(scale(forward, 18.0f * speed), carried_with);
    // Turning about its own x axis by its mass times 6 degrees a second (0x1014df1f).
    b.w = rotate(b.q, Vec3{b.mass * 6.0f / 57.29578f, 0, 0});
    b.asleep = false;
    b.still = 0;
    hurl(world, carry_->body, player->id(), false);
    // Thrown fast enough, a crime by its weight (0x1014df4f).
    if (speed >= kThrowSeen && carry_->throw_level > 0) {
        world.criminal_act(carry_->throw_level, -1, "PhysicsThrow " + std::string(world.entity(carry_->body)->value("model")));
    }
    carry_.reset();
    world.touch();
}

bool PhysicsProps::link(EntityId id, const formats::Vec3& at) {
    const auto it = bodies_.find(id);
    if (it == bodies_.end()) {
        return false;
    }
    links_[id] = at;
    it->second.asleep = false;
    it->second.still = 0;
    return true;
}

void PhysicsProps::ignore_collisions(EntityId id, EntityId who, double until) {
    ignores_[id] = {who, until};
}

EntityId PhysicsProps::ignored_by(EntityId id) const {
    const auto it = ignores_.find(id);
    if (it != ignores_.end() && now_ < it->second.until) {
        return it->second.who;
    }
    const auto b = bodies_.find(id);
    return b != bodies_.end() ? b->second.family : kNoEntity;
}

void PhysicsProps::pull_links(World& world, float h) {
    // Each held body's origin (its model's, -com from its mass centre) is
    // taken to its place over this substep, gravity given back; its spin
    // dies away as the hand's does.
    for (auto it = links_.begin(); it != links_.end();) {
        const auto b_it = bodies_.find(it->first);
        const Entity* e = world.entity(it->first);
        if (b_it == bodies_.end() || !e || e->removed()) {
            it = links_.erase(it);
            continue;
        }
        Body& b = b_it->second;
        const Vec3 r = rotate(b.q, scale(b.com, -1.0f));
        const Vec3 origin = vadd(b.x, r);
        const Vec3 want = scale(sub(Vec3{it->second[0], it->second[1], it->second[2]}, origin), 1.0f / h);
        b.v = sub(want, cross(b.w, r));
        b.v[2] += kGravity * h;
        b.w = scale(b.w, std::max(0.0f, 1.0f - kHeldSpinDamping * h));
        b.asleep = false;
        b.still = 0;
        ++it;
    }
}

void PhysicsProps::hurl(const World& world, EntityId id, EntityId by, bool shoved) {
    const auto it = bodies_.find(id);
    if (!kLooseThings || it == bodies_.end() || it->second.frozen || it->second.held || it->second.debris) {
        return;
    }
    Body::Hurled& h = it->second.hurled;
    const bool already = world.time() < h.until && h.by == by;
    if (shoved && already && !h.shoved) {
        return; // Still flying from the throw.
    }
    if (!shoved || !already) {
        h = {};
    }
    h.by = by;
    h.shoved = shoved;
    h.until = world.time() + (shoved ? kShovedFor : kHurledFor);
}

void PhysicsProps::note_ran_into(const World& world, EntityId id, EntityId by) {
    const Body* b = body(id);
    if (in_fight_ && b && b->mass >= kShovedLightest && b->mass <= kShovedHeaviest) {
        hurl(world, id, by, true);
    }
}

void PhysicsProps::shove_by_blow(const World& world, EntityId id, EntityId by, const formats::Vec3& dir, int strength) {
    const auto it = bodies_.find(id);
    const float flat = std::hypot(dir[0], dir[1]);
    if (!kLooseThings || it == bodies_.end() || flat < 1e-3f || (carry_ && carry_->body == id)) {
        return;
    }
    Body& b = it->second;
    if (b.frozen || b.held || b.debris || b.mass < kShovedLightest || b.mass > kShovedHeaviest ||
        held_by_constraint(id)) {
        return;
    }
    const Vec3 way{dir[0] / flat, dir[1] / flat, 0};
    const float want = blow_shove_speed(b.mass, strength), have = dot(b.v, way);
    if (have >= want) {
        return;
    }
    wake(id);
    b.v = vadd(b.v, scale(way, want - have));
    b.v[2] = std::max(b.v[2], want * 0.25f); // Off the ground it stands on, not stopped by its friction.
    b.attacker = by;
    b.attacker_until = world.time() + 10.0;
    hurl(world, id, by, true);
}

void PhysicsProps::knock_by_body(EntityId id, const formats::Vec3& dir, float speed) {
    const auto it = bodies_.find(id);
    const float flat = std::hypot(dir[0], dir[1]);
    if (!kLooseThings || it == bodies_.end() || flat < 1e-3f || (carry_ && carry_->body == id)) {
        return;
    }
    Body& b = it->second;
    if (b.frozen || b.held || b.debris || b.mass > kShovedHeaviest || held_by_constraint(id)) {
        return;
    }
    const Vec3 way{dir[0] / flat, dir[1] / flat, 0};
    const float want = std::min(speed, blow_shove_speed(b.mass, 5)), have = dot(b.v, way);
    if (have >= want) {
        return;
    }
    wake(id);
    b.v = vadd(b.v, scale(way, want - have));
    b.v[2] = std::max(b.v[2], want * 0.25f);
}

PhysicsProps::Shield PhysicsProps::shield(const World& world) const {
    if (!kLooseThings || !in_fight_ || !carry_) {
        return Shield::None;
    }
    const Body* b = body(carry_->body);
    const Entity* e = world.entity(carry_->body);
    if (!b || b->points.empty() || !e || e->removed() || b->worn >= shield_toughness(b->mass, b->surface)) {
        return Shield::None;
    }
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (std::size_t i = 0; i < b->points.size(); ++i) {
        const formats::Vec3 c = corner(*b, i);
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], c[k]);
            hi[k] = std::max(hi[k], c[k]);
        }
    }
    if (!shield_sized(lo, hi)) {
        return Shield::None;
    }
    return shield_half(b->surface) ? Shield::Half : Shield::Whole;
}

void PhysicsProps::knock_away(World& world, const formats::Vec3& from) {
    const Player* player = world.player();
    if (!carry_ || !player || !bodies_.count(carry_->body)) {
        return;
    }
    const EntityId id = carry_->body;
    // Aside, across the way the blow came, and up a little.
    Vec3 way{player->feet()[0] - from[0], player->feet()[1] - from[1], 0};
    const float l = std::max(std::hypot(way[0], way[1]), 1e-3f);
    way = scale(way, 1.0f / l);
    Body& b = bodies_.at(id);
    const Vec3 side = b.x[0] * way[1] - b.x[1] * way[0] > player->feet()[0] * way[1] - player->feet()[1] * way[0]
                          ? Vec3{way[1], -way[0], 0}
                          : Vec3{-way[1], way[0], 0};
    const float speed = std::min(180.0f, 180.0f * 40.0f / std::max(b.mass, 1.0f));
    b.v = {}; // (No throw of the player's: not one to be hurt by, nor a crime.)
    drop(world);
    b.v = vadd(scale(side, speed), Vec3{0, 0, speed * 0.6f});
    b.w = {0, 0, 2.0f};
}

bool PhysicsProps::wear_shield(World& world, float points, const formats::Vec3& from) {
    if (!carry_ || points <= 0) {
        return false;
    }
    const EntityId id = carry_->body;
    const auto it = bodies_.find(id);
    Entity* e = world.entity(id);
    if (it == bodies_.end() || !e) {
        return false;
    }
    it->second.worn += points;
    const float most = shield_toughness(it->second.mass, it->second.surface);
    const bool gone = it->second.worn >= most;
    char line[96];
    std::snprintf(line, sizeof line, "shield: stops %.0f, %.0f of %.0f used%s", points, it->second.worn, most,
                  gone ? ", used up" : "");
    carry_news_.push_back(line);
    if (!gone) {
        return false;
    }
    knock_away(world, from);
    // One that can break does, but never one the map calls by name: a quest
    // may want it.
    if (e->targetname().empty() && e->receives_impact_damage()) {
        world.damage(id, {10000.0f, damage_bits::Club, from, kNoEntity});
    }
    return true;
}

bool PhysicsProps::shield_faces(const World& world, const formats::Vec3& from) const {
    const Player* player = world.player();
    if (!player || !carry_) {
        return false;
    }
    const Vec3 ahead = level_view(*player);
    return (from[0] - player->feet()[0]) * ahead[0] + (from[1] - player->feet()[1]) * ahead[1] > 0;
}

bool PhysicsProps::slows_carrier() const {
    const Body* b = carry_ ? body(carry_->body) : nullptr;
    return kLooseThings && in_fight_ && b && b->mass >= kShieldSlows;
}

void PhysicsProps::look_ahead(const World& world) {
    const double now = world.time();
    for (auto& [id, b] : bodies_) {
        if (b.asleep || b.hurled.shoved || now >= b.hurled.until || length(b.v) < kThrownLeast) {
            continue;
        }
        const float half = b.radius * 0.7f;
        for (const CharacterHull& c : characters_) {
            if (c.id == b.hurled.by || std::find(b.hurled.warned.begin(), b.hurled.warned.end(), c.id) != b.hurled.warned.end()) {
                continue;
            }
            for (int s = 1; s <= 8; ++s) {
                const float t = kLookAhead * static_cast<float>(s) / 8.0f;
                const Vec3 at{b.x[0] + b.v[0] * t, b.x[1] + b.v[1] * t, b.x[2] + b.v[2] * t - 0.5f * kGravity * t * t};
                bool in = true;
                for (int k = 0; k < 3 && in; ++k) {
                    in = at[k] + half > c.at[k] + c.lo[k] && at[k] - half < c.at[k] + c.hi[k];
                }
                if (in) {
                    b.hurled.warned.push_back(c.id);
                    if (incoming_.size() < 32) {
                        incoming_.push_back({id, c.id, b.hurled.by, length(b.v), {b.x[0], b.x[1], b.x[2]}});
                    }
                    break;
                }
            }
        }
    }
}

void PhysicsProps::hurled_landings(World& world, const std::vector<Contact>& contacts) {
    std::map<EntityId, float> fastest;
    for (const Contact& c : contacts) {
        float& f = fastest[c.body];
        f = std::max(f, c.closing);
    }
    for (const auto& [id, speed] : fastest) {
        const auto it = bodies_.find(id);
        const Entity* e = world.entity(id);
        if (it == bodies_.end() || !e || world.time() >= it->second.hurled.until || !e->targetname().empty() ||
            !e->receives_impact_damage()) {
            continue;
        }
        const Body& b = it->second;
        if (const float damage = hurled_damage(b.mass, speed, b.hurled.shoved); damage > 0) {
            world.damage(id, {damage, damage_bits::Crush, {b.x[0], b.x[1], b.x[2]}, b.hurled.by});
        }
    }
}

void PhysicsProps::hold(World& world, float h) {
    if (!carry_) {
        return;
    }
    const Player* player = world.player();
    const auto it = bodies_.find(carry_->body);
    const Entity* e = world.entity(carry_->body);
    if (!player || it == bodies_.end() || !e || e->removed() || e->hidden() || it->second.frozen) {
        carry_.reset();
        return;
    }
    Body& b = it->second;
    const Rules* rules = world.rules();
    const PhysicsHandRules hand = rules ? rules->hand : PhysicsHandRules{};
    const Vec3 eye = player->eye();
    Vec3 target = vadd(eye, scale(player->view_direction(), carry_->distance));
    Vec3 r = rotate(b.q, carry_->grip);
    const bool shielding = shield(world) != Shield::None;
    if (shielding) {
        // OpenBL's: held by its middle close before the chest, its top below
        // the eyes, whichever way they look up or down.
        const Vec3 ahead = level_view(*player);
        float deep = 0, half = 0;
        for (const Vec3& p : b.points) {
            const Vec3 c = rotate(b.q, p);
            deep = std::max(deep, -dot(c, ahead));
            half = std::max(half, std::abs(c[2]));
        }
        const formats::Vec3 feet = player->feet();
        target = vadd(Vec3{feet[0], feet[1], 0}, scale(ahead, kShieldOut + deep));
        target[2] = std::max(std::min(feet[2] + (eye[2] - feet[2]) * 0.65f, eye[2] - kShieldBelowEyes - half),
                             feet[2] + half + 2.0f);
        r = {};
    }
    const Vec3 grip = vadd(b.x, r);
    // Held back too far (by a wall, by what it is caught on): let go once
    // it is beyond the reach and Hand_Hold_Distance more ("distance that you
    // can hang onto something, added to initial distance").
    Vec3 away = sub(grip, eye);
    float reach = static_cast<float>(hand.initial_distance + hand.hold_distance);
    if (shielding) { // (Held low, and swung round fast: OpenBL's.)
        away[2] = 0;
        reach += kShieldSlack;
    }
    if (length(away) > reach) {
        if (in_fight_) {
            carry_news_.push_back("carried: let go, held back out of reach");
        }
        drop(world);
        return;
    }
    // The grip's velocity towards the point, no faster a change than the
    // Strength's force allows the mass (its newtons as inches a second
    // squared), against gravity as well.
    const Vec3 want = scale(sub(target, grip), 1.0f / kHoldTime);
    const Vec3 have = vadd(b.v, cross(b.w, r));
    Vec3 change = sub(want, have);
    change[2] += kGravity * h; // What gravity takes in this substep, given back.
    const float most = carry_->force / b.mass * kInchesPerMetre * h;
    if (const float l = length(change); l > most) {
        change = scale(change, most / l);
    }
    b.v = vadd(b.v, change);
    b.w = scale(b.w, std::max(0.0f, 1.0f - kHeldSpinDamping * h));
    b.asleep = false;
    b.still = 0;
}

void PhysicsProps::watch_carried(World& world) {
    if (!carry_) {
        return;
    }
    const auto it = bodies_.find(carry_->body);
    if (it == bodies_.end()) {
        return;
    }
    const Body& b = it->second;
    const std::string what(world.entity(carry_->body)->value("model"));
    carry_->lowest = std::min(carry_->lowest, b.x[2]);
    // Raised above its lowest, a supernatural act by its weight; moved far
    // from where it was taken, likewise (0x1014b792, 0x1014b8e4).
    if (carry_->lift_level > 0 && b.x[2] > carry_->lowest + kLiftHeight) {
        world.supernatural_act(carry_->lift_level, -1, "PhysicsLift " + what);
        carry_->lifted = true;
    }
    const float dx = b.x[0] - carry_->start[0], dy = b.x[1] - carry_->start[1];
    if (carry_->drag_level > 0 && dx * dx + dy * dy > kDragDistance * kDragDistance) {
        world.supernatural_act(carry_->drag_level, -1, "PhysicsDrag " + what);
        carry_->dragged = true;
    }
}

void PhysicsProps::collide_others(World& world, EntityId id, Body& b, std::vector<EntityId>& woken,
                                  std::vector<Contact>& contacts) {
    // Its hull as the others' corners are traced against it (where the
    // entity was last placed): their ways that pass nowhere near it are
    // not traced.
    Transform placed = b.map_pose;
    if (const auto moved = world.render_transform(id)) {
        placed = moved->after(placed);
    }
    const Vec3 middle = placed.apply(b.com);
    const float near = b.reach + 1.0f;
    for (auto& [other_id, o] : bodies_) {
        // A body awake pushes its own corners out of this one (collide):
        // solved here as well, each contact would be solved twice and
        // overshoot, and the two would jostle each other for ever. Debris
        // passes through debris.
        if (other_id == id || (!o.asleep && !o.frozen) || (b.debris && o.debris)) {
            continue;
        }
        const Vec3 gap = sub(o.x, b.x);
        const float reach = b.reach + o.radius + 1.0f;
        if (dot(gap, gap) > reach * reach || apart(id, other_id)) {
            continue;
        }
        const Entity* oe = world.entity(other_id);
        if (!oe || oe->removed() || oe->hidden()) {
            continue;
        }
        for (std::size_t j = 0; j < o.points.size(); ++j) {
            const Vec3 c = corner(o, j);
            // Where the corner was against this body a substep ago, carried
            // to where this body is now: its way in, in this body's frame.
            const Vec3 local = rotate(conj(b.q_prev), sub(c, b.x_prev));
            const Vec3 from = vadd(b.x, rotate(b.q, local));
            if (length(sub(from, c)) < 1e-5f) {
                continue;
            }
            {
                const Vec3 d = sub(c, from), w = sub(middle, from);
                const float dd = dot(d, d);
                const float f = dd > 0 ? std::clamp(dot(w, d) / dd, 0.0f, 1.0f) : 0.0f;
                const Vec3 off = sub(w, scale(d, f));
                if (dot(off, off) > near * near) {
                    continue;
                }
            }
            const Trace t = world.trace_prop(id, from, c);
            if (t.start_solid || t.fraction >= 1.0f) {
                continue;
            }
            const Vec3 n = t.normal; // Out of this body.
            const float full = dot(sub(t.end, c), n);
            if (full <= 0) {
                continue;
            }
            // (Overlap there already eased out, as in collide.)
            const float depth = std::min(full, std::max(0.0f, -dot(sub(c, from), n)));
            if (const float eased = std::min(full - depth, kEaseOut * static_cast<float>(kTick) / kSubsteps); eased > 0) {
                b.x = sub(b.x, scale(n, eased));
                b.x_prev = sub(b.x_prev, scale(n, eased));
            }
            if (depth <= 0) {
                continue;
            }
            // The corner out along this body's face, with friction on its
            // slide across it; the push shared by the two (all this body's
            // if the other cannot move).
            const Vec3 moved = sub(c, from);
            Vec3 fix = scale(n, depth);
            const Vec3 slide = sub(moved, scale(n, dot(moved, n)));
            if (const float along = length(slide); along > 1e-6f) {
                fix = sub(fix, scale(slide, std::min(1.0f, b.friction * o.friction * depth / along)));
            }
            touched_.insert({std::min(id, other_id), std::max(id, other_id)});
            {
                Contact k;
                k.body = id;
                k.other = o.frozen ? kNoBody : other_id;
                k.at = c;
                k.n = scale(n, -1.0f); // Out of the other's corner, for this body.
                k.closing = -dot(moved, n) / (static_cast<float>(kTick) / kSubsteps);
                k.elasticity = b.elasticity * o.elasticity;
                contacts.push_back(k);
            }
            const float d = length(fix);
            if (d < 1e-5f) {
                continue;
            }
            const Vec3 dir = scale(fix, 1.0f / d);
            const Vec3 r = sub(c, b.x);
            const Vec3 a = cross(r, dir);
            float w = 1.0f / b.mass + dot(a, inv_inertia_world(b, a));
            const bool moves = !o.frozen && d > kWakeDepth; // (A settling touch leaves it asleep.)
            const Vec3 r2 = sub(c, o.x);
            if (moves) {
                if (o.asleep) {
                    wake(other_id);
                    woken.push_back(other_id);
                }
                const Vec3 a2 = cross(r2, dir);
                w += 1.0f / o.mass + dot(a2, inv_inertia_world(o, a2));
            }
            const float lambda = d / w;
            b.x = sub(b.x, scale(dir, lambda / b.mass));
            b.q = turned(b.q, inv_inertia_world(b, cross(r, scale(dir, -lambda))));
            if (moves) {
                o.x = vadd(o.x, scale(dir, lambda / o.mass));
                o.q = turned(o.q, inv_inertia_world(o, cross(r2, scale(dir, lambda))));
            }
        }
    }
}

void PhysicsProps::collide_characters(World& world, EntityId id, Body& b, std::vector<Contact>& contacts) {
    if (b.debris || (carry_ && carry_->body == id)) {
        return;
    }
    const auto hull = [&](const formats::Vec3& at, const formats::Vec3& lo, const formats::Vec3& hi, EntityId who) {
        const Vec3 mid{at[0] + (lo[0] + hi[0]) * 0.5f, at[1] + (lo[1] + hi[1]) * 0.5f, at[2] + (lo[2] + hi[2]) * 0.5f};
        if (length(sub(mid, b.x)) > b.radius + length(sub(Vec3{hi[0], hi[1], hi[2]}, Vec3{lo[0], lo[1], lo[2]})) * 0.5f + 1.0f) {
            return;
        }
        // Its box's corners, the middles of its faces and of its upright edges.
        std::vector<Vec3> samples;
        for (int c = 0; c < 8; ++c) {
            samples.push_back({at[0] + (c & 1 ? hi[0] : lo[0]), at[1] + (c & 2 ? hi[1] : lo[1]), at[2] + (c & 4 ? hi[2] : lo[2])});
        }
        for (int k = 0; k < 3; ++k) {
            for (const float side : {lo[k], hi[k]}) {
                Vec3 p = mid;
                p[k] = at[k] + side;
                samples.push_back(p);
            }
        }
        for (const Vec3& c : samples) {
            const Vec3 local = rotate(conj(b.q_prev), sub(c, b.x_prev));
            const Vec3 from = vadd(b.x, rotate(b.q, local));
            if (length(sub(from, c)) < 1e-5f) {
                continue;
            }
            const Trace t = world.trace_prop(id, from, c);
            if (t.start_solid || t.fraction >= 1.0f) {
                continue;
            }
            const Vec3 n = t.normal; // Out of the body.
            const float depth = dot(sub(t.end, c), n);
            if (depth <= 0) {
                continue;
            }
            const Vec3 r = sub(c, b.x);
            const Vec3 dir = scale(n, -1.0f); // The body moves off the point.
            const Vec3 a = cross(r, dir);
            const float lambda = depth / (1.0f / b.mass + dot(a, inv_inertia_world(b, a)));
            b.x = vadd(b.x, scale(dir, lambda / b.mass));
            b.q = turned(b.q, inv_inertia_world(b, cross(r, scale(dir, lambda))));
            touched_characters_.insert({id, who});
            Contact k;
            k.body = id;
            k.other = kNoBody;
            k.at = c;
            k.n = dir;
            k.closing = -dot(sub(c, from), n) / (static_cast<float>(kTick) / kSubsteps);
            k.elasticity = b.elasticity * 0.25f;
            contacts.push_back(k);
        }
    };
    const EntityId ignored = ignored_by(id);
    for (const CharacterHull& c : characters_) {
        if (c.id != ignored) {
            hull(c.at, c.lo, c.hi, c.id);
        }
    }
}

void PhysicsProps::bounce(const std::vector<Contact>& contacts, float) {
    for (const Contact& c : contacts) {
        if (c.closing < kBounceSpeed || c.elasticity <= 0) {
            continue;
        }
        Body& b = bodies_.at(c.body);
        Body* o = c.other != kNoBody ? &bodies_.at(c.other) : nullptr;
        const Vec3 r = sub(c.at, b.x);
        Vec3 vel = vadd(b.v, cross(b.w, r));
        Vec3 r2{};
        if (o) {
            r2 = sub(c.at, o->x);
            vel = sub(vel, vadd(o->v, cross(o->w, r2)));
        }
        // The point's speed out of the surface now, and what it should be.
        const float now = dot(vel, c.n);
        const float want = c.elasticity * c.closing;
        if (want <= now) {
            continue;
        }
        const Vec3 a = cross(r, c.n);
        float w = 1.0f / b.mass + dot(a, inv_inertia_world(b, a));
        if (o) {
            const Vec3 a2 = cross(r2, c.n);
            w += 1.0f / o->mass + dot(a2, inv_inertia_world(*o, a2));
        }
        const float j = (want - now) / w;
        b.v = vadd(b.v, scale(c.n, j / b.mass));
        b.w = vadd(b.w, inv_inertia_world(b, cross(r, scale(c.n, j))));
        if (o) {
            o->v = sub(o->v, scale(c.n, j / o->mass));
            o->w = vadd(o->w, inv_inertia_world(*o, cross(r2, scale(c.n, -j))));
        }
    }
}

void PhysicsProps::advance(World& world, double seconds) {
    if (frame_limited_) {
        if (seconds > 1.0 || seconds < 0.0) {
            seconds = 0.0; // "Reset physics clock"
        } else {
            seconds = std::min(seconds, 0.1);
        }
    }
    now_ = world.time();
    for (auto it = ignores_.begin(); it != ignores_.end();) {
        it = now_ >= it->second.until ? ignores_.erase(it) : std::next(it);
    }
    carry_time_ += std::max(seconds, 0.0);
    int ticks = static_cast<int>(carry_time_ / kTick);
    carry_time_ -= ticks * kTick;
    constexpr int kMaxTicks = 600; // Ten seconds at most at once.
    ticks = std::min(ticks, kMaxTicks);
    const float h = static_cast<float>(kTick / kSubsteps);
    const float floor = world.bsp().models.empty() ? -32768.0f : world.bsp().models.front().mins[2] - 512.0f;
    const auto movable = [&](EntityId id, const Body& b) {
        const Entity* e = world.entity(id);
        return !b.asleep && !b.frozen && e && !e->removed() && !e->hidden();
    };
    const std::uint64_t first_tick = ticks_;
    ticks_ += static_cast<std::uint64_t>(ticks); // (Those stepping nothing count too.)
    for (int tick = 0; tick < ticks; ++tick) {
        wake_unheld(world, first_tick + static_cast<std::uint64_t>(tick));
        // The bodies awake, stepped together a substep at a time, so those
        // that touch move each other.
        std::vector<EntityId> active;
        for (const auto& [id, b] : bodies_) {
            if (movable(id, b)) {
                active.push_back(id);
            }
        }
        if (carry_ && bodies_.count(carry_->body) && std::find(active.begin(), active.end(), carry_->body) == active.end()) {
            active.push_back(carry_->body);
        }
        for (const auto& [id, at] : links_) {
            if (bodies_.count(id) && !bodies_.at(id).frozen && std::find(active.begin(), active.end(), id) == active.end()) {
                active.push_back(id);
            }
        }
        if (active.empty()) {
            break;
        }
        for (const EntityId id : active) {
            bodies_.at(id).stepped = true;
        }
        // The characters standing in the bodies' way this tick.
        characters_.clear();
        if (Player* p = world.player(); p && !p->removed() && !p->dead()) {
            characters_.push_back({p->id(), p->feet(), p->mins(), p->maxs()});
        }
        for (EntityId n = 0; n < world.entity_count(); ++n) {
            const Entity* e = world.entity(n);
            if (!e || e->removed() || e->hidden() || !npc_solid_class(e->classname())) {
                continue;
            }
            if (const Character* c = world.character(n); c && dead(*c)) {
                continue;
            }
            const NpcHull hull = npc_hull(*e); // (Its own: a runner's is 24 units high.)
            characters_.push_back({n, e->position(), hull.mins, hull.maxs});
        }
        // A body held to another moves it: both are stepped.
        for (const Constraint& c : constraints_) {
            if (!c.spec.active || c.spec.b == kWorld) {
                continue;
            }
            const bool a_in = std::find(active.begin(), active.end(), c.spec.a) != active.end();
            const bool b_in = std::find(active.begin(), active.end(), c.spec.b) != active.end();
            if (a_in != b_in) {
                const EntityId other = a_in ? c.spec.b : c.spec.a;
                wake(other);
                if (movable(other, bodies_.at(other))) {
                    active.push_back(other);
                }
            }
        }
        // Where each is drawn from (drawn_motion): its entity as the tick
        // begins (those woken during it included).
        for (auto& [id, b] : bodies_) {
            const Entity* e = world.entity(id);
            b.tick_start = e ? e->motion() : std::nullopt;
        }
        // Each moving body's velocity as the tick begins, for impact damage.
        std::map<EntityId, std::pair<Vec3, Vec3>> before;
        for (const EntityId id : active) {
            const Body& b = bodies_.at(id);
            before[id] = {b.v, b.w};
        }
        touched_.clear();
        touched_characters_.clear();
        touched_statics_.clear();
        std::vector<Contact> all_contacts;
        for (int s = 0; s < kSubsteps; ++s) {
            std::vector<Contact> tick_contacts;
            for (auto& [id, b] : bodies_) {
                b.x_prev = b.x;
                b.q_prev = b.q;
            }
            hold(world, h);
            pull_links(world, h);
            if (carry_ && std::find(active.begin(), active.end(), carry_->body) == active.end()) {
                active.push_back(carry_->body);
            }
            for (const EntityId id : active) {
                Body& b = bodies_.at(id);
                b.v[2] -= kGravity * h;
                if (b.damping * h >= 1.0f) {
                    b.v = {}; // (Damped away at once: ch_temple_2's bar, 20,000, hangs where it is.)
                }
                b.x = vadd(b.x, scale(b.v, h));
                b.q = turned(b.q, scale(b.w, h));
            }
            // The constraints first, the collisions after them: what a body
            // strikes has the last word (a shutter swung into its wall stops
            // there rather than being pulled back into it each substep).
            solve_constraints(h);
            std::vector<EntityId> woken;
            std::vector<Contact>& contacts = tick_contacts;
            // (The entities stay where they are until every body is
            // stepped: each is read once for all the bodies' traces.)
            world.begin_trace_focus();
            for (std::size_t k = 0; k < active.size(); ++k) {
                collide(world, active[k], bodies_.at(active[k]), h, woken, contacts);
                collide_others(world, active[k], bodies_.at(active[k]), woken, contacts);
                collide_characters(world, active[k], bodies_.at(active[k]), contacts);
            }
            world.end_trace_focus();
            for (const EntityId id : woken) {
                if (std::find(active.begin(), active.end(), id) == active.end() && movable(id, bodies_.at(id))) {
                    active.push_back(id);
                }
            }
            for (const EntityId id : active) {
                Body& b = bodies_.at(id);
                b.v = scale(sub(b.x, b.x_prev), 1.0f / h);
                b.w = scale(rotation_vector(mul(b.q, conj(b.q_prev))), 1.0f / h);
                // Its .phy's damping, and the rolling resistance while it
                // touches something.
                const bool touching = b.on_edge || std::any_of(b.touching.begin(), b.touching.end(),
                                                               [](const Vec3& n) { return dot(n, n) > 0; });
                // Held by a constraint, a body's swing dies away: OpenBL's
                // stand-in for Ipion's air drag (air_density, not read),
                // without which a hanging lantern swings for ever.
                const float drag = !held_by_constraint(id) ? 0.0f : b.thrust ? kThrustDrag : kConstraintDrag;
                b.v = scale(b.v, std::max(0.0f, 1.0f - (b.damping + drag) * h));
                b.w = scale(b.w, std::max(0.0f, 1.0f - (b.rot_damping + drag + (touching ? kRollDrag : 0.0f)) * h));
                // Nothing faster than 4,000 units/s.
                if (const float sp = length(b.v); sp > 4000.0f) {
                    b.v = scale(b.v, 4000.0f / sp);
                }
                place_entity(world, id, b); // Where the others' traces find it next substep.
            }
            bounce(contacts, h);
            all_contacts.insert(all_contacts.end(), contacts.begin(), contacts.end());
        }
        // Where the tick took each: drawn between there and where it began.
        moved_.assign(active.begin(), active.end());
        std::sort(moved_.begin(), moved_.end());
        for (const EntityId id : active) {
            Body& b = bodies_.at(id);
            const Entity* e = world.entity(id);
            b.tick_from = b.tick_start;
            b.tick_to = e ? e->motion() : std::nullopt;
            b.tick = first_tick + static_cast<std::uint64_t>(tick) + 1;
        }
        moved_tick_ = first_tick + static_cast<std::uint64_t>(tick) + 1;
        for (const EntityId id : active) {
            Body& b = bodies_.at(id);
            // Still: every corner within kStillReach of where it was when
            // the body last stopped going anywhere; for half a second, it
            // sleeps (a stack's jostling in place does not keep it awake).
            // Fallen out of the world, it stops.
            bool still = b.anchor.size() == b.points.size();
            for (std::size_t i = 0; still && i < b.points.size(); ++i) {
                still = length(sub(corner(b, i), b.anchor[i])) < kStillReach;
            }
            if (still) {
                b.still += static_cast<float>(kTick);
            } else {
                b.still = 0;
                b.rests.clear();
                b.anchor.resize(b.points.size());
                for (std::size_t i = 0; i < b.points.size(); ++i) {
                    b.anchor[i] = corner(b, i);
                }
            }
            // What it lies on while it lies still (the places as it falls asleep).
            const auto lies_on = [&](EntityId on) {
                if (std::none_of(b.rests.begin(), b.rests.end(), [&](const Body::Rest& r) { return r.on == on; })) {
                    b.rests.push_back({on, {}, 0});
                }
            };
            for (const auto& [one, other] : touched_) {
                if (one == id || other == id) {
                    lies_on(one == id ? other : one);
                }
            }
            for (const auto* pairs : {&touched_characters_, &touched_statics_}) {
                for (auto p = pairs->lower_bound({id, 0}); p != pairs->end() && p->first == id; ++p) {
                    lies_on(p->second);
                }
            }
            const float still_for = b.thrust && held_by_constraint(id) ? kStillHanging : 0.5f;
            if ((b.still > still_for && !(carry_ && carry_->body == id) && !links_.count(id)) || b.x[2] < floor) {
                b.asleep = true;
                b.slept_tick = first_tick + static_cast<std::uint64_t>(tick);
                b.v = b.w = {};
                b.anchor.clear();
                std::vector<Body::Rest> rests;
                for (const Body::Rest& r : b.rests) {
                    if (const auto now = rest_on(world, b, r.on)) {
                        rests.push_back(*now);
                    }
                }
                b.rests = std::move(rests);
            }
        }
        watch_carried(world);
        check_constraints();
        impact_damage(world, before);
        impact_sounds(world, all_contacts);
        if (kLooseThings) {
            hurled_landings(world, all_contacts);
            look_ahead(world);
        }
        // Each body that struck something this tick (VPhysicsCollision): its
        // entity told what (kNoEntity: the world), and how fast it closed.
        std::map<EntityId, std::pair<EntityId, float>> struck;
        for (const Contact& c : all_contacts) {
            auto& [other, speed] = struck.try_emplace(c.body, kNoEntity, 0.0f).first->second;
            if (c.closing > speed) {
                other = c.other == kNoBody ? kNoEntity : c.other;
                speed = c.closing;
            }
        }
        for (const auto& [id, hit] : struck) {
            if (Entity* e = world.entity(id); e && hit.second > 0) {
                e->struck(world, hit.first, hit.second);
            }
        }
    }
}

namespace {

// The mass of an entity's static physics object: its model's .phy, or a
// brush's solid in the map's collision lump; 0 without either.
float static_mass(World& world, const Entity& e) {
    const std::string_view model = e.value("model");
    if (model.size() > 1 && model[0] == '*') {
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index == 0 || index >= world.bsp().models.size()) {
            return 0;
        }
        const auto shape = PhysicsShape::from_brush(world.bsp(), index);
        return shape ? shape->mass : 0.0f;
    }
    const PhysicsShape* shape = world.physics_shape(model);
    return shape ? shape->mass : 0.0f;
}

} // namespace

void PhysicsProps::impact_damage(World& world, const std::map<EntityId, std::pair<Vec3, Vec3>>& before) {
    // CBaseEntity::TakeDamageFromCollision (0x100a8400): the one struck is
    // hurt if the other causes impact damage and it receives it, by
    // CalculateDefaultPhysicsDamage (0x10152060: Source's
    // CalculatePhysicsImpactDamage with the NPC table) times its
    // physdamagescale; a crush's damage (DMG_CRUSH), from the other.
    struct Hit {
        EntityId victim, by;
        float damage;
        formats::Vec3 from;
    };
    std::vector<Hit> hits;
    // Only the collisions that begin this tick.
    const auto touched = touched_;
    const auto touched_characters = touched_characters_;
    const auto touched_statics = touched_statics_;
    std::erase_if(touched_, [&](const auto& p) { return touching_before_.count(p) != 0; });
    std::erase_if(touched_characters_, [&](const auto& p) { return touching_characters_before_.count(p) != 0; });
    std::erase_if(touched_statics_, [&](const auto& p) { return touching_statics_before_.count(p) != 0; });
    touching_before_ = touched;
    touching_characters_before_ = touched_characters;
    touching_statics_before_ = touched_statics;
    const auto pre = [&](EntityId id) {
        const auto it = before.find(id);
        return it != before.end() ? it->second : std::pair<Vec3, Vec3>{};
    };
    // The struck one's damage from the striker `other` (id `by`): its own
    // mass and the speed it lost (CalculatePhysicsImpactDamage, 0x10151c00).
    const auto blow = [&](const Entity& ve, float my_mass, float my_dv, const Body& other, EntityId by) {
        const ImpactTable& table = kNpcImpactTable;
        const auto [other_v, other_w] = pre(by);
        // Angular velocity in degrees a second, along the body's own axes (Ipion's).
        const Vec3 local_w = scale(rotate(conj(other.q), other_w), 57.29578f);
        const float other_speed_sqr = dot(other_v, other_v);
        const float other_ang_sqr = dot(local_w, local_w);
        const float other_mass = other.mass;
        // m_impactEnergyScale: physdamagescale, 0.1 for 0 (CBreakableProp's
        // Spawn), 1 if below.
        float scale_e = ve.number("physdamagescale");
        if (scale_e == 0) {
            scale_e = 0.1f;
        } else if (scale_e < 0) {
            scale_e = 1.0f;
        }
        if (other_mass < table.min_mass ||
            (other_mass < table.small_mass_max && other_speed_sqr < table.small_mass_min_speed_sqr) ||
            (other_speed_sqr < table.min_speed_sqr && other_ang_sqr < table.min_rot_speed_sqr)) {
            return 0.0f;
        }
        float damage = 0;
        if (other_ang_sqr > table.min_rot_speed_sqr) {
            // (Ipion's inertia, as GetInertia gives it: kilogram square metres.)
            const Vec3 inertia = scale(Vec3{1.0f / other.inv_inertia[0], 1.0f / other.inv_inertia[1], 1.0f / other.inv_inertia[2]},
                                       kSquareMetresPerSquareInch);
            const float momentum = std::abs(inertia[0] * local_w[0]) + std::abs(inertia[1] * local_w[1]) +
                                   std::abs(inertia[2] * local_w[2]);
            damage = read_damage_table(table.angular, momentum * scale_e);
        }
        // The energy the collision took from each, in this one's mass.
        float energy = my_dv * my_dv * my_mass;
        const float other_dv = length(other_v) - length(other.v);
        float other_energy = other_dv * other_dv * other_mass;
        if (other_mass >= table.large_mass_min) {
            other_energy *= table.large_mass_scale;
        }
        energy += other_energy;
        energy *= scale_e / my_mass;
        damage += read_damage_table(table.linear, energy);
        if (other_mass < table.small_mass_max && table.small_mass_cap > 0) {
            damage = std::clamp(damage, 0.0f, table.small_mass_cap);
        }
        return damage;
    };
    // OpenBL's: what one thrown or shoved does to a thing it strikes that can
    // break, but none the map calls by name (docs/scripting/loose_things.md#throws-that-hurt).
    const double now = world.time();
    const auto thrown_blow = [&](const Entity& ve, const Body& other, EntityId by) {
        if (now >= other.hurled.until || other.thrown || !ve.targetname().empty()) {
            return 0.0f;
        }
        return hurled_damage(other.mass, length(pre(by).first), other.hurled.shoved);
    };
    for (const auto& [a, c] : touched_) {
        for (const auto& [victim, by] : {std::pair{a, c}, std::pair{c, a}}) {
            const Entity* ve = world.entity(victim);
            const Entity* be = world.entity(by);
            const auto vb = bodies_.find(victim), bb = bodies_.find(by);
            if (!ve || !be || vb == bodies_.end() || bb == bodies_.end() || !ve->receives_impact_damage()) {
                continue;
            }
            const Body& me = vb->second;
            const Body& other = bb->second;
            const float my_dv = length(pre(victim).first) - length(me.v);
            const float hard = thrown_blow(*ve, other, by);
            if (!be->causes_impact_damage() && hard <= 0) {
                continue;
            }
            if (const float damage = std::max(hard, be->causes_impact_damage() ? blow(*ve, me.mass, my_dv, other, by) : 0.0f);
                damage > 0) {
                hits.push_back({victim, by, damage, {other.x[0], other.x[1], other.x[2]}});
            }
        }
    }
    // A static object struck (a solid prop_dynamic, a func_breakable:
    // CBreakableProp's and CBreakable's VPhysicsCollision, 0x1018fe80 and
    // 0x1010e5c0, call TakeDamageFromCollision too). It does not move, so
    // it lost no speed; not moveable, its inverse mass is 1 over its
    // object's mass (0x10151ebe), the .phy's (the brush's solid in the
    // collision lump). *OpenBL's:* a prop without a .phy (its object a box)
    // has no mass to weigh by, and is not hurt. That Ipion reports a
    // collision with a static object to the game is Source's
    // (CALLBACK_GLOBAL_COLLIDE_STATIC); vphysics.dll was not read.
    for (const auto& [by, victim] : touched_statics_) {
        const Entity* ve = world.entity(victim);
        const Entity* be = world.entity(by);
        const auto bb = bodies_.find(by);
        if (!ve || !be || ve->removed() || bb == bodies_.end() || bodies_.count(victim) ||
            !ve->receives_impact_damage()) {
            continue;
        }
        const Body& other = bb->second;
        const float hard = thrown_blow(*ve, other, by);
        const float mass = be->causes_impact_damage() ? static_mass(world, *ve) : 0.0f;
        if (mass <= 0 && hard <= 0) {
            continue;
        }
        if (const float damage = std::max(hard, mass > 0 ? blow(*ve, mass, 0.0f, other, by) : 0.0f); damage > 0) {
            hits.push_back({victim, by, damage, {other.x[0], other.x[1], other.x[2]}});
        }
    }
    for (const Hit& h : hits) {
        world.damage(h.victim, {h.damage, 1 /* DMG_CRUSH */, h.from, h.by});
    }
    // Characters struck (ReceivesImpactDamage: always): the player's table
    // for the player, the NPCs' for NPCs, the damage a part of the
    // character's most health (times m_iMaxHealth over 100, 0x100a85e3).
    // *OpenBL's:* a character's own mass is the push mass (85 kg), its
    // velocity the player's (an NPC's, none), its scale 1.
    for (const auto& [by, victim] : touched_characters_) {
        if (Entity* e = world.entity(by)) {
            e->struck_character(world, victim);
        }
    }
    // OpenBL's: those a thrown or a shoved thing meets at speed, each once
    // (docs/scripting/loose_things.md); the game hurts them (take_hits). One
    // shoved may have touched them before it was.
    std::map<std::pair<EntityId, EntityId>, std::optional<std::size_t>> by_rule;
    for (const auto& [by, victim] : touched_characters) {
        const auto bb = bodies_.find(by);
        const Player* player = world.player();
        const Character* sheet = player && player->id() == victim ? player->character() : world.character(victim);
        const Entity* struck = world.entity(victim);
        if (bb == bodies_.end() || now >= bb->second.hurled.until || bb->second.thrown || bb->second.hurled.by == victim ||
            !sheet || dead(*sheet) || (struck && gargoyle_class(struck->classname()))) {
            continue;
        }
        Body& b = bb->second;
        const Vec3 v = pre(by).first;
        const float speed = length(v);
        if (std::find(b.hurled.met.begin(), b.hurled.met.end(), victim) != b.hurled.met.end()) {
            by_rule[{by, victim}] = std::nullopt;
            continue;
        }
        if (hurled_damage(b.mass, speed, b.hurled.shoved) <= 0 || hits_.size() >= 64) {
            continue;
        }
        b.hurled.met.push_back(victim);
        by_rule[{by, victim}] = hits_.size();
        hits_.push_back({by, victim, b.hurled.by, b.mass, speed, {b.x[0], b.x[1], b.x[2]},
                         {v[0] / speed, v[1] / speed, v[2] / speed}, b.hurled.shoved, 0.0f});
    }
    for (const auto& [by, victim] : touched_characters_) {
        const Entity* be = world.entity(by);
        const auto bb = bodies_.find(by);
        Player* player = world.player();
        const bool is_player = player && player->id() == victim;
        Character* sheet = is_player ? player->character() : world.character(victim);
        if (const Entity* struck = world.entity(victim); struck && gargoyle_class(struck->classname())) {
            continue; // Stone: no impact hurts him (docs/scripting/gargoyle.md#what-does-not-touch-him).
        } else if (struck && werewolf_class(struck->classname())) {
            continue; // The pieces of what it smashes (docs/scripting/werewolf.md#it-can-be-killed).
        }
        if (!be || bb == bodies_.end() || !be->causes_impact_damage() || !sheet || dead(*sheet)) {
            continue;
        }
        const ImpactTable& table = is_player ? kPlayerImpactTable : kNpcImpactTable;
        const Body& other = bb->second;
        if (other.thrown) {
            continue; // Its thrower's blow is what it does (Body::thrown).
        }
        // Pushed by this character just now (walking into it): no harm to it.
        if (other.pushed_by == victim && world.time() - other.pushed_at < 0.1) {
            continue;
        }
        const auto [other_v, other_w] = pre(by);
        const Vec3 local_w = scale(rotate(conj(other.q), other_w), 57.29578f);
        const float other_speed_sqr = dot(other_v, other_v), other_ang_sqr = dot(local_w, local_w);
        if (other.mass < table.min_mass ||
            (other.mass < table.small_mass_max && other_speed_sqr < table.small_mass_min_speed_sqr) ||
            (other_speed_sqr < table.min_speed_sqr && other_ang_sqr < table.min_rot_speed_sqr)) {
            continue;
        }
        float damage = 0;
        if (other_ang_sqr > table.min_rot_speed_sqr) {
            // (Ipion's inertia, as GetInertia gives it: kilogram square metres.)
                const Vec3 inertia = scale(Vec3{1.0f / other.inv_inertia[0], 1.0f / other.inv_inertia[1], 1.0f / other.inv_inertia[2]},
                                           kSquareMetresPerSquareInch);
            damage = read_damage_table(table.angular, std::abs(inertia[0] * local_w[0]) + std::abs(inertia[1] * local_w[1]) +
                                                           std::abs(inertia[2] * local_w[2]));
        }
        const float other_dv = length(other_v) - length(other.v);
        float energy = other_dv * other_dv * other.mass;
        if (other.mass >= table.large_mass_min) {
            energy *= table.large_mass_scale;
        }
        damage += read_damage_table(table.linear, energy / kShoveMass);
        if (other.mass < table.small_mass_max && table.small_mass_cap > 0) {
            damage = std::clamp(damage, 0.0f, table.small_mass_cap);
        }
        damage *= static_cast<float>(sheet->current("Max_Health")) * 0.01f;
        if (damage <= 0) {
            continue;
        }
        if (const auto rule = by_rule.find({by, victim}); rule != by_rule.end()) {
            if (rule->second) {
                hits_[*rule->second].crush = damage; // The game's to choose between.
            }
            continue;
        }
        if (is_player) {
            player->hurt_unsoaked(world, damage, 1 /* DMG_CRUSH */, by);
        } else {
            world.hurt_npc(victim, damage, 1, by);
        }
    }
}

void PhysicsProps::impact_sounds(World& world, const std::vector<Contact>& contacts) {
    // CBaseEntity::VPhysicsCollision (0x100a6640) -> PhysCollisionSound
    // (0x10031d50): each body that struck something plays its own
    // material's "impact" sound, at (speed / 320)² of full volume
    // (0x10449298), nothing under physics_impact_sound_min (0.1: 101
    // units/s), at most physics_impact_sound_max (1); not within 0.025 s of
    // its last; nothing if either material's gamematerial is X. *OpenBL's:*
    // the speed is the contact's closing speed, the fastest of the tick's.
    std::map<EntityId, std::pair<float, const Contact*>> fastest;
    for (const Contact& c : contacts) {
        auto& f = fastest[c.body];
        if (c.closing > f.first) {
            f = {c.closing, &c};
        }
    }
    const formats::SurfaceProperties& surfaces = world.surface_properties();
    for (const auto& [id, f] : fastest) {
        const auto it = bodies_.find(id);
        if (it == bodies_.end()) {
            continue;
        }
        Body& b = it->second;
        const float volume = std::min(1.0f, f.first * f.first / (320.0f * 320.0f));
        if (volume < 0.1f || world.time() - b.last_impact < 0.025) {
            continue;
        }
        const formats::SurfaceProperty& mine = surfaces.find(b.surface);
        char other_material = 'C';
        if (f.second->other != kNoBody) {
            if (const auto o = bodies_.find(f.second->other); o != bodies_.end()) {
                other_material = surfaces.find(o->second.surface).game_material;
            }
        }
        if (mine.game_material == 'X' || other_material == 'X') {
            continue;
        }
        b.last_impact = world.time();
        // Its "impact": a game sound ("Metal.Impact"), its own volume times
        // this (as Source's impact sounds play it).
        for (const std::string& name : mine.all("impact")) {
            if (world.play_game_sound(id, name, volume) != 0) {
                break;
            }
        }
        // NPCs hear it as the doing of whoever let go of it lately (a fifth
        // of a second; once a second for each). The original's is
        // PHYSICS_LOUD whatever the speed; *OpenBL's* is by how hard it
        // landed (docs/scripting/loose_things.md#noise), and a louder one is
        // heard within the second.
        if (b.attacker != kNoBody && world.time() < b.attacker_until) {
            const int loudness = kLooseThings ? landing_loudness(f.first) : 2;
            static constexpr NoiseType kNoises[] = {NoiseType::PhysicsSoft, NoiseType::PhysicsMedium,
                                                    NoiseType::PhysicsLoud};
            std::erase_if(noise_slots_, [&](const NoiseSlot& s) { return s.until <= world.time(); });
            const auto slot = std::find_if(noise_slots_.begin(), noise_slots_.end(),
                                           [&](const NoiseSlot& s) { return s.who == b.attacker; });
            const bool louder = slot != noise_slots_.end() && loudness > slot->loudness;
            if (louder || (slot == noise_slots_.end() && noise_slots_.size() < 8)) {
                if (louder) {
                    *slot = {b.attacker, world.time() + 1.0, loudness};
                } else {
                    noise_slots_.push_back({b.attacker, world.time() + 1.0, loudness});
                }
                world.make_noise(kNoises[loudness], {b.x[0], b.x[1], b.x[2]}, b.attacker);
            }
        }
    }
}

void PhysicsProps::push_by_brush(World& world, EntityId brush, std::size_t model, const Transform& before,
                                 const Transform& now, double seconds) {
    const Entity* be = world.entity(brush);
    if (!be || bodies_.empty() || model >= world.bsp().models.size()) {
        return;
    }
    const float dt = static_cast<float>(std::max(seconds, 1e-4));
    const Transform origin = Transform::translate(be->origin());
    const Transform delta = now.after(inverse(before));
    const auto& m = world.bsp().models[model];
    const Vec3 lo{m.mins[0], m.mins[1], m.mins[2]}, hi{m.maxs[0], m.maxs[1], m.maxs[2]};
    const formats::Vec3 centre = now.after(origin).apply({(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f});
    const float reach = length(sub(hi, lo)) * 0.5f;
    const auto inside = [&](const Transform& motion, const Body& b) {
        for (std::size_t i = 0; i < b.points.size(); ++i) {
            const formats::Vec3 c = corner(b, i);
            if (world.collision().trace_moved(model, motion.after(origin), c, c, {0, 0, 0}, {0, 0, 0}, contents::Solid).start_solid) {
                return true;
            }
        }
        return false;
    };
    for (auto& [id, b] : bodies_) {
        const Entity* e = world.entity(id);
        if (b.frozen || !e || e->removed() || e->hidden() || length(sub(b.x, {centre[0], centre[1], centre[2]})) > reach + b.radius) {
            continue;
        }
        if (!inside(now, b)) {
            continue;
        }
        // Where it was against the brush before, carried as the brush moved.
        const Vec3 x = delta.apply(b.x);
        const Quat turn = from_rotation(delta.rotation);
        const Vec3 moved = sub(x, b.x);
        for (Vec3& o : b.outside) {
            o = delta.apply(o);
        }
        b.x = x;
        b.q = normalize(mul(turn, b.q));
        b.x_prev = b.x;
        b.q_prev = b.q;
        b.v = scale(moved, 1.0f / dt);
        b.w = scale(rotation_vector(turn), 1.0f / dt);
        wake(id);
        place_entity(world, id, b);
        // Drawn between its last tick's places as the brush carried them.
        if (b.tick == ticks_) {
            b.tick_from = delta.after(b.tick_from.value_or(Transform{}));
            b.tick_to = e->motion();
        }
    }
}

void PhysicsProps::shove_by_npcs(World& world, double seconds) {
    const float dt = static_cast<float>(std::max(seconds, 1e-4));
    for (EntityId id = 0; id < world.entity_count(); ++id) {
        const Entity* e = world.entity(id);
        if (!e || e->removed() || e->hidden() || !npc_solid_class(e->classname())) {
            continue;
        }
        const Character* c = world.character(id);
        if (c && dead(*c)) {
            continue;
        }
        const formats::Vec3 at = e->position();
        const NpcHull hull = npc_hull(*e);
        const auto [it, fresh] = npc_places_.try_emplace(id, at);
        const formats::Vec3 was = it->second;
        it->second = at;
        const float speed = fresh ? 0.0f : std::hypot(at[0] - was[0], at[1] - was[1]) / dt;
        for (auto& [bid, b] : bodies_) {
            if (b.debris || b.frozen || b.mass >= kShoveMass || length(sub(b.x, {at[0], at[1], at[2] + 36.0f})) > b.radius + 48.0f) {
                continue;
            }
            const Entity* be = world.entity(bid);
            if (!be || be->removed() || be->hidden() ||
                (world.time() < b.hurled.until && ignored_by(bid) == id)) { // (One dodged flies past them.)
                continue;
            }
            // Its box against the NPC's hull, a unit grown.
            bool overlaps = true;
            for (int k = 0; k < 3 && overlaps; ++k) {
                float lo = 1e30f, hi = -1e30f;
                for (std::size_t i = 0; i < b.points.size(); ++i) {
                    const float v = corner(b, i)[static_cast<std::size_t>(k)];
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                }
                overlaps = hi >= at[k] + hull.mins[k] - 1.0f && lo <= at[k] + hull.maxs[k] + 1.0f;
            }
            if (!overlaps) {
                continue;
            }
            Vec3 dir{b.x[0] - at[0], b.x[1] - at[1], 0};
            const float l = std::hypot(dir[0], dir[1]);
            if (l < 1e-3f) {
                continue;
            }
            dir = scale(dir, 1.0f / l);
            const float want = std::max(speed, 60.0f);
            const float have = dot(b.v, dir);
            if (have >= want) {
                continue;
            }
            wake(bid);
            b.v = vadd(b.v, scale(dir, want - have));
            b.pushed_by = id;
            b.pushed_at = world.time();
        }
    }
}

void PhysicsProps::shove_out(const World& world, EntityId id, const formats::Vec3& at, EntityId by) {
    const auto it = bodies_.find(id);
    if (it == bodies_.end() || it->second.frozen || it->second.mass >= kShoveMass) {
        return;
    }
    Body& b = it->second;
    Vec3 dir{b.x[0] - at[0], b.x[1] - at[1], 0};
    const float l = std::hypot(dir[0], dir[1]);
    dir = l > 1e-3f ? scale(dir, 1.0f / l) : Vec3{1, 0, 0};
    constexpr float kSpeed = 60.0f;
    const float have = dot(b.v, dir);
    if (have >= kSpeed) {
        return;
    }
    wake(id);
    b.v = vadd(b.v, scale(dir, kSpeed - have));
    b.pushed_by = by;
    b.pushed_at = world.time();
}

void PhysicsProps::save_state(formats::KvNode& out) const {
    for (const auto& [id, b] : bodies_) {
        formats::KvNode& n = formats::add_block(out, std::to_string(id));
        formats::add_value(n, "asleep", b.asleep ? "1" : "0");
        formats::add_value(n, "frozen", b.frozen ? "1" : "0");
        if (b.asleep && (b.stepped || !b.rests.empty())) {
            std::string rests;
            for (const Body::Rest& r : b.rests) {
                char one[128];
                std::snprintf(one, sizeof one, "%s%u %g %g %g %g", rests.empty() ? "" : " ", static_cast<unsigned>(r.on),
                              r.at[0], r.at[1], r.at[2], r.high);
                rests += one;
            }
            formats::add_value(n, "rests", rests.empty() ? "none" : rests);
        }
        if (b.thrust) {
            formats::add_value(n, "thrust", "1");
        }
        if (b.debris) {
            formats::add_value(n, "debris", "1");
        }
        if (b.worn > 0) {
            formats::add_value(n, "worn", std::to_string(b.worn));
        }
        char text[160];
        std::snprintf(text, sizeof text, "%g %g %g %g %g %g", b.v[0], b.v[1], b.v[2], b.w[0], b.w[1], b.w[2]);
        formats::add_value(n, "velocity", text);
    }
}

void PhysicsProps::load_state(const World& world, const formats::KvNode* in) {
    for (auto& [id, b] : bodies_) {
        sync(world, id);
        b.buried.assign(b.points.size(), false);
        b.still = 0;
        const formats::KvNode* n = in ? formats::block_of(*in, std::to_string(id)) : nullptr;
        if (!n) {
            continue; // A save from before props moved: as the map has it.
        }
        b.asleep = formats::value_of(*n, "asleep") == "1";
        b.frozen = formats::value_of(*n, "frozen") == "1";
        b.rests.clear();
        const std::string rests(formats::value_of(*n, "rests"));
        b.stepped = !rests.empty();
        if (rests != "none") {
            std::istringstream text(rests);
            for (Body::Rest r; text >> r.on >> r.at[0] >> r.at[1] >> r.at[2] >> r.high;) {
                b.rests.push_back(r);
            }
        }
        // A save from before this was kept: a thing dropped or broken off
        // settles again, for it may hang where what it lay on was.
        if (const Entity* e = world.entity(id); rests.empty() && b.asleep && e && e->created()) {
            b.asleep = false;
        }
        b.thrust = formats::value_of(*n, "thrust") == "1";
        b.debris = formats::value_of(*n, "debris") == "1";
        b.worn = static_cast<float>(std::atof(std::string(formats::value_of(*n, "worn")).c_str()));
        b.hurled = {};
        if (b.debris) {
            debris_.insert(id);
        } else {
            debris_.erase(id);
        }
        std::sscanf(std::string(formats::value_of(*n, "velocity")).c_str(), "%f %f %f %f %f %f", &b.v[0], &b.v[1],
                    &b.v[2], &b.w[0], &b.w[1], &b.w[2]);
    }
}

} // namespace openbl::sim
