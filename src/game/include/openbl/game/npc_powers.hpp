#pragma once

// OpenBL's: enemy vampires use the disciplines their templates give them, and
// hunters their holy ones
// (docs/scripting/enemy_powers.md), where the original's only ever have one
// that a map's script switches on. Part of the Alternative Balancing option;
// a power a script gave stays the script's.

#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/world.hpp"

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// In the order they are preferred, two being as urgent. The last three are
// mortals', the hunters'.
enum class NpcPower { BloodShield, Fortitude, Presence, Celerity, Potence, Protean, HolyLight, DivineVision, ShieldOfFaith };
inline constexpr std::size_t kNpcPowers = 9;
constexpr bool holy(NpcPower power) { return power >= NpcPower::HolyLight; }
std::string_view power_name(NpcPower power); // The discipline's: "Celerity"; "Thaumaturgy" for the shield.

// How a fight stands for an NPC as it thinks of using a power.
struct FightView {
    bool hand_to_hand = true; // Not a gun in hand.
    float distance = 0;       // To the player, units.
    float health = 1;         // What is left of its own, 0..1,
    float lost = 0;           // and what it lost of it in the last kLately seconds.
    float foe_health = 1;     // The player's.
    bool foe_guards = false;  // The player's guard is up.
    bool foe_gun = false;     // The player holds a gun.
    float fought = 0;         // Seconds since it saw the player.
    int friends = 0;          // Others fighting the player near it.
    bool presence_about = false; // One of them has Presence on.
    int blood = 10;
    bool sees = true;         // It sees the player now,
    float unseen = 0;         // or has not for so many seconds.
    bool foe_kindred = true;  // The player is a vampire: the holy light blinds no one else.
};

// How much it wants `power` at `level` now: 0 not at all, 1 it would help,
// 2 it needs it.
int power_urgency(NpcPower power, int level, const FightView& view);

class NpcPowers {
public:
    static constexpr float kWarning = 0.6f;    // Seconds it stands before the power is on.
    static constexpr float kWait = 10.0f;      // From one power's end to the next.
    static constexpr int kKeptBlood = 2;       // It uses none with this much left or less,
    static constexpr int kSavedBlood = 5;      // and with this much only what it needs.
    static constexpr float kLately = 4.0f;     // The time its losses are counted over.
    static constexpr float kApart = 3.0f;      // Between two of a group beginning one.
    static constexpr float kGroup = 1024.0f;   // How near those of a group are.
    static constexpr float kThink = 0.5f;      // Between its thoughts.
    // The holy ones, which cost nothing:
    static constexpr float kFaithLasts = 20.0f; // The shield and the sight (stats.txt's are 40 s),
    static constexpr float kFaithWait = 20.0f;  // and from one's end to the next (Bach's shield's pause).
    static constexpr int kMostLight = 3;        // The highest holy light: 4.8 s of blindness.
    static constexpr float kLightReach = 768.0f; // How far off it is cast (Bach's from his perch).
    static constexpr float kLightApart = 15.0f; // Between two on the player, whoever casts them (Bach's).
    static constexpr float kLightAfter = 0.8f;  // It stands with the cross raised after the flash.

    // What the player does, that the sim does not know.
    struct PlayerState {
        bool guards = false, gun = false;
    };
    // A step of the game: `on`, the option (off, no new power is begun, and
    // those on run out). `held`: whether something else has an NPC now.
    void update(sim::World& world, NpcActions& actions, NpcCombat& combat, const PlayerState& state,
                const std::function<bool(sim::EntityId)>& held, bool on, float time);
    void reset();

    // Standing through the warning: it neither moves nor attacks.
    bool casting(sim::EntityId id) const { return casts_.contains(id); }
    struct Cast {
        NpcPower power = NpcPower::Potence;
        int level = 0;
        float until = 0;
        bool flashed = false; // The holy light's flash is over: it lowers the cross.
    };
    const std::map<sim::EntityId, Cast>& casts() const { return casts_; }
    // Those begun since the last call: the program's flash of light.
    std::vector<std::pair<sim::EntityId, NpcPower>> take_begun() { return std::exchange(begun_, {}); }
    // The player blinded by a holy light since the last call: for so many seconds, 0 not.
    float take_blinding() { return std::exchange(blinding_, 0.0f); }
    // Those done with the cross since: their own weapon in hand again.
    std::vector<sim::EntityId> take_lowered() { return std::exchange(lowered_, {}); }
    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // How the fight stands for `id`, and the levels it could use now, by
    // NpcPower (0: none, or a script's or its own is on).
    FightView view(sim::World& world, const NpcCombat& combat, const PlayerState& state, sim::EntityId id, float time) const;
    static std::array<int, kNpcPowers> levels(sim::World& world, sim::EntityId id);
    // Whether NPC `id` could ever use one: not a boss whose fight is its own.
    static bool may_use(const sim::Entity& e);

private:
    struct Mind {
        float saw_at = -1;    // Since when it fights the player in sight; -1: it does not.
        float lost_at = -1;   // Since when it looks for them in vain; -1: it sees them.
        float next_think = 0, next_use = 0;
        float health = -1;    // When last looked at.
        std::deque<std::pair<float, float>> losses; // When, and the share of its health.
    };
    void begin(sim::World& world, NpcActions& actions, sim::EntityId id, NpcPower power, int level, float time);
    void take_effect(sim::World& world, NpcCombat& combat, sim::EntityId id, const Cast& cast);
    void flash(sim::World& world, NpcActions& actions, sim::EntityId id, int level, float time);
    void run_out(sim::World& world, NpcActions& actions, NpcCombat& combat, float time, float dt);

    std::map<sim::EntityId, Mind> minds_;
    std::map<sim::EntityId, Cast> casts_;
    std::vector<std::pair<sim::EntityId, float>> group_; // Who began one lately, and when.
    std::vector<std::pair<sim::EntityId, NpcPower>> begun_;
    std::vector<std::string> log_;
    std::vector<sim::EntityId> lowered_;
    float blinding_ = 0;
    float light_at_ = -1000.0f; // The last holy light begun, by anyone.
    float last_ = -1;
};

} // namespace openbl::game
