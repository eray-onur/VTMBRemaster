#pragma once

// *OpenBL's own:* Potence seen and felt (docs/scripting/disciplines.md#potence-felt).
// The higher its level, the farther a killing blow throws the body, the
// heavier a blow lands, and the larger the cracks it leaves in a wall it
// meets. Looks and feel only: no damage, chance or noise changes by it.

#include "openbl/formats/bsp.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// The whole of it, on or off.
inline constexpr bool kPotenceFeel = true;

// How a body killed by a blow is thrown: along the ground and up, units a second.
struct KillingLaunch {
    float out = 0, up = 0;
};
// `raw_attack`: the attacker's weapon feat; `flying`: the blow was one that
// throws; `potence`: the level in force (0: as without it).
KillingLaunch killing_launch(float raw_attack, bool flying, int potence);

// How heavy a weapon lands (game::weapon_heaviness's 0 to 1) with Potence
// behind it: past 1 for a heavy one.
float potence_heaviness(float heavy, int potence);
// How low its sounds play: 1 without it, 0.75 at level 5.
float potence_pitch(int potence);

// What a surface shows of a blow with Potence behind it.
enum class WallMark { None, Stone, Wood, Metal };
// By its material's letter and its name in surfaceproperties.txt: what is
// soft, loose or wet shows none, nor glass, which cracks its own way
// (docs/RENDERING.md#realistic-glass).
WallMark wall_mark(char material, std::string_view surface);
// The game's own decal for it, `variant` 1 to kWallMarkVariants: on stone the
// crumbled dents the original ships and never shows (decals/hits/concrete/impact1
// to 5), else the hits its guns leave. All are 6.4 units across as they are.
std::string wall_mark_decal(WallMark mark, int variant);
inline constexpr int kWallMarkVariants = 5;
inline constexpr float kWallMarkDecalSize = 6.4f;
// How wide it is, units; a blade's is narrower than a fist's or a club's.
float wall_mark_size(int potence, bool blade);
// How large the sledgehammer's cracks (sledgehammer_pound_fx2, without its
// ring, flash and splinters) show on stone for a moment, of their size on
// the ground.
float wall_crack_scale(int potence);
// How many puffs of dust it throws beside any blow's own.
int wall_dust(int potence);

// Where a bare hand's blow leaves its mark: the original's hit record reaches
// wider than the fist is drawn, so the drawn hands are followed from when the
// swing meets the wall, and the mark is where one comes to it; none if none does.
class HandMark {
public:
    // The swing met the wall at `at`, whose face looks along `normal`.
    void start(const formats::Vec3& at, const formats::Vec3& normal);
    // A frame: where the hands are drawn. The place on the wall, once a hand
    // has reached it or come back from nearly reaching it.
    std::optional<formats::Vec3> update(float seconds, std::span<const formats::Vec3> hands);
    bool waiting() const { return waiting_; }
    float nearest() const { return nearest_; }
    const formats::Vec3& normal() const { return normal_; }
    void stop() { waiting_ = false; }

private:
    bool waiting_ = false;
    formats::Vec3 at_{}, normal_{}, hand_{};
    float nearest_ = 0, left_ = 0;
};

// The marks left so far, so that blows at one spot do not pile them up black.
class WallMarks {
public:
    // Whether one of `size` belongs at `at`: not in the middle of one as large.
    bool add(const formats::Vec3& at, float size);
    void clear() { marks_.clear(); }

private:
    struct Mark {
        formats::Vec3 at{};
        float size = 0;
    };
    static constexpr std::size_t kKept = 64;
    std::vector<Mark> marks_;
};

} // namespace openbl::game
