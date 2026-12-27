// Entity classes that only change what is drawn, or where something is.

#include "classes.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/transform.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

namespace openbl::sim {

namespace {

// The frames of a sprite's picture (what Source's server asks
// modelinfo->GetModelFrameCount for): its material's $basetexture's frame
// count, read from the texture's header. 1 when it cannot be read.
int sprite_frame_count(const vfs::GameFileSystem* files, std::string_view model) {
    if (!files) {
        return 1;
    }
    std::string path = formats::normalize_game_path(model);
    if (!path.starts_with("materials/")) {
        path = "materials/" + path;
    }
    if (const auto dot = path.rfind('.'); dot != std::string::npos && path.find('/', dot) == std::string::npos) {
        path = path.substr(0, dot);
    }
    const auto vmt = files->read(path + ".vmt");
    if (!vmt) {
        return 1;
    }
    try {
        const formats::Material m =
            formats::parse_vmt(std::string_view(reinterpret_cast<const char*>(vmt->data()), vmt->size()));
        const auto texture = m.texture_path("$basetexture");
        if (!texture) {
            return 1;
        }
        // A VTF's frame count is the 16 bits at byte 24 (after the
        // signature, version, header size, width, height and flags).
        const auto frames_at = [](std::span<const std::byte> vtf) {
            return vtf.size() >= 26 ? static_cast<int>(std::to_integer<unsigned>(vtf[24]) |
                                                       (std::to_integer<unsigned>(vtf[25]) << 8))
                                    : 1;
        };
        if (const auto data = files->read(*texture + ".vtf")) {
            return std::max(frames_at(*data), 1);
        }
        if (const auto data = files->read(*texture + ".tth")) {
            const formats::TthHeader header = formats::parse_tth_header(*data);
            return std::max(frames_at(std::span(*data).subspan(std::min(header.vtf_offset, data->size()))), 1);
        }
    } catch (const std::exception&) {
    }
    return 1;
}

// env_sprite: drawn while on. Spawnflag 1 ("Start on") starts it on;
// StartHidden starts it off either way. Spawnflag 2 ("Play once"):
// turned on, it runs through its frames once at its framerate, then turns
// itself off (vampire.dll's CSprite::Animate, 0x1042ee50: past its last
// frame, with spawnflag 2, TurnOff; else it wraps). Source's TurnOn starts
// the frames over. sm_pier_1's lightning bolts are such sprites, turned on
// every 1 to 10 s by logic_timers; drawn on for good, the storm never let up.
class EnvSprite final : public Entity {
public:
    EnvSprite(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        // CSprite::Spawn (vampire.dll 0x1042e635): off only with a name and
        // "Start on" unset; a sprite without a name is on whatever its flags.
        set_hidden((!(spawnflags() & 1) && !value("targetname").empty()) || value("StartHidden") == "1");
    }
    void activate(World& world) override {
        Entity::activate(world);
        if (!hidden()) {
            play_once(world);
        }
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        bool hide = hidden();
        bool on = false;
        if (iequals(name, "ShowSprite") || iequals(name, "TurnOn")) {
            hide = false;
            on = true;
        } else if (iequals(name, "HideSprite") || iequals(name, "TurnOff")) {
            hide = true;
        } else if (iequals(name, "ToggleSprite") || iequals(name, "Toggle")) {
            hide = !hide;
            on = !hide;
        } else {
            return false;
        }
        if (hide != hidden()) {
            set_hidden(hide);
            world.touch();
        }
        if (on) {
            play_once(world);
        } else if (hide && (spawnflags() & 2)) {
            set_next_think(std::nullopt);
        }
        return true;
    }
    void think(World& world) override {
        Entity::think(world);
        if ((spawnflags() & 2) && !hidden()) {
            set_hidden(true); // Past its last frame.
            world.touch();
        }
    }

private:
    // Play once: off when its frame passes the last (frames - 1, counted
    // at `framerate` a second from 0). Without a framerate the frame never
    // moves and it stays on.
    void play_once(World& world) {
        if (!(spawnflags() & 2)) {
            return;
        }
        const std::string_view rate = value("framerate");
        const double framerate = rate.empty() ? 10.0 : std::atof(std::string(rate).c_str());
        if (framerate <= 0.0) {
            set_next_think(std::nullopt);
            return;
        }
        if (frames_ == 0) {
            frames_ = sprite_frame_count(world.files(), value("model"));
        }
        set_next_think(world.time() + static_cast<double>(frames_ - 1) / framerate);
    }

    int frames_ = 0;
};

// env_shake: StartShake shakes the view of a player within its "radius"
// (everywhere with spawnflag 1), by its "amplitude", "frequency" and
// "duration"; less the further off. Spawnflag 4 shakes one in the air too.
// StopShake ends it; Amplitude and Frequency set those. Source's CEnvShake;
// the client plays it (game::ScreenShake).
// A point gib (Source's CGib, as env_shooter's simulation 0 makes them):
// flies under gravity (MOVETYPE_FLYGRAVITY), turning, bounces off the world
// and comes to rest, then fades out once its life is over. OpenBL's: how it
// bounces (half its speed kept off what it strikes, friction on the
// ground) and its second's fade, as Source's CGib's were not read in
// vampire.dll.
class PointGib final : public Entity {
public:
    using Entity::Entity;
    void launch(World& world, const formats::Vec3& velocity, const formats::Vec3& spin, float life) {
        at_ = origin();
        angles_ = parse_angles(value("angles"));
        start_angles_ = angles_;
        velocity_ = velocity;
        spin_ = spin;
        fade_at_ = world.time() + std::max(life, 0.0f);
        set_next_think(world.time());
    }
    void think(World& world) override {
        constexpr double kStep = 1.0 / 33.0;
        set_next_think(world.time() + kStep);
        if (world.time() >= fade_at_ + kFade) {
            world.remove(id());
            return;
        }
        if (resting_) {
            return;
        }
        const float dt = static_cast<float>(kStep);
        velocity_[2] -= 800.0f * dt; // sv_gravity.
        const formats::Vec3 to{at_[0] + velocity_[0] * dt, at_[1] + velocity_[1] * dt, at_[2] + velocity_[2] * dt};
        const Trace t = world.trace(at_, to, {-2, -2, -2}, {2, 2, 2}, contents::Solid | contents::Moveable, id());
        at_ = t.end;
        if (t.fraction < 1.0f && !t.start_solid) {
            // Off what it struck: the speed into it reversed at half, along it kept.
            const float into = velocity_[0] * t.normal[0] + velocity_[1] * t.normal[1] + velocity_[2] * t.normal[2];
            if (!sounds_.empty()) {
                const float speed = std::abs(velocity_[2]);
                if (speed >= 200.0f || std::uniform_int_distribution<int>(0, 3)(world.sound_rng()) == 0) {
                    Sound s;
                    s.path = world.pick_sound(sounds_);
                    s.origin = at_;
                    s.volume = sound_volume_ * std::min(1.0f, speed / 350.0f);
                    s.soundlevel = 75;
                    if (s.volume > 0.0f) {
                        world.start_sound(std::move(s));
                    }
                }
            }
            for (std::size_t k = 0; k < 3; ++k) {
                velocity_[k] -= 1.5f * into * t.normal[k];
            }
            if (t.normal[2] > 0.7f) {
                // On the ground: friction, the turning stops (BounceGibTouch).
                for (float& v : velocity_) {
                    v *= 0.55f;
                }
                spin_ = {0, 0, 0};
                angles_[0] = angles_[2] = 0.0f;
                if (std::hypot(velocity_[0], velocity_[1], velocity_[2]) < 20.0f) {
                    resting_ = true;
                }
            }
        }
        for (std::size_t k = 0; k < 3; ++k) {
            angles_[k] += spin_[k] * dt;
        }
        set_motion(world, angle_pose(at_, angles_).after(inverse(angle_pose(origin(), start_angles_))));
    }
    float alpha(double time) const override {
        return time <= fade_at_ ? 1.0f : std::clamp(static_cast<float>(1.0 - (time - fade_at_) / kFade), 0.0f, 1.0f);
    }
    void set_sounds(std::vector<std::string> files, float volume) {
        sounds_ = std::move(files);
        sound_volume_ = volume;
    }

private:
    static formats::Vec3 parse_angles(std::string_view text) {
        formats::Vec3 a{};
        std::sscanf(std::string(text).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
        return a;
    }
    static constexpr double kFade = 1.0;
    formats::Vec3 at_{}, angles_{}, start_angles_{}, velocity_{}, spin_{};
    double fade_at_ = 0;
    bool resting_ = false;
    std::vector<std::string> sounds_;
    float sound_volume_ = 1.0f;
};

// env_shooter (vampire.dll's CEnvShooter on CGibShooter;
// docs/scripting/props.md#gib-shooters-env_shooter): Shoot shoots m_iGibs of
// "shootmodel", one every "delay" seconds (ShootThink, 0x100f4ba0): along
// its facing, scattered by m_flVariance (its forward, right and up each by
// a random -1 to 1 of it), at m_flVelocity. Simulation 0 a point gib
// (CGib, turning 100-200 and 100-300 degrees a second), 1 a physics one
// (debris, spun -60 to 60 a second about each axis), living m_flGibLife
// (5% either way). Spawnflag 1 shoots again; else it is gone when done.
class EnvShooter final : public Entity {
public:
    EnvShooter(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        gibs_ = std::max(static_cast<int>(number("m_iGibs")), 0);
        capacity_ = gibs_;
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "Shoot")) {
            shooting_ = true;
            set_next_think(world.time());
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void think(World& world) override {
        if (!shooting_) {
            return;
        }
        set_next_think(world.time() + std::max(static_cast<double>(number("delay")), 1.0 / 66.0));
        if (gibs_ > 0) {
            shoot(world);
        }
        if (--gibs_ <= 0) {
            if (spawnflags() & 1) {
                gibs_ = capacity_;
                shooting_ = false;
                set_next_think(std::nullopt);
            } else {
                world.remove(id());
            }
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "gibs", gibs_);
        formats::add_value(out, "shooting", shooting_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        gibs_ = static_cast<int>(formats::number_of(in, "gibs", gibs_));
        shooting_ = formats::value_of(in, "shooting") == "1";
    }

private:
    void shoot(World& world) {
        std::mt19937& rng = world.sound_rng();
        std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
        // AngleVectors of its angles.
        formats::Vec3 a{};
        std::sscanf(std::string(value("angles")).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
        constexpr float kRad = 3.14159265f / 180.0f;
        const float sp = std::sin(a[0] * kRad), cp = std::cos(a[0] * kRad), sy = std::sin(a[1] * kRad),
                    cy = std::cos(a[1] * kRad), sr = std::sin(a[2] * kRad), cr = std::cos(a[2] * kRad);
        const formats::Vec3 forward{cp * cy, cp * sy, -sp};
        const formats::Vec3 right{-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp};
        const formats::Vec3 up{cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
        const float variance = number("m_flVariance");
        const float r = unit(rng) * variance, f = unit(rng) * variance, u = unit(rng) * variance;
        formats::Vec3 dir{};
        for (std::size_t k = 0; k < 3; ++k) {
            dir[k] = forward[k] + right[k] * r + forward[k] * f + up[k] * u;
        }
        const float len = std::max(std::hypot(dir[0], dir[1], dir[2]), 1e-6f);
        for (float& v : dir) {
            v /= len;
        }
        const float speed = number("m_flVelocity");
        const formats::Vec3 velocity{dir[0] * speed, dir[1] * speed, dir[2] * speed};
        const float life = number("m_flGibLife") * std::uniform_real_distribution<float>(0.95f, 1.05f)(rng);
        // VectorAngles of the way it flies.
        const float yaw = std::atan2(dir[1], dir[0]) / kRad;
        const float pitch = -std::atan2(dir[2], std::hypot(dir[0], dir[1])) / kRad;
        const formats::Vec3 at = position();
        char origin_text[96], angles_text[96];
        std::snprintf(origin_text, sizeof origin_text, "%g %g %g", at[0], at[1], at[2]);
        std::snprintf(angles_text, sizeof angles_text, "%g %g 0", pitch, yaw);
        const std::string model(value("shootmodel"));
        const std::string skin(value("skin"));
        if (number("simulation") != 0) {
            const EntityId gib = world.create({{"classname", "prop_physics"},
                                               {"model", model},
                                               {"origin", origin_text},
                                               {"angles", angles_text},
                                               {"skin", skin},
                                               {"spawnflags", "4"}}); // Debris.
            world.spawn(gib);
            if (world.physics().has(gib)) {
                std::uniform_real_distribution<float> spin(-60.0f * kRad, 60.0f * kRad);
                world.physics().set_velocity(gib, {velocity[0], velocity[1], velocity[2]}, {spin(rng), spin(rng), spin(rng)});
                world.fire_input(gib, "FadeOutKill", std::to_string(life), id(), id());
                return;
            }
            world.remove(gib); // No hull to fly with: a point gib instead.
        }
        const EntityId gib = world.create({{"classname", "gib"},
                                           {"model", model},
                                           {"origin", origin_text},
                                           {"angles", angles_text},
                                           {"skin", skin}});
        world.spawn(gib);
        if (auto* g = dynamic_cast<PointGib*>(world.entity(gib))) {
            g->launch(world, velocity,
                      {std::uniform_real_distribution<float>(100.0f, 200.0f)(rng),
                       std::uniform_real_distribution<float>(100.0f, 300.0f)(rng), 0.0f},
                      life);
        }
    }
    int gibs_ = 0, capacity_ = 0;
    bool shooting_ = false;
};

// env_fade (CEnvFade; docs/scripting/props.md#screen-fades-env_fade): Fade
// (0x10100f90) fades the screen to "rendercolor" at "renderamt" over
// "duration" seconds and holds it "holdtime": spawnflag 1 from the colour
// (in), else to it (out); 8 out and back in again (the client's flag
// 0x20); 2 multiplying the picture; 4 only for the activator, if it is the
// player (UTIL_ScreenFade; else every player's, UTIL_ScreenFadeAll).
// OnBeginFade then.
class EnvFade final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (!iequals(name, "Fade")) {
            return false;
        }
        const int flags = spawnflags();
        const bool to_player = !(flags & 4) || (world.player() && activator == world.player()->id());
        if (to_player) {
            World::Fade fade;
            fade.kind = (flags & 1) ? World::Fade::Kind::In
                        : (flags & 8) ? World::Fade::Kind::OutIn
                                      : World::Fade::Kind::Out;
            int r = 255, g = 255, b = 255;
            const std::string color(value("rendercolor"));
            if (!color.empty()) {
                std::sscanf(color.c_str(), "%d %d %d", &r, &g, &b);
            }
            fade.color = {std::clamp(r, 0, 255) / 255.0f, std::clamp(g, 0, 255) / 255.0f, std::clamp(b, 0, 255) / 255.0f};
            fade.alpha = std::clamp(number("renderamt", 255.0f), 0.0f, 255.0f) / 255.0f;
            fade.duration = number("duration");
            fade.hold = number("holdtime");
            fade.modulate = (flags & 2) != 0;
            world.screen_fade(fade);
        }
        fire_output(world, "OnBeginFade", activator);
        return true;
    }
};

class EnvShake final : public Entity {
public:
    EnvShake(EntityId id, formats::BspEntityPairs kv)
        : Entity(id, std::move(kv)), amplitude_(number("amplitude")), frequency_(number("frequency")) {}
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        const bool start = iequals(name, "StartShake");
        if (start || iequals(name, "StopShake")) {
            World::Shake shake;
            shake.origin = origin();
            shake.amplitude = amplitude_;
            shake.frequency = frequency_;
            shake.duration = number("duration");
            shake.radius = (spawnflags() & 1) ? 0.0f : number("radius");
            shake.in_air = (spawnflags() & 4) != 0;
            shake.stop = !start;
            // Nothing is felt beyond the radius (an env_shake with none set
            // and not global shakes nobody).
            if (shake.stop || (spawnflags() & 1) || shake.radius > 0) {
                world.request_shake(shake);
            }
            return true;
        }
        if (iequals(name, "Amplitude")) {
            amplitude_ = std::strtof(std::string(parameter).c_str(), nullptr);
            return true;
        }
        if (iequals(name, "Frequency")) {
            frequency_ = std::strtof(std::string(parameter).c_str(), nullptr);
            return true;
        }
        return false;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_number(out, "amplitude", amplitude_);
        formats::add_number(out, "frequency", frequency_);
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        amplitude_ = static_cast<float>(formats::number_of(in, "amplitude", amplitude_));
        frequency_ = static_cast<float>(formats::number_of(in, "frequency", frequency_));
    }

private:
    float amplitude_ = 0, frequency_ = 0;
};

// point_teleport: Teleport puts its "target" where the entity stands,
// facing as it faces: the player (!player), whose view turns with it, the
// player's controller NPC (!playercontroller: the player follows it;
// nobody when there is none), or the first entity of that name. Source's
// CPointTeleport. The hubs' manholes and sewer pipes are these. An NPC put
// over the floor falls to it by its step physics (sm_warehouse_1's
// teleport_wolf_land sets Beckett 9 units over the platform); here it is on
// the floor at once (OpenBL's: no fall, as Npc's TeleportToEntity).
class PointTeleport final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) override {
        if (!iequals(name, "Teleport")) {
            return false;
        }
        const std::string_view target = value("target");
        if (iequals(target, "!playercontroller")) {
            if (Entity* npc = world.entity(world.player_controller())) {
                npc->place(world, origin(), yaw());
                world.follow_controller();
            }
            return true;
        }
        if (iequals(target, "!player")) {
            if (Player* player = world.player()) {
                player->teleport(world, origin());
                player->turn_view(yaw());
                world.update_touches();
            }
            return true;
        }
        Entity* e = iequals(target, "!activator") ? world.entity(activator) : nullptr;
        if (!e) {
            if (const auto named = world.find_by_name(target); !named.empty()) {
                e = world.entity(named.front());
            }
        }
        if (e && !e->removed()) {
            if (Player* player = world.player(); player && e == player) {
                player->teleport(world, origin());
                player->turn_view(yaw());
                world.update_touches();
            } else {
                e->place(world, origin(), yaw());
                if (auto* npc = dynamic_cast<Npc*>(e)) {
                    npc->land(world);
                }
            }
        }
        return true;
    }
};

} // namespace

EntityId throw_point_gib(World& world, std::string_view model, const formats::Vec3& origin,
                         const formats::Vec3& velocity, const formats::Vec3& spin, float life) {
    char origin_text[96], angles_text[96];
    std::snprintf(origin_text, sizeof origin_text, "%g %g %g", origin[0], origin[1], origin[2]);
    std::snprintf(angles_text, sizeof angles_text, "%g %g 0",
                  -std::atan2(velocity[2], std::hypot(velocity[0], velocity[1])) * 57.29577951f,
                  std::atan2(velocity[1], velocity[0]) * 57.29577951f);
    const EntityId gib = world.create(
        {{"classname", "gib"}, {"model", std::string(model)}, {"origin", origin_text}, {"angles", angles_text}});
    world.spawn(gib);
    if (auto* g = dynamic_cast<PointGib*>(world.entity(gib))) {
        g->launch(world, velocity, spin, life);
    }
    return gib;
}

void set_gib_sounds(World& world, EntityId gib, std::vector<std::string> files, float volume) {
    if (auto* g = dynamic_cast<PointGib*>(world.entity(gib))) {
        g->set_sounds(std::move(files), volume);
    }
}

void add_effect_classes(EntityClasses& classes) {
    classes["env_sprite"] = make<EnvSprite>();
    classes["env_shake"] = make<EnvShake>();
    classes["env_fade"] = make<EnvFade>();
    classes["env_shooter"] = make<EnvShooter>();
    classes["gib"] = make<PointGib>();
    classes["point_teleport"] = make<PointTeleport>();
}

} // namespace openbl::sim
