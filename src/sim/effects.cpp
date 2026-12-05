// Entity classes that only change what is drawn, or where something is.

#include "classes.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace openbl::sim {

namespace {

// env_sprite: drawn while on. Spawnflag 1 ("Start on") starts it on;
// StartHidden starts it off either way.
class EnvSprite final : public Entity {
public:
    EnvSprite(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        set_hidden(!(spawnflags() & 1) || value("StartHidden") == "1");
    }
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        bool hide = hidden();
        if (iequals(name, "ShowSprite") || iequals(name, "TurnOn")) {
            hide = false;
        } else if (iequals(name, "HideSprite") || iequals(name, "TurnOff")) {
            hide = true;
        } else if (iequals(name, "ToggleSprite") || iequals(name, "Toggle")) {
            hide = !hide;
        } else {
            return false;
        }
        if (hide != hidden()) {
            set_hidden(hide);
            world.touch();
        }
        return true;
    }
};

// env_shake: StartShake shakes the view of a player within its "radius"
// (everywhere with spawnflag 1), by its "amplitude", "frequency" and
// "duration"; less the further off. Spawnflag 4 shakes one in the air too.
// StopShake ends it; Amplitude and Frequency set those. Source's CEnvShake;
// the client plays it (game::ScreenShake).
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
// CPointTeleport. The hubs' manholes and sewer pipes are these.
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
            for (const EntityId id : world.find_by_name(target)) {
                e = world.entity(id);
                break;
            }
        }
        if (e && !e->removed()) {
            if (Player* player = world.player(); player && e == player) {
                player->teleport(world, origin());
                player->turn_view(yaw());
                world.update_touches();
            } else {
                e->place(world, origin(), yaw());
            }
        }
        return true;
    }
};

} // namespace

void add_effect_classes(EntityClasses& classes) {
    classes["env_sprite"] = make<EnvSprite>();
    classes["env_shake"] = make<EnvShake>();
    classes["env_fade"] = make<EnvFade>();
    classes["point_teleport"] = make<PointTeleport>();
}

} // namespace openbl::sim
