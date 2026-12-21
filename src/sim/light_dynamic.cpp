#include "openbl/sim/light_dynamic.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/transform.hpp"
#include "openbl/sim/world.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace openbl::sim {

LightDynamic::LightDynamic(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    const auto num = [&](std::string_view key) { return std::atof(std::string(value(key)).c_str()); };
    // m_Flags and m_ActualFlags, a byte.
    actual_flags_ = static_cast<int>(static_cast<unsigned char>(std::atoi(std::string(value("spawnflags")).c_str())));
    int r = 255, g = 255, b = 255;
    if (std::sscanf(std::string(value("_light")).c_str(), "%d %d %d", &r, &g, &b) == 3) {
        colour_ = {r & 255, g & 255, b & 255};
    }
    // The int key, as the client takes it: a signed byte (dlight_t's
    // exponent, engine.dll 0x200ab80b).
    exponent_ = static_cast<int>(static_cast<signed char>(std::atoi(std::string(value("brightness")).c_str())));
    radius_ = static_cast<float>(num("distance"));
    inner_ = static_cast<float>(num("_inner_cone"));
    outer_ = static_cast<float>(num("_cone"));
    spot_ = static_cast<float>(num("spotlight_radius"));
    style_ = std::atoi(std::string(value("style")).c_str());
    std::sscanf(std::string(value("angles")).c_str(), "%f %f %f", &angles_[0], &angles_[1], &angles_[2]);
    if (const float pitch = static_cast<float>(num("pitch")); pitch != 0.0f) {
        angles_[0] = -pitch;
    }
}

bool LightDynamic::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                         EntityId caller) {
    if (iequals(name, "TurnOn")) {
        on_ = true;
    } else if (iequals(name, "TurnOff")) {
        on_ = false;
    } else if (iequals(name, "Toggle")) {
        on_ = !on_;
    } else {
        return Entity::input(world, name, parameter, activator, caller);
    }
    world.touch();
    return true;
}

void LightDynamic::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "on", on_ ? "1" : "0");
}

void LightDynamic::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    on_ = formats::value_of(in, "on") != "0";
}

std::pair<formats::Vec3, formats::Vec3> LightDynamic::beam(const World& world, bool drawn) const {
    Transform pose = angle_pose(origin(), angles_);
    if (const auto moved = drawn ? world.drawn_transform(id()) : world.render_transform(id())) {
        pose = moved->after(pose);
    }
    const auto& r = pose.rotation;
    return {pose.translation, {r[0], r[3], r[6]}};
}

void add_light_classes(EntityClasses& classes) {
    classes["light_dynamic"] = make<LightDynamic>();
}

} // namespace openbl::sim
