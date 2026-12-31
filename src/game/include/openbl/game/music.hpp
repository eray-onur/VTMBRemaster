#pragma once

// OpenBL's Music on the Beat (docs/AUDIO.md#music-on-the-beat): a scheme's
// calm, combat and alert music played by the client, its changes on the beat
// of what plays, the calm music taken up where it was. What is wanted, the
// mood and the maps' outputs stay the world's (sim::SoundSchemes).

#include "openbl/audio/mixer.hpp"
#include "openbl/audio/spatial.hpp"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// A shipped track's pulse, as measured in its file: the first beat (seconds
// into it) and the beats a minute.
struct BeatGrid {
    std::string_view file; // Normalised, under sound/.
    float seconds;         // The file's length: another file by its name is another piece.
    float first;
    float bpm;

    double beat() const { return 60.0 / bpm; }
    // Four beats: every measured track counts in fours.
    double bar() const { return 4.0 * beat(); }
};
// The track's, if it has one that was measured; `seconds`: how long the clip is.
const BeatGrid* beat_grid(std::string_view file, double seconds);

// The part of a track to go round (seconds): from its first sound to a whole
// number of beats later where the file ends on one (within a sixteenth of a
// second), else without the silence an MP3 encoder adds at both ends (under
// 80 ms each; more than that is the track's own).
std::pair<double, double> music_loop(const formats::AudioClip& clip, const BeatGrid* grid);

class Music {
public:
    using Clip = std::shared_ptr<const formats::AudioClip>;
    enum Slot { kCalm, kCombat, kAlert };

    // A slot of the scheme now in force.
    struct Track {
        std::string file; // Normalised; empty: no music there (or its file is lost).
        Clip clip;        // Null while it is decoded.
        float level = 0;  // The volume it plays at, all told.
        float seconds = 2; // The scheme's fade.
        bool dry = false, no_pause = false;
    };
    // A voice's share for the room's bus (game::room_share).
    using RoomShare = std::function<float(bool dry, std::optional<audio::RoomRange>&)>;

    explicit Music(audio::Mixer& mixer) : mixer_(mixer) {}

    // Once a frame: `now` is the slot the mood asks for. `fade_out`: how long
    // a scheme that has gone takes to fade (seconds).
    void update(const std::array<Track, 3>& tracks, Slot now, float fade_out, float dt, const RoomShare& room = {});
    // OpenBL's Hunted Music (docs/AUDIO.md#hunted-music), 0..1: the calm
    // music back and without its highs, from the next update() on.
    void set_hunted(float share) { hunted_ = share; }
    // What that does to a calm track: its gain and its muffle.
    static float hunted_gain(float share) { return 1.0f - 0.42f * share; }
    static float hunted_muffle(float share) { return 0.85f * share; }
    // Stops it all and forgets where the calm tracks were (another map).
    void stop();

    // The file heard now (not one that waits or leaves), and where in it.
    std::string_view playing() const;
    float position() const;
    // Files heard, waiting for their beat or fading out.
    std::size_t voices() const { return voices_.size(); }

    // The longest a fight's music waits for the calm music's beat; slower
    // pulses are taken by their halves.
    static constexpr double kLongestWait = 0.52;

private:
    enum class State { Waiting, Playing, Leaving };
    struct Voice {
        State state = State::Playing;
        Slot slot = kCalm;
        std::string file;
        audio::Mixer::Sound sound = 0;
        const BeatGrid* grid = nullptr;
        float level = 0; // Moves to its track's.
        float fade = 0;  // 0..1, and its change a second.
        float rate = 0;
        float out = 0;     // Waiting: how long what plays then takes to leave.
        float seconds = 2; // Its scheme's fade.
        std::optional<audio::RoomRange> room;
    };
    Voice* find(State state);
    void leave(Voice& v, float seconds);
    void start(const Track& track, Slot slot, bool mood_changed);

    audio::Mixer& mixer_;
    std::vector<Voice> voices_;
    float hunted_ = 0;
    std::map<std::string, double, std::less<>> where_; // The calm tracks': seconds into each.
};

} // namespace openbl::game
