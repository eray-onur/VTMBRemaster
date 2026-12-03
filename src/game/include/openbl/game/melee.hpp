#pragma once

// Melee attacks as vampire.dll plays them (docs/scripting/melee.md): the
// attack sequences of a weapon on the player's body, the one an attack picks
// for the movement keys held, combos within an attack's window, and where
// the swing's hit spheres are as it plays.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// Source's input buttons, as the attack choice reads them.
namespace buttons {
constexpr std::uint32_t Jump = 2;
constexpr std::uint32_t Forward = 8;
constexpr std::uint32_t Back = 16;
constexpr std::uint32_t MoveLeft = 512;
constexpr std::uint32_t MoveRight = 1024;
constexpr std::uint32_t Movement = 0x79a; // What the choice compares (also IN_LEFT, IN_RIGHT).
} // namespace buttons

// The sequence OpenBL plays for a flying knockback's activity: of the two
// families that answer them with equal weight (knockback_flying_* and
// knockback_flyinggut_*), the gut ones, which footage of the original shows
// (thrown, the player lies on his back about 1.5 s, legs up, then gets up in
// half a second; knockback_flying_land sits up at once). Empty for other
// activities.
std::string_view flight_sequence(std::string_view activity);

// A stretch of an attack in which a bone strikes: a sphere this big about it.
struct MeleeHitWindow {
    float start = 0, end = 0; // Cycles.
    std::int32_t bone = -1;   // In the sequence's file.
    float radius = 0;
    // The knockbacks a victim it lands on plays, by the side struck (front,
    // its right, behind, its left): choices of activity.
    std::array<std::vector<std::string>, 4> reactions;
};

struct MeleeAttack {
    std::string label;
    // The movement buttons it answers (MdlSequence::attack_directions): 0 for
    // none held, -1 only as a combo's next attack.
    std::int32_t directions = -1;
    std::string next;                           // The combo's next attack; empty: none.
    std::string blocked;                        // Its blocked reaction's activity (ACT_BLOCKED_REACTION_LEFT).
    std::array<float, 3> window{0.0f, 1.0f, 1.0f}; // A click in [0, 1] chains the next, which starts at [2].
    float duration = 0;                          // Seconds.
    std::vector<MeleeHitWindow> hits;
    // What an NPC picks its attack by (docs/scripting/melee.md#the-attack-an-npc-makes):
    // how far from its victim it is made (the least and the most, the
    // attacker's origin to the victim's middle over the ground; both 0:
    // not known), the boxes its swing passes through in the attacker's
    // space as it starts (x forward, y left; mins then maxs), its weight
    // among its activity's, and how far its root motion carries the
    // attacker forward.
    std::array<float, 2> range{};
    std::vector<std::array<float, 6>> sweep;
    std::int32_t weight = 0;
    float travel = 0;
    std::shared_ptr<const formats::MdlFile> file; // Holding the sequence.
    std::size_t sequence = 0;
};

class MeleeMoves {
public:
    // A weapon's attacks on a body model, by its activity suffix (the item's
    // anim_prefix, e.g. "FISTS": ACT_MELEE_ATTACK_FISTS on the ground,
    // ACT_MELEE_AIR_ATTACK_FISTS in the air), searched through the model's
    // includes as its sequences are.
    static MeleeMoves load(const vfs::GameFileSystem& files, const std::string& model, std::string_view weapon);

    // The attack for the movement buttons held (vampire.dll 0x10160f90): the
    // first attack answering exactly those buttons (or, with none held, one
    // for none), else the last answering forward or back among them, else the
    // last to the side, else the last for none.
    const MeleeAttack* choose(std::uint32_t held, bool airborne) const;
    const MeleeAttack* find(std::string_view label) const;
    bool empty() const { return ground_.empty() && air_.empty(); }
    // A fighter's reaction by activity (blocks, guards, dodges, knockbacks,
    // the recoil when a blow is blocked): the weapon's own sequence for
    // `activity` (ACT_BLOCKED_REACTION_LEFT_fists, ACT_BLOCK_fists), else
    // the plain one (ACT_KNOCKBACK_SMALL_HIGH_BACK); null if the body has
    // neither.
    const MeleeAttack* reaction(std::string_view activity) const;
    const MeleeAttack* recoil(std::string_view activity) const { return reaction(activity); }
    // The attacks on the ground the movement keys pick from (an NPC picks
    // among them).
    const std::vector<MeleeAttack>& ground() const { return ground_; }

private:
    std::vector<MeleeAttack> ground_, air_, all_; // all_: every attack, combo steps too.
    std::vector<std::pair<std::string, MeleeAttack>> reactions_; // By activity.
    std::string weapon_;
};

// Where a swing strikes this frame.
struct MeleeStrike {
    formats::Vec3 at{};
    float radius = 0;
    const MeleeHitWindow* hit = nullptr; // Its hit record.
};

class MeleeFighter {
public:
    // The attack button (`time` in seconds): a new attack when none is under
    // way and the weapon's attack rate allows, or the current attack's next
    // in its combo window (it starts at the window's end).
    void attack(const MeleeMoves& moves, std::uint32_t held, bool airborne, float time);
    // Cuts the attack under way short for `recoil` (a blocked reaction),
    // which then plays as an attack would: the controls wait for it.
    void recoil(const MeleeAttack& recoil, float time);
    // Starts `attack` now, whatever is under way (an NPC's choice).
    void start(const MeleeAttack& attack, float time);
    // Ends what is under way (knocked back out of it).
    void stop() {
        current_ = nullptr;
        queued_ = nullptr;
    }
    // Moves on to `time`: a chained attack starts when the current one
    // reaches it, and an attack is over at its end. Returns the strikes
    // of the attack under way, its body standing at `feet` facing `yaw`.
    std::vector<MeleeStrike> update(const MeleeMoves& moves, float time, const formats::Vec3& feet, float yaw);

    const MeleeAttack* current() const { return current_; }
    // How fast the attack under way carries the body at `time` (its root
    // motion), over the ground, facing `yaw`; zero when none is.
    std::array<float, 2> root_velocity(float time, float yaw) const;
    float started() const { return started_; }
    // Counts the attacks started: a new number is a new attack (the same
    // sequence again restarts).
    std::uint32_t count() const { return count_; }

    float attack_rate = 0.5f; // The item's Attack_Rate: seconds between attacks.

private:
    const MeleeAttack* current_ = nullptr;
    const MeleeAttack* queued_ = nullptr;
    float started_ = 0.0f;
    float last_start_ = -1e9f;
    std::uint32_t count_ = 0;
};

} // namespace openbl::game
