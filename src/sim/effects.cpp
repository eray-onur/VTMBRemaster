// Entity classes that only change what is drawn, or where something is.

#include "classes.hpp"
#include "openbl/sim/player.hpp"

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
    classes["point_teleport"] = make<PointTeleport>();
}

} // namespace openbl::sim
