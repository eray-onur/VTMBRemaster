#pragma once

// Ming Xiao in ch_temple_4 (npc_VMingXiao, vampire.dll's CNPC_VMingXiao;
// docs/scripting/ming_xiao.md): what the simulation keeps of her fight.
// sim::Npc holds her state (MingXiaoState) and saves it; game::MingXiao
// runs the fight on it.

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/script_host.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <string_view>

namespace openbl::sim {

// npc_VMingXiao: Ming Xiao, the double of her change, and her proxies.
bool ming_xiao_class(std::string_view classname);
// npc_VMingXiaoTentacle: a severed tentacle, then a grub.
bool ming_xiao_tentacle_class(std::string_view classname);

// rules.txt's Ming_Xiao_Info (read at 0x101e72dd), with the code's own
// defaults (most of them the values the shipped file has commented out).
// Each TentacleCountDependent value is a base and a delta, the delta
// counted once for each tentacle she has lost (6 less those connected).
struct MingXiaoRules {
    struct Scaled {
        float base = 0, delta = 0;
        float at(int connected) const { return base + delta * static_cast<float>(6 - connected); }
    };
    // General. A tentacle's hit points as she spawns and once regrown.
    float tentacle_hp_initial = 200, tentacle_hp_regrown = 160;
    // The % chance, as she picks a schedule, that she looks for a pillar to throw.
    int throw_chance = 60;
    // Between charges: with 3 tentacles or more, with fewer.
    float charge_reset_normal = 10, charge_reset_desperate = 10;
    // A proxy's playback rates, and its time between spits.
    float proxy_speed_general = 1.4f, proxy_speed_attack = 2, proxy_speed_movement = 2;
    float proxy_spit_time = 16;
    // Her body's damage divided (more than 2 tentacles on); a melee
    // weapon's multiplied; the % chance a melee blow on her body hits a
    // tentacle.
    float nohit_damage_divide = 4, melee_damage_scalar = 2;
    int melee_tentacle_hit_percent = 20;
    // Between a front tentacle's blows, and a middle one's.
    float front_time_long = 8, front_time_medium = 5, front_time_short = 8;
    float middle_time_medium = 4, middle_time_short = 1.5f;
    // Her yaw speeds.
    float turn_speed_normal = 6, turn_speed_attack = 2;
    // TentacleCountDependent: her playback rates; after a proxy is killed,
    // before the next; between her spits; the front and middle tentacles'
    // times multiplied; between throws, the player far (over 200) or near.
    Scaled speed_general{1, 0}, speed_attack{1.4f, 0.05f}, speed_movement{1.6f, 0.05f};
    Scaled proxy_respawn{6, -1};
    Scaled spit_time{15, -1};
    Scaled attack_scalar{1, -0.2f};
    Scaled throw_far{16, -3}, throw_near{30, -7};

    static MingXiaoRules from_rules_txt(const formats::KvDocument& doc);
};

// Her tentacles, as her code numbers them (and her model's body parts 1 to
// 6 order them): 0 front right, 1 front left, 2 middle right, 3 middle
// left, 4 back right, 5 back left.
inline constexpr int kMingTentacles = 6;

// CNPC_VMingXiao's own fields (its datadesc, 0x10642e88), as her Spawn
// (0x103927a0) sets them. Times are the world's.
struct MingXiaoState {
    static constexpr double kNever = std::numeric_limits<double>::infinity(); // FLT_MAX: no regrowth due.
    // m_hParentMingZhao: a proxy's Ming Xiao. m_iTentacleID: the tentacle
    // a proxy rose from; -1 Ming herself.
    EntityId parent = kNoEntity;
    int tentacle_id = -1;
    // m_rbProxyRegistered, m_rhProxies (kNoEntity: none), m_flProxyReadyTimer.
    std::array<bool, kMingTentacles> proxy_registered{};
    std::array<EntityId, kMingTentacles> proxies{};
    double proxy_ready = 0;
    // m_rhSeveredTentacles: each severed one's npc_VMingXiaoTentacle.
    std::array<EntityId, kMingTentacles> severed{};
    // m_flSpitAttackTimer: her next spit not before.
    double spit_timer = 0;
    // m_rflAttackTimers, m_rflHitPoints, m_rflRegrowTimers (shown again from then).
    std::array<double, kMingTentacles> attack_timers{};
    std::array<float, kMingTentacles> hit_points{};
    std::array<double, kMingTentacles> regrow_timers{};
    // m_iConnectedTentacleCount; m_iSeveredTentacleMask (bit i: tentacle i
    // gone); m_eLastLostTentacle (her Spawn leaves it 0).
    int connected = kMingTentacles;
    std::uint32_t severed_mask = 0;
    int last_lost = 0;
    // m_flIdealRange: HOLD_DISTANCE's. m_flChargeReadyTime. m_bBlockedByFriend.
    float ideal_range = 300;
    double charge_ready = 0;
    bool blocked_by_friend = false;
    // m_iCoordinateTentacleID: CoordinateTroops' turn. m_bPlayedDeathAnim.
    int coordinate_id = 0;
    bool played_death_anim = false;

    MingXiaoState() {
        proxies.fill(kNoEntity);
        severed.fill(kNoEntity);
        regrow_timers.fill(kNever);
    }
    // IsProxy (0x10398870).
    bool proxy() const { return tentacle_id != -1; }
    // IsTentacleConnected (0x10398000).
    bool connected_tentacle(int i) const { return (severed_mask & (1u << i)) == 0; }
    // Her body value (0x10398800): her severed mask, so bit i hides
    // tentacle i (docs/scripting/ming_xiao.md#her-body-groups).
    std::int32_t body() const { return static_cast<std::int32_t>(severed_mask); }
};

// Her ideal range (0x103986b0): 400 for each front tentacle connected and
// 300 for each middle one, over twice their number; 300 with none.
float ming_xiao_ideal_range(const MingXiaoState& state);
// GetAttackDelay (0x103983d0): a tentacle's time between blows, by the
// player's distance. Front: Medium over 150, else Short (its Long is read
// for over 200 and thrown away); middle: Medium over 150, else Short; both
// times max(0, the scalar). Back: the far throw time over 200, else the
// near, at least 0. Any other: 20.
float ming_xiao_attack_delay(const MingXiaoRules& rules, const MingXiaoState& state, int tentacle,
                             float player_distance);
// Her time between spits (0x10397f70): a proxy's ProxySpitAttackTime, else
// SpitAttackTime by her tentacles, at least 0.
float ming_xiao_spit_delay(const MingXiaoRules& rules, const MingXiaoState& state);

} // namespace openbl::sim
