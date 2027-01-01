#include "openbl/sim/env_particle.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <cmath>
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
    ramp_time_ = static_cast<float>(number("ramp_time"));
    ramp_from_ = rate_scale_;
    std::string effect(value("particle_definition"));
    std::transform(effect.begin(), effect.end(), effect.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (effect.starts_with("particles/")) {
        effect.erase(0, 10);
    }
    rain_ = effect.starts_with("rain") && effect.find("nopr") == std::string::npos &&
            (round_player() || this->classname() == "func_particle");
}

float EnvParticle::rain_at(double now) const {
    if (!rain_ || removed() || hidden() || !on_) {
        return 0.0f;
    }
    // Rain_Box_emitter gives 60 drops a second to each 128-unit cube of its
    // brush; rain_follow_emitter 850 to its 1024 x 1024 x 512 units, 256 of
    // those cubes, or the same to twice that height (attach type 10, as
    // far below the player as above: sm_oceanhouse_1's).
    constexpr float kBox = 60.0f / (850.0f / 256.0f);
    return std::clamp(rate_scale_at(now) * (rain_box() ? kBox : attach_type_ == 10 ? 0.5f : 1.0f), 0.0f, 1.0f);
}

float EnvParticle::rate_scale_at(double now) const {
    if (ramp_from_ == rate_scale_ || !(ramp_time_ > 0.0f)) {
        return rate_scale_;
    }
    const float step = ramp_rate_ * static_cast<float>(std::max(now - ramp_since_, 0.0));
    return ramp_from_ < rate_scale_ ? std::min(ramp_from_ + step, rate_scale_) : std::max(ramp_from_ - step, rate_scale_);
}

bool EnvParticle::on_screen() const {
    return attach_type_ == 5 || attach_type_ == 7 || attach_type_ == 14 || attach_type_ == 16;
}

void EnvParticle::activate(World& world) {
    Entity::activate(world);
    attached_ = parent();
    if (hud() && !on_screen()) {
        std::fprintf(stderr, "%s has an invalid attach type!\n", targetname().c_str());
        world.remove(id());
    }
}

bool EnvParticle::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                        EntityId caller) {
    if (iequals(name, "TurnOn")) {
        // m_bActive and m_flStartTime (gpGlobals->curtime): every TurnOn is
        // a new start, also while it is on (the tutorial's muzzle flash,
        // turned on every 0.2 s by a timer and never off).
        on_ = true;
        ++starts_;
        if (hud() && world.player()) {
            attached_ = world.player()->id();
        }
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
    } else if (iequals(name, "SetRateScale") || iequals(name, "SetRampTime")) {
        // Below 0: 0 ("SetRateScale: Invalid rate scale %f"). Either marks
        // a new ramp, from where it is now.
        const float v = std::max(static_cast<float>(std::atof(std::string(parameter).c_str())), 0.0f);
        ramp_from_ = rate_scale_at(world.time());
        ramp_since_ = world.time();
        (iequals(name, "SetRateScale") ? rate_scale_ : ramp_time_) = v;
        ramp_rate_ = ramp_time_ > 0.0f ? 1.0f / ramp_time_ : 1.0f;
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
    formats::add_number(out, "ramp_time", ramp_time_);
    formats::add_number(out, "ramp_from", ramp_from_);
    formats::add_number(out, "ramp_since", ramp_since_);
    formats::add_number(out, "ramp_rate", ramp_rate_);
}

void EnvParticle::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    on_ = formats::value_of(in, "on") == "1";
    starts_ = static_cast<std::uint32_t>(formats::number_of(in, "starts", starts_));
    attached_ = in.find("attached") ? static_cast<EntityId>(formats::number_of(in, "attached")) : attached_;
    attach_type_ = static_cast<int>(formats::number_of(in, "attach_type", attach_type_));
    rate_scale_ = static_cast<float>(formats::number_of(in, "rate_scale", rate_scale_));
    ramp_time_ = static_cast<float>(formats::number_of(in, "ramp_time", ramp_time_));
    ramp_from_ = static_cast<float>(formats::number_of(in, "ramp_from", rate_scale_));
    ramp_since_ = formats::number_of(in, "ramp_since", ramp_since_);
    ramp_rate_ = static_cast<float>(formats::number_of(in, "ramp_rate", ramp_rate_));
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

InspectionNode::InspectionNode(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    brush_ = classname() == "inspection_brush";
    rating_ = static_cast<int>(number("inspection"));
}

void InspectionNode::activate(World& world) {
    Entity::activate(world);
    if (!brush_) {
        set_next_think(world.time());
    }
}

void InspectionNode::think(World& world) {
    // Its parent gone, or none: it goes (UTIL_Remove, 0x100fc217).
    const Entity* p = world.entity(parent());
    if (!p || p->removed()) {
        set_next_think(std::nullopt);
        world.remove(id());
        return;
    }
    set_next_think(world.time() + 0.1);
}

bool item_glints(const Entity& item) {
    const std::string& c = item.classname();
    if (item.value("glints") == "1") {
        return true;
    }
    return (c.starts_with("item_g_") || c.starts_with("item_k_") || c.starts_with("item_m_") ||
            c.starts_with("item_p_")) &&
           c != "item_g_warrens4_passkey";
}

std::vector<InspectionGlint> inspection_glints(const World& world) {
    std::vector<InspectionGlint> out;
    const Player* player = world.player();
    const Character* c = player ? player->character() : nullptr;
    if (!c) {
        return out;
    }
    const formats::Vec3 eye = player->eye();
    // The feat (the feats list's Inspection, 0x100fc338) and the clan
    // template (0x100fc397).
    const int feat = c->trait("Inspection").value_or(0);
    const auto malkavian = clan_number("Malkavian");
    const bool insight = malkavian && c->current("Clan") == *malkavian;
    const auto consider = [&](EntityId source, EntityId on, bool brush, int rating) {
        const auto box = world.entity_box(on);
        if (!box) {
            return;
        }
        float d2 = 0.0f;
        for (int k = 0; k < 3; ++k) {
            const float m = (box->first[k] + box->second[k]) * 0.5f - eye[k];
            d2 += m * m;
        }
        // Off from its range on (0x100fc2b7: 600 a node, 0x100fd2f7: 800 a
        // brush), and below its rating (0x100fc393).
        const float range = brush ? 800.0f : 600.0f;
        const float d = std::sqrt(d2);
        if (d >= range || feat < rating) {
            return;
        }
        InspectionGlint g;
        g.source = source;
        g.on = on;
        g.brush = brush;
        g.insight = insight;
        g.rate = std::clamp(1.0f - d / range, 0.05f, 1.0f);
        g.box = {box->first, box->second};
        out.push_back(g);
    };
    const std::vector<EntityId>& nodes = world.ids_of<InspectionNode>();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto* n = static_cast<const InspectionNode*>(world.entity(nodes[i]));
        if (n->removed() || n->hidden()) {
            continue;
        }
        if (n->brush()) {
            consider(n->id(), n->id(), true, n->rating());
            continue;
        }
        const Entity* p = world.entity(n->parent());
        if (p && !p->removed()) {
            consider(n->id(), p->id(), false, n->rating());
        }
    }
    const std::vector<EntityId>& items = item_ids(world);
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Entity* e = world.entity(items[i]);
        if (!e->removed() && !e->hidden() && item_glints(*e)) {
            consider(e->id(), e->id(), false, 0);
        }
    }
    return out;
}

namespace {

// env_spark (CEnvSpark, Source's; vampire.dll's Spawn, 0x10103e00): sparks
// only once started, by spawnflag 64 (start on) or StartSpark, then every
// up to "MaxDelay" seconds, with a sparks0N.wav unless spawnflag 256
// (silent). The one shipped, sm_warehouse_1's forky_spark on the forklift,
// has neither the flag nor anyone sending it an input: it never sparks.
// OpenBL keeps whether it is on (StartSpark, StopSpark, ToggleSpark) and
// draws no sparks, as none are ever made in vanilla.
class EnvSpark final : public Entity {
public:
    EnvSpark(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) { on_ = (spawnflags() & 64) != 0; }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "StartSpark")) {
            on_ = true;
        } else if (iequals(name, "StopSpark")) {
            on_ = false;
        } else if (iequals(name, "ToggleSpark")) {
            on_ = !on_;
        } else if (!iequals(name, "SparkOnce")) {
            return Entity::input(world, name, parameter, activator, caller);
        }
        return true;
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "on", on_ ? "1" : "0");
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        on_ = formats::value_of(in, "on") == "1";
    }

private:
    bool on_ = false;
};

// env_floating_camera (CEnvFloatingCamera, vampire.dll; la_dane_1's
// Ship_Float, which the map's logic_auto starts): StartWaves (0x10103800)
// sets it enabled and sends the player the ScreenShake message's command 5
// with its "amplitude", "frequency", "duration" and yaw (0x10103860);
// StopWaves (0x10103830) clears it and sends command 6. The view rocks as
// game::floating_camera says. *OpenBL's:* the waves go on after a game is
// loaded (the world keeps them, the entity saves that they run); the
// original's client loses them at a load, and only a level change's
// OnMapLoad starts them again.
class EnvFloatingCamera final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override {
        if (iequals(name, "StartWaves")) {
            start(world, world.time());
            return true;
        }
        if (iequals(name, "StopWaves")) {
            started_.reset();
            world.set_floating_camera(std::nullopt);
            return true;
        }
        return Entity::input(world, name, parameter, activator, caller);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        if (started_) {
            formats::add_value(out, "waves_since", std::to_string(*started_));
        }
    }
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        if (const std::string_view since = formats::value_of(in, "waves_since"); !since.empty()) {
            start(world, std::atof(std::string(since).c_str()));
        }
    }

private:
    void start(World& world, double at) {
        started_ = at;
        float a[3] = {0, 0, 0};
        std::sscanf(std::string(value("angles")).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
        world.set_floating_camera(World::FloatingCamera{at, static_cast<float>(number("amplitude")),
                                                        static_cast<float>(number("frequency")),
                                                        static_cast<float>(number("duration")), a[1]});
    }

    std::optional<double> started_;
};

} // namespace

void add_particle_classes(EntityClasses& classes) {
    classes["env_floating_camera"] = make<EnvFloatingCamera>();
    classes["env_particle"] = make<EnvParticle>();
    classes["env_particle_hud"] = make<EnvParticle>();
    classes["func_particle"] = make<EnvParticle>(); // CFuncParticle, on CEnvParticle (its datadesc's base).
    classes["env_spark"] = make<EnvSpark>();
    classes["env_steam"] = make<EnvSteam>();
    classes["env_steamjet"] = make<EnvSteam>();
    classes["inspection_node"] = make<InspectionNode>();
    classes["inspection_brush"] = make<InspectionNode>();
}

} // namespace openbl::sim
