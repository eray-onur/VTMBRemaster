#pragma once

// OpenBL's room reverb (docs/AUDIO.md#room-reverb): the sound a room of a
// given size gives back, for the rooms the maps name no dsp_room preset for.
// A feedback delay network: eight delay lines whose lengths follow the
// room's mean free path, mixed into each other each turn, each losing what
// makes the whole die away by 60 dB in the room's time, its lows and highs
// each in their own. Before them the first echoes, one off each near wall.

#include <array>
#include <cstddef>
#include <vector>

namespace openbl::audio {

// One wall's echo: how long after the sound, and what of it on each side.
struct FirstEcho {
    float seconds = 0.0f;
    float left = 0.0f, right = 0.0f;

    bool operator==(const FirstEcho&) const = default;
};

struct RoomAcoustics {
    static constexpr std::size_t kEchoes = 6;

    float size = 4.0f;       // The mean distance to its walls, metres.
    float seconds = 0.6f;    // How long a sound takes to die away by 60 dB.
    float damping = 4000.0f; // Hz: a low-pass over all of it, what the first bounce keeps.
    float level = 0.0f;      // The reverb's level beside the sound that feeds it; 0: none.
    // The times of the lows (under 250 Hz) and the highs (over 2.5 kHz) to that.
    float low = 1.0f, high = 1.0f;
    std::array<FirstEcho, kEchoes> echoes{};
    float tail = 1.0f; // What the echoes leave the rest, of the level.

    bool operator==(const RoomAcoustics&) const = default;
};

class RoomReverb {
public:
    RoomReverb();
    // The room from now on. Its time, highs and level ease there over about
    // a third of a second. A size a quarter or more off starts a second set
    // of lines with the new one, the first left to ring out.
    void set_room(const RoomAcoustics& room) { target_ = room; }
    // Adds the reverb of `in` (stereo pairs) to `out`.
    void process(const float* in, float* out, int frames);
    // Nothing sounding and nothing to come.
    bool silent() const { return target_.level <= 0.0f && now_.level < 1e-4f; }

private:
    static constexpr std::size_t kLines = 8;
    struct Tank {
        std::array<std::vector<float>, kLines> lines;
        std::array<std::size_t, kLines> length{};
        std::array<std::size_t, kLines> at{};
        std::array<float, kLines> gain{}, gain_to{}; // At a buffer's start and its end.
        // Each turn's loss: `gain` over all, and by how much more or less
        // the lows (`bass`) and the highs (`treble`) go: two shelves.
        std::array<float, kLines> bass{}, treble{};
        std::array<float, kLines> low{}, mid{}; // Their low-passes.
        float size = 0.0f;
        float feed = 0.0f;   // What of the sound goes in: eased to 1 for the current one, 0 for the other.
        float heard = 0.0f;  // What of it comes out: faded to 0 before it is made anew.
        float scale = 1.0f, scale_to = 1.0f; // Keeps a steady sound's reverb as loud whatever the time.
        void make(float size);
        void set_time(float seconds, float low, float high); // What the gains go to over the next buffer.
        void settle();                // They are there already.
        void clear();
    };
    struct Diffuser {
        std::vector<float> line;
        std::size_t at = 0;
        float next(float x);
    };
    RoomAcoustics target_, now_;
    std::array<Tank, 2> tanks_;
    int current_ = 0;
    std::array<std::array<Diffuser, 3>, 2> diffusers_;
    std::array<std::vector<float>, 2> early_; // The way to the walls and back.
    std::size_t early_at_ = 0, early_delay_ = 1;
    struct Tap {
        std::size_t delay = 1;
        float left = 0.0f, right = 0.0f;
    };
    std::array<Tap, RoomAcoustics::kEchoes> taps_{}; // As last heard.
    std::array<float, 2> dull_{}, dull2_{};          // `damping`'s low-passes: the tail's and the echoes'.
};

} // namespace openbl::audio
