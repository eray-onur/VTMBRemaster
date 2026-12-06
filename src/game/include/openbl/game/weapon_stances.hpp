#pragma once

// The player's body with a weapon in hand (docs/CAMERA.md#the-players-body):
// the activity vampire.dll's CVampirePlayer::SetAnimation picks (ACT_IDLE,
// ACT_AIM, ACT_WALK, ACT_WALK_RELAXED, ...) goes through the weapon's own
// activity table (CBaseCombatCharacter::Weapon_TranslateActivity,
// 0x10327ec0, and the weapon's ActivityOverride, 0x1024f210) and then the
// player's (CBasePlayer::NPC_TranslateActivity, 0x101647a0); the first
// translation the body's model has a sequence for is played.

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

// The activities (and labels) a model's sequences carry, through its
// includes, without case.
ActivitySet model_activities(const vfs::GameFileSystem& files, const std::string& model);

// The first of `candidates` that `have` holds; empty if none.
std::string first_present(const std::vector<std::string>& candidates, const ActivitySet& have);

// vampire.dll's readiness (0x1015ff40): a weapon is readied for 5 seconds
// after an attack (the time 0x1015fdf0 stamps as SetAnimation starts one).
inline constexpr float kWeaponReadySeconds = 5.0f;

} // namespace openbl::game
