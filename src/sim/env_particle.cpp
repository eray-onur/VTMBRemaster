#include "openbl/sim/env_particle.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <cstdlib>
#include <string>

namespace openbl::sim {

EnvParticle::EnvParticle(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    on_ = value("active") == "1" && value("StartHidden") != "1";
    // One that follows a parent is the scripts' path's even when on from
    // the start, as if turned on then: it is placed on what it follows
    // (la_bradbury_3's torches, attach type Attachment on an item's
    // "particle"), and TurnOff and Kill reach it.
    from_start_ = on_ && value("parentname").empty();
    if (on_ && !from_start_) {
        starts_ = 1;
    }
    attach_type_ = std::atoi(std::string(value("attach_type")).c_str());
    if (const std::string_view ramp = value("ramp_scale"); !ramp.empty()) {
        rate_scale_ = static_cast<float>(std::atof(std::string(ramp).c_str()));
    }
}

void EnvParticle::activate(World& world) {
    Entity::activate(world);
    attached_ = parent();
}

bool EnvParticle::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                        EntityId caller) {
    if (iequals(name, "TurnOn")) {
        // m_bActive and m_flStartTime (gpGlobals->curtime): every TurnOn is
        // a new start, also while it is on (the tutorial's muzzle flash,
        // turned on every 0.2 s by a timer and never off).
        on_ = true;
        ++starts_;
    } else if (iequals(name, "TurnOff")) {
        on_ = false;
    } else if (iequals(name, "SetParent")) {
        if (iequals(parameter, "!player")) {
            attached_ = world.player() ? world.player()->id() : kNoEntity;
        } else if (iequals(parameter, "!activator") || iequals(parameter, "!caller")) {
            attached_ = iequals(parameter, "!activator") ? activator : caller;
        } else {
            const auto found = parameter.empty() ? std::vector<EntityId>{} : world.find(parameter);
            attached_ = found.empty() ? kNoEntity : found.front();
        }
    } else if (iequals(name, "SetAttachType")) {
        attach_type_ = std::atoi(std::string(parameter).c_str());
    } else if (iequals(name, "SetRateScale")) {
        rate_scale_ = static_cast<float>(std::atof(std::string(parameter).c_str()));
    } else if (iequals(name, "SetRampTime")) {
        // The ramp to the rate scale's target (m_fRampTime): not run.
    } else {
        return false;
    }
    world.touch();
    return true;
}

void EnvParticle::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "on", on_ ? "1" : "0");
    formats::add_number(out, "starts", starts_);
    formats::add_number(out, "attached", attached_);
    formats::add_number(out, "attach_type", attach_type_);
    formats::add_number(out, "rate_scale", rate_scale_);
}

void EnvParticle::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    on_ = formats::value_of(in, "on") == "1";
    starts_ = static_cast<std::uint32_t>(formats::number_of(in, "starts", starts_));
    attached_ = in.find("attached") ? static_cast<EntityId>(formats::number_of(in, "attached")) : attached_;
    attach_type_ = static_cast<int>(formats::number_of(in, "attach_type", attach_type_));
    rate_scale_ = static_cast<float>(formats::number_of(in, "rate_scale", rate_scale_));
}

EnvSteam::EnvSteam(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    on_ = value("InitialState") == "1";
}

bool EnvSteam::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                     EntityId caller) {
    if (iequals(name, "TurnOn") || iequals(name, "TurnOff") || iequals(name, "Toggle")) {
        on_ = iequals(name, "TurnOn") ? true : iequals(name, "TurnOff") ? false : !on_;
    } else if (iequals(name, "Rate") || iequals(name, "Speed") || iequals(name, "SpreadSpeed") ||
               iequals(name, "JetLength") || iequals(name, "StartSize") || iequals(name, "EndSize")) {
        for (const char* key : {"Rate", "Speed", "SpreadSpeed", "JetLength", "StartSize", "EndSize"}) {
            if (iequals(name, key)) {
                set_value(key, std::string(parameter));
            }
        }
    } else {
        return Entity::input(world, name, parameter, activator, caller);
    }
    world.touch();
    return true;
}

void EnvSteam::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "on", on_ ? "1" : "0");
}

void EnvSteam::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    on_ = formats::value_of(in, "on") == "1";
}

void add_particle_classes(EntityClasses& classes) {
    classes["env_particle"] = make<EnvParticle>();
    classes["env_steam"] = make<EnvSteam>();
    classes["env_steamjet"] = make<EnvSteam>();
}

} // namespace openbl::sim
