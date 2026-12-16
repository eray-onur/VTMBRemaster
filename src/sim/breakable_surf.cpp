// func_breakable_surf, breakable glass (vampire.dll's CBreakableSurface;
// docs/scripting/props.md#func_breakable_surf), and window_pane, a pane of
// it that falls out whole (CWindowPane).

#include "classes.hpp"
#include "openbl/sim/breakable_surf.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/filters.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/transform.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>

namespace openbl::sim {

namespace {

using formats::Vec3;

Vec3 add(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 scale(const Vec3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
Vec3 normalized(const Vec3& a) {
    const float l = length(a);
    return l > 0.0f ? scale(a, 1.0f / l) : a;
}

// Source's VectorAngles: the pitch and yaw that face along `f`.
Vec3 vector_angles(const Vec3& f) {
    constexpr float kDeg = 180.0f / 3.14159265358979f;
    if (f[0] == 0.0f && f[1] == 0.0f) {
        return {f[2] > 0.0f ? 270.0f : 90.0f, 0.0f, 0.0f};
    }
    float yaw = std::atan2(f[1], f[0]) * kDeg;
    if (yaw < 0.0f) {
        yaw += 360.0f;
    }
    float pitch = std::atan2(-f[2], std::sqrt(f[0] * f[0] + f[1] * f[1])) * kDeg;
    if (pitch < 0.0f) {
        pitch += 360.0f;
    }
    return {pitch, yaw, 0.0f};
}

// Source's AngleVectors' right and up (the angle matrix's columns: up the
// third, right the second negated).
void angle_vectors(const Vec3& angles, Vec3& right, Vec3& up) {
    const Transform t = angle_pose({}, angles);
    right = {-t.rotation[1], -t.rotation[4], -t.rotation[7]};
    up = {t.rotation[2], t.rotation[5], t.rotation[8]};
}

Vec3 parse_vec(std::string_view text) {
    Vec3 v{};
    std::sscanf(std::string(text).c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
    return v;
}

std::string vec_text(const Vec3& v) {
    char text[96];
    std::snprintf(text, sizeof text, "%.9g %.9g %.9g", v[0], v[1], v[2]);
    return text;
}

constexpr double kTick = 1.0 / 66.0; // The server's frame: a touch, or BreakThink's next look.
constexpr float kGravity = 800.0f;   // sv_gravity (MOVETYPE_FLYGRAVITY).
constexpr int kMaxPanes = 16;        // Across or up (Die, 0x10111fa1).
constexpr float kPaneSize = 0.0833333358f; // 1/12 as the float at 0x1046001c: a pane per 12 units.
constexpr float kShardSize = 4.0f;   // CreateShards' (0x10113199).
constexpr std::string_view kPaneModel = "models/gibs/brokenglass_piece.mdl";

// window_pane (CWindowPane, vampire.dll; Spawn 0x1010f5f0): a pane fallen
// out whole (DropPane), brokenglass_piece.mdl lying in the glass's plane,
// SOLID_BBOX by its model's box, falling under gravity (MOVETYPE_FLYGRAVITY)
// and turning by its angular velocity. Touching anything but other glass
// (PaneTouch, 0x1010f710: collision group 4 aside) it shatters (Die,
// 0x1010f740): a 12 by 12 spray of white shards where it is, and it is
// gone. *OpenBL's:* what it touches is what World::trace finds on its way
// (the world, brush entities, props, NPCs; not the player).
class WindowPane final : public Entity {
public:
    using Entity::Entity;
    void spawn(World& world) override {
        Entity::spawn(world);
        if (!started_) {
            at_ = origin();
            angles_ = parse_vec(value("angles"));
            start_angles_ = angles_;
            started_ = true;
        }
        if (const auto box = world.model_bounds(kPaneModel)) {
            mins_ = box->first;
            maxs_ = box->second;
        }
        set_next_think(world.time() + kTick);
    }
    void set_spin(const Vec3& spin) { spin_ = spin; }
    void think(World& world) override {
        const float dt = static_cast<float>(kTick);
        velocity_[2] -= kGravity * dt;
        const Vec3 to = add(at_, scale(velocity_, dt));
        const Trace t = world.trace(at_, to, mins_, maxs_,
                                    contents::Solid | contents::Window | contents::Grate | contents::Moveable |
                                        contents::Monster,
                                    id());
        if (t.fraction < 1.0f || t.start_solid) {
            at_ = t.end;
            World::Shatter s;
            s.origin = at_;
            s.angles = angles_;
            s.force_origin = at_;
            s.width = s.height = 12.0f;
            world.note_shatter(s);
            world.remove(id());
            return;
        }
        at_ = to;
        for (int k = 0; k < 3; ++k) {
            angles_[k] += spin_[k] * dt;
        }
        set_motion(world, angle_pose(at_, angles_).after(inverse(angle_pose(origin(), start_angles_))));
        set_next_think(world.time() + kTick);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "pane_at", vec_text(at_));
        formats::add_value(out, "pane_angles", vec_text(angles_));
        formats::add_value(out, "pane_velocity", vec_text(velocity_));
        formats::add_value(out, "pane_spin", vec_text(spin_));
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (!formats::value_of(in, "pane_at").empty()) {
            at_ = parse_vec(formats::value_of(in, "pane_at"));
            angles_ = parse_vec(formats::value_of(in, "pane_angles"));
            velocity_ = parse_vec(formats::value_of(in, "pane_velocity"));
            spin_ = parse_vec(formats::value_of(in, "pane_spin"));
            start_angles_ = parse_vec(value("angles"));
            started_ = true;
            set_motion(world, angle_pose(at_, angles_).after(inverse(angle_pose(origin(), start_angles_))));
            set_next_think(world.time() + kTick);
        }
    }

private:
    Vec3 at_{}, angles_{}, start_angles_{}, velocity_{}, spin_{};
    Vec3 mins_{-9.65f, -15.0892f, 0.0f}, maxs_{4.4924f, 18.7137f, 0.6542f}; // The model's, until read.
    bool started_ = false;
};

// func_breakable_surf (CBreakableSurface: Spawn 0x101134f0, TraceAttack
// 0x10110da0, OnTakeDamage 0x10110b20, Die 0x10111ba0). Whole until its
// health is gone, then cracked and no longer solid, in panes of about 12
// units (at most 16 across and up) that shatter where struck, where
// walked through, and fall when too little holds them.
class FuncBreakableSurf final : public Entity {
public:
    FuncBreakableSurf(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        health_ = static_cast<int>(number("health", 0.0f));
        fragility_ = static_cast<int>(number("fragility", 0.0f));
        surface_type_ = static_cast<int>(number("surfacetype", 0.0f));
        lower_left_ = parse_vec(value("lowerleft"));
        upper_left_ = parse_vec(value("upperleft"));
        lower_right_ = parse_vec(value("lowerright"));
        upper_right_ = parse_vec(value("upperright"));
        rng_.seed(19700101u + id);
    }
    void spawn(World& world) override {
        Entity::spawn(world);
        // Hammer's error (1: not a quad, 2: not flat): "Unable to create a
        // breakable surface", and it is removed (0x10113520).
        if (const int error = static_cast<int>(number("error", 0.0f)); error == 1 || error == 2) {
            std::cerr << "func_breakable_surf " << id() << ": unable to create a breakable surface\n";
            world.remove(id());
        }
    }
    // Melee swings gather it by its flag 0x20000000, which Spawn always
    // sets. *OpenBL's:* until the last pane is gone.
    bool breakable() const override { return !broken_ || num_broken_ < wide_ * high_; }
    bool take_damage(World& world, const Damage& d) override {
        if (removed() || hidden()) {
            return false;
        }
        if (d.line) {
            trace_attack(world, d, (*d.line)[0], (*d.line)[1]);
            return true;
        }
        // OnTakeDamage: a blast's alone, from where it went off to this
        // one's middle (a trace of no contents, so it ends there), its
        // direction toward the blast.
        if (!(d.bits & damage_bits::Blast)) {
            return false;
        }
        const Vec3 centre = middle(world);
        trace_attack(world, d, centre, centre, normalized(sub(d.from, centre)));
        return true;
    }
    void think(World& world) override {
        if (settling_) {
            settling_ = false;
            break_think(world);
        }
        const bool left = broken_ && num_broken_ < wide_ * high_;
        if (left && !hidden()) {
            touches(world);
        }
        if (settling_ || (broken_ && num_broken_ < wide_ * high_)) {
            set_next_think(world.time() + kTick);
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "health", health_);
        formats::add_value(out, "broken", broken_ ? "1" : "0");
        if (!broken_) {
            return;
        }
        formats::add_number(out, "wide", wide_);
        formats::add_number(out, "high", high_);
        formats::add_value(out, "corner", vec_text(corner_));
        formats::add_value(out, "normal", vec_text(normal_));
        formats::add_number(out, "panel_width", panel_width_);
        formats::add_number(out, "panel_height", panel_height_);
        formats::add_number(out, "num_broken", num_broken_);
        formats::add_value(out, "settling", settling_ ? "1" : "0");
        std::ostringstream supports;
        for (int w = 0; w < wide_; ++w) {
            for (int h = 0; h < high_; ++h) {
                supports << (w || h ? " " : "") << supports_[static_cast<std::size_t>(w * kMaxPanes + h)];
            }
        }
        formats::add_value(out, "supports", supports.str());
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        health_ = static_cast<int>(formats::number_of(in, "health", health_));
        broken_ = formats::value_of(in, "broken") == "1";
        if (!broken_) {
            return;
        }
        wide_ = std::clamp(static_cast<int>(formats::number_of(in, "wide", 0)), 0, kMaxPanes);
        high_ = std::clamp(static_cast<int>(formats::number_of(in, "high", 0)), 0, kMaxPanes);
        corner_ = parse_vec(formats::value_of(in, "corner"));
        normal_ = parse_vec(formats::value_of(in, "normal"));
        panel_width_ = static_cast<float>(formats::number_of(in, "panel_width", 12.0));
        panel_height_ = static_cast<float>(formats::number_of(in, "panel_height", 12.0));
        num_broken_ = static_cast<int>(formats::number_of(in, "num_broken", 0));
        settling_ = formats::value_of(in, "settling") == "1";
        supports_.fill(1.0f);
        std::istringstream supports{std::string(formats::value_of(in, "supports"))};
        for (int w = 0; w < wide_; ++w) {
            for (int h = 0; h < high_; ++h) {
                supports >> supports_[static_cast<std::size_t>(w * kMaxPanes + h)];
            }
        }
        angle_vectors(vector_angles(scale(normal_, -1.0f)), right_, up_);
        // Not solid (and the client's panes drawn again: the original's
        // RecalcThink, 0x1010ff40, also throws every broken pane's shards
        // again; OpenBL's does not).
        world.set_brush_solid(id(), false);
        ++revision_;
        set_next_think(world.time() + kTick);
    }
    GlassPanes panes() const {
        GlassPanes p;
        p.broken = broken_;
        p.wide = wide_;
        p.high = high_;
        p.corner = corner_;
        p.right = right_;
        p.up = up_;
        p.normal = normal_;
        p.panel_width = panel_width_;
        p.panel_height = panel_height_;
        p.surface_type = surface_type_;
        for (int w = 0; w < wide_; ++w) {
            for (int h = 0; h < high_; ++h) {
                p.solid[static_cast<std::size_t>(w * kMaxPanes + h)] = !is_broken(w, h);
            }
        }
        p.revision = revision_;
        return p;
    }

private:
    // TraceAttack: the damage, if its filter lets the attacker through, off
    // its health; at none left it breaks (or, broken, OnBreak again), and
    // a blow's or a shot's panes shatter where it struck, a blast's all.
    void trace_attack(World& world, const Damage& d, const Vec3& start, const Vec3& end,
                      std::optional<Vec3> direction = std::nullopt) {
        if (const std::string_view filter = value("dmg_filter_name");
            !filter.empty() && !passes_filter(world, filter, d.attacker)) {
            return;
        }
        health_ = static_cast<int>(static_cast<float>(health_) - d.points);
        fire_output(world, "OnHealthChanged", d.attacker, std::to_string(health_));
        if (health_ > 0) {
            return;
        }
        const Vec3 dir = direction ? *direction : normalized(sub(end, start));
        if (!broken_) {
            die(world, d.attacker, dir);
        } else {
            fire_output(world, "OnBreak", d.attacker);
        }
        constexpr int kStrikes =
            damage_bits::Club | damage_bits::Slash | damage_bits::Bullet | damage_bits::Buckshot; // 0x4000086
        if (d.bits & kStrikes) {
            float fw = 0, fh = 0;
            pane_pos(end, fw, fh);
            const int w = static_cast<int>(fw), h = static_cast<int>(fh);
            const Vec3 struck = scale(dir, 500.0f);
            shatter_pane(world, w, h, struck, end);
            if (surface_type_ == 0) {
                // The panes beside, when struck within a fifth of one.
                const float across = fw - static_cast<float>(w), along = fh - static_cast<float>(h);
                if (across > 0.8f && w != wide_ - 1) {
                    shatter_pane(world, w + 1, h, struck, end);
                } else if (across < 0.2f && w != 0) {
                    shatter_pane(world, w - 1, h, struck, end);
                }
                if (along > 0.8f && h != high_ - 1) {
                    shatter_pane(world, w, h + 1, struck, end);
                } else if (along < 0.2f && h != 0) {
                    shatter_pane(world, w, h - 1, struck, end);
                }
                // And, by chance, the one or two above.
                const Vec3 above = scale(dir, 1000.0f);
                if (random_int(0, 1) == 0) {
                    shatter_pane(world, w, h + 1, above, end);
                    if (random_int(0, 1) == 0) {
                        shatter_pane(world, w, h + 2, above, end);
                    }
                }
            }
        } else if ((d.bits & damage_bits::Blast) && surface_type_ == 0) {
            const Vec3 force = scale(normal_, dot(normal_, dir) > 0.0f ? 3000.0f : -3000.0f);
            const int total = wide_ * high_;
            if (num_broken_ >= total) {
                return;
            }
            const Vec3 angles = vector_angles(scale(normal_, -1.0f));
            if (static_cast<float>(num_broken_) < static_cast<float>(total) * 0.1f) {
                // Hardly broken yet: one spray over the whole of it.
                shards(world, corner_, angles, force, end, static_cast<float>(wide_) * panel_width_,
                       static_cast<float>(high_) * panel_height_);
            } else {
                // Else a spray for each run of panes left, column by column.
                for (int w = 0; w < wide_; ++w) {
                    int run = 0;
                    for (int h = 0; h <= high_; ++h) {
                        if (h < high_ && !is_broken(w, h)) {
                            ++run;
                            continue;
                        }
                        if (run > 0) {
                            const Vec3 at = add(add(corner_, scale(right_, static_cast<float>(w) * panel_width_)),
                                                scale(up_, static_cast<float>(h - run) * panel_height_));
                            shards(world, at, angles, force, end, panel_width_, static_cast<float>(run) * panel_height_);
                        }
                        run = 0;
                    }
                }
            }
            break_all_panes();
        }
        ++revision_;
        world.touch();
    }

    // Die: OnBreak; the panes laid out along the face, as many as fit in
    // 12 units (at most 16), all held; no longer solid, but touched.
    void die(World& world, EntityId breaker, const Vec3& dir) {
        if (broken_) {
            return;
        }
        broken_ = true;
        fire_output(world, "OnBreak", breaker);
        const Vec3 a = sub(lower_left_, lower_right_), b = sub(lower_left_, upper_left_);
        normal_ = normalized({a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]});
        // Struck from the other side: the corners a unit along it, and it
        // turned to face the way the blow went.
        float sign = -1.0f;
        if (dot(normal_, dir) < 0.0f) {
            for (Vec3* v : {&lower_left_, &upper_left_, &lower_right_, &upper_right_}) {
                *v = add(*v, normal_);
            }
            normal_ = scale(normal_, -1.0f);
            sign = 1.0f;
        }
        angle_vectors(vector_angles(scale(normal_, -1.0f)), right_, up_);
        // Its width the edge across (lower left to lower right) if that
        // runs along the right, else the other one, then the corner lowest
        // along both.
        Vec3 across = a, along = b;
        if (std::abs(dot(right_, a)) < 0.5f) {
            across = scale(b, sign);
            along = scale(a, sign);
        }
        const bool left = dot(right_, across) < 0.0f, low = dot(up_, along) < 0.0f;
        corner_ = left ? (low ? lower_left_ : upper_left_) : (low ? lower_right_ : upper_right_);
        const float width = length(across), height = length(along);
        wide_ = std::min(static_cast<int>(width * kPaneSize), kMaxPanes);
        high_ = std::min(static_cast<int>(height * kPaneSize), kMaxPanes);
        panel_width_ = wide_ > 0 ? width / static_cast<float>(wide_) : width;
        panel_height_ = high_ > 0 ? height / static_cast<float>(high_) : height;
        supports_.fill(1.0f);
        world.set_brush_solid(id(), false);
        ++revision_;
        set_next_think(world.time() + kTick);
        world.touch();
    }

    // Where `p` lies on the face, in panes across and up (0x101128d0).
    void pane_pos(const Vec3& p, float& w, float& h) const {
        const Vec3 d = sub(p, corner_);
        w = dot(d, right_) / panel_width_;
        h = dot(d, up_) / panel_height_;
    }
    bool is_broken(int w, int h) const {
        // Out of range counts as broken (0x101123b0).
        if (w < 0 || w >= wide_ || h < 0 || h >= high_) {
            return true;
        }
        return supports_[static_cast<std::size_t>(w * kMaxPanes + h)] == -1.0f;
    }
    // BreakPane (0x10112b90): gone from the grid, and BreakThink looks at
    // what is left to hold the rest.
    void break_pane(World& world, int w, int h) {
        ++num_broken_;
        supports_[static_cast<std::size_t>(w * kMaxPanes + h)] = -1.0f;
        ++revision_;
        settling_ = true;
        if (!next_think() || *next_think() > world.time() + kTick) {
            set_next_think(world.time() + kTick);
        }
    }
    // BreakAllPanes (0x10112a10).
    void break_all_panes() {
        for (int w = 0; w < wide_; ++w) {
            for (int h = 0; h < high_; ++h) {
                supports_[static_cast<std::size_t>(w * kMaxPanes + h)] = -1.0f;
            }
        }
        num_broken_ = wide_ * high_;
        ++revision_;
    }
    Vec3 pane_corner(int w, int h) const {
        return add(add(corner_, scale(right_, static_cast<float>(w) * panel_width_)),
                   scale(up_, static_cast<float>(h) * panel_height_));
    }
    // ShatterPane (0x101132a0): a pane still there breaks into shards.
    void shatter_pane(World& world, int w, int h, const Vec3& force, const Vec3& force_origin) {
        if (is_broken(w, h)) {
            return;
        }
        break_pane(world, w, h);
        shards(world, pane_corner(w, h), vector_angles(scale(normal_, -1.0f)), force, force_origin, panel_width_,
               panel_height_);
    }
    // DropPane (0x10112d50): a pane falls out whole, a window_pane, with a
    // 12 by 12 spray of shards where it was.
    void drop_pane(World& world, int w, int h) {
        if (is_broken(w, h)) {
            return;
        }
        break_pane(world, w, h);
        const Vec3 at = pane_corner(w, h);
        const Vec3 angles = vector_angles(scale(normal_, -1.0f));
        shards(world, at, angles, {}, {}, 12.0f, 12.0f);
        // CreateWindowPane (0x1010f8b0), then turning -120 to 120 degrees a
        // second about each axis (rand() * 0.0073244 - 120).
        const EntityId pane = world.create({{"classname", "window_pane"},
                                            {"model", std::string(kPaneModel)},
                                            {"origin", vec_text(at)},
                                            {"angles", vec_text(angles)}});
        world.spawn(pane);
        if (auto* p = dynamic_cast<WindowPane*>(world.entity(pane))) {
            std::uniform_int_distribution<int> c_rand(0, 32767);
            Vec3 spin{};
            for (float& s : spin) {
                s = static_cast<float>(c_rand(rng_)) * 0.0073244f - 120.0f;
            }
            p->set_spin(spin);
        }
    }
    // CreateShards (0x10113050): the client's spray, white glass.
    void shards(World& world, const Vec3& at, const Vec3& angles, const Vec3& force, const Vec3& force_origin, float width,
                float height) const {
        World::Shatter s;
        s.origin = at;
        s.angles = angles;
        s.force = force;
        s.force_origin = force_origin;
        s.width = width;
        s.height = height;
        s.shard_size = kShardSize;
        s.surface_type = surface_type_;
        world.note_shatter(s);
    }
    // GetSupport (0x10112470): how much holds pane (w, h), from the panes
    // about it, the edges holding as panes do; the one under it holds most.
    float support(int w, int h) const {
        const auto s = [&](int x, int y) {
            return std::max(0.0f, supports_[static_cast<std::size_t>(x * kMaxPanes + y)]);
        };
        const bool top = h == high_ - 1, bottom = h == 0, first = w == 0, last = w == wide_ - 1;
        float sum = top ? 1.01f : s(w, h + 1) + 0.01f;
        sum += bottom ? 1.25f : 1.25f * s(w, h - 1);
        sum += first ? 1.0f : s(w - 1, h);
        sum += last ? 1.0f : s(w + 1, h);
        sum += (!bottom && !first) ? s(w - 1, h - 1) : 1.0f;
        sum += (!bottom && !last) ? s(w + 1, h - 1) : 1.0f;
        sum += (!top && !last) ? 0.25f * s(w + 1, h + 1) : 0.25f;
        sum += (!top && !first) ? 0.25f * s(w - 1, h + 1) : 0.25f;
        return sum;
    }
    // BreakThink (0x10112650): each pane's support, from all as they were,
    // over 6.75 (what a pane with all about it has); one held by less than
    // its fragility in hundredths of a fifth falls out whole or shatters,
    // even odds, and the rest are looked at again next frame.
    void break_think(World& world) {
        if (surface_type_ == 1) {
            return;
        }
        std::array<float, 256> next{};
        for (int w = 0; w < wide_; ++w) {
            for (int h = 0; h < high_; ++h) {
                if (!is_broken(w, h)) {
                    next[static_cast<std::size_t>(w * kMaxPanes + h)] = support(w, h);
                }
            }
        }
        const float least = static_cast<float>(static_cast<double>(fragility_) * 0.01 * 0.2);
        bool fell = false;
        for (int w = 0; w < wide_; ++w) {
            for (int h = 0; h < high_; ++h) {
                if (is_broken(w, h)) {
                    continue;
                }
                float& held = supports_[static_cast<std::size_t>(w * kMaxPanes + h)];
                held = static_cast<float>(next[static_cast<std::size_t>(w * kMaxPanes + h)] * 0.14814814814814814);
                if (held < least) {
                    if (random_int(0, 1) != 0) {
                        drop_pane(world, w, h);
                    } else {
                        shatter_pane(world, w, h, {}, {});
                    }
                    fell = true;
                }
            }
        }
        if (fell) {
            settling_ = true;
            ++revision_;
            world.touch();
        }
    }
    // The player and the NPCs in it (Touch, each frame they are).
    void touches(World& world) {
        const std::string_view model = value("model");
        if (model.size() < 2 || model[0] != '*') {
            return;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index == 0 || index >= world.bsp().models.size()) {
            return;
        }
        Transform pose = Transform::translate(origin());
        if (const auto moved = world.render_transform(id())) {
            pose = moved->after(pose);
        }
        const auto box = world.prop_box(id());
        if (!box) {
            return;
        }
        const auto inside = [&](const Vec3& at, const Vec3& mins, const Vec3& maxs) {
            for (int k = 0; k < 3; ++k) {
                if (at[k] + maxs[k] < box->first[k] || at[k] + mins[k] > box->second[k]) {
                    return false;
                }
            }
            return world.collision().trace_moved(index, pose, at, at, mins, maxs, contents::Any).start_solid;
        };
        if (const Player* player = world.player(); player && !player->dead() && !player->hidden() &&
                                                   inside(player->feet(), player->mins(), player->maxs())) {
            surface_touch(world, player->feet(), player->mins(), player->maxs(), player->velocity());
        }
        std::unordered_map<EntityId, Vec3> now;
        const std::vector<EntityId>& npcs = world.ids_of<Npc>();
        for (std::size_t i = 0; i < npcs.size() && num_broken_ < wide_ * high_; ++i) {
            const Entity* e = world.entity(npcs[i]);
            const Character* c = world.character(npcs[i]);
            if (!e || e->removed() || e->hidden() || (c && dead(*c))) {
                continue;
            }
            const Vec3 at = e->position();
            const NpcHull hull = npc_hull(*e);
            if (!inside(at, hull.mins, hull.maxs)) {
                continue;
            }
            // *OpenBL's:* its velocity from where it was a frame ago.
            Vec3 velocity{};
            if (const auto was = touching_.find(npcs[i]); was != touching_.end()) {
                velocity = scale(sub(at, was->second), static_cast<float>(1.0 / kTick));
            }
            now[npcs[i]] = at;
            surface_touch(world, at, hull.mins, hull.maxs, velocity);
        }
        touching_ = std::move(now);
    }
    // SurfaceTouch (0x101104c0): the panes behind the toucher's box,
    // projected on the face, shatter, and by chance the column before and
    // the one after the next (the original's maxW + 1), flung at five
    // times its velocity from its origin.
    void surface_touch(World& world, const Vec3& at, const Vec3& mins, const Vec3& maxs, const Vec3& velocity) {
        const auto on_face = [&](const Vec3& p) { return sub(p, scale(normal_, dot(sub(p, corner_), normal_))); };
        float w1 = 0, h1 = 0, w2 = 0, h2 = 0;
        pane_pos(on_face(add(at, mins)), w1, h1);
        pane_pos(on_face(add(at, maxs)), w2, h2);
        const int min_w = static_cast<int>(std::floor(std::max(0.0f, std::min(w1, w2))));
        const int max_w = static_cast<int>(std::ceil(std::min(static_cast<float>(wide_), std::max(w1, w2))));
        const int min_h = static_cast<int>(std::floor(std::max(0.0f, std::min(h1, h2))));
        const int max_h = static_cast<int>(std::ceil(std::min(static_cast<float>(high_), std::max(h1, h2))));
        const Vec3 force = scale(velocity, 5.0f);
        for (int h = min_h; h < max_h; ++h) {
            if (random_int(0, 1)) {
                shatter_pane(world, min_w - 1, h, force, at);
            }
            for (int w = min_w; w < max_w; ++w) {
                shatter_pane(world, w, h, force, at);
            }
            if (random_int(0, 1)) {
                shatter_pane(world, max_w + 1, h, force, at);
            }
        }
        ++revision_;
        world.touch();
    }
    Vec3 middle(const World& world) const {
        if (const auto box = world.prop_box(id())) {
            return scale(add(box->first, box->second), 0.5f);
        }
        return origin();
    }
    int random_int(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng_); }

    int health_ = 0;
    int fragility_ = 0;
    int surface_type_ = 0;
    bool broken_ = false;
    Vec3 lower_left_{}, upper_left_{}, lower_right_{}, upper_right_{};
    // Laid out by Die.
    int wide_ = 0, high_ = 0;
    Vec3 corner_{}, normal_{}, right_{}, up_{};
    float panel_width_ = 0, panel_height_ = 0;
    std::array<float, 256> supports_{}; // By w * 16 + h; -1 broken.
    int num_broken_ = 0;
    bool settling_ = false; // BreakThink to come.
    std::uint32_t revision_ = 0;
    std::unordered_map<EntityId, Vec3> touching_; // NPCs in it last frame, where they were.
    std::mt19937 rng_;
};

} // namespace

std::optional<GlassPanes> glass_panes(const World& world, EntityId id) {
    const auto* glass = dynamic_cast<const FuncBreakableSurf*>(world.entity(id));
    if (!glass) {
        return std::nullopt;
    }
    return glass->panes();
}

void add_breakable_surf_classes(EntityClasses& classes) {
    classes["func_breakable_surf"] = make<FuncBreakableSurf>();
    classes["window_pane"] = make<WindowPane>();
}

} // namespace openbl::sim
