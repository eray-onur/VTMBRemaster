#pragma once

// Wet footprints and splashes (OpenBL's; docs/RENDERING.md#wet-footsteps):
// feet that step on rain-wet ground, in a puddle or in water come away wet,
// and leave prints on dry, hard ground for some steps, each fainter than
// the last, drying away; stepping in puddles and shallow water throws a
// ring and some drops. Seen (and in puddles, heard) only: nothing in the
// game reads it.

#include "openbl/formats/bsp.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <vector>

namespace openbl::game {

// How much of the ground at (x, y) is under a puddle when it is `wet`
// (0..1) wet: shaders/wet_reflections.hlsl's puddle_at, so that feet splash
// where puddles are drawn. The two must stay the same.
float puddle_at(float x, float y, float wet);

class WetFootsteps {
public:
    static constexpr float kSoakKept = 0.86f;    // Of the wet on a foot, what a step on dry ground leaves on it.
    static constexpr float kSoakLeast = 0.12f;   // Less than this leaves no print: about 14 steps.
    static constexpr float kSoakSeconds = 60.0f; // Feet dry on their own in this long.
    static constexpr float kPrintSeconds = 25.0f;
    static constexpr float kRingSeconds = 0.8f;
    static constexpr float kFootSide = 4.0f;     // A foot from the walker's middle line,
    static constexpr float kFootHalfLength = 5.5f;
    static constexpr float kFootHalfWidth = 2.1f;
    static constexpr std::size_t kMaxPrints = 256, kMaxRings = 24, kMaxDrops = 240;

    // What is under a point at a walker's feet.
    struct Ground {
        formats::Vec3 point{};
        formats::Vec3 normal{0, 0, 1};
        float wet = 0;            // How wet the rain has it here, 0..1 (0: dry, or sheltered).
        float puddle = 0;         // How much a puddle covers it, 0..1.
        bool water = false;       // Water's surface.
        bool takes_prints = true; // Hard, and it does not move.
    };
    struct World {
        // Nothing: no ground there, or not known.
        std::function<std::optional<Ground>(const formats::Vec3& at)> ground;
        std::function<float(const formats::Vec3& at)> light; // 0..1, as shown.
    };
    enum class Landed { Nothing, Dry, Wet, Puddle, Water };

    struct Print {
        formats::Vec3 point{}, normal{0, 0, 1};
        formats::Vec3 forward{}; // Along the ground, a unit long.
        bool left = false;
        float strength = 0; // 0..1, as it was left.
        float age = 0;
        float shown() const; // 0..1 now.
    };
    struct Ring {
        formats::Vec3 point{};
        float strength = 0, light = 0, age = 0;
        bool puddle = false; // Else on water.
    };
    struct Drop {
        formats::Vec3 position{}, velocity{};
        float floor = 0, light = 0, size = 0, age = 0;
    };

    // Walker `id` sets a foot down: its middle at `feet`, going (or facing)
    // `yaw` degrees, `force` 0..1 (creeping to running).
    Landed step(std::uint32_t id, const formats::Vec3& feet, float yaw, bool left, float force, const World& world);
    // A walker whose steps nothing counts: where its feet are this frame;
    // steps come by the way it has gone.
    void walk(std::uint32_t id, const formats::Vec3& feet, float dt, const World& world);
    void update(float dt);
    void clear();

    // How wet a walker's feet are, 0..1.
    float soak(std::uint32_t id) const;
    const std::deque<Print>& prints() const { return prints_; }
    const std::deque<Ring>& rings() const { return rings_; }
    const std::vector<Drop>& drops() const { return drops_; }

private:
    struct Walker {
        float soak = 0;
        std::optional<formats::Vec3> last;
        float gone = 0; // Since its last step.
        bool left = false;
        float unseen = 0; // Seconds since it last stepped or walked.
    };
    void splash(const Ground& ground, float size, float force, bool ring, const World& world);
    void leave_print(const Ground& ground, float yaw, bool left, float strength, const World& world);

    std::map<std::uint32_t, Walker> walkers_;
    std::deque<Print> prints_;
    std::deque<Ring> rings_;
    std::vector<Drop> drops_;
    std::minstd_rand rng_{7};
};

} // namespace openbl::game
