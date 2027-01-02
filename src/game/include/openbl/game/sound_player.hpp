#pragma once

// The client's half of sound (docs/AUDIO.md): plays what the world has
// playing (sim::World::sounds) on the mixer, each sound at its distance and
// direction from the listener as the original's engine hears it.

#include "openbl/audio/mixer.hpp"
#include "openbl/audio/spatial.hpp"
#include "openbl/game/music.hpp"
#include "openbl/game/room_probe.hpp"
#include "openbl/game/sound_ways.hpp"
#include "openbl/game/storm_sounds.hpp"
#include "openbl/game/voice_levels.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <atomic>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <vector>
#include <string>
#include <string_view>

namespace openbl::game {

// Where sounds are heard from: the view (the camera's eye in third person).
struct Listener {
    formats::Vec3 position{};
    formats::Vec3 right{0, -1, 0};  // Unit; Source's +y is left.
    formats::Vec3 forward{1, 0, 0}; // Unit, along the view (its pitch too).
};

// engine.dll's automatic spatial pass (0x2011afc0; docs/AUDIO.md#room-effects):
// one trace a sound update, 1200 units from the listener, three a side (to
// the side, and half of that a little ahead and behind); once the six are
// in, each side's mean distance (held to 600) sets dsp_spatial's delay on
// that side, about a twelfth of a millisecond a unit, when the right side's
// moved by a tenth or more, two sides within a quarter of their mean of each
// other pushed that far apart; then nothing for a quarter of a second.
class SpatialPass {
public:
    // The values for each side's delay (Mixer::set_spatial), when they change.
    struct Change {
        int channel;
        float value;
    };
    std::vector<Change> update(const sim::World& world, const Listener& listener, double now);

private:
    int dir_ = 0, sub_ = 0;
    std::array<int, 6> distance_{};
    std::array<float, 2> mean_{};
    double last_ = 0.0;
};

// The gains a sound plays at: its volume, its fall-off with distance
// (audio::distance_gain) and its pan, twice Source's two-speaker levels so
// that a sound in front plays at its full volume. The player's own sounds
// (music on the player) are in front at full volume, as Source treats the
// view entity's.
// `aside`: how far another way in turns the direction it is heard from
// (HeardPast::aside).
audio::Stereo sound_gains(const sim::World& world, const sim::Sound& sound, const Listener& listener,
                          const formats::Vec3& aside = {});

// How far ahead of the listener a sound is (audio::Mixer::Voice::front):
// the listener's forward . the unit direction to it, as the original's
// SpatializeChannel takes it for its four speakers; 1 (ahead) for the
// player's own sounds, sounds heard everywhere and sounds at the listener.
float sound_front(const sim::World& world, const sim::Sound& sound, const Listener& listener,
                  const formats::Vec3& aside = {});

// Occlusion (engine.dll 0x2011a6a8..0x2011aec1, docs/AUDIO.md#occlusion):
// the gain a sound behind walls aims for. A trace from the listener to the
// sound through the world's solid and moveable brushes and props (mask
// 0x4091; not characters); clear, 1. Blocked, four more to points offset
// around the sound across the line of sight by 138 units (the channel's
// radius, which the engine computes from a level read as 0: (0 - 60) x 216
// / 80 + 24), and each blocked trace past the first takes off
// snd_obscured_gain_dB, -2.7 dB. Sounds on the player and those heard
// everywhere are never obscured.
float obscured_target(const sim::World& world, const sim::Sound& sound, const Listener& listener);
// How many of those traces are blocked: 0 when the straight one is clear,
// else 1 and the offset ones blocked (up to 5); and the gain for that many.
int obscured_traces(const sim::World& world, const sim::Sound& sound, const Listener& listener);
float obscured_gain(int traces);
// OpenBL's: how muffled a sound behind walls is (audio::Mixer::Voice::muffle),
// the share of the five traces blocked: a fifth for one heard round a
// corner, which the original does not lower at all (docs/AUDIO.md#occlusion).
inline float obscured_muffle(int traces) { return static_cast<float>(traces) / 5.0f; }

// OpenBL's: how a sound with `traces` of its lines blocked is heard, through
// the wall and by the way round it (SoundWays::way; none: through the wall
// alone, as above): docs/AUDIO.md#round-walls. Never quieter nor duller than
// through the wall alone, never louder than in the open.
struct HeardPast {
    float gain = 1, muffle = 0;
    float share = 0;         // Of the way round, in where it is heard from, 0..1.
    formats::Vec3 aside{};   // Added to the unit direction to it.
    float farther = 0;       // Units, added to how far away it sounds.
};
HeardPast heard_past(const sim::World& world, const sim::Sound& sound, const Listener& listener, int traces,
                     const std::optional<SoundWays::Way>& way);

// The share of a sound painted into dsp_room's bus (SND_GetDspMix,
// audio::room_share): 0 for a dry one; else along the range it latched when
// first placed (`latched`, set from `mix` the first time) by its distance
// from the listener, 12 units for the player's own.
float room_share(const sim::World& world, const sim::Sound& sound, const Listener& listener,
                 std::optional<audio::RoomRange>& latched, const audio::Mixer::RoomMix& mix);

// OpenBL's: how much the way to a sound `distance` units off muffles it
// (Voice::muffle's scale; docs/AUDIO.md#distance): none within 256 units,
// about 11 kHz's worth at 1,000, 0.7 at most.
float distance_muffle(float distance);
// OpenBL's: the share of a sound the room reverb is fed: more of a far one,
// whose own way to the listener is weaker beside the room's. None for one
// heard everywhere (music), marked dry, or music marked NoPause.
float echo_share(const sim::World& world, const sim::Sound& sound, const Listener& listener);

// OpenBL's: the pitch a sound's own movement gives it (docs/AUDIO.md#distance).
// The listener's movement gives none: the camera's cuts and turns are no
// travel through the air.
class Doppler {
public:
    // Units a second: 343 m/s.
    static constexpr float kSound = 13504.0f;
    // A step of `dt` seconds with the sound at `at`: its pitch.
    float update(const formats::Vec3& at, const formats::Vec3& listener, float dt);

private:
    bool known_ = false;
    formats::Vec3 last_{};
    float since_ = 0, target_ = 0, now_ = 0; // Speeds toward the listener, of sound's.
};

// OpenBL's: how much a fight's track is turned down (dB, 0 or less) so that
// it comes in no more than 4 LU louder than the calm one it takes over from
// (Balanced Mix; docs/AUDIO.md#balanced-mix), each file's loudness (LUFS)
// taken at its scheme's volume. 4 dB at most: where the scheme means the
// fight to be far louder, it still is.
float fight_track_cut(float calm_lufs, float calm_volume, float lufs, float volume);

// OpenBL's: a shipped sound that grates is turned down and dulled (Balanced
// Mix; docs/AUDIO.md#balanced-mix): the broken fluorescent tube's, a hard
// buzz at 1.2 kHz that cuts in and out. Any other file: as it is.
struct Softened {
    float gain = 1, muffle = 0;
};
Softened softened(std::string_view path);

// OpenBL's: how the world sounds to a player `rate` times as fast as it is
// (sim::celerity_rate; docs/AUDIO.md#slowed-sounds): lower, not by all of it
// (at level 5, 0.4, no word would be made out), and duller.
struct Slowed {
    float pitch = 1, muffle = 0;
};
Slowed slowed(float rate);

// Hunted Music's rumble under a calm track this loud as it plays (none: as
// under a quiet one): 6 LU under it, so that with the dulled track the two
// together are a little fainter than the track alone was.
float rumble_gain(std::optional<float> calm_lufs);
// A steady clip that can go round: its last `seconds` crossed into its first,
// by which it is shorter.
formats::AudioClip seamless(const formats::AudioClip& clip, double seconds);

class SoundPlayer {
public:
    SoundPlayer(audio::Mixer& mixer, const vfs::GameFileSystem& files) : mixer_(mixer), files_(files) {}
    ~SoundPlayer();
    SoundPlayer(const SoundPlayer&) = delete;
    SoundPlayer& operator=(const SoundPlayer&) = delete;

    // Once a frame: starts the world's new sounds (once their files are
    // decoded, which happens off this thread), stops those it no longer has
    // and sets each one's gains and pitch. `paused`: the game is stopped (a
    // menu); its sounds hold, except music marked NoPause. No world: nothing
    // plays.
    void update(const sim::World* world, const Listener& listener, bool paused, float dt = 0.0f);
    void stop_all();
    // OpenBL's options: the room's reverb (Room Reverb), a sound's distance
    // and movement, and its way round walls (Distance Effects), the characters' voices brought to one
    // level (Even Voice Levels; also for the conversation's own voice).
    void set_room_reverb(bool on) { room_reverb_ = on; }
    void set_distance_effects(bool on) { distance_effects_ = on; }
    void set_even_voices(bool on);
    // Rain from where it lands, and thunder (Storm Sounds; docs/AUDIO.md#storm-sounds).
    void set_storm_sounds(bool on) { storm_sounds_ = on; }
    // A fight's music nearer the calm music's level, and what grates turned
    // down (Balanced Mix, with
    // audio::Mixer::set_limiter).
    void set_balanced_music(bool on) { balanced_music_ = on; }
    // Lost files heard as sim::sound_stand_in has them (Restored Sounds).
    void set_restored_sounds(bool on);
    // The schemes' music played by game::Music, its changes on the beat
    // (Music on the Beat; docs/AUDIO.md#music-on-the-beat).
    void set_music_on_beat(bool on) { music_on_beat_ = on; }
    const Music& music() const { return music_; }
    // The music while someone looks for the player and nobody sees them
    // (sim::SoundSchemes::hunted; docs/AUDIO.md#hunted-music): the calm track
    // dull and further off, over a low rumble, and with Music on the Beat it
    // takes a fight's place once all have lost them.
    void set_hunted_music(bool on) { hunted_music_ = on; }
    // How much faster than the world the player is by Celerity, eased: its
    // sounds are slowed with it (slowed()), not the player's own, the music
    // or a window's.
    float slowed_by() const { return slowed_by_; }
    // How much of that is heard now, 0..1.
    float hunted() const { return hunted_; }
    // The storm as last heard.
    const StormSounds::State& storm() const { return storm_state_; }
    // A character's line at `path` as Even Voice Levels has it (as it is,
    // with that off). Safe from any thread.
    formats::AudioClip evened(formats::AudioClip clip, const std::string& path);
    // The room last measured.
    const audio::RoomAcoustics& room() const { return room_; }
    // How sound `id` is heard past the walls as last traced: how far it turns
    // it aside, and how much farther it sounds.
    std::optional<HeardPast> past(sim::SoundId id) const;
    // Sounds playing now.
    std::size_t playing() const { return playing_.size() + music_.voices(); }
    // How far into the world's sound `id` its file has played (seconds);
    // nullopt while it has not started (decoding, no file) or once over.
    std::optional<float> position(sim::SoundId id) const;

private:
    using Clip = std::shared_ptr<const formats::AudioClip>;
    // The decoded file, empty while it is decoding or if it cannot be.
    Clip clip(const std::string& path, bool& pending);
    // Part of it (sim::Sound::part).
    Clip clip(const sim::Sound& sound, bool& pending);

    // What is heard for a file that is not there (null: it is, or nothing).
    const sim::StandIn* stand_in(const std::string& path) const;
    // How loud a track is (LUFS), its stand-in's gain with it; nullopt until
    // it has been measured, off this thread, or if it cannot be.
    std::optional<float> track_loudness(const std::string& path);

    // A fight's track against the calm one (Balanced Mix): its gain, 1 until
    // both have been measured.
    float fight_balance(const std::string& calm, float calm_volume, const std::string& path, float volume);
    // The schemes' music, a step of `dt` on.
    void update_music(const sim::World& world, const Listener& listener, float dt);

    // The hunt's share and its rumble, a step of `dt` on.
    void update_hunted(const sim::World& world, float dt);

    // How a blocked sound is heard, by the way round with Distance Effects on.
    HeardPast heard_now(const sim::World& world, const sim::Sound& sound, const Listener& listener);

    // The storm's sounds, a step of `dt` on.
    void update_storm(const sim::World& world, const Listener& listener, float dt);
    void stop_storm();

    audio::Mixer& mixer_;
    const vfs::GameFileSystem& files_;
    const sim::World* world_ = nullptr;
    struct Playing {
        audio::Mixer::Sound handle = 0; // 0: not started (decoding, or no file).
        bool failed = false;
        // Its obscured gain, easing toward the last target (0x2011a460:
        // a quarter of a second); not traced yet (or not heard since).
        float obscured = 1.0f, obscured_target = 1.0f;
        float muffle = 0.0f, muffle_target = 0.0f; // OpenBL's (obscured_muffle), eased as the gain.
        formats::Vec3 aside{}, aside_target{};     // The way round the wall's (heard_past), likewise.
        float farther = 0.0f, farther_target = 0.0f;
        bool traced = false;
        // The room range it latched when first placed (audio::room_range).
        std::optional<audio::RoomRange> room;
        Doppler doppler;
        const sim::StandIn* lost = nullptr; // What it is heard as.
        Softened soft;                      // As Balanced Mix has it.
        float balance = 1.0f;               // Balanced Mix's gain, eased.
    };
    double clock_ = 0.0; // Seconds of updates.
    bool room_reverb_ = true, distance_effects_ = true;
    std::atomic<bool> even_voices_{false};
    std::future<std::unique_ptr<SoundWays>> ways_coming_; // Made off this thread.
    std::unique_ptr<SoundWays> ways_;                     // world_'s.
    formats::Vec3 flooded_at_{};
    double flooded_ = -1.0; // By clock_; under 0: not yet.
    RoomProbe probe_;
    audio::RoomAcoustics room_;
    VoiceLevels levels_{files_}; // Outlives clips_, whose threads ask it.
    sim::SoundId trace_turn_ = 0; // The last sound traced in its turn.
    SpatialPass spatial_;
    std::map<sim::SoundId, Playing> playing_;
    std::map<std::string, std::shared_future<Clip>> clips_; // By normalised path.
    std::uint64_t files_turn_ = 0;                          // vfs::GameFileSystem::changed_since.
    std::map<std::pair<std::string, std::pair<float, float>>, Clip> parts_;
    std::map<std::string, std::shared_future<std::optional<float>>> loudness_; // The tracks', by path.
    bool balanced_music_ = false;
    bool music_on_beat_ = false;
    Music music_{mixer_};
    std::array<Music::Track, 3> music_tracks_; // Their clips are kept while the scheme lasts.
    bool hunted_music_ = false;
    float slowed_by_ = 1;
    float hunted_ = 0;
    Clip rumble_clip_; // Made to go round.
    audio::Mixer::Sound rumble_ = 0;
    bool restored_sounds_ = false;
    bool storm_sounds_ = false;
    StormSounds storm_;
    StormSounds::State storm_state_;
    std::array<audio::Mixer::Sound, 5> rain_{}; // Four sides, roof.
    // Claps waiting for their files, and those playing.
    std::vector<StormSounds::Clap> claps_;
    std::vector<audio::Mixer::Sound> thunder_;
    float own_rain_ = 0; // How far these have taken over from the map's own loop, 0..1.
};

} // namespace openbl::game
