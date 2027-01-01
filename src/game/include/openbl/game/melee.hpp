#pragma once

// Melee attacks as vampire.dll plays them (docs/scripting/melee.md): the
// attack sequences of a weapon on the player's body, the one an attack picks
// for the movement keys held, combos within an attack's window, and where
// the swing's hit spheres are as it plays.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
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

// A stretch of an attack in which a bone strikes (the sequence's hit
// record, as MeleeSwingStep reads it, 0x10343020): a segment from `a` to
// `b` in the bone's space ((15, 0, 0) to the bone on a forearm: along it;
// (1, 1, 1) to (-1, -1, -1) on a finger or a foot: a point at the bone).
struct MeleeHitWindow {
    float start = 0, end = 0; // Cycles.
    std::int32_t bone = -1;   // In the sequence's file.
    formats::Vec3 a{}, b{};
    // The knockbacks a victim it lands on plays, by the side struck (front,
    // its right, behind, its left): choices of activity.
    std::array<std::vector<std::string>, 4> reactions;
};

// Whether a hit record with these reactions throws whom it strikes: it names
// an ACT_KNOCKBACK_FLYING_INTO_*. The original reads a byte of the record for
// it (+0xba, 2; asked at 0x1029fec0): over all the game's models, the 104
// records with flying reactions have 2 there and no other has.
bool blow_throws(const std::array<std::vector<std::string>, 4>& reactions);
// A throw as the stagger on the ground it is when it does not come off:
// ACT_KNOCKBACK_FLYING_INTO_BACK is ACT_KNOCKBACK_NORMAL_HIGH_BACK, each
// other activity itself. The original's TranslateFlyingKnockbackActivity
// (0x10344c80), which it does for the player alone.
std::string stagger_for(std::string_view activity);
std::array<std::vector<std::string>, 4> staggers(std::array<std::vector<std::string>, 4> reactions);

// The player's guard, OpenBL's part of it (docs/scripting/melee.md#a-guard-worth-raising).
class Guard {
public:
    // Each update: whether the key is down, on the player's clock.
    void update(bool down, float time);
    // Whether it was raised just before now: within kTimed seconds, the key
    // having been up for kRest before (one hammered on is never on time).
    bool timed(float time) const { return raised_ && time - *raised_ <= kTimed; }

    static constexpr float kTimed = 0.25f, kRest = 0.5f;
    static constexpr float kSoftened = 0.5f; // The damage of a blow that gets through it.
    static constexpr float kOpen = 1.5f;     // How long an attacker thrown off by it cannot dodge or block.

private:
    bool down_ = false;
    float let_go_ = -kRest;
    std::optional<float> raised_;
};
// What a guard facing a blow makes of it, the dice having said `reaction`.
// `giant`: the attacker's blows no guard stops. `firm`: it does not stagger.
struct GuardedBlow {
    bool avoided = false;  // It does nothing.
    bool staggers = false; // And the attacker is thrown off.
    sim::DefenderReaction reaction = sim::DefenderReaction::Hit;
};
GuardedBlow guard_blow(sim::DefenderReaction reaction, bool timed, bool giant, bool firm);
// Those whose blows a guard only softens: far bigger than the player.
bool strikes_through_guards(std::string_view classname);

struct MeleeAttack {
    std::string label;
    // The movement buttons it answers (MdlSequence::attack_directions): 0 for
    // none held, -1 only as a combo's next attack.
    std::int32_t directions = -1;
    std::string next;                           // The combo's next attack; empty: none.
    std::string blocked;                        // Its blocked reaction's activity (ACT_BLOCKED_REACTION_LEFT).
    // The dodge it calls for in an NPC it is aimed at (ACT_DODGE_DUCK);
    // empty: none, the NPC steps back (docs/scripting/melee.md#the-npcs-dodge).
    std::string dodge;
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

// The middle distance of an NPC's attacks (vampire.dll 0x103ea9c3): the mean
// of their sweeps' boxes' middles ahead, within the least and the most they
// are made from. Ready and facing its victim with none of them to make, it is
// too close nearer than a quarter of it, else too far to attack (0x103eab06).
float melee_middle(const std::vector<const MeleeAttack*>& attacks, float least, float most);

class MeleeMoves {
public:
    // A weapon's attacks on a body model, by its activity suffix (the item's
    // anim_prefix, e.g. "FISTS": ACT_MELEE_ATTACK_FISTS on the ground,
    // ACT_MELEE_AIR_ATTACK_FISTS in the air), searched through the model's
    // includes as its sequences are. An empty suffix: the plain
    // ACT_MELEE_ATTACK and ACT_MELEE_AIR_ATTACK. `also`: other activities
    // whose sequences are kept (of_activity), since any sequence with hit
    // records strikes as it plays (MeleeSwingUpdate, 0x10346cd0): the
    // werewolf's step back.
    static MeleeMoves load(const vfs::GameFileSystem& files, const std::string& model, std::string_view weapon,
                           std::initializer_list<std::string_view> also = {});

    // The attack for the movement buttons held (vampire.dll 0x10160f90): the
    // first attack answering exactly those buttons (or, with none held, one
    // for none), else the last answering forward or back among them, else the
    // last to the side, else the last for none.
    const MeleeAttack* choose(std::uint32_t held, bool airborne) const;
    const MeleeAttack* find(std::string_view label) const;
    // The attacks whose sequences are of `activity` (the frenzy's
    // ACT_ATTACK_FRENZY), whatever the weapon.
    std::vector<const MeleeAttack*> of_activity(std::string_view activity) const;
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

// A hit record's part of a swing over one step (at most 10 ms: the swing
// is stepped a hundred times a second, MeleeSwingUpdate 0x10346cd0): the
// points along its segment, about 6 units apart (one, its middle, for a
// segment of 12 units or less), each moved from where it was the step
// before to where it is (`rays`: from, to; B's end first); and the box
// about the segment then and now.
struct MeleeStrike {
    std::vector<std::array<formats::Vec3, 2>> rays;
    formats::Vec3 mins{}, maxs{};
    const MeleeHitWindow* hit = nullptr; // Its hit record.
    std::size_t record = 0;              // Its index among the attack's.
    // Where it reaches now: its segment's far end (the record's `a`).
    const formats::Vec3& at() const { return rays.back()[1]; }
};

// Where the strike's points meet a box (a character's: its hull, the
// collision box the original clips each point's ray to, 0x10343b34; not
// its hitboxes): the first ray through it, or starting in it, where it
// enters (or starts). Nothing in the way counts: no line of sight.
std::optional<formats::Vec3> strike_meets_box(const MeleeStrike& strike, const formats::Vec3& mins,
                                              const formats::Vec3& maxs);
// Whether the strike's box overlaps a box (what is not a character, a prop
// or a breakable, is struck by that alone, 0x10343eb0).
bool strike_overlaps(const MeleeStrike& strike, const formats::Vec3& mins, const formats::Vec3& maxs);

class MeleeFighter {
public:
    // An attack asked for at `time` (seconds): a new one when none is under
    // way (a player's next may start as the last ends: the original leaves
    // Attack_Rate to NPCs, vampire.dll 0x103ea2af), or the current attack's
    // next in its combo window (it starts at the window's end). Whether it
    // was taken.
    bool attack(const MeleeMoves& moves, std::uint32_t held, bool airborne, float time);
    // The player's attack button: attack(), and one that comes too early is
    // kept for kPressKept seconds, for update() to take once the combo
    // window opens or the attack under way is over (OpenBL's: the original
    // drops it).
    void press(const MeleeMoves& moves, std::uint32_t held, bool airborne, float time);
    void forget_press() { pressed_.reset(); }
    static constexpr float kPressKept = 0.25f;
    // Cuts the attack under way short for `recoil` (a blocked reaction),
    // which then plays as an attack would: the controls wait for it.
    void recoil(const MeleeAttack& recoil, float time);
    // Starts `attack` now, whatever is under way (an NPC's choice), played
    // `rate` times as fast (above 0): its hit windows, end and root motion
    // with it, as MeleeSwingUpdate steps the cycle by the playback rate
    // (0x10346dd7).
    void start(const MeleeAttack& attack, float time, float rate = 1.0f);
    // The next pass of the attack that has just ended, straight after it:
    // as start, but the records keep whom they struck. In the original only
    // being out of its stretch makes a record forget (MeleeSwingStep,
    // 0x103443d8), not the sequence starting over, so one whose stretch is
    // the whole sequence strikes a victim once in all the passes.
    void go_on(const MeleeAttack& attack, float time, float rate = 1.0f);
    // Ends what is under way (knocked back out of it).
    void stop() {
        current_ = nullptr;
        queued_ = nullptr;
        pressed_.reset();
    }
    // Moves on to `time`: a chained attack starts when the current one
    // reaches it, and an attack is over at its end. Returns the strikes
    // of the attack under way, its body standing at `feet` facing `yaw`.
    std::vector<MeleeStrike> update(const MeleeMoves& moves, float time, const formats::Vec3& feet, float yaw);

    const MeleeAttack* current() const { return current_; }
    // How fast the attack under way carries the body at `time` (its root
    // motion), over the ground, facing `yaw`; zero when none is.
    std::array<float, 2> root_velocity(float time, float yaw) const;
    // How far it carries the body between two moments (seconds; its root
    // motion from the one's cycle to the other's, as CPlayerMove::SetupMove
    // asks Studio_SeqMovement each frame, vampire.dll 0x101863c9), facing
    // `yaw`: over the ground, and up. Zero when none is.
    std::array<float, 3> root_motion(float from, float to, float yaw) const;
    float started() const { return started_; }
    float rate() const { return rate_; }
    // Counts the attacks started: a new number is a new attack (the same
    // sequence again restarts).
    std::uint32_t count() const { return count_; }
    // Whether the strike's record has struck `victim` already: each
    // record keeps whom it struck, forgotten while it is out of its
    // stretch, so a victim is struck once a stretch.
    bool struck(const MeleeStrike& strike, std::uint32_t victim) const;
    // `victim` struck by `strike`: struck for every record whose stretch
    // overlaps the strike's record's (a character), or for every record
    // (`all`: what was struck by the box alone).
    void mark_struck(const MeleeStrike& strike, std::uint32_t victim, bool all = false);

    // The item's Attack_Rate: the least seconds between an NPC's attacks (a
    // frenzied player's shadow is one). attack() does not wait for it.
    float attack_rate = 0.5f;

private:
    const MeleeAttack* current_ = nullptr;
    const MeleeAttack* queued_ = nullptr;
    float started_ = 0.0f;
    float rate_ = 1.0f; // The attack under way's playback rate.
    // A press that came too early, and the buttons held with it.
    struct Press {
        std::uint32_t held = 0;
        bool airborne = false;
        float time = 0;
    };
    std::optional<Press> pressed_;
    // Seconds the attack under way takes at its rate.
    float pass() const { return current_->duration / rate_; }
    std::uint32_t count_ = 0;
    // The swing under way: the attack it is (and its number), where it
    // stood at the last step (cycle, time, feet, yaw), where each record's
    // segment was then (world: a, b), and whom each has struck.
    const MeleeAttack* swing_ = nullptr;
    std::uint32_t swing_count_ = 0;
    float swing_cycle_ = 0, swing_time_ = 0, swing_yaw_ = 0;
    formats::Vec3 swing_feet_{};
    std::vector<std::array<formats::Vec3, 2>> ends_;
    std::vector<std::vector<std::uint32_t>> struck_;
    std::vector<std::size_t> forget_; // Records past their stretch, to forget at the next update.
    bool going_on_ = false; // The attack started is the last one's next pass (go_on).
};

} // namespace openbl::game
