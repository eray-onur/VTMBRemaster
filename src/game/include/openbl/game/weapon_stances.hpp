#pragma once

// The player's body with a weapon in hand (docs/CAMERA.md#the-players-body):
// the activity vampire.dll's CVampirePlayer::SetAnimation picks (ACT_IDLE,
// ACT_AIM, ACT_WALK, ACT_WALK_RELAXED, ...) goes through the weapon's own
// activity table (CBaseCombatCharacter::Weapon_TranslateActivity,
// 0x10327ec0, and the weapon's ActivityOverride, 0x1024f210) and then the
// player's (CBasePlayer::NPC_TranslateActivity, 0x101647a0); the first
// translation the body's model has a sequence for is played.

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::game {

// Names compared without case.
struct ActivityLess {
    bool operator()(std::string_view a, std::string_view b) const;
    using is_transparent = void;
};
using ActivitySet = std::set<std::string, ActivityLess>;

// The activities to try for `activity` with `item` (an item_w_ classname;
// item_w_unarmed or empty for none) in hand, in the original's order: the
// weapon table's entries for it (its own suffix's, then the tables it falls
// back on), each through the player's translation (ACT_WALK_RELAXED and
// ACT_RUN_RELAXED become ACT_WALK and ACT_RUN), and last the activity
// itself so translated.
std::vector<std::string> player_weapon_activities(std::string_view item, std::string_view activity);

// The tables of a gun or thrown weapon (its own suffix, then those it falls
// back on: REM700, TWOHANDED); empty for anything else.
std::vector<std::string> player_weapon_tables(std::string_view item);

// The same for a view model's activity (ACT_VM_RELOAD, ACT_VM_IDLE2...),
// whose translation picks the hands' sequence: the weapon's SendWeaponAnim
// (vampire.dll 0x10253390) passes it through its ActivityOverride
// (0x1024f210) and gives the hands (the player's second view model) that
// activity's sequence, as ACT_VM_RELOAD_GLOCK. The rows' suffix is the
// view's (the Mac-10's MAC10, the Uzi's UZI), then the tables it falls back
// on; last the activity itself.
std::vector<std::string> player_view_activities(std::string_view item, std::string_view activity);

// The activities (and labels) a model's sequences carry, through its
// includes, without case.
ActivitySet model_activities(const vfs::GameFileSystem& files, const std::string& model);

// Seconds the first sequence of `activity` (or of that label) lasts in a
// model or its includes, looked for in the renderer's order
// (ModelLibrary::find_sequence); 0 if none.
float sequence_seconds(const vfs::GameFileSystem& files, const std::string& model, std::string_view activity);

// One of the sequences of `activity` in a model or its includes (the
// model's own first, a label counted once), picked by their weights as
// Source's SelectWeightedSequence picks (anim::pick_weighted, advancing
// `seed`): its label; empty if none.
std::string weighted_sequence(const vfs::GameFileSystem& files, const std::string& model, std::string_view activity,
                              std::uint32_t& seed);

// The first of `candidates` that `have` holds; empty if none.
std::string first_present(const std::vector<std::string>& candidates, const ActivitySet& have);

// vampire.dll's readiness (0x1015ff40): a weapon is readied for 5 seconds
// after an attack (the time 0x1015fdf0 stamps as SetAnimation starts one).
inline constexpr float kWeaponReadySeconds = 5.0f;

} // namespace openbl::game
