#include "openbl/sim/beam.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace openbl::sim {

namespace {

constexpr double kDamageStep = 0.1; // UpdateThink hurts ten times a second.

// Whether the segment a-b passes through the box lo-hi.
bool segment_meets_box(const formats::Vec3& a, const formats::Vec3& b, const formats::Vec3& lo, const formats::Vec3& hi) {
    float enter = 0.0f, leave = 1.0f;
    for (std::size_t i = 0; i < 3; ++i) {
        const float d = b[i] - a[i];
        if (std::abs(d) < 1e-6f) {
            if (a[i] < lo[i] || a[i] > hi[i]) {
                return false;
            }
            continue;
        }
        float t0 = (lo[i] - a[i]) / d, t1 = (hi[i] - a[i]) / d;
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave) {
            return false;
        }
    }
    return true;
}

} // namespace

EnvBeam::EnvBeam(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    int r = 255, g = 255, b = 255;
    std::sscanf(std::string(value("rendercolor")).c_str(), "%d %d %d", &r, &g, &b);
    color_ = {std::clamp(r, 0, 255) / 255.0f, std::clamp(g, 0, 255) / 255.0f, std::clamp(b, 0, 255) / 255.0f};
    width_ = number("BoltWidth");
    noise_ = number("NoiseAmplitude");
}

void EnvBeam::activate(World& world) {
    Entity::activate(world);
    // "Start on": its first strike as the map starts (CEnvBeam::Activate).
    if (spawnflags() & kStartOn) {
        active_ = true;
        set_next_think(world.time());
    }
}

bool EnvBeam::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                    EntityId caller) {
    if (iequals(name, "TurnOn") || (iequals(name, "Toggle") && !active_)) {
        if (!active_) {
            active_ = true;
            fired_ = world.time(); // (0x100fefc3: the time it was off is not billed.)
            set_next_think(world.time());
        }
        return true;
    }
    if (iequals(name, "TurnOff") || iequals(name, "Toggle")) {
        // (A strike already shown lives out its life, as the original's
        // temporary beam does.)
        active_ = false;
        set_next_think(std::nullopt);
        return true;
    }
    if (iequals(name, "StrikeOnce")) {
        strike(world);
        return true;
    }
    if (iequals(name, "Color")) {
        int r = 255, g = 255, b = 255;
        std::sscanf(std::string(parameter).c_str(), "%d %d %d", &r, &g, &b);
        color_ = {std::clamp(r, 0, 255) / 255.0f, std::clamp(g, 0, 255) / 255.0f, std::clamp(b, 0, 255) / 255.0f};
        return true;
    }
    // CBeam's InputWidth (0x100bc080; its width at both ends) and InputNoise
    // (0x100bc0f0). The Fu lab's and the museum's level scripts thin their
    // lasers to 1 so (SetBeamWidth). A strike keeps BoltWidth and
    // NoiseAmplitude.
    if (iequals(name, "Width")) {
        width_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
        return true;
    }
    if (iequals(name, "Noise")) {
        noise_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
        return true;
    }
    return Entity::input(world, name, parameter, activator, caller);
}

bool EnvBeam::ends(const World& world, formats::Vec3& start, formats::Vec3& end) const {
    const auto first = [&](std::string_view key, formats::Vec3& at) {
        const std::string_view name = value(key);
        if (name.empty()) {
            return false;
        }
        const auto found = world.find_by_name(name);
        if (found.empty()) {
            return false;
        }
        at = world.entity(found.front())->position();
        return true;
    };
    return first("LightningStart", start) && first("LightningEnd", end);
}

void EnvBeam::think(World& world) {
    if (!active_) {
        return;
    }
    const float life = number("life");
    if (life != 0.0f) {
        // StrikeThink (0x100ff090): it strikes, shown for its life, and again
        // its life and StrikeTime later (a random part of StrikeTime with
        // spawnflag 4).
        double again = life + number("StrikeTime");
        if (spawnflags() & kRandom) {
            again = life + std::uniform_real_distribution<double>(0.0, std::max(number("StrikeTime"), 0.0f))(world.sound_rng());
        }
        set_next_think(world.time() + again);
        strike(world);
        return;
    }
    // On for good: UpdateThink (0x100ffce0) hurts what crosses it each tenth
    // of a second, by its damage times the seconds since it last did.
    set_next_think(world.time() + kDamageStep);
    if (number("damage") > 0 && world.time() >= fired_ + kDamageStep - 1e-9) {
        hurt(world, world.time() - fired_);
    }
}

void EnvBeam::strike(World& world) {
    formats::Vec3 a{}, b{};
    if (!ends(world, a, b)) {
        return;
    }
    const float life = number("life");
    if (life != 0.0f) {
        shown_until_ = world.time() + life;
        // Its damage at once (BeamDamageInstant: a second's worth; Source's,
        // not read in vampire.dll).
        if (number("damage") > 0) {
            fired_ = world.time() - 1.0;
            hurt(world, 1.0);
        }
    } else {
        fired_ = world.time();
    }
    // Sparks where it lands (impact_particle, Bloodlines').
    if (const std::string_view particle = value("impact_particle"); !particle.empty()) {
        World::ExplosionEffect fx;
        fx.origin = b;
        fx.particle = std::string(particle);
        world.request_explosion_effect(std::move(fx));
    }
}

void EnvBeam::hurt(World& world, double seconds) {
    fired_ = world.time();
    formats::Vec3 a{}, b{};
    Player* p = world.player();
    if (!p || !ends(world, a, b)) {
        return;
    }
    // The line, as far as the world lets it through (MASK_SOLID), against
    // the player's box. (OpenBL: NPCs crossing it are not hurt.) What it
    // does is rolled, as most damage is: its damage times the seconds as
    // dice of bashing, one at least (BeamDamage, 0x100bbef0).
    const Trace t = world.trace(a, b, {0, 0, 0}, {0, 0, 0}, contents::Solid, id());
    const formats::Vec3 feet = p->feet(), lo_off = p->mins(), hi_off = p->maxs();
    const formats::Vec3 lo{feet[0] + lo_off[0], feet[1] + lo_off[1], feet[2] + lo_off[2]};
    const formats::Vec3 hi{feet[0] + hi_off[0], feet[1] + hi_off[1], feet[2] + hi_off[2]};
    if (segment_meets_box(a, t.end, lo, hi)) {
        const int dice = std::max(1, static_cast<int>(number("damage") * static_cast<float>(seconds) + 1e-3f));
        p->hurt(world, DiceDamage{DamageKind::Bashing, dice, 0}, id());
    }
}

std::optional<EnvBeam::View> EnvBeam::view(const World& world) const {
    if (hidden() || removed()) {
        return std::nullopt;
    }
    // A strike shows for its life, on or off (Strike, 0x100ff310, needs only
    // its ends: the Fu lab's arcs are off and struck by StrikeOnce); a beam
    // on for good, while it is on.
    if (number("life") != 0.0f ? world.time() >= shown_until_ : !active_) {
        return std::nullopt;
    }
    View v;
    if (!ends(world, v.start, v.end)) {
        return std::nullopt;
    }
    const bool struck = number("life") != 0.0f;
    v.width = struck ? number("BoltWidth") : width_;
    v.noise = struck ? number("NoiseAmplitude") : noise_;
    std::array<float, 3> color = color_;
    if (value("_recolored") == "1") {
        // The Color input changed it (World::send_input keeps it as rendercolor).
        int r = 255, g = 255, b = 255;
        std::sscanf(std::string(value("rendercolor")).c_str(), "%d %d %d", &r, &g, &b);
        color = {std::clamp(r, 0, 255) / 255.0f, std::clamp(g, 0, 255) / 255.0f, std::clamp(b, 0, 255) / 255.0f};
    }
    v.color = {color[0], color[1], color[2], std::clamp(number("renderamt", 255.0f), 0.0f, 255.0f) / 255.0f};
    std::string material = formats::normalize_game_path(value("texture"));
    if (material.starts_with("materials/")) {
        material = material.substr(10);
    }
    if (const auto dot = material.rfind('.'); dot != std::string::npos) {
        material = material.substr(0, dot);
    }
    v.material = std::move(material);
    v.scroll = number("TextureScroll");
    v.shade_start = (spawnflags() & kShadeStart) != 0;
    v.shade_end = (spawnflags() & kShadeEnd) != 0;
    return v;
}

void EnvBeam::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "active", active_ ? "1" : "0");
    formats::add_number(out, "shown_until", shown_until_);
    char color[64];
    std::snprintf(color, sizeof(color), "%.6g %.6g %.6g", color_[0], color_[1], color_[2]);
    formats::add_value(out, "color", color);
    formats::add_number(out, "width", width_);
    formats::add_number(out, "noise", noise_);
}

void EnvBeam::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    active_ = formats::value_of(in, "active") == "1";
    shown_until_ = formats::number_of(in, "shown_until");
    std::sscanf(std::string(formats::value_of(in, "color")).c_str(), "%f %f %f", &color_[0], &color_[1], &color_[2]);
    width_ = static_cast<float>(formats::number_of(in, "width", width_));
    noise_ = static_cast<float>(formats::number_of(in, "noise", noise_));
    fired_ = world.time();
    set_next_think(active_ ? std::optional<double>(world.time()) : std::nullopt);
}

void add_beam_classes(EntityClasses& classes) {
    classes["env_beam"] = make<EnvBeam>();
}

} // namespace openbl::sim
