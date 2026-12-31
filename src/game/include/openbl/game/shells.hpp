#pragma once

// The shells and clips guns throw out (docs/formats/models.md#shells-and-clips),
// as the client's temporary entities have them: thrown by
// CTempEnts::EjectBrass (client.dll 0x1003ca30), moved by
// C_LocalTempEntity::Frame (0x1003ab80), heard by its PlaySound (0x1003cfe0),
// faded by its die check (0x1003aa00).
//
// They are no entities of the simulation: a fixed pool of plain values, whose
// memory is taken once. Nothing meets a shell and a shell meets nothing that
// moves about: no bullet, no other shell, no character.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/game/anim_events.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <string_view>
#include <vector>

namespace openbl::game {

class Shells {
public:
    // The original's 500 temp entities are for everything it throws, and it
    // throws nothing more while all are taken (TempEntAlloc, 0x1003cdd0).
    // *OpenBL's:* these are the shells' alone, and the oldest makes way.
    static constexpr std::size_t kCapacity = 256;
    static constexpr int kTypes = 6; // Ejection's.
    // Steps of a set length, so that a faster picture asks no more traces.
    // (The original moves them once a frame.)
    static constexpr double kStep = 1.0 / 60.0;
    static constexpr int kMostSteps = 6;      // At once: past them, time is let go.
    static constexpr float kFadeSpeed = 0.5f; // Over 2 s (TempEntAlloc, 0x1003a815).
    static constexpr std::size_t kMostSounds = 4; // Begun in one update (OpenBL's).
    static constexpr float kSilent = 0.03f;       // A bounce quieter than this makes no sound (OpenBL's).

    struct Hit {
        float fraction = 1.0f;
        formats::Vec3 normal{};
        bool inside = false; // It starts in something solid.
        bool moves = false;  // It met something that may go away (a prop, a door), not the world.
    };
    using Trace = std::function<Hit(const formats::Vec3& start, const formats::Vec3& end)>;
    struct Sound {
        int type = 0; // Ejection's: whose sounds (ejection_sounds).
        formats::Vec3 at{};
        float volume = 0;
    };
    // One to draw anew. `slot`: its place among those of its type, its own
    // until it is gone, so that a model once made is used again and again.
    struct Look {
        int type = 0;
        std::size_t slot = 0;
        bool gone = false;
        formats::Vec3 at{}, angles{}; // Pitch, yaw, roll.
        float alpha = 1.0f;
    };

    explicit Shells(std::uint32_t seed = 1);

    // Throws what `e` says (its count) from `at` along `forward` (a unit
    // vector) at `now`: at 150 to 200 units a second plus `carried`, a shell
    // scattered; turning up to 256 degrees a second about each axis, from
    // `angles` on.
    void eject(const Ejection& e, const formats::Vec3& at, const formats::Vec3& forward, const formats::Vec3& carried,
               const formats::Vec3& angles, double now);
    // One, moving at `velocity`.
    void add(int type, const formats::Vec3& at, const formats::Vec3& velocity, const formats::Vec3& angles,
             const formats::Vec3& spin, double now);
    // Moves them on to `now` under `gravity` (sv_gravity); those faded out
    // are gone.
    void update(double now, float gravity, const Trace& trace);
    // The sounds of the last update.
    const std::vector<Sound>& sounds() const { return sounds_; }
    // What looks otherwise than when last asked: those moving, fading, just
    // come to rest, and those gone (first, as another may have their slot).
    // Those at rest are left out: they cost nothing.
    const std::vector<Look>& changed();

    std::size_t size() const { return shells_.size(); }
    std::size_t resting() const;
    std::size_t traces() const { return traces_; } // Asked for by the last update.
    void clear();

private:
    struct Shell {
        std::uint8_t type = 0;
        bool resting = false, on_moving = false;
        bool drawn = false; // As it is now, by changed().
        std::uint16_t slot = 0;
        std::uint16_t rested = 0; // Steps since it was last looked at at rest.
        float alpha = 1.0f;
        double die = 0;
        formats::Vec3 at{}, was{}, velocity{}, angles{}, turned{}, spin{}; // `was`, `turned`: a step ago.
    };
    void step(double now, float gravity, const Trace& trace);
    bool move(Shell& s, float gravity, const Trace& trace);
    void hear(const Shell& s, float damp);
    void let_go(const Shell& s);

    std::vector<Shell> shells_; // In the order thrown; never more than kCapacity.
    std::array<std::vector<std::uint16_t>, kTypes> free_; // Each type's slots, the lowest last.
    std::vector<Look> gone_, looks_;
    std::vector<Sound> sounds_;
    double clock_ = -1.0; // As far as the steps have come.
    double now_ = 0;
    std::size_t traces_ = 0;
    std::mt19937 rng_;
};

// The shells and clips a view model's sequence for `activity` (its first)
// throws, and how long after it begins, played as authored.
struct TimedEjection {
    float after = 0; // Seconds.
    Ejection what;
};
std::vector<TimedEjection> sequence_ejections(const formats::MdlFile& mdl, std::string_view activity);

// A frame's angles (Source's MatrixAngles): pitch, yaw and roll, degrees.
formats::Vec3 frame_angles(const formats::Vec3& forward, const formats::Vec3& left, const formats::Vec3& up);

} // namespace openbl::game
