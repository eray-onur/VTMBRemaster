#include "openbl/game/copy_props.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

// The bats' colours, stage by stage (vampire.dll's bytes at 0x1058d1b0,
// 0x1058d1b8 and 0x1058d1c0: red, green and blue).
constexpr std::array<std::array<float, 3>, 5> kNivbed = {{
    {255, 255, 255},
    {255, 255, 255},
    {236, 0, 10},
    {114, 9, 0},
    {80, 0, 0},
}};

constexpr float kThink = 0.1f; // CActivityCopyPropActivityCopyThink: curtime + 0.1.

} // namespace

void CopyProps::spawn(const sim::World& world, sim::EntityId victim, const Spawn& spawn, float time) {
    clear(victim);
    const sim::Entity* e = world.entity(victim);
    if (!e || spawn.model.empty()) {
        return;
    }
    // The count is read once and set back to 1 (0x1018e8af); outside 1..5
    // it is 1 (0x1018e7b3).
    const int count = spawn.count >= 1 && spawn.count <= 5 ? spawn.count : 1;
    const float yaw = e->yaw();
    formats::Vec3 at = e->position();
    // _FORWARD comes after the spawn: each moved along the victim's facing
    // (GetVectors, 0x1018ed72).
    const float r = yaw * 0.017453292f;
    at[0] += std::cos(r) * spawn.forward;
    at[1] += std::sin(r) * spawn.forward;
    for (int i = 0; i < count; ++i) {
        Copy c;
        c.key = next_key_++;
        c.victim = victim;
        c.model = formats::normalize_game_path(spawn.model);
        c.position = at;
        // The victim's angles, the yaw turned by 360 / count x i (an integer
        // division, 0x1018e7f4).
        c.yaw = yaw + static_cast<float>(360 / count * i);
        c.random = spawn.random;
        // Its first think: at once (DispatchSpawn sets the think,
        // 0x1018e2c6, for curtime).
        c.next_think = time;
        if (spawn.colour > 0) {
            // _NIVBED_COLOR (0x1018ec20): from the table's second stage on,
            // over the seconds given, a quarter of them a step.
            c.colour_start = time;
            c.colour_seconds = spawn.colour;
        }
        copies_.push_back(std::move(c));
    }
}

void CopyProps::set_random(sim::EntityId victim, bool random) {
    for (Copy& c : copies_) {
        if (c.victim == victim) {
            c.random = random;
        }
    }
}

void CopyProps::fade(sim::EntityId victim, float seconds, float time) {
    for (Copy& c : copies_) {
        // Only a copy not fading yet (render mode 0, 0x1018ebb8).
        if (c.victim == victim && c.fade_start < 0 && seconds > 0) {
            c.fade_start = time;
            c.fade_seconds = seconds;
        }
    }
}

void CopyProps::clear(sim::EntityId victim) {
    std::erase_if(copies_, [&](const Copy& c) { return c.victim == victim; });
}

void CopyProps::update(const sim::World& world, NpcActions& actions, float time) {
    std::erase_if(copies_, [&](const Copy& c) {
        const sim::Entity* e = world.entity(c.victim);
        return !e || e->removed();
    });
    for (Copy& c : copies_) {
        if (time < c.next_think) {
            continue;
        }
        c.next_think = time + kThink;
        // The victim's activity (+0xfec), and its own sequence for it
        // (SelectWeightedSequence, 0x100125c1): a new one only when it
        // differs from what it plays (0x1018e3d4).
        const NpcActions::Playing* playing = actions.playing(c.victim);
        const std::string activity = playing && !playing->activity.empty() ? playing->activity : "ACT_IDLE";
        const auto file = actions.model(c.model);
        if (!file) {
            continue;
        }
        const formats::MdlSequence* pick = nullptr;
        int total = 0;
        for (const formats::MdlSequence& s : file->sequences) {
            if (s.animation < 0 || !formats::iequals(s.activity_name, activity)) {
                continue;
            }
            const int w = std::abs(s.activity_weight);
            total += w;
            if (total == 0 || std::uniform_int_distribution<int>(0, total - 1)(rng_) < w) {
                pick = &s;
            }
        }
        if (!pick || formats::iequals(pick->label, c.sequence)) {
            continue;
        }
        c.sequence = pick->label;
        c.number = next_number_++;
        c.looping = (pick->flags & formats::sequence_flags::Looping) != 0;
        // Its cycle from 0, or from a random point up to 0.45 when random
        // (RandomFloat(0, 0.45), 0x1018e3ee).
        c.cycle = c.random ? std::uniform_real_distribution<float>(0.0f, 0.45f)(rng_) : 0.0f;
    }
}

float CopyProps::alpha(const Copy& copy, float time) {
    if (copy.fade_start < 0 || copy.fade_seconds <= 0) {
        return 1.0f;
    }
    // Approach(0, alpha, 255 / seconds x dt) each think (0x1018e632).
    return std::clamp(1.0f - (time - copy.fade_start) / copy.fade_seconds, 0.0f, 1.0f);
}

std::array<float, 3> CopyProps::colour(const Copy& copy, float time) {
    if (copy.colour_start < 0 || copy.colour_seconds <= 0) {
        return {255, 255, 255};
    }
    // Stage k (1 to 4) goes from the table's colour k - 1 to colour k over
    // a quarter of the time (0x1018e46e: each channel approached by its
    // difference over that quarter a second). OpenBL's: a straight blend;
    // the original steps each channel by whole numbers a think, so its
    // green's 0 to 9 (0.9 a think) never moves and the bats stay at the
    // third stage's (114, 0, 0).
    const float step = copy.colour_seconds * 0.25f;
    const float t = (time - copy.colour_start) / step;
    if (t >= 4.0f) {
        return kNivbed[4];
    }
    const int k = std::clamp(static_cast<int>(t), 0, 3);
    const float f = t - static_cast<float>(k);
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = kNivbed[static_cast<std::size_t>(k)][i] +
                 (kNivbed[static_cast<std::size_t>(k) + 1][i] - kNivbed[static_cast<std::size_t>(k)][i]) * f;
    }
    return out;
}

} // namespace openbl::game
