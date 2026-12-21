#pragma once

// The summoned creatures that copy a power's victim (vampire.dll's
// activity_copy_prop, CActivityCopyProp; docs/scripting/disciplines.md#the-summoned-creatures):
// the Ravens' five ravens, the Spectral Wolves' wolf and the Bloodsuckers'
// bats. The victim's schedule makes them (TASK_ACTIVITY_COPY_PROP_SPAWN,
// 0x1018e790), each standing where the victim stood; each think (every
// 0.1 s, 0x1018e330) a copy plays its own model's sequence for the
// victim's activity, so the ravens circle and the wolf mauls as the victim
// writhes. They fade (_FADEOUT, 0x1018eb50), the bats turn from white to
// blood red (_NIVBED_COLOR, 0x1018ec20), and they go with the schedule
// (_CLEAR, 0x1018e910).

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace openbl::sim {
class World;
}

namespace openbl::game {

class NpcActions;

class CopyProps {
public:
    struct Spawn {
        std::string model;
        int count = 1;        // TASK_ACTIVITY_COPY_PROP_SET_COUNT: 1 to 5, else 1.
        bool random = false;  // _SET_RANDOM: a new sequence starts at a random cycle.
        float forward = 0;    // _FORWARD: moved this far along the victim's facing.
        float colour = 0;     // _NIVBED_COLOR: seconds of the bats' turn to red; 0 none.
    };
    // Victim `victim`'s copies made at `time`, after any it had (the spawn
    // clears them first): `count` of them on its place, turned by 360 /
    // count degrees each from its facing.
    void spawn(const sim::World& world, sim::EntityId victim, const Spawn& spawn, float time);
    // Its copies' random start off or on (_SET_RANDOM 0 before the ravens' fade).
    void set_random(sim::EntityId victim, bool random);
    // Its copies fading out over `seconds` from `time` (_FADEOUT): alpha
    // falls 255 / seconds a second. Those already fading go on as they were.
    void fade(sim::EntityId victim, float seconds, float time);
    // Its copies gone (_CLEAR, and the schedule broken off: the
    // ACTIVITY_COPY_PROP_CLEAN flag).
    void clear(sim::EntityId victim);
    void clear_all() { copies_.clear(); }
    // To `time`: each copy's think, every 0.1 s. A copy whose victim is gone
    // goes too.
    void update(const sim::World& world, NpcActions& actions, float time);

    struct Copy {
        std::uint32_t key = 0; // Its own number from 1, for the renderer.
        sim::EntityId victim = sim::kNoEntity;
        std::string model;
        formats::Vec3 position{};
        float yaw = 0;
        // What it plays: its sequence's label (empty until its first think),
        // a number new with each sequence started, where in its cycle it
        // began, whether it loops.
        std::string sequence;
        std::uint32_t number = 0;
        float cycle = 0;
        bool looping = false;
        bool random = false;
        float next_think = 0;
        float fade_start = -1, fade_seconds = 0;
        float colour_start = -1, colour_seconds = 0;
    };
    const std::vector<Copy>& copies() const { return copies_; }
    // How opaque it is at `time`, 0 to 1.
    static float alpha(const Copy& copy, float time);
    // Its render colour at `time`, 0 to 255 each: white but for the bats'
    // turn, through the table at 0x1058d1b0 a quarter of its time a step.
    static std::array<float, 3> colour(const Copy& copy, float time);

private:
    std::vector<Copy> copies_;
    std::uint32_t next_key_ = 1;
    std::uint32_t next_number_ = 1;
    std::mt19937 rng_{0xc0b1};
};

} // namespace openbl::game
