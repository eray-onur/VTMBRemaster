#pragma once

// OpenBL's lasting blood (docs/RENDERING.md#lasting-blood): a pool of blood
// spreads on the floor under the dead, and stays. The original leaves the
// dead no pool (its blood is the hit's stains on the walls behind them and
// on their bodies: docs/scripting/damage.md#decals).
//
// A pool starts at a fifth of its size and spreads to the whole of it over
// kSpread seconds, quickly at first; it is placed again each time it has
// grown by kStep of its size. Its body gone, it fades in kFade seconds; at
// most kMaxPools lie in a map, the oldest fading as another starts.

#include "openbl/formats/bsp.hpp"

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace openbl::game {

class BloodPools {
public:
    static constexpr float kSpread = 20.0f;
    static constexpr float kStart = 0.2f; // Of its size, as it starts.
    static constexpr float kStep = 0.03f; // Of its size, between placings.
    static constexpr float kFade = 4.0f;
    static constexpr std::size_t kMaxPools = 32;

    struct Pool {
        std::uint64_t key = 0;   // WorldRenderer::set_pool's.
        std::int32_t body = -1;  // Whose blood (an entity).
        formats::Vec3 at{};      // On the floor.
        float size = 0;          // Its whole size, the square it lies in (units).
        float started = 0;
        int variant = 0;         // Its picture (render::blood_pool_material).
        float drawn = 0;         // The size last placed (0: not yet).
        float fade_from = -1;    // When it began to fade (-1: it does not).
        float opacity = 1;
    };
    // What a pool's drawing needs done, by update.
    struct Change {
        enum class Kind { Place, Fade, Remove } kind = Kind::Place;
        std::uint64_t key = 0;
        formats::Vec3 at{};
        float size = 0;   // Place: the size to place it at.
        float opacity = 1;
        int variant = 0;
    };

    // `body`'s blood begins to spread at `at`, `size` units across when
    // whole; nothing if it bleeds already. Its picture by the body's number.
    void bleed(std::int32_t body, const formats::Vec3& at, float size, float time);
    // A pool whole already (a game loaded with the dead lying where they fell).
    void bleed_whole(std::int32_t body, const formats::Vec3& at, float size, float time);
    bool bleeding(std::int32_t body) const;
    // At `time`: the pools to place again (grown), fade, or take away;
    // `present` says whether a body is still there.
    std::vector<Change> update(float time, const std::function<bool(std::int32_t)>& present);
    // Every pool's key, all gone (a map left, the option turned off); those still drawn to be taken away.
    std::vector<std::uint64_t> clear();
    const std::vector<Pool>& pools() const { return pools_; }

    // How much of its size a pool spreads to `t` seconds after it starts.
    static float spread(float t);

private:
    std::vector<Pool> pools_;
    std::uint64_t next_key_ = 1;
};

// OpenBL's lasting blood on the living: whoever has fed, or killed with a
// blow, bears its blood (decals on their body, each under a key) for
// kStay seconds, then it fades over kFadeOff; rain on their skin washes it
// away sooner, all of it in kWash seconds of a soaking.
class BloodMarks {
public:
    static constexpr float kStay = 120.0f;
    static constexpr float kFadeOff = 60.0f;
    static constexpr float kWash = 30.0f;

    // A new mark on `entity` at `time`: the key to place its decals under.
    std::uint64_t mark(std::int32_t entity, float time);
    struct Change {
        std::uint64_t key = 0;
        float opacity = 1; // 0: gone.
    };
    // At `time`: the marks to draw fainter, or take away; `wet` says how
    // wet a character's skin is (0..1).
    std::vector<Change> update(float time, const std::function<float(std::int32_t)>& wet);
    // Every mark's key, all gone.
    std::vector<std::uint64_t> clear();
    std::size_t count() const { return marks_.size(); }

private:
    struct Mark {
        std::uint64_t key = 0;
        std::int32_t entity = -1;
        float placed = 0;
        float washed = 0; // 0..1.
        float last = 0;   // When last moved on.
        float opacity = 1;
    };
    std::vector<Mark> marks_;
    std::uint64_t next_key_ = 1;
};

// How large a pool a body leaves (units across the square it lies in), by
// its class and the share of its blood left (BloodPool over BloodPool_Max):
// none for a body drained dry; a rat's small.
float blood_pool_size(std::string_view classname, float blood_share);

// A pool's picture (the game's own spills, decals/details/blood_spill and
// blood_spill2, are faint dried stains, at most a third opaque): `size`
// texels square, RGBA8 encoded as the game's textures are; dark red and
// nearly opaque where it is deep, thinner and lighter at its edge; round,
// with lobes run out from it, its rim uneven, different for each `seed`.
// Clear outside, in the colour of its edge (so mips do not darken it), and
// filling the square but for a margin. kBloodPoolVariants of them are drawn.
std::vector<std::uint8_t> blood_pool_texels(std::uint32_t size, std::uint32_t seed);
inline constexpr int kBloodPoolVariants = 4;

} // namespace openbl::game
