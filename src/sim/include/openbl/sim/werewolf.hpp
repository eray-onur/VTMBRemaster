#pragma once

// The werewolf fight's map classes (sp_observatory_2; docs/scripting/werewolf.md):
// the werewolf's hints (info_node_werewolf_hint) and its zones
// (trigger_werewolf_zone). The werewolf itself is game::Werewolf.

#include "openbl/sim/triggers.hpp"
#include "openbl/sim/world.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace openbl::sim {

// The werewolf's hint types (the hint's "hinttype", 15000 on; named by
// CNPC_VWerewolf's debug table, 0x103ceb60).
enum class WerewolfHintType : int {
    None = 0,
    RoofJumpDown = 15000,
    SmashDoorFront,
    SmashDoorLeft,
    SmashDoorRight,
    SqueezeFront,
    SqueezeLeft,
    SqueezeRight,
    WindowLeap,
    FenceLeap,
    RockLeap,
    PatioLeap,
    BreakZone,
    JumpToEndpoint,
    DeathSequence,
    JumpDown,
    JumpUp,
    RoofEgress,
    FilthyCheater,
    ObsDoorSqueeze,
};

// info_node_werewolf_hint: a node of the map's graph with a hint on it
// (CNodeEnt::Spawn, 0x102d78d0, makes the hint an ai_hint carrying the
// node's keys; OpenBL keeps the map's class name). Its hinttype is kept
// only if it is one of the werewolf's (15000 to 15018). Keys: target_name
// (the hint it opens, or the point_target it leads to), UserData,
// StartHintDisabled, group_id (overwritten by the inside and outside zones).
// Inputs EnableHint, DisableHint, SetUserData; outputs OnAnimEvent1 to 8, fired
// by animation event 1003 in what the werewolf plays at it
// (CAI_Hint::FireAnimEvent, 0x102d09b0). (info_node_werewolf is a plain
// node: the graph comes from the .ain.)
class WerewolfHint final : public Entity {
public:
    WerewolfHint(EntityId id, formats::BspEntityPairs kv);
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    WerewolfHintType type() const { return type_; }
    // (Hidden, it is disabled: StartHidden runs CAI_Hint's ScriptHide,
    // 0x102d0860, and a hidden entity hears no EnableHint. sp_observatory_2
    // starts 32 of its door and wall hints so, the ones from the side:
    // the werewolf never uses them.)
    bool enabled() const { return enabled_ && !hidden() && !removed(); }
    std::string_view target_name() const { return value("target_name"); }
    float user_data() const { return user_data_; }
    int group() const { return group_; }
    void set_group(int group) { group_ = group; }
    // OnAnimEvent<n>, n 1 to 8, with the NPC as activator.
    void fire_anim_event(World& world, int n, EntityId npc);

private:
    WerewolfHintType type_ = WerewolfHintType::None;
    bool enabled_ = true;
    float user_data_ = 0;
    int group_ = 0;
};

// The bits of the werewolf's zone word (CNPC_VWerewolf +0x66e8, its debug
// names where it has them).
namespace werewolf_zone {
constexpr std::uint32_t NoTallAnims = 0x1;
constexpr std::uint32_t PlayerOnBreakable = 0x2;
constexpr std::uint32_t PlayerOnPlatform = 0x4;
constexpr std::uint32_t Type4 = 0x8;  // No zone in the map.
constexpr std::uint32_t Type5 = 0x10; // Nor this.
constexpr std::uint32_t Underground = 0x20; // The werewolf teleports out.
constexpr std::uint32_t PlayerInside = 0x40;
constexpr std::uint32_t PlayerOutside = 0x80;
constexpr std::uint32_t WolfOnPlatform = 0x100;
constexpr std::uint32_t PlayerInBathroom = 0x200;
constexpr std::uint32_t PlayerInStation = 0x400;
constexpr std::uint32_t WolfInside = 0x800;
constexpr std::uint32_t WolfOutside = 0x1000;
} // namespace werewolf_zone

// trigger_werewolf_zone (CTriggerWWZone, vampire.dll 0x103da470): tells the
// werewolf where it and the player are. zone_type picks the bit (see
// werewolf_zone); target_name names a hint (the stairs' break hint). The
// work is in Touch (0x103dafd0), every tick for whatever touches it, past
// the trigger's filters: so it sees the werewolf although its spawnflags
// allow only the player; its trigger outputs (OnStartTouch, OnEndTouch) are
// the trigger base's, for the player. OpenBL keeps what each zone reports:
// the werewolf's word is all the zones' reports, and where the original
// zeroes the word, the reports are cleared (touching sets them again).
// EndTouch clears its bit, except that the werewolf leaving a zone_type 3
// or 6 sets it again (0x103db93a, 0x103db986: a slip; the platform bit then
// sticks until the werewolf clears its word).
class WerewolfZone final : public Trigger {
public:
    using Trigger::Trigger;
    bool active_for_npcs() const override;
    bool sees_all_npcs() const override { return true; }
    void start_touch(World& world, EntityId activator) override;
    void touching(World& world, EntityId activator) override;
    void end_touch(World& world, EntityId activator) override;

    int zone_type() const { return static_cast<int>(number("zone_type", 0.0f)); }
    std::string_view target_name() const { return value("target_name"); }
    std::uint32_t reports() const { return removed() ? 0 : reports_; }
    void clear_reports() { reports_ = 0; }
    // Whether the player is touching it now.
    bool player_inside() const { return player_inside_; }

private:
    // Its bit for `who`: the player, or the werewolf; 0 for anyone else.
    std::uint32_t bit_for(const World& world, EntityId who) const;
    std::uint32_t reports_ = 0;
    bool player_inside_ = false;
};

// The first npc_VWerewolf (GetWerewolf, 0x103dad80); kNoEntity if none.
EntityId the_werewolf(const World& world);
// Whether `point` lies inside brush entity `brush`'s volume, where it is now.
bool in_brush(const World& world, EntityId brush, const formats::Vec3& point);

} // namespace openbl::sim
