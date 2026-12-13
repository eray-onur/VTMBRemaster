#include "openbl/sim/scene.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace openbl::sim {

namespace {

constexpr double kStep = 1.0 / 30.0; // How often a playing scene looks at its events.

float yaw_of(const Entity& e) {
    return e.yaw();
}

} // namespace

void SceneEntity::activate(World& world) {
    Entity::activate(world);
    // The scene file (CSceneEntity's Precache, LoadScene).
    const std::string path = formats::normalize_game_path(value("SceneFile"));
    if (const vfs::GameFileSystem* files = world.files(); files && !path.empty()) {
        if (const auto data = files->read(path)) {
            auto scene = std::make_shared<formats::VcdScene>(
                formats::parse_vcd({reinterpret_cast<const char*>(data->data()), data->size()}));
            end_ = 0;
            for (const formats::VcdActor& actor : scene->actors) {
                for (const formats::VcdChannel& channel : actor.channels) {
                    for (const formats::VcdEvent& event : channel.events) {
                        end_ = std::max({end_, event.start, event.end});
                    }
                }
            }
            scene_ = std::move(scene);
        }
    }
}

EntityId SceneEntity::find_actor(World& world, std::string_view name) const {
    // FindNamedEntity (0x10083cd0).
    if (iequals(name, "Player") || iequals(name, "!player")) {
        return world.player() ? world.player()->id() : kNoEntity;
    }
    if (iequals(name, "!playercontroller")) {
        return world.player_controller();
    }
    const auto found = world.find_by_name(name);
    return found.empty() ? kNoEntity : found.front();
}

double SceneEntity::time_in(const World& world) const {
    return playing_ ? world.time() - start_ : 0.0;
}

bool SceneEntity::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                        EntityId caller) {
    if (iequals(name, "Start")) {
        // Not without a scene, nor again while it plays.
        if (scene_ && !playing_) {
            start(world);
        }
        return true;
    }
    if (iequals(name, "Pause")) {
        paused_ = true;
        return true;
    }
    if (iequals(name, "Resume")) {
        paused_ = false;
        return true;
    }
    if (iequals(name, "Cancel")) {
        cancel(world);
        return true;
    }
    if (iequals(name, "Kill") || iequals(name, "KillHierarchy")) {
        cancel(world);
    }
    return Entity::input(world, name, parameter, activator, caller);
}

void SceneEntity::start(World& world) {
    playing_ = true;
    paused_ = false;
    completed_ = false;
    start_ = world.time();
    last_ = -1.0;
    ++plays_;
    actors_.clear();
    saved_.clear();
    for (const formats::VcdActor& actor : scene_->actors) {
        // Inactive or not (`active "0"`): the original never asks (only its
        // scene writer reads the flag). sp_ninesintro's part 1 has the
        // player's puppet so.
        const EntityId id = find_actor(world, actor.name);
        actors_.push_back(id);
        Entity* e = world.entity(id);
        if (!e || !dynamic_cast<Npc*>(e)) {
            continue;
        }
        saved_.push_back({id, e->position(), yaw_of(*e)});
        // position_start 1 (0x10081ed0): on the scene, facing as it faces.
        if (places_actors()) {
            e->place(world, position(), yaw());
        }
    }
    // hide_ents (0x100826b0): the characters that would spoil it, those
    // hostile to the player, out of sight while it plays; not its actors.
    if (number("hide_ents") != 0) {
        for (EntityId id = 0; id < world.entity_count(); ++id) {
            Entity* e = world.entity(id);
            if (!e || e->removed() || e->hidden() || !dynamic_cast<Npc*>(e) ||
                std::find(actors_.begin(), actors_.end(), id) != actors_.end()) {
                continue;
            }
            const Character* c = world.character(id);
            if ((c && dead(*c)) || !e->value("player_reaction").starts_with("D_HT")) {
                continue;
            }
            world.fire_input(id, "ScriptHide", {}, this->id(), this->id());
            hid_.push_back(id);
        }
    }
    fire_output(world, "OnStart", kNoEntity);
    set_next_think(world.time());
}

void SceneEntity::fire(World& world, double from, double to) {
    for (std::size_t a = 0; a < scene_->actors.size(); ++a) {
        const formats::VcdActor& actor = scene_->actors[a];
        const EntityId who = a < actors_.size() ? actors_[a] : kNoEntity;
        for (const formats::VcdChannel& channel : actor.channels) {
            for (const formats::VcdEvent& event : channel.events) {
                if (event.type == "speak") {
                    // speak (0x10081700): its sound on the actor's voice, a
                    // little early (snd_mixahead), at 80 dB (full_sound: heard
                    // everywhere), from override_speech_target if set. The
                    // event's own level is read and not used.
                    const double at = event.start - kSpeechLead;
                    if (at <= from || at > to || who == kNoEntity) {
                        continue;
                    }
                    // Its extension made .mp3 where that file is (V_SetExtension
                    // on "sound/%s", 0x1008174b): 67 of the maps' scenes name
                    // a .wav the game has as an .mp3.
                    std::string path = event.param;
                    const std::size_t dot = path.rfind('.'), slash = path.find_last_of("/\\");
                    std::string mp3 = (dot != std::string::npos && (slash == std::string::npos || dot > slash))
                                          ? path.substr(0, dot) + ".mp3"
                                          : path + ".mp3";
                    if (world.sound_file(mp3)) {
                        path = std::move(mp3);
                    }
                    Sound sound;
                    sound.path = std::move(path);
                    sound.soundlevel = number("full_sound") != 0 ? 0 : 80;
                    sound.height = 64.0f;
                    if (const std::string_view over = value("override_speech_target"); !over.empty()) {
                        if (const auto found = world.find_by_name(over); !found.empty()) {
                            sound.source = found.front();
                        }
                    }
                    world.say(who, std::move(sound));
                } else if (event.type == "firetrigger") {
                    // OnTrigger1..4, the actor its activator; none found, none fired.
                    if (event.start <= from || event.start > to || who == kNoEntity) {
                        continue;
                    }
                    const int n = std::atoi(event.param.c_str());
                    if (n >= 1 && n <= 4) {
                        fire_output(world, "OnTrigger" + std::to_string(n), who);
                    }
                }
            }
        }
    }
}

void SceneEntity::think(World& world) {
    if (!playing_ || !scene_) {
        return;
    }
    set_next_think(world.time() + kStep);
    // Paused or hidden (ScriptHide stops its thinking), nothing happens:
    // what falls due meanwhile happens when it goes on.
    if (paused_ || hidden()) {
        return;
    }
    const double now = time_in(world);
    fire(world, last_, now);
    last_ = now;
    if (now > end_) {
        finish(world);
    }
}

void SceneEntity::finish(World& world) {
    // 0x10081b60: position_end (0x100821f0): 0 where they are, 1 on the
    // scene, 2 back where they stood, 3 on the animation's root (the game's,
    // which poses them: game::ChoreoScenes).
    const int end = static_cast<int>(number("position_end"));
    for (const Pose& p : saved_) {
        Entity* e = world.entity(p.actor);
        if (!e) {
            continue;
        }
        if (end == 1) {
            e->place(world, position(), yaw());
        } else if (end == 2) {
            e->place(world, p.at, p.yaw);
        }
    }
    playing_ = false;
    paused_ = false;
    completed_ = true;
    set_next_think(std::nullopt);
    fire_output(world, "OnCompletion", id());
    unhide(world);
}

void SceneEntity::cancel(World& world) {
    if (!playing_) {
        return;
    }
    // 0x10082b80: no position_end. (The original also leaves position_start
    // 1's actors frozen and not solid; OpenBL lets them go.)
    playing_ = false;
    paused_ = false;
    set_next_think(std::nullopt);
    unhide(world);
    fire_output(world, "OnCanceled", id());
}

void SceneEntity::unhide(World& world) {
    for (const EntityId id : std::exchange(hid_, {})) {
        if (const Entity* e = world.entity(id); e && !e->removed()) {
            world.fire_input(id, "ScriptUnhide", {}, this->id(), this->id());
        }
    }
}

void SceneEntity::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    if (!playing_) {
        return;
    }
    formats::add_value(out, "playing", "1");
    formats::add_value(out, "paused", paused_ ? "1" : "0");
    formats::add_number(out, "start", start_);
    formats::add_number(out, "last", last_);
    formats::add_number(out, "plays", plays_);
    std::string actors, hid;
    for (const EntityId a : actors_) {
        actors += (actors.empty() ? "" : " ") + std::to_string(a == kNoEntity ? -1 : static_cast<long long>(a));
    }
    for (const EntityId h : hid_) {
        hid += (hid.empty() ? "" : " ") + std::to_string(h);
    }
    formats::add_value(out, "actors", actors);
    formats::add_value(out, "hid", hid);
    formats::KvNode& poses = formats::add_block(out, "saved");
    for (const Pose& p : saved_) {
        char line[160];
        std::snprintf(line, sizeof(line), "%u %.9g %.9g %.9g %.9g", p.actor, p.at[0], p.at[1], p.at[2], p.yaw);
        formats::add_value(poses, "pose", line);
    }
}

void SceneEntity::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    playing_ = formats::value_of(in, "playing") == "1";
    if (!playing_) {
        return;
    }
    paused_ = formats::value_of(in, "paused") == "1";
    start_ = formats::number_of(in, "start");
    last_ = formats::number_of(in, "last", -1.0);
    plays_ = static_cast<std::uint32_t>(formats::number_of(in, "plays"));
    const auto ids = [](std::string_view text) {
        std::vector<EntityId> out;
        const std::string s(text);
        const char* p = s.c_str();
        char* end = nullptr;
        for (long long v = std::strtoll(p, &end, 10); end != p; v = std::strtoll(p, &end, 10)) {
            out.push_back(v < 0 ? kNoEntity : static_cast<EntityId>(v));
            p = end;
        }
        return out;
    };
    actors_ = ids(formats::value_of(in, "actors"));
    hid_ = ids(formats::value_of(in, "hid"));
    saved_.clear();
    if (const formats::KvNode* poses = formats::block_of(in, "saved")) {
        for (const formats::KvNode& c : poses->children) {
            Pose p;
            if (std::sscanf(c.value.c_str(), "%u %f %f %f %f", &p.actor, &p.at[0], &p.at[1], &p.at[2], &p.yaw) == 5) {
                saved_.push_back(p);
            }
        }
    }
    set_next_think(world.time());
}

void add_scene_classes(EntityClasses& classes) {
    classes["logic_choreographed_scene"] = make<SceneEntity>();
}

} // namespace openbl::sim
