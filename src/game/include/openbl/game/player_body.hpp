#pragma once

// The player's body as third person shows it (docs/CAMERA.md#the-players-body):
// the clan template's model for the character's gender and armour, and the
// sequence it plays as it moves.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"

#include <cstdint>
#include <string>

namespace openbl::game {

// The template's M_Body<armor> or F_Body<armor> ("Player_<clan>" in
// clandoc000.txt), as a normalised game path; empty if it names none.
std::string player_body_model(const sim::Rules& rules, const sim::Character& character, int armor = 0);

// What the body plays: a sequence (by label), the direction of travel
// relative to its facing (the move_yaw pose parameter, degrees, right
// positive), and its ground speed, which the sequence's playback follows.
struct BodyAnimation {
    std::string sequence;
    float move_yaw = 0.0f;
    float speed = 0.0f;
    // Changes when the sequence starts over (an attack again).
    std::uint32_t restart = 0;
};

// Picks the body's sequence from how the player moves: standing (idle01),
// walking, running, crouched (crouch, sneak while moving), leaping or hopping,
// falling and landing.
class BodyAnimator {
public:
    // `facing`: the body's yaw in degrees. `jumping`: off the ground by a
    // jump. `walk_speed`, `run_speed`: the player's; it runs once clearly
    // faster than halfway between them, and walks once clearly slower.
    // `swimming`: waist-deep or more (swim moving, treadwater still).
    // `ladder`: on a ladder: 1 climbing up, -1 down, 2 hanging (ladder_up,
    // ladder_down, the climb's pace following the rise).
    BodyAnimation update(const formats::Vec3& velocity, float facing, bool on_ground, bool jumping, bool crouched,
                         float walk_speed, float run_speed, float seconds, bool swimming = false, int ladder = 0);

private:
    // In the air, as vampire.dll's m_VAirMovement tells it: a leap (a
    // running jump), a hop going up then down (a standing one), or a fall.
    enum class Air { None, Leap, HopUp, HopDown, Falling };
    Air air_ = Air::None;
    float airborne_ = 0.0f;    // Seconds off the ground.
    float fall_speed_ = 0.0f;  // Downwards, as it lands.
    bool hard_ = false;        // The landing is a hard one.
    bool moving_ = false;
    bool running_ = false;
    float move_yaw_ = 0.0f;
    float landing_ = 0.0f;  // Seconds of "land" left to play.
};

} // namespace openbl::game
