#pragma once

// Sounds on the server (docs/AUDIO.md): what a map has playing, which the
// client plays and positions around the listener, as the original's server
// emits sounds for its engine to mix. Entities start and stop them
// (ambient_generic, ambient_soundscheme); one-shots end after their file's
// length.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/sound_scheme.hpp"
#include "openbl/formats/surface_properties.hpp"
#include "openbl/sim/script_host.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace openbl::sim {

class World;
class Character;

using SoundId = std::uint64_t; // Unique across worlds; 0: none.

struct Sound {
    std::string path;            // Under sound/, as the data names it.
    EntityId source = kNoEntity; // Heard from this entity, wherever it is (else from `origin`).
    // The entity that plays it, when it is heard from another (an
    // ambient_generic's SourceEntityName): removed, it takes the sound with it.
    EntityId owner = kNoEntity;
    formats::Vec3 origin{};
    float height = 0; // Heard this far above its source's origin (an NPC's voice, from its eyes).
    float volume = 1.0f; // 0..1.
    int soundlevel = 0;  // dB; 0: heard everywhere, at full volume, from no direction.
    float pitch = 1.0f;  // Playback rate.
    // OpenBL's: only this much of the file, from and to (seconds into it),
    // eased in and out and brought to half of full scale.
    std::optional<std::pair<float, float>> part;
    bool loop = false;   // Loops all of it (files that mark a loop loop anyway).
    bool dry = false;      // No room effects.
    bool no_pause = false; // Goes on while the game is paused (music).
    // A scheme's combat or alert track: the calm one it takes over from (its
    // file and the scheme's volume for it) and its own full volume, for
    // OpenBL's Balanced Mix to set them against each other.
    struct Partner {
        std::string path;
        float volume = 0;
        float own_volume = 0;
        bool operator==(const Partner&) const = default;
    };
    std::optional<Partner> partner;
    // A scheme's music (not its ambient track), which OpenBL's Music on the
    // Beat plays itself (game::Music).
    bool music = false;
    double start = 0;      // The world's clock when it started.
    std::optional<double> end; // When a sound played once is over (from its file's length).
};

// OpenBL's: what is heard for a looping file the maps name and the game never
// shipped (docs/AUDIO.md#restored-sounds): the same recording under another
// name, or for two music tracks the nearest that shipped, at `gain`. Null for
// any other file. Only for a file that is not there: a mod may bring it.
struct StandIn {
    std::string_view lost;
    std::string_view file;
    float gain = 1.0f;
};
const StandIn* sound_stand_in(std::string_view path);

// A game sound (Source's sound scripts: the files scripts/game_sounds_manifest.txt
// precaches, scripts/game_sounds_surfaceproperties.txt in Bloodlines): a
// name ("Metal.Impact") for some wave files and how they play.
struct GameSound {
    std::vector<std::string> waves;  // "wave", and each of "rndwave"'s; one at random.
    float volume_lo = 1, volume_hi = 1; // "volume": a value, or two ends to pick between.
    int pitch_lo = 100, pitch_hi = 100; // "pitch": percent, the same.
    int soundlevel = 75;                // "soundlevel": dB, or SNDLVL_*.
};

// A sound level (dB) that falls to nothing `radius` units away: 20 log10(r /
// 36) + 40, truncated, as vampire.dll turns ambient_generic's "radius" and a
// scheme's AudibleRadius into one; 0 (heard everywhere) for r <= 0.
int soundlevel_for_radius(float radius);

// Plays an item's sound by its SoundData name ("attack", "attack_npc",
// "empty", "reload", "deploy", "pickup", ...: an activation's, else the
// magazine's, else the item's; one of its files at random) from `source`,
// at full volume, 75 dB (Source's ATTN_NORM). 0 if the item has none.
// `activation`: whose block's sounds come first; by default the one tagged
// Primary (formats::ItemDef::primary), what an NPC's weapon fires.
inline constexpr std::size_t kPrimaryActivation = static_cast<std::size_t>(-1);
SoundId play_item_sound(World& world, std::string_view item, std::string_view name, EntityId source,
                        std::size_t activation = kPrimaryActivation);
// The same heard from a point: a thrown weapon's own (WeaponSound with no
// owner plays from the weapon; an energy ball's "botch" where it bursts).
SoundId play_item_sound_at(World& world, std::string_view item, std::string_view name, const formats::Vec3& at,
                           std::size_t activation = kPrimaryActivation);

// What a weapon's blows sound like on what they hit: its
// "impact_snd_group" (fist, blade, metal, wood, bullet); fist if none.
std::string impact_group(const World& world, std::string_view item);
// How a hit went: UTIL_ImpactTrace's `kind` (0x101cfef0). A blow: Crit
// landed, Norm landed through a block, Soak blocked or soaked to nothing
// (MeleeHit, 0x102579f0); a shot: Norm it did damage, Soak none
// (RangedDamage, 0x10268330); the player's swing on a wall: Norm.
enum class ImpactOutcome { Soak, Norm, Crit };
// An item's projectile_impact_sound where its projectile hit: nothing if it has
// none, or if the same was begun there less than a twentieth of a second ago
// (OpenBL's: a volley's pellets, which arrive together and in the original
// each play it).
SoundId play_projectile_impact(World& world, std::string_view item, const formats::Vec3& at);

// A blow or a bullet striking a surface: one of its
// "<group>_<soak|norm|crit>_impact" files ("blade_crit_impact"), heard
// from `source` (else from `at`), volume 0.75 to 1, pitch 94 to 106, 75 dB
// (the client's 0x10038c40). A victim with Blood Shield up
// (impact_blood_shield) is heard as the shield's hit_1 to 3 instead.
// 0 if the surface has none.
SoundId play_impact_sound(World& world, const formats::SurfaceProperty& surface, std::string_view group,
                          ImpactOutcome outcome, EntityId source, const formats::Vec3& at,
                          bool blood_shield = false);
// The material letter an impact shows (UTIL_ImpactTrace's and DecalTrace's,
// 0x100a6c50) for a hit on `material` (a surface's gamematerial): soaked,
// flesh (F) shows flesh_soak (K), or on a `victim` with Fortitude's soak up
// fortitude_soak (R), with Blood Shield up bloodshield_soak (Z); and A shows
// B. Flesh otherwise shows special_dmg_soak (Q), soaked or not, on a victim
// whose damage something carried has just softened (Character::kSpecialHit).
char impact_material(char material, ImpactOutcome outcome, const Character* victim);
// IsFortitudeSoak (0x103300c0): a Kindred with Fortitude active, anyone
// else with Shield of Faith active (whether it soaked anything or not).
bool impact_fortitude_soak(const Character& c);
// IsBloodShield (0x10330220): its HealthBuffer (Blood Shield's) not spent,
// or its MiscFlag Forced_BloodShield set (the Blood Guardian's, for good).
bool impact_blood_shield(const Character& c);
// Whether its body shows the shield (render fx 0x24): so shielded, or with
// Fx_Bloodshield in force from anything else (a template's ClanEffect).
bool blood_shield_look(const Character& c);
// The particle effect a hit plays where it strikes material `material` (a
// letter, impact_material's) with `item`: particleimpacttable.txt's (the
// client's GetImpactParticle). Empty if the table has none for it.
// (docs/scripting/damage.md#impact-effects.)
std::string impact_particle(const World& world, char material, std::string_view item);
// The same for a hit landed on `surface` (a model's $surfaceprop) by name.
std::string impact_particle(const World& world, std::string_view surface, std::string_view item);

// An NPC's voice folder (the Character scheme, sound/character/...): its
// "soundgroup", else its stat template's SoundGroup, under its gender's
// folder (male, female), or monster, animal or the other gender's where
// that group is; with no group, its gender's folder. Gender: the
// template's, or for "Male, Female" the model's (OpenBL: a woman's model
// names her: "female", prostitute, stripper, "_girl").
std::string character_sound_folder(const World& world, EntityId npc);
// Whether an NPC is a woman: its template's Gender, or for "Male, Female"
// its model's (as character_sound_folder reckons it).
bool npc_female(const World& world, EntityId npc);
// An NPC's footstep (vampire.dll 0x1026d460, on its model's animation
// events 2050 and 2051, heavy 2052 and 2053): the stepleft or stepright of
// the surface under it, one at random, at its template's
// NormalFootfallVol and heard NormalFootfallDist away (HeavyFootfall*;
// footstep_npc_use_templates 1), else footstep_normal_vol 0.5 over
// footstep_normal_dist 256 (heavy: 0.85 over 512). `event` is the
// animation event's number. Andrei's normal ones are his own
// (docs/scripting/andrei.md#sounds-and-splashes), and so are a runner's
// (docs/scripting/andrei_blood.md#sounds): for 2050 one of its
// foot_steps_3 and _4, for 2051 of _1 and _2, then one of Breath1 to 4, on
// its body channel, volume 1, 75 dB (attenuation 0.8): the breath stops
// the step at once, as the original's engine has it. The first Tzimisce
// creation's too (docs/scripting/tzimisce.md#its-voice-and-steps): the
// screen shakes, and one of its six spi_footstep_indiv on its body channel.
// The Gargoyle and Zygaena shake it as well, each with stomps of his own
// (docs/scripting/gargoyle.md#his-fight, zygaena.md#his-blows).
SoundId play_npc_footstep(World& world, EntityId npc, int event);
// The original's body channel (CHAN_BODY): an entity's sounds on it cut
// each other short (World::play_on_channel).
inline constexpr int kBodyChannel = 4;
// A runner's grunt as it attacks (TASK_MELEE_ATTACK1 and 2's start,
// 0x103c35d0, to 0x103c3ff0): one of Exert_Heavy_1 to 3 on its body
// channel, volume 1, 75 dB.
SoundId play_runner_exert(World& world, EntityId npc);
// Its sound `name` (sndscheme_char.txt: "pain", "death", "riled", ...),
// as CVSoundScheme::Play (0x101f5950) plays it: one of variants 1 to the
// sound's MaxRange, on its voice channel (a new line cuts the last; the
// sound before it gone), volume 1, 66 dB (attenuation 1.25), or
// `soundlevel` if given.
inline constexpr int kVoiceSoundLevel = 66;
SoundId play_character_sound(World& world, EntityId npc, std::string_view name, int soundlevel = kVoiceSoundLevel);
// One of sentence group `group`'s sounds at random (scripts/sentences.txt:
// SPI_DIES for SPI_DIES0, SPI_DIES1), as SENTENCEG_PlayRndSz plays it
// (vampire.dll 0x101aeb60): on the NPC's voice channel; 0 if the group has none.
SoundId play_sentence(World& world, EntityId npc, std::string_view group, float volume, int soundlevel);

// The sound scheme manager (vampire.dll's CSoundSchemeManager): one per map.
// It keeps four looping tracks, the ambient loop and the music, combat and
// alert music, all playing at once; the mood fades one music track up and
// the others down. A scheme fading in hands it its tracks: a track already
// playing the same file is kept (its volume retargeted), another fades out
// as the new one fades in. It also keeps the random sounds the schemes play.
class SoundSchemes {
public:
    enum Slot { kAmbient, kMusic, kCombat, kAlert };
    // Calm: the music; combat: the player fought within
    // soundscheme_combat_music_time (15 s) or while cops or hunters pursue
    // the player; alert, before either: the heightened alert after a chase.
    enum class Mood { Calm = 1, Combat = 2, Alert = 3 };

    struct Track {
        std::string file;
        float volume = 0; // Now.
        float target = 0; // Fading towards.
        float full = 0;   // The scheme's volume for it.
        float rate = 0;   // Volume per second, `full` over the fade time.
        bool dry = false, no_pause = false;
        bool music = false; // Any slot but the ambient one's.
        SoundId sound = 0;
    };

    // A scheme fades in over `seconds`: its tracks take the slots.
    void fade_in(World& world, const formats::SoundScheme& scheme, float seconds);
    // Every track fades out over `seconds` (a scheme fading out).
    void fade_out(World& world, float seconds);
    // Moves the mood, fades and sounds on by `dt` seconds.
    void update(World& world, double dt);

    Mood mood() const { return mood_; }
    // OpenBL's, for the client's Hunted Music (docs/AUDIO.md#hunted-music):
    // someone looks for the player and nobody sees them. In a calm mood, an
    // NPC in search of them (World::note_search), up to kSearchHeld after;
    // in a combat one, once everyone after them has not seen them for
    // kUnseen, until someone does or the mood is over; never while cops or
    // hunters pursue them. The mood itself and its outputs know nothing of it.
    bool hunted() const { return hunted_; }
    // *OpenBL's:* the map plays a fight's track of its own everywhere
    // (ambient_generic): the scheme's music is silent until it is over.
    bool map_fight() const { return map_fight_; }
    void note_map_fight(SoundId sound) { map_fight_sound_ = sound; }
    static constexpr double kSearchHeld = 4.0, kUnseen = 8.0;
    const std::array<Track, 4>& tracks() const { return tracks_; }
    const std::vector<Track>& fading() const { return fading_; }

    // Random sounds: how many are playing (all schemes'), and whether a
    // scheme's sound `index` is.
    std::size_t random_playing() const { return randoms_.size(); }
    bool random_playing(EntityId scheme, std::size_t index) const;
    // Plays a scheme's random sound somewhere around the player: a world
    // yaw and a distance across the ground from them, at a height around
    // the scheme entity's.
    void play_random(World& world, EntityId scheme, std::size_t index, const formats::SchemeRandomSound& sound,
                     const formats::Vec3& scheme_origin, std::mt19937& rng);
    // The ambient_soundscheme that last faded in (vampire.dll 0x1022b590
    // hands it to the player, +0x1e04) and its RoomDSP: the room the player
    // is in when no trigger_environmental_audio says otherwise. Only the
    // unused test2.txt has one (111). And how many random sounds it has that
    // are ever heard, for OpenBL's Small Sounds (a Frequency of 0 or 1 never
    // beats the roll).
    void set_room_scheme(EntityId scheme, int room_dsp, int random_sounds) {
        room_scheme_ = scheme;
        room_dsp_ = room_dsp;
        random_sounds_ = random_sounds;
    }
    int random_sounds() const { return random_sounds_; }
    int room_dsp(const World& world) const;

private:
    void set_track(World& world, Slot slot, const std::optional<formats::SchemeTrack>& track, float seconds);
    void fade_out(Slot slot, float seconds);
    // Fades a track on by dt and plays it at its volume; false once it is
    // silent and stopped.
    bool step(World& world, Track& track, float dt);

    std::array<Track, 4> tracks_{};
    std::vector<Track> fading_; // Tracks a new scheme replaced, fading out.
    struct Random {
        EntityId scheme;
        std::size_t index;
        double end;
    };
    std::vector<Random> randoms_;
    Mood mood_ = Mood::Calm;
    bool hunted_ = false;
    bool map_fight_ = false;
    SoundId map_fight_sound_ = 0;
    EntityId room_scheme_ = kNoEntity;
    int room_dsp_ = 0;
    int random_sounds_ = 0;
};

} // namespace openbl::sim
