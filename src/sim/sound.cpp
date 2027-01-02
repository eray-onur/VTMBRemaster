// Sounds on the server (docs/AUDIO.md): the map's table of playing sounds,
// the sound scheme manager, and the entities that make sounds:
// ambient_generic and ambient_soundscheme, as vampire.dll runs them.

#include "openbl/sim/sound.hpp"

#include "classes.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/script_text.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/zip.hpp"
#include "openbl/formats/wav.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <random>

namespace openbl::sim {

int soundlevel_for_radius(float radius) {
    if (radius <= 0.0f) {
        return 0;
    }
    return static_cast<int>(20.0 * std::log10(radius / 36.0) + 40.0);
}

SoundId play_item_sound(World& world, std::string_view item, std::string_view name, EntityId source,
                        std::size_t activation) {
    const Rules* rules = world.rules();
    if (!rules) {
        return 0;
    }
    const auto it = rules->item_defs.find(std::string(item));
    if (it == rules->item_defs.end()) {
        return 0;
    }
    const std::vector<std::string>* files =
        it->second.sound(name, activation == kPrimaryActivation ? it->second.primary() : activation);
    return files ? world.play_sound(source, world.pick_sound(*files)) : 0;
}

SoundId play_item_sound_at(World& world, std::string_view item, std::string_view name, const formats::Vec3& at,
                           std::size_t activation) {
    const Rules* rules = world.rules();
    if (!rules) {
        return 0;
    }
    const auto it = rules->item_defs.find(std::string(item));
    if (it == rules->item_defs.end()) {
        return 0;
    }
    const std::vector<std::string>* files =
        it->second.sound(name, activation == kPrimaryActivation ? it->second.primary() : activation);
    if (!files) {
        return 0;
    }
    Sound s;
    s.path = world.pick_sound(*files);
    if (s.path.empty()) {
        return 0;
    }
    s.origin = at;
    s.soundlevel = 75;
    return world.start_sound(std::move(s));
}

std::string impact_group(const World& world, std::string_view item) {
    if (const Rules* rules = world.rules()) {
        if (const auto it = rules->item_defs.find(std::string(item));
            it != rules->item_defs.end() && !it->second.impact_group.empty()) {
            return formats::normalize_game_path(it->second.impact_group);
        }
    }
    return "fist";
}

SoundId play_projectile_impact(World& world, std::string_view item, const formats::Vec3& at) {
    if (!world.rules()) {
        return 0;
    }
    const auto def = world.rules()->item_defs.find(item);
    if (def == world.rules()->item_defs.end() || def->second.projectile_impact_sound.empty()) {
        return 0;
    }
    const std::string& path = def->second.projectile_impact_sound;
    for (const auto& [id, s] : world.sounds()) {
        if (s.path == path && world.time() - s.start < 0.05 &&
            std::hypot(s.origin[0] - at[0], s.origin[1] - at[1], s.origin[2] - at[2]) < 128.0f) {
            return 0;
        }
    }
    Sound s;
    s.path = path;
    s.origin = at;
    s.soundlevel = 75;
    return world.start_sound(std::move(s));
}

SoundId play_impact_sound(World& world, const formats::SurfaceProperty& surface, std::string_view group,
                          ImpactOutcome outcome, EntityId source, const formats::Vec3& at, bool blood_shield) {
    static constexpr const char* kOutcomes[] = {"soak", "norm", "crit"};
    const std::string key = std::string(group) + "_" + kOutcomes[static_cast<int>(outcome)] + "_impact";
    std::string path = world.pick_sound(surface.all(key));
    if (path.empty()) {
        return 0; // (The shield's sound too needs the surface to have one.)
    }
    if (blood_shield) {
        static constexpr const char* kShield[] = {"disciplines/thaumaturgy/blood shield/hit_1.wav",
                                                  "disciplines/thaumaturgy/blood shield/hit_2.wav",
                                                  "disciplines/thaumaturgy/blood shield/hit_3.wav"};
        path = world.pick_sound({kShield[0], kShield[1], kShield[2]});
    }
    Sound s;
    s.path = std::move(path);
    s.source = source;
    s.origin = at;
    s.soundlevel = 75;
    s.volume = std::uniform_real_distribution<float>(0.75f, 1.0f)(world.sound_rng());
    s.pitch = static_cast<float>(std::uniform_int_distribution<int>(94, 106)(world.sound_rng())) / 100.0f;
    return world.start_sound(std::move(s));
}

bool impact_fortitude_soak(const Character& c) {
    return c.kindred ? c.current("Active_Fortitude") > 0 : c.current("Active_Shield_of_Faith") > 0;
}

bool blood_shield_look(const Character& c) {
    return impact_blood_shield(c) || c.fx("Fx_Bloodshield") > 0;
}

bool impact_blood_shield(const Character& c) {
    return c.current("HealthBuffer") > 0 || (c.misc_flags & Character::kForcedBloodShield) != 0;
}

char impact_material(char material, ImpactOutcome outcome, const Character* victim) {
    const bool special = victim && (victim->misc_flags & Character::kSpecialHit) != 0;
    if (outcome != ImpactOutcome::Soak) {
        return material == 'F' && special ? 'Q' : material;
    }
    if (material == 'A') {
        return 'B';
    }
    if (material != 'F') {
        return material;
    }
    if (victim && impact_fortitude_soak(*victim)) {
        return 'R';
    }
    if (victim && impact_blood_shield(*victim)) {
        return 'Z';
    }
    return special ? 'Q' : 'K';
}

std::string impact_particle(const World& world, char material, std::string_view item) {
    const Rules* rules = world.rules();
    return std::string(world.particle_impact_table().effect(material, rules ? rules->weapon_kind(item) : std::string(item)));
}

std::string impact_particle(const World& world, std::string_view surface, std::string_view item) {
    return impact_particle(world, world.surface_properties().find(surface).game_material, item);
}

bool npc_female(const World& world, EntityId npc) {
    const Entity* e = world.entity(npc);
    if (!e) {
        return false;
    }
    std::string gender = "Male, Female";
    if (const Rules* rules = world.rules()) {
        std::string name(e->value("stattemplate"));
        auto t = formats::resolve_char_template(rules->templates, name.empty() ? "NPCGeneric" : name);
        if (t.template_name.empty()) {
            t = formats::resolve_char_template(rules->templates, "NPCGeneric");
        }
        if (const std::string_view g = formats::vdata_field(t.general, "Gender"); !g.empty()) {
            gender = std::string(g);
        }
    }
    if (formats::iequals(gender, "Female") || formats::iequals(gender, "Male")) {
        return formats::iequals(gender, "Female");
    }
    const std::string model = formats::normalize_game_path(e->value("model"));
    return model.find("female") != std::string::npos || model.find("prostitute") != std::string::npos ||
           model.find("stripper") != std::string::npos || model.find("_girl") != std::string::npos;
}

std::string character_sound_folder(const World& world, EntityId npc) {
    const Entity* e = world.entity(npc);
    const Rules* rules = world.rules();
    const vfs::GameFileSystem* files = world.files();
    if (!e || !files) {
        return {};
    }
    std::string group(e->value("soundgroup"));
    if (zombie_class(e->classname()) || ghoul_croucher_class(e->classname())) {
        // CNPC_VZombie::SetModel (0x103e0540), and the ghoul croucher's
        // (0x1037b1f0): by its sex, whatever the template says.
        group = npc_female(world, npc) ? "Zombie_Female" : "Zombie_Male";
    }
    if (rules && group.empty()) {
        std::string name(e->value("stattemplate"));
        auto t = formats::resolve_char_template(rules->templates, name.empty() ? "NPCGeneric" : name);
        if (t.template_name.empty()) {
            t = formats::resolve_char_template(rules->templates, "NPCGeneric");
        }
        group = std::string(formats::vdata_field(t.general, "SoundGroup"));
    }
    const bool female = npc_female(world, npc);
    const std::string own = female ? "female" : "male", other = female ? "male" : "female";
    if (group.empty()) {
        return "character/" + own;
    }
    group = formats::normalize_game_path(group);
    for (const std::string& root : {own, std::string("monster"), std::string("animal"), other}) {
        if (files->is_directory("sound/character/" + root + "/" + group)) {
            return "character/" + root + "/" + group;
        }
    }
    if (files->is_directory("sound/character/" + group)) {
        return "character/" + group;
    }
    if (dog(*e)) {
        return {}; // *OpenBL's:* no man's cries for the dog: the game ships none of its own.
    }
    return "character/" + own;
}

SoundId play_runner_exert(World& world, EntityId npc) {
    const int n = std::uniform_int_distribution<int>(1, 3)(world.sound_rng());
    return world.play_on_channel(
        npc, kBodyChannel, "character/monster/TC_Runner/Exert_Heavy_" + std::to_string(n) + ".wav", 1.0f, 75);
}

SoundId play_npc_footstep(World& world, EntityId npc, int event) {
    const Entity* e = world.entity(npc);
    if (!e) {
        return 0;
    }
    const bool heavy = event >= 2052;
    // The first Tzimisce creation's (CNPC_VTzimisce::HandleAnimEvent,
    // 0x103ba410: 2050 and 2051): the screen shakes within 1024 units
    // (UTIL_ScreenShake: amplitude 2, frequency 0.2, 0.2 s, not in the
    // air), and one of its six steps on its body channel, volume 1, 75 dB
    // (attenuation 0.8).
    if (!heavy && tzimisce_creation_class(e->classname())) {
        World::Shake shake;
        shake.origin = e->position();
        shake.amplitude = 2.0f;
        shake.frequency = 0.2f;
        shake.duration = 0.2f;
        shake.radius = 1024.0f;
        world.request_shake(shake);
        const int n = std::uniform_int_distribution<int>(1, 6)(world.sound_rng());
        return world.play_on_channel(
            npc, kBodyChannel,
            "character/monster/spiderchick/spi_footstep_indiv_" + std::to_string(n) + ".wav", 1.0f, 75);
    }
    // The second creation's (CNPC_VTzimisceHeadClaw::HandleAnimEvent,
    // 0x103c1540: 2050 and 2051): the screen shakes within 1024 units
    // (amplitude 1.3, frequency 0.2, 0.2 s), and its Footstep (0x103c2640):
    // for 2050 one of Foot_Step3 and 4, for 2051 of Foot_Step1 and 2, on its
    // body channel, volume 1, 75 dB.
    if (!heavy && tzimisce_headclaw_class(e->classname())) {
        World::Shake shake;
        shake.origin = e->position();
        shake.amplitude = 1.3f;
        shake.frequency = 0.2f;
        shake.duration = 0.2f;
        shake.radius = 1024.0f;
        world.request_shake(shake);
        const int n = std::uniform_int_distribution<int>(event == 2050 ? 3 : 1,
                                                         event == 2050 ? 4 : 2)(world.sound_rng());
        return world.play_on_channel(npc, kBodyChannel,
                                     "character/monster/TC_FatGuy/Foot_Step" + std::to_string(n) + ".wav",
                                     1.0f, 75);
    }
    // A runner's (CNPC_VTzimisceRunner::HandleAnimEvent, 0x103c32c0: 2050
    // and 2051 to its footstep, 0x103c4160): a step, then a breath on the
    // same channel, which cuts the step short at once.
    if (!heavy && tzimisce_runner_class(e->classname())) {
        const std::string folder = "character/monster/TC_Runner/";
        auto& rng = world.sound_rng();
        const int step =
            std::uniform_int_distribution<int>(event == 2050 ? 3 : 1, event == 2050 ? 4 : 2)(rng);
        world.play_on_channel(npc, kBodyChannel, folder + "foot_steps_" + std::to_string(step) + ".wav", 1.0f,
                              75);
        const int breath = std::uniform_int_distribution<int>(1, 4)(rng);
        return world.play_on_channel(npc, kBodyChannel, folder + "Breath" + std::to_string(breath) + ".wav",
                                     1.0f, 75);
    }
    // The Gargoyle's (CNPC_VGargoyle::HandleAnimEvent, 0x103786c0, its step
    // 0x10379f90) and Zygaena's (CNPC_VHengeyokai's, 0x1037fb60): the screen
    // shakes as under the first creation, and one of his four stomps.
    // Zygaena's only once he has changed (+0x6694, which his change's end
    // sets); till then, and so for one that never does (Prelude I's beast),
    // his steps are nothing at all.
    const bool gargoyle = gargoyle_class(e->classname());
    if (!heavy && (gargoyle || hengeyokai_class(e->classname()))) {
        if (const auto* npc = dynamic_cast<const Npc*>(e); !gargoyle && !(npc && npc->hengeyokai_changed())) {
            return 0;
        }
        World::Shake shake;
        shake.origin = e->position();
        shake.amplitude = 2.0f;
        shake.frequency = 0.2f;
        shake.duration = 0.2f;
        shake.radius = 1024.0f;
        world.request_shake(shake);
        const int n = std::uniform_int_distribution<int>(1, 4)(world.sound_rng());
        return world.play_sound(npc,
                                std::string("character/monster/") + (gargoyle ? "gargoyle" : "hengeyokai") + "/stomp_" +
                                    std::to_string(n) + ".wav",
                                1.0f, 75);
    }
    // Andrei's (CNPC_VSabbatLeader::HandleAnimEvent, 0x103a7000: events 2050
    // and 2051 to his FootstepSound, 0x103aa5e0, whatever his form): one of
    // his beast's seven steps at random, volume 1, 75 dB.
    if (!heavy && formats::iequals(e->classname(), "npc_VSabbatLeader")) {
        const int n = std::uniform_int_distribution<int>(1, 7)(world.sound_rng());
        return world.play_sound(npc, "character/monster/andrei_transformed/step" + std::to_string(n) + ".wav", 1.0f, 75);
    }
    float volume = heavy ? 0.85f : 0.5f, distance = heavy ? 512.0f : 256.0f;
    if (const Rules* rules = world.rules()) {
        const std::string name(e->value("stattemplate"));
        auto t = formats::resolve_char_template(rules->templates, name.empty() ? "NPCGeneric" : name);
        if (t.template_name.empty()) {
            t = formats::resolve_char_template(rules->templates, "NPCGeneric");
        }
        const auto field = [&](std::string_view key, float fallback) {
            const std::string_view v = formats::vdata_field(t.general, key);
            return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
        };
        volume = field(heavy ? "HeavyFootfallVol" : "NormalFootfallVol", volume);
        distance = field(heavy ? "HeavyFootfallDist" : "NormalFootfallDist", distance);
    }
    // The surface it stands on.
    const formats::Vec3 at = e->position();
    const Trace t = world.trace({at[0], at[1], at[2] + 8.0f}, {at[0], at[1], at[2] - 32.0f}, {0, 0, 0}, {0, 0, 0},
                                contents::Solid, npc);
    const formats::SurfaceProperty& surface = world.surface(t.fraction < 1.0f ? t.texinfo : -1);
    const bool left = std::uniform_int_distribution<int>(0, 1)(world.sound_rng()) == 0;
    return world.play_sound(npc, world.pick_sound(surface.all(left ? "stepleft" : "stepright")), volume,
                            soundlevel_for_radius(distance));
}

SoundId play_sentence(World& world, EntityId npc, std::string_view group, float volume, int soundlevel) {
    const auto& groups = world.sentence_groups();
    const auto it = groups.find(std::string(group));
    if (it == groups.end() || it->second.empty()) {
        return 0;
    }
    const auto n = std::uniform_int_distribution<std::size_t>(0, it->second.size() - 1)(world.sound_rng());
    Sound s;
    s.path = it->second[n];
    s.source = npc;
    s.volume = volume;
    s.soundlevel = soundlevel;
    return world.say(npc, std::move(s));
}

SoundId play_character_sound(World& world, EntityId npc, std::string_view name, int soundlevel) {
    const std::string folder = character_sound_folder(world, npc);
    if (folder.empty()) {
        return 0;
    }
    const auto& sounds = world.character_sounds();
    const auto it = sounds.find(std::string(name));
    const int range = it != sounds.end() ? it->second.max_range : 3;
    Sound s;
    s.path = world.scheme_sound(folder, name, range);
    if (s.path.empty()) {
        return 0;
    }
    s.source = npc;
    s.soundlevel = soundlevel;
    return world.say(npc, std::move(s)); // CHAN_VOICE: the new line cuts the last.
}

const std::map<std::string, World::CharacterSound, ILess>& World::character_sounds() const {
    if (!character_sounds_) {
        character_sounds_.emplace();
        if (files_) {
            if (const auto data = files_->read("vdata/system/sndscheme_char.txt")) {
                const formats::KvDocument doc = formats::parse_keyvalues(
                    std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
                // SoundSchemeTables/SoundScheme(Character)/SoundList/Sound...
                std::vector<const formats::KvNode*> stack;
                for (const auto& r : doc.roots) {
                    stack.push_back(&r);
                }
                while (!stack.empty()) {
                    const formats::KvNode* n = stack.back();
                    stack.pop_back();
                    if (formats::iequals(n->key, "Sound") && n->is_block) {
                        const formats::KvNode* name = n->find("Name");
                        if (!name) {
                            continue;
                        }
                        CharacterSound s;
                        for (const formats::KvNode& c : n->children) {
                            if (formats::iequals(c.key, "MaxRange")) {
                                s.max_range = std::max(1, std::atoi(c.value.c_str()));
                            } else if (formats::iequals(c.key, "Activity")) {
                                s.activities.push_back(c.value);
                            }
                        }
                        character_sounds_->emplace(name->value, std::move(s));
                        continue;
                    }
                    for (const auto& c : n->children) {
                        stack.push_back(&c);
                    }
                }
            }
        }
    }
    return *character_sounds_;
}

const std::map<std::string, std::vector<std::string>, ILess>& World::sentence_groups() const {
    if (!sentence_groups_) {
        sentence_groups_.emplace();
        if (files_) {
            if (const auto data = files_->read("scripts/sentences.txt")) {
                const formats::SentenceList list = formats::parse_sentences(
                    std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
                for (const formats::Sentence& s : list.sentences) {
                    // The group: the name less its trailing digits.
                    std::size_t end = s.name.size();
                    while (end > 0 && std::isdigit(static_cast<unsigned char>(s.name[end - 1]))) {
                        --end;
                    }
                    if (end > 0 && end < s.name.size() && !s.sound.empty()) {
                        (*sentence_groups_)[s.name.substr(0, end)].push_back(s.sound);
                    }
                }
            }
        }
    }
    return *sentence_groups_;
}

// The world's sounds.

SoundId World::start_sound(Sound sound) {
    static std::atomic<SoundId> next{1};
    const SoundId id = next++;
    sound.start = time_;
    sound.end.reset();
    if (!sound.loop) {
        // Played once, it is over after its file's length (at once if that
        // cannot be read); a file marking a loop plays until stopped.
        const std::optional<SoundFile> file = sound_file(sound.path);
        if (!file || !file->loops) {
            const float seconds = !file ? 0.0f : sound.part ? sound.part->second - sound.part->first : file->seconds;
            sound.end = time_ + seconds / std::max(sound.pitch, 0.01f);
        }
    }
    sounds_.emplace(id, std::move(sound));
    return id;
}

void World::set_sound_volume(SoundId id, float volume) {
    if (const auto it = sounds_.find(id); it != sounds_.end()) {
        it->second.volume = volume;
    }
}

void World::set_sound_pitch(SoundId id, float pitch) {
    if (const auto it = sounds_.find(id); it != sounds_.end()) {
        it->second.pitch = pitch;
    }
}

void World::set_sound_partner(SoundId id, std::optional<Sound::Partner> partner) {
    if (const auto it = sounds_.find(id); it != sounds_.end() && it->second.partner != partner) {
        it->second.partner = std::move(partner);
    }
}

void World::stop_sound(SoundId id) {
    sounds_.erase(id);
}

formats::Vec3 World::sound_position(const Sound& sound) const {
    const Entity* e = entity(sound.source);
    if (!e) {
        return sound.origin;
    }
    // Unheard (SetFakeSilence): where the original's client puts it
    // (C_BaseEntity::GetSoundSpatialization, client.dll 0x100a3010), far
    // out of hearing; it plays on.
    if (e->fake_silent()) {
        return {4096.0f, 4096.0f, 4096.0f};
    }
    // Heard from another (SetSoundOverrideEnt): from that one's origin
    // (0x1009f5d0), raised by the middle of its own model's bounds as the
    // client raises any model's sound (0x100a3128).
    if (const std::string& name = e->sound_override(); !name.empty()) {
        const auto found = find_by_name(name);
        if (const Entity* o = found.empty() ? nullptr : entity(found.front()); o && !o->removed()) {
            formats::Vec3 at = o->position();
            const std::string_view model = e->value("model");
            const auto file = model.empty() || model.starts_with('*')
                                  ? nullptr
                                  : model_file(formats::normalize_game_path(model));
            if (file && file->hull_max[2] > file->hull_min[2]) {
                for (int i = 0; i < 3; ++i) {
                    at[i] += (file->hull_min[i] + file->hull_max[i]) * 0.5f;
                }
            } else {
                at[2] += sound.height;
            }
            return at;
        }
    }
    // A brush entity (a door, a train) is heard from its middle. Its
    // model's box is about its origin: a door with an origin brush (every
    // door that turns) has it at its hinge, and its middle is the box's
    // from there. (Taken from the map's own origin instead, a door's sounds
    // came from thousands of units off and were not heard.)
    formats::Vec3 at = e->origin();
    if (const std::string_view model = e->value("model"); model.starts_with("*")) {
        const auto index = static_cast<std::size_t>(std::atoi(std::string(model.substr(1)).c_str()));
        if (index < bsp_.models.size()) {
            const formats::BspModel& m = bsp_.models[index];
            for (int i = 0; i < 3; ++i) {
                at[i] += (m.mins[i] + m.maxs[i]) * 0.5f;
            }
        }
    }
    if (const std::optional<Transform> t = render_transform(e->id())) {
        at = t->apply(at);
    }
    at[2] += sound.height;
    return at;
}

SoundId World::say(EntityId speaker, Sound sound) {
    if (const auto it = voices_.find(speaker); it != voices_.end()) {
        stop_sound(it->second);
    }
    if (sound.source == kNoEntity) {
        sound.source = speaker; // (A scene's override_speech_target speaks for it.)
    }
    const SoundId id = start_sound(std::move(sound));
    voices_[speaker] = id;
    return id;
}

SoundId World::play_on_channel(EntityId source, int channel, std::string path, float volume, int soundlevel) {
    if (path.empty()) {
        return 0;
    }
    const auto key = std::pair(source, channel);
    if (const auto it = channels_.find(key); it != channels_.end()) {
        if (const auto playing = sounds_.find(it->second); playing != sounds_.end()) {
            if (formats::iequals(playing->second.path, path)) {
                return it->second; // (0x2011930c.)
            }
            stop_sound(it->second);
        }
    }
    const SoundId id = play_sound(source, std::move(path), volume, soundlevel);
    channels_[key] = id;
    return id;
}

SoundId World::voice(EntityId speaker) const {
    const auto it = voices_.find(speaker);
    return it != voices_.end() && sounds_.contains(it->second) ? it->second : 0;
}

SoundId World::say_line(EntityId speaker, Sound sound) {
    const SoundId id = say(speaker, std::move(sound));
    lines_[speaker] = id;
    return id;
}

bool World::saying_line(EntityId speaker) const {
    const auto it = lines_.find(speaker);
    return it != lines_.end() && voice(speaker) == it->second;
}

const StandIn* sound_stand_in(std::string_view path) {
    static constexpr StandIn kLost[] = {
        // The same recordings, sample for sample, less the loop they marked.
        {"area/santa_monica/clinic/clinic main bg4.wav", "area/santa_monica/clinic/clinic main bg2.wav"},
        {"environmental/fire/fire_roaring2.wav", "environmental/fire/fire_roaring.wav"},
        {"environmental/weather/wind_misc2_loop.wav", "environmental/weather/wind_misc2.wav"},
        // Named by a path that is not theirs.
        {"music/creepy_ambience.mp3", "music/music/creepy_ambience.wav"},
        {"music/creepy_ambience.wav", "music/music/creepy_ambience.wav"},
        {"sound/environmental/interior/room_small.wav", "environmental/interior/room_small.wav"},
        // Never shipped: the nearest track, brought to the volume its own
        // schemes give it (40 of the pier's 50; 20 to 25 of Metalhead's 50).
        {"music/santa_monica/santa_monica_theme.mp3", "music/santa_monica/santa_monica_theme2.mp3", 0.8f},
        {"music/stems/vampire extra music stem6.mp3", "music/stems/vampire extra music stem5.mp3", 0.45f},
    };
    const std::string key = formats::normalize_game_path(path);
    for (const StandIn& s : kLost) {
        if (s.lost == key) {
            return &s;
        }
    }
    return nullptr;
}

std::optional<World::SoundFile> World::sound_file(std::string_view path) const {
    if (!files_) {
        return std::nullopt;
    }
    for (const std::string& changed : files_->changed_since(sound_files_turn_)) {
        std::erase_if(sound_files_, [&](const auto& file) { return "sound/" + formats::normalize_game_path(file.first) == changed; });
    }
    if (const auto it = sound_files_.find(path); it != sound_files_.end()) {
        return it->second;
    }
    std::optional<SoundFile> file;
    if (const auto data = files_->read("sound/" + std::string(path))) {
        try {
            if (formats::normalize_game_path(path).ends_with(".mp3")) {
                file = SoundFile{static_cast<float>(formats::mp3_seconds(*data)), false};
            } else {
                const formats::WavInfo info = formats::wav_info(*data);
                file = SoundFile{static_cast<float>(info.seconds), info.loops};
            }
        } catch (const formats::FormatError&) {
        }
    } else if (const StandIn* in = sound_stand_in(path)) {
        // Lost, and heard as another, looping: it plays until it is stopped,
        // whether or not Restored Sounds lets it be heard.
        if (auto other = sound_file(in->file)) {
            file = SoundFile{other->seconds, true};
        }
    }
    sound_files_.emplace(std::string(path), file);
    return file;
}

const formats::SurfaceProperties& World::surface_properties() const {
    if (!surface_properties_) {
        surface_properties_.emplace();
        if (files_) {
            if (const auto data = files_->read("scripts/surfaceproperties.txt")) {
                const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
                surface_properties_.emplace(formats::parse_keyvalues(text));
            }
        }
    }
    return *surface_properties_;
}

const formats::ParticleImpactTable& World::particle_impact_table() const {
    if (!particle_impact_table_) {
        particle_impact_table_.emplace();
        if (files_) {
            if (const auto data = files_->read("vdata/system/particleimpacttable.txt")) {
                const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
                particle_impact_table_.emplace(formats::parse_keyvalues(text));
            }
        }
    }
    return *particle_impact_table_;
}

const GameSound* World::game_sound(std::string_view name) const {
    const auto lower = [](std::string s) {
        for (char& c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    if (!game_sounds_) {
        game_sounds_.emplace();
        const auto read = [&](std::string_view path) -> std::optional<formats::KvDocument> {
            const auto data = files_ ? files_->read(path) : std::nullopt;
            if (!data) {
                return std::nullopt;
            }
            return formats::parse_keyvalues(std::string(reinterpret_cast<const char*>(data->data()), data->size()));
        };
        // Two ends of a range ("0.6,0.4": between them), or one value.
        const auto range = [](const std::string& v, float& lo, float& hi) {
            const std::size_t comma = v.find(',');
            const float a = static_cast<float>(std::atof(v.c_str()));
            const float b = comma == std::string::npos ? a : static_cast<float>(std::atof(v.c_str() + comma + 1));
            lo = std::min(a, b);
            hi = std::max(a, b);
        };
        if (const auto manifest = read("scripts/game_sounds_manifest.txt")) {
            for (const formats::KvNode& root : manifest->roots) {
                for (const formats::KvNode& entry : root.children) {
                    if (entry.is_block || !formats::iequals(entry.key, "precache_file")) {
                        continue;
                    }
                    const auto script = read(entry.value);
                    if (!script) {
                        continue;
                    }
                    for (const formats::KvNode& sound : script->roots) {
                        if (!sound.is_block) {
                            continue;
                        }
                        GameSound g;
                        for (const formats::KvNode& kv : sound.children) {
                            if (formats::iequals(kv.key, "wave") && !kv.is_block) {
                                g.waves.push_back(kv.value);
                            } else if (formats::iequals(kv.key, "rndwave") && kv.is_block) {
                                for (const formats::KvNode& w : kv.children) {
                                    if (formats::iequals(w.key, "wave") && !w.is_block) {
                                        g.waves.push_back(w.value);
                                    }
                                }
                            } else if (formats::iequals(kv.key, "volume")) {
                                if (!formats::iequals(kv.value, "VOL_NORM")) {
                                    range(kv.value, g.volume_lo, g.volume_hi);
                                }
                            } else if (formats::iequals(kv.key, "pitch")) {
                                float lo = 100, hi = 100;
                                if (!kv.value.starts_with("PITCH_NORM")) {
                                    range(kv.value, lo, hi);
                                }
                                g.pitch_lo = static_cast<int>(lo);
                                g.pitch_hi = static_cast<int>(hi);
                            } else if (formats::iequals(kv.key, "soundlevel")) {
                                // SNDLVL_75dB, SNDLVL_NORM (75), or a number.
                                std::string v = kv.value;
                                if (formats::iequals(v, "SNDLVL_NORM")) {
                                    g.soundlevel = 75;
                                } else {
                                    const std::size_t digit = v.find_first_of("0123456789");
                                    g.soundlevel = digit == std::string::npos ? 75 : std::atoi(v.c_str() + digit);
                                }
                            }
                        }
                        game_sounds_->emplace(lower(sound.key), std::move(g));
                    }
                }
            }
        }
    }
    const auto it = game_sounds_->find(lower(std::string(name)));
    return it == game_sounds_->end() ? nullptr : &it->second;
}

SoundId World::play_game_sound(EntityId source, std::string_view name, float volume) {
    const GameSound* g = game_sound(name);
    if (!g || g->waves.empty()) {
        return 0;
    }
    Sound s;
    s.path = pick_sound(g->waves);
    s.source = source;
    if (const Entity* e = entity(source)) {
        s.origin = e->position();
    }
    std::uniform_real_distribution<float> v(g->volume_lo, g->volume_hi);
    s.volume = std::clamp(v(sound_rng_) * volume, 0.0f, 1.0f);
    s.pitch = static_cast<float>(std::uniform_int_distribution<int>(g->pitch_lo, g->pitch_hi)(sound_rng_)) / 100.0f;
    s.soundlevel = g->soundlevel;
    return start_sound(std::move(s));
}

const formats::SurfaceProperty& World::surface(std::int32_t texinfo) const {
    if (const auto it = texinfo_surfaces_.find(texinfo); it != texinfo_surfaces_.end()) {
        return *it->second;
    }
    std::string prop;
    if (files_ && texinfo >= 0 && static_cast<std::size_t>(texinfo) < bsp_.texinfos.size()) {
        const std::int32_t data = bsp_.texinfos[static_cast<std::size_t>(texinfo)].texdata;
        if (data >= 0 && static_cast<std::size_t>(data) < bsp_.texdatas.size()) {
            // The material's "$surfaceprop" (a map's patch material: its
            // base's), the map's own pakfile first.
            if (!pak_ && !bsp_.pakfile.empty()) {
                try {
                    pak_.emplace(bsp_.pakfile);
                } catch (const formats::FormatError&) {
                }
            }
            auto read = [&](const std::string& p) -> std::optional<std::vector<std::byte>> {
                if (pak_) {
                    if (const formats::ZipArchive::Entry* e = pak_->find(p)) {
                        try {
                            return pak_->read(*e);
                        } catch (const formats::FormatError&) {
                        }
                    }
                }
                return files_->read(p);
            };
            std::string path = "materials/" + bsp_.texdatas[static_cast<std::size_t>(data)].material + ".vmt";
            for (int depth = 0; depth < 4 && prop.empty(); ++depth) {
                const auto bytes = read(path);
                if (!bytes) {
                    break;
                }
                try {
                    const formats::Material m = formats::parse_vmt(
                        std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
                    if (formats::is_vmt_patch(m)) {
                        path = formats::vmt_patch_include(m);
                    } else if (const auto p = m.param("$surfaceprop")) {
                        prop = std::string(*p);
                        break;
                    } else {
                        break;
                    }
                } catch (const formats::FormatError&) {
                    break;
                }
            }
        }
    }
    const formats::SurfaceProperty* s = &surface_properties().find(prop.empty() ? "default" : prop);
    texinfo_surfaces_.emplace(texinfo, s);
    return *s;
}

std::string World::pick_sound(const std::vector<std::string>& files) {
    if (files.empty()) {
        return {};
    }
    return files[std::uniform_int_distribution<std::size_t>(0, files.size() - 1)(sound_rng_)];
}

std::string World::scheme_sound(std::string_view folder, std::string_view name, int max_range) {
    std::string any = scheme_sound(folder, name); // Fills the cache.
    const auto it = scheme_sounds_.find(formats::normalize_game_path(folder) + "|" + formats::normalize_game_path(name));
    if (it == scheme_sounds_.end() || it->second.size() <= 1 || max_range <= 0 ||
        static_cast<int>(it->second.size()) <= max_range) {
        return any;
    }
    // Numbered: 1 to MaxRange (they are kept in order).
    return it->second[std::uniform_int_distribution<std::size_t>(0, static_cast<std::size_t>(max_range) - 1)(sound_rng_)];
}

std::string World::scheme_sound(std::string_view folder, std::string_view name) {
    std::string key = formats::normalize_game_path(folder) + "|" + formats::normalize_game_path(name);
    auto it = scheme_sounds_.find(key);
    if (it == scheme_sounds_.end()) {
        std::vector<std::string> found;
        std::string dir = formats::normalize_game_path(folder);
        const std::string base = formats::normalize_game_path(name);
        while (files_ && found.empty()) {
            const std::string stem = (dir.empty() ? "" : dir + "/") + base;
            for (int n = 1; files_->exists("sound/" + stem + "_" + std::to_string(n) + ".wav"); ++n) {
                found.push_back(stem + "_" + std::to_string(n) + ".wav");
            }
            if (found.empty() && files_->exists("sound/" + stem + ".wav")) {
                found.push_back(stem + ".wav");
            }
            if (dir.empty()) {
                break;
            }
            const std::size_t slash = dir.rfind('/');
            dir = slash == std::string::npos ? std::string() : dir.substr(0, slash);
        }
        it = scheme_sounds_.emplace(std::move(key), std::move(found)).first;
    }
    return pick_sound(it->second);
}

SoundId World::play_sound(EntityId source, std::string path, float volume, int soundlevel) {
    if (path.empty()) {
        return 0;
    }
    Sound s;
    s.path = std::move(path);
    s.source = source;
    s.volume = volume;
    s.soundlevel = soundlevel;
    return start_sound(std::move(s));
}

void World::update_sounds(double dt) {
    sound_schemes_.update(*this, dt);
    if (player_) {
        player_->feed_tick(*this);
        player_->discipline_sounds(*this);
        player_->wolf_tick(*this);
        player_->whisper_tick(*this);
    }
    // One-shots are over once they have played through; an entity removed
    // takes its sounds with it, and so does the one playing it (an
    // ambient_generic killed stops its sound, CAmbientGeneric::UpdateOnRemove,
    // wherever it is heard from).
    for (auto it = sounds_.begin(); it != sounds_.end();) {
        const Entity* source = entity(it->second.source);
        const Entity* owner = entity(it->second.owner);
        if ((it->second.end && *it->second.end <= time_) || (source && source->removed()) ||
            (owner && owner->removed())) {
            it = sounds_.erase(it);
        } else {
            ++it;
        }
    }
}

// The scheme manager.

void SoundSchemes::fade_in(World& world, const formats::SoundScheme& scheme, float seconds) {
    set_track(world, kAmbient, scheme.ambient, seconds);
    set_track(world, kMusic, scheme.music, seconds);
    set_track(world, kCombat, scheme.combat, seconds);
    set_track(world, kAlert, scheme.alert, seconds);
}

void SoundSchemes::fade_out(World&, float seconds) {
    for (int slot = kAmbient; slot <= kAlert; ++slot) {
        fade_out(static_cast<Slot>(slot), seconds);
    }
}

void SoundSchemes::set_track(World&, Slot slot, const std::optional<formats::SchemeTrack>& track, float seconds) {
    Track& t = tracks_[slot];
    if (!track || track->file.empty() || track->volume == 0.0f) {
        fade_out(slot, seconds);
        return;
    }
    // The same file (compared as written) goes on playing at the new volume.
    if (t.file != track->file) {
        fade_out(slot, seconds);
        t.file = track->file;
    }
    t.target = t.full = track->volume;
    t.rate = track->volume / seconds;
    t.dry = track->dry;
    t.no_pause = track->no_pause;
    t.music = slot != kAmbient;
}

void SoundSchemes::fade_out(Slot slot, float seconds) {
    Track& t = tracks_[slot];
    if (t.file.empty()) {
        return;
    }
    t.target = 0;
    t.rate = t.full / seconds;
    fading_.push_back(std::move(t));
    t = Track{};
}

bool SoundSchemes::step(World& world, Track& t, float dt) {
    if (t.volume != t.target) {
        const float move = t.rate * dt;
        t.volume = t.volume < t.target ? std::min(t.volume + move, t.target) : std::max(t.volume - move, t.target);
        t.volume = std::clamp(t.volume, 0.0f, t.full);
    }
    if (t.volume < 0.01f && t.target < 0.01f) {
        if (t.sound) {
            world.stop_sound(t.sound);
            t.sound = 0;
        }
        return false;
    }
    if (t.sound && world.sound_playing(t.sound)) {
        world.set_sound_volume(t.sound, t.volume);
    } else {
        // Played on the player, heard everywhere, looping (flags 0x101).
        Sound s;
        s.path = t.file;
        s.source = world.player() ? world.player()->id() : kNoEntity;
        s.volume = t.volume;
        s.loop = true;
        s.dry = t.dry;
        s.no_pause = t.no_pause;
        s.music = t.music;
        t.sound = world.start_sound(std::move(s));
    }
    return true;
}

void SoundSchemes::update(World& world, double dt_seconds) {
    const auto dt = static_cast<float>(dt_seconds);
    // The mood (0x10228a80): alert through the heightened alert that
    // follows a chase, before all; else combat within 15 s of a fight or
    // while cops or hunters pursue the player; else calm. A change tells
    // events_world.
    constexpr double kCombatMusicTime = 15.0; // soundscheme_combat_music_time.
    const bool fighting = world.last_combat() && world.time() - *world.last_combat() < kCombatMusicTime;
    const Mood was = mood_;
    mood_ = world.cops().heightened()                                                   ? Mood::Alert
            : fighting || world.cops().pursuing() > 0 || world.cops().hunting() > 0 ? Mood::Combat
                                                                                    : Mood::Calm;
    if (mood_ != was) {
        const auto events = world.find_by_class("events_world");
        if (!events.empty()) {
            Entity* e = world.entity(events.front());
            const EntityId activator = world.player() ? world.player()->id() : kNoEntity;
            // The new mode's start, then the old one's end (0x10228e80).
            e->fire_output(world,
                           mood_ == Mood::Combat  ? "OnCombatMusicStart"
                           : mood_ == Mood::Alert ? "OnAlertMusicStart"
                                                  : "OnNormalMusicStart",
                           activator);
            e->fire_output(world,
                           was == Mood::Combat  ? "OnCombatMusicEnd"
                           : was == Mood::Alert ? "OnAlertMusicEnd"
                                                : "OnNormalMusicEnd",
                           activator);
        }
    }
    const auto within = [&](const std::optional<double>& at, double seconds) {
        return at && world.time() - *at < seconds;
    };
    if (mood_ == Mood::Calm) {
        hunted_ = within(world.last_search(), kSearchHeld);
    } else if (mood_ == Mood::Alert || world.cops().pursuing() > 0 || world.cops().hunting() > 0 ||
               within(world.last_seen_fighting(), kUnseen)) {
        hunted_ = false;
    } else if (within(world.last_combat(), 1.0)) {
        hunted_ = true; // They are still at it. (Once they give up, it stays till the mood goes.)
    }
    // It fades one music track up to its full volume and the other two down.
    // (*OpenBL's:* none while the map plays a fight's track of its own, as
    // hw_cemetery_1 does through its quest's last 50 seconds: two at once.)
    map_fight_ = map_fight_sound_ && world.sound_playing(map_fight_sound_);
    tracks_[kMusic].target = mood_ == Mood::Calm && !map_fight_ ? tracks_[kMusic].full : 0.0f;
    tracks_[kCombat].target = mood_ == Mood::Combat && !map_fight_ ? tracks_[kCombat].full : 0.0f;
    tracks_[kAlert].target = mood_ == Mood::Alert && !map_fight_ ? tracks_[kAlert].full : 0.0f;
    for (Track& t : tracks_) {
        if (!t.file.empty()) {
            step(world, t, dt);
        }
    }
    for (const Slot slot : {kCombat, kAlert}) {
        const Track &t = tracks_[slot], &calm = tracks_[kMusic];
        if (t.sound) {
            world.set_sound_partner(t.sound, calm.file.empty() || calm.file == t.file
                                                 ? std::nullopt
                                                 : std::optional(Sound::Partner{calm.file, calm.full, t.full}));
        }
    }
    std::erase_if(fading_, [&](Track& t) { return !step(world, t, dt); });
    std::erase_if(randoms_, [&](const Random& r) { return r.end <= world.time(); });
}

int SoundSchemes::room_dsp(const World& world) const {
    const Entity* e = room_scheme_ != kNoEntity ? world.entity(room_scheme_) : nullptr;
    return e && !e->removed() ? room_dsp_ : 0;
}

bool SoundSchemes::random_playing(EntityId scheme, std::size_t index) const {
    return std::ranges::any_of(randoms_, [&](const Random& r) { return r.scheme == scheme && r.index == index; });
}

void SoundSchemes::play_random(World& world, EntityId scheme, std::size_t index,
                               const formats::SchemeRandomSound& r, const formats::Vec3& scheme_origin,
                               std::mt19937& rng) {
    const Player* player = world.player();
    if (!player) {
        return;
    }
    auto uniform = [&](float a, float b) { return std::uniform_real_distribution<float>(std::min(a, b), std::max(a, b))(rng); };
    const float yaw = uniform(r.angle_min, r.angle_max) * std::numbers::pi_v<float> / 180.0f;
    const float distance = uniform(r.dist_min, r.dist_max);
    const formats::Vec3 at = player->position();
    Sound s;
    s.path = r.file;
    s.origin = {at[0] + std::cos(yaw) * distance, at[1] + std::sin(yaw) * distance,
                uniform(scheme_origin[2] - r.height_min, scheme_origin[2] + r.height_max)};
    s.volume = r.volume;
    s.soundlevel = soundlevel_for_radius(r.audible_radius);
    s.pitch = static_cast<float>(std::uniform_int_distribution<int>(std::min(r.pitch_min, r.pitch_max),
                                                                    std::max(r.pitch_min, r.pitch_max))(rng)) /
              100.0f;
    s.dry = r.dry;
    const SoundId id = world.start_sound(std::move(s));
    // It counts as playing for its file's length and a fifth of a second.
    const auto& sound = world.sounds().at(id);
    randoms_.push_back({scheme, index, (sound.end ? *sound.end : world.time()) + 0.2});
}

namespace {

double parameter_number(std::string_view parameter) {
    return std::strtod(std::string(parameter).c_str(), nullptr);
}

// ambient_soundscheme: names a scheme file ("scheme_file", with sound/ in
// front) that fades in when the map starts if "start_enabled", or on its
// FadeIn input (seconds, at least 0.5; 2 at the start), and out on FadeOut.
// Only one is ever enabled: the one that fades in last (CSoundSchemeManager,
// 0x10229270, has each of the others go off first, 0x1022b660), so a scheme
// faded in once and replaced can be faded in again.
// While enabled it thinks every 0.1 s: one of its random sounds in turn may
// play, if fewer than its RandomSoundCount (all schemes') are playing and
// that one is not, with a chance of Frequency in 1000.
class AmbientSoundScheme final : public Entity {
public:
    AmbientSoundScheme(EntityId id, formats::BspEntityPairs kv)
        : Entity(id, std::move(kv)), start_enabled_(number("start_enabled") != 0), rng_(id) {}

    void spawn(World& world) override {
        if (const vfs::GameFileSystem* files = world.files()) {
            if (const auto data = files->read(value("scheme_file"))) {
                const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
                scheme_ = formats::parse_sound_scheme(formats::parse_keyvalues(text));
            }
        }
    }
    void activate(World& world) override {
        if (start_enabled_) {
            fade_in(world, 2.0f);
        }
    }
    // Entering the map again: an enabled scheme fades in again, as the
    // original's does when the map is restored.
    void revisit(World& world, bool) override {
        if (enabled_) {
            enabled_ = false;
            fade_in(world, 2.0f);
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        if (iequals(name, "FadeIn")) {
            fade_in(world, static_cast<float>(parameter_number(parameter)));
        } else if (iequals(name, "FadeOut")) {
            if (enabled_) {
                world.sound_schemes().fade_out(world, std::max(0.5f, static_cast<float>(parameter_number(parameter))));
                enabled_ = false;
                set_next_think(std::nullopt);
            }
        } else {
            return false;
        }
        return true;
    }
    void think(World& world) override {
        SoundSchemes& schemes = world.sound_schemes();
        const auto& sounds = scheme_.random_sounds;
        if (!sounds.empty() && schemes.random_playing() < static_cast<std::size_t>(scheme_.random_sound_count)) {
            if (next_ >= sounds.size()) {
                next_ = 0;
            }
            if (!schemes.random_playing(id(), next_)) {
                const int roll = std::uniform_int_distribution<int>(1, 1000)(rng_); // soundscheme_randomness.
                if (sounds[next_].frequency > roll) {
                    schemes.play_random(world, id(), next_, sounds[next_], position(), rng_);
                }
            }
            ++next_;
        }
        set_next_think(world.time() + 0.1);
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "enabled", enabled_ ? "1" : "0");
    }
    // Loaded: enabled as it was saved (the one enabled at the start fades
    // out if a script had faded it out).
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        const bool enabled = formats::value_of(in, "enabled") == "1";
        if (enabled && !enabled_) {
            fade_in(world, 2.0f);
        } else if (!enabled && enabled_) {
            input(world, "FadeOut", "0.5", kNoEntity, kNoEntity);
        }
    }
    const formats::SoundScheme& scheme() const { return scheme_; }

private:
    void fade_in(World& world, float seconds) {
        if (enabled_) {
            return;
        }
        for (const EntityId id : world.find_by_class("ambient_soundscheme")) {
            if (auto* other = dynamic_cast<AmbientSoundScheme*>(world.entity(id))) {
                other->enabled_ = false;
                other->set_next_think(std::nullopt);
            }
        }
        world.sound_schemes().fade_in(world, scheme_, std::max(0.5f, seconds));
        const auto heard = std::ranges::count_if(scheme_.random_sounds,
                                                 [](const formats::SchemeRandomSound& r) { return r.frequency > 1; });
        world.sound_schemes().set_room_scheme(id(), scheme_.room_dsp, static_cast<int>(heard));
        enabled_ = true;
        set_next_think(world.time() + 0.1);
    }

    bool start_enabled_;
    bool enabled_ = false;
    formats::SoundScheme scheme_;
    std::size_t next_ = 0; // The random sound to try next.
    std::mt19937 rng_;
};

// ambient_generic: a sound placed in the map ("message", under sound/), as
// Half-Life's and Source's play it, with Bloodlines' additions. "health" is
// the volume (0..10), "radius" how far it is heard (spawnflag 1: everywhere),
// "pitch" its pitch (100 normal). Spawnflag 16 starts it silent; spawnflag 32
// marks it as played once, and then it never starts with the map; otherwise it
// is a looping sound that stays on until stopped, though the file only loops if it marks a loop or
// "flag_force_looping" is set. "fadein" and "fadeout" (seconds for the full
// range, in 0.2 s steps of a whole hundredth: vampire.dll's int(20 /
// seconds)) ramp it from "volstart" when it starts and to nothing when it
// stops. Played from "SourceEntityName" when that names an entity.
// PlaySound, StopSound, ToggleSound, Volume (0..10), FadeIn and FadeOut
// (seconds). Its "sound_event" makes NPCs a noise each time it starts
// (docs/AUDIO.md#ambient_generic).
class AmbientGeneric final : public Entity {
public:
    AmbientGeneric(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
        looping_ = number("flag_force_looping") != 0 || (spawnflags() & 32) == 0;
        // Only a looping one starts with the map (its Precache, 0x101ac930:
        // m_fActive is set without spawnflag 16 and with +0x4bd, looping);
        // a one-shot waits for its input, whatever spawnflag 16 says.
        active_ = looping_ && (spawnflags() & 16) == 0;
        volrun_ = std::clamp(static_cast<int>(number("health", 10)) * 10, 0, 100);
        volstart_ = std::clamp(static_cast<int>(number("volstart")), 0, 10) * 10;
        fadein_ = step_for(number("fadein"));
        fadeout_ = step_for(number("fadeout"));
    }

    void activate(World& world) override {
        if (const std::string_view name = value("SourceEntityName"); !name.empty()) {
            if (const auto found = world.find(name); !found.empty()) {
                source_ = found.front();
            }
        }
        if (active_) {
            active_ = false;
            toggle(world);
        }
    }
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) override {
        if (iequals(name, "PlaySound")) {
            if (!active_) {
                toggle(world);
            }
        } else if (iequals(name, "StopSound")) {
            if (active_) {
                toggle(world);
            }
        } else if (iequals(name, "ToggleSound")) {
            toggle(world);
        } else if (iequals(name, "Volume")) {
            volrun_ = std::clamp(static_cast<int>(parameter_number(parameter) * 10), 0, 100);
            volume_ = volrun_;
            fading_in_ = false;
            send_volume(world);
        } else if (iequals(name, "FadeIn")) {
            fadein_ = step_for(static_cast<float>(parameter_number(parameter)));
            volstart_ = 0;
            if (!active_) {
                toggle(world);
            }
        } else if (iequals(name, "FadeOut")) {
            fadeout_ = step_for(static_cast<float>(parameter_number(parameter)));
            if (active_) {
                toggle(world);
            }
        } else {
            return false;
        }
        return true;
    }
    // The ramp: a step every 0.2 s.
    void think(World& world) override {
        if (fading_in_) {
            volume_ = std::min(volume_ + fadein_, volrun_);
            fading_in_ = volume_ < volrun_;
        } else if (fading_out_) {
            volume_ = std::max(volume_ - fadeout_, 0);
            if (volume_ == 0) {
                fading_out_ = false;
                world.stop_sound(sound_);
                sound_ = 0;
            }
        }
        send_volume(world);
        if (fading_in_ || fading_out_) {
            set_next_think(world.time() + 0.2);
        }
    }
    void save_state(formats::KvNode& out) const override {
        Entity::save_state(out);
        formats::add_value(out, "active", active_ ? "1" : "0");
        formats::add_number(out, "volume", volrun_);
    }
    // Loaded: a looping sound that was on plays again.
    void load_state(World& world, const formats::KvNode& in) override {
        Entity::load_state(world, in);
        volrun_ = static_cast<int>(formats::number_of(in, "volume", volrun_));
        const bool active = formats::value_of(in, "active") == "1";
        world.stop_sound(sound_);
        sound_ = 0;
        active_ = false;
        if (active) {
            fadein_ = 0;
            toggle(world, false);
        }
    }

private:
    // A fight's music by its name ("Music/Creepy_Ambience_Combat.mp3").
    static bool fight_track(std::string_view message) {
        const std::string file = formats::normalize_game_path(message);
        return file.starts_with("music/") && file.find("combat") != std::string::npos;
    }
    // Volume units (0..100) per 0.2 s step for a fade over `seconds`.
    static int step_for(float seconds) {
        return seconds > 0.0f ? static_cast<int>(100.0f / seconds * 0.2f) : 0;
    }
    void send_volume(World& world) const {
        world.set_sound_volume(sound_, static_cast<float>(volume_) / 100.0f);
    }
    // As Source's ToggleSound: on, a looping sound becomes active; a
    // one-shot starts again from the beginning each time. (`noise`: false
    // for a loaded game's sound played again.)
    void toggle(World& world, bool noise = true) {
        if (active_) {
            if (fadeout_) {
                fading_out_ = true;
                fading_in_ = false;
                set_next_think(world.time() + 0.2);
            } else {
                world.stop_sound(sound_);
                sound_ = 0;
            }
            active_ = false;
            return;
        }
        active_ = looping_;
        world.stop_sound(sound_);
        fading_out_ = false;
        fading_in_ = fadein_ > 0;
        volume_ = fading_in_ ? volstart_ : volrun_;
        Sound s;
        s.path = std::string(value("message"));
        s.source = source_ != kNoEntity ? source_ : id();
        s.owner = id();
        s.volume = static_cast<float>(volume_) / 100.0f;
        s.soundlevel = (spawnflags() & 1) ? 0 : soundlevel_for_radius(number("radius", 1250));
        s.pitch = std::clamp(number("pitch", 100), 1.0f, 255.0f) / 100.0f;
        s.loop = number("flag_force_looping") != 0;
        s.dry = number("flag_no_sfx") != 0;
        const bool fight = (spawnflags() & 1) && fight_track(s.path);
        sound_ = s.path.empty() ? 0 : world.start_sound(std::move(s));
        if (fight && sound_) {
            world.sound_schemes().note_map_fight(sound_);
        }
        if (fading_in_) {
            set_next_think(world.time() + 0.2);
        }
        if (noise) {
            sound_event(world);
        }
    }
    // Its noise for NPCs as it starts (the start of vampire.dll's
    // ToggleSound, 0x101ad470, from 0x101ad789): sound_event's SOUND_ bits
    // (m_nSoundEvent, +0x4cc), owned by sound_event_owner (+0x4d4, found by
    // name each time until found, 0x101ad9a0); none without an owner but
    // for CARCASS (0x20) and DANGER_SNIPERONLY (0x800) ("%s has invalid
    // NPC sound event parameters"). Its level (+0x4d0) held within 1 and 3
    // is the volume, VolumeLevels' (180, 240, 1200 units); it lasts the
    // sound file's length, at least 1 s (the engine's GetSoundDuration);
    // CSoundEnt::InsertSound (0x101bac90) is told it is not occludable.
    // From where the sound plays (its source's centre).
    void sound_event(World& world) {
        const int bits = static_cast<int>(number("sound_event"));
        if (bits == 0 || !world.rules()) {
            return;
        }
        if (owner_ == kNoEntity || !world.entity(owner_) || world.entity(owner_)->removed()) {
            owner_ = kNoEntity;
            const std::string_view name = value("sound_event_owner");
            if (iequals(name, "!player")) {
                owner_ = world.player() ? world.player()->id() : kNoEntity;
            } else if (!name.empty()) {
                if (const auto found = world.find_by_name(name); !found.empty()) {
                    owner_ = found.front();
                }
            }
        }
        if (owner_ == kNoEntity && bits != 0x20 && bits != 0x800) {
            return;
        }
        const auto klass = noise_class_of_bits(bits);
        const auto& volumes = world.rules()->sound_volumes.volumes;
        const auto level = static_cast<std::size_t>(std::clamp(static_cast<int>(number("sound_event_level")), 1, 3));
        if (!klass || level >= volumes.size()) {
            return;
        }
        double seconds = 0;
        if (const auto file = world.sound_file(value("message"))) {
            seconds = file->seconds;
        }
        const Entity* from = world.entity(source_ != kNoEntity ? source_ : id());
        world.perception().insert_noise(world, *klass, from ? from->position() : position(), volumes[level],
                                        std::max(seconds, 1.0), false, owner_);
    }

    bool active_ = false;  // A looping sound is on.
    bool looping_ = true;
    int volrun_ = 100;     // Its volume, 0..100.
    int volstart_ = 0;     // Where a fade in starts.
    int volume_ = 0;       // Now.
    int fadein_ = 0, fadeout_ = 0; // Per step; 0: none.
    bool fading_in_ = false, fading_out_ = false;
    EntityId source_ = kNoEntity;
    EntityId owner_ = kNoEntity; // sound_event_owner, once found.
    SoundId sound_ = 0;
};

} // namespace

void add_sound_classes(EntityClasses& classes) {
    classes["ambient_generic"] = make<AmbientGeneric>();
    classes["ambient_soundscheme"] = make<AmbientSoundScheme>();
}

} // namespace openbl::sim
