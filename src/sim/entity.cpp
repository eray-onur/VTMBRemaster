#include "openbl/sim/entity.hpp"

#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace openbl::sim {

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

Entity::Entity(EntityId id, formats::BspEntityPairs keyvalues) : id_(id), keyvalues_(std::move(keyvalues)) {
    classname_ = std::string(value("classname"));
    targetname_ = std::string(value("targetname"));
    hidden_ = value("StartHidden") == "1";
    const std::string_view model = value("model");
    if (model.size() > 4 && iequals(model.substr(model.size() - 4), ".mdl")) {
        skin_ = static_cast<std::int32_t>(number("skin"));
    }
    for (const auto& [key, val] : keyvalues_) {
        if (key.size() > 2 && (key[0] == 'O' || key[0] == 'o') && (key[1] == 'n' || key[1] == 'N')) {
            if (auto output = formats::parse_entity_output(val)) {
                outputs_.push_back({key, std::move(*output)});
            }
        }
    }
}

std::string_view Entity::value(std::string_view key) const {
    for (auto it = keyvalues_.rbegin(); it != keyvalues_.rend(); ++it) {
        if (iequals(it->first, key)) {
            return it->second;
        }
    }
    return {};
}

void Entity::set_value(std::string_view key, std::string value) {
    if (iequals(key, "targetname")) {
        targetname_ = value;
    }
    for (auto it = keyvalues_.rbegin(); it != keyvalues_.rend(); ++it) {
        if (iequals(it->first, key)) {
            it->second = std::move(value);
            return;
        }
    }
    keyvalues_.emplace_back(std::string(key), std::move(value));
}

float Entity::number(std::string_view key, float fallback) const {
    const std::string text(value(key));
    if (text.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const float v = std::strtof(text.c_str(), &end);
    return end == text.c_str() ? fallback : v;
}

formats::Vec3 Entity::use_point() const {
    formats::Vec3 o = origin();
    if (talks()) {
        o[2] += 48.0f;
    }
    return o;
}

formats::Vec3 Entity::origin() const {
    formats::Vec3 o{};
    const std::string text(value("origin"));
    std::sscanf(text.c_str(), "%f %f %f", &o[0], &o[1], &o[2]);
    return o;
}

float Entity::yaw() const {
    formats::Vec3 angles{};
    const std::string text(value("angles"));
    std::sscanf(text.c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    if (!motion_) {
        return angles[1];
    }
    const auto& r = motion_->rotation;
    return angles[1] + std::atan2(r[3], r[0]) * 57.29577951308232f;
}

void Entity::face(World& world, float yaw) {
    formats::Vec3 angles{};
    const std::string text(value("angles"));
    std::sscanf(text.c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    // A turn about the map origin, from the map's yaw.
    const float turn = (yaw - angles[1]) / 57.29577951308232f;
    const float c = std::cos(turn);
    const float s = std::sin(turn);
    const formats::Vec3 o = origin();
    Transform t;
    t.rotation = {c, -s, 0, s, c, 0, 0, 0, 1};
    t.translation = {o[0] - (c * o[0] - s * o[1]), o[1] - (s * o[0] + c * o[1]), 0.0f};
    set_motion(world, t);
}

void Entity::set_motion(World& world, std::optional<Transform> motion) {
    motion_ = std::move(motion);
    world.touch();
}

SavedFields saved_fields(const formats::SaveEntity& saved) {
    SavedFields out;
    for (const formats::SaveStruct& s : saved.data) {
        for (const formats::SaveRecord& r : s.fields) {
            out.emplace(r.name, &r);
        }
    }
    return out;
}

int saved_int(const SavedFields& fields, std::string_view name, int fallback) {
    const auto it = fields.find(name);
    if (it == fields.end()) {
        return fallback;
    }
    // Booleans are one byte.
    if (it->second->data.size() == 1) {
        return static_cast<int>(it->second->data[0]);
    }
    return it->second->as_int().value_or(fallback);
}

std::optional<formats::Vec3> saved_vec3(const SavedFields& fields, std::string_view name) {
    const auto it = fields.find(name);
    return it == fields.end() ? std::nullopt : it->second->as_vec3();
}

void Entity::restore(World& world, const SavedFields& saved) {
    if (const auto it = saved.find("m_iName"); it != saved.end()) {
        if (const std::string name = it->second->as_string(); !iequals(name, targetname())) {
            set_value("targetname", name);
        }
    }
    const bool hidden = saved_int(saved, "m_bScriptHidden") != 0;
    if (hidden != hidden_) {
        set_hidden(hidden);
        world.touch();
    }
}

void Entity::spawn(World&) {}

void Entity::activate(World&) {}

bool Entity::input(World&, std::string_view, std::string_view, EntityId, EntityId) {
    return false;
}

bool Entity::use(World&, EntityId) {
    return false;
}

void Entity::think(World&) {
    next_think_.reset();
}

bool Entity::common_input(World& world, std::string_view name, std::string_view parameter, EntityId activator) {
    if (iequals(name, "Kill") || iequals(name, "KillHierarchy")) {
        world.remove(id_);
        return true;
    }
    if (iequals(name, "ScriptHide") || iequals(name, "ScriptUnhide")) {
        const bool hide = iequals(name, "ScriptHide");
        if (hidden_ != hide) {
            hidden_ = hide;
            world.touch();
        }
        return true;
    }
    for (int n = 1; n <= 4; ++n) {
        if (iequals(name, "FireUser" + std::to_string(n))) {
            fire_output(world, "OnUser" + std::to_string(n), activator, parameter);
            return true;
        }
    }
    if (iequals(name, "Skin") && skin_ >= 0) {
        const auto skin = static_cast<std::int32_t>(std::strtol(std::string(parameter).c_str(), nullptr, 10));
        if (skin != skin_ && skin >= 0) {
            skin_ = skin;
            world.touch();
        }
        return true;
    }
    if (iequals(name, "AddOutput")) {
        // "key value" sets a keyvalue; "OnOutput target:input:param:delay:times"
        // adds a connection (Source's form, with ':' between the fields).
        const std::size_t space = parameter.find(' ');
        if (space == std::string_view::npos) {
            return true;
        }
        const std::string key(parameter.substr(0, space));
        std::string rest(parameter.substr(space + 1));
        if (key.size() > 2 && (key[0] == 'O' || key[0] == 'o') && rest.find(':') != std::string::npos) {
            std::replace(rest.begin(), rest.end(), ':', ',');
            if (auto output = formats::parse_entity_output(rest)) {
                outputs_.push_back({key, std::move(*output)});
            }
        } else {
            keyvalues_.emplace_back(key, rest);
        }
        return true;
    }
    return false;
}

void Entity::fire_output(World& world, std::string_view name, EntityId activator, std::string_view parameter) {
    for (Connection& c : outputs_) {
        if (!iequals(c.output, name) || c.target.times == 0) {
            continue;
        }
        if (c.target.times > 0) {
            --c.target.times;
        }
        if (!c.target.input.empty()) {
            const std::string_view param = c.target.parameter.empty() ? parameter : std::string_view(c.target.parameter);
            world.queue_input(c.target.target, c.target.input, param, c.target.delay, activator, id_);
        }
        if (!c.target.python.empty()) {
            world.queue_script(c.target.python, c.target.delay, {id_, activator});
        }
    }
    std::erase_if(outputs_, [](const Connection& c) { return c.target.times == 0; });
}

} // namespace openbl::sim
