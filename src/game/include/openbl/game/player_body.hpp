#pragma once

// The player's body as third person shows it (docs/CAMERA.md#the-players-body):
// the clan template's model for the character's gender and armour, and the
// sequence it plays as it moves.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"

#include <string>

namespace openbl::game {

// The template's M_Body<armor> or F_Body<armor> ("Player_<clan>" in
// clandoc000.txt), as a normalised game path; empty if it names none.
std::string player_body_model(const sim::Rules& rules, const sim::Character& character, int armor = 0);

// What the body plays: a sequence (by label), the direction of travel
// relative to its facing (the move_yaw pose parameter, degrees, left
// positive), and its ground speed, which the sequence's playback follows.
struct BodyAnimation {
    std::string sequence;
    float move_yaw = 0.0f;
    float speed = 0.0f;
};

// Picks the body's sequence from how the player moves: standing (idle01),
// walking, running, crouched (crouch, sneak while moving), jumping, falling
// and landing.
class BodyAnimator {
public:
    // `facing`: the body's yaw in degrees. `walk_speed`, `run_speed`: the
    // player's; above halfway between them it runs.
    BodyAnimation update(const formats::Vec3& velocity, float facing, bool on_ground, bool crouched, float walk_speed,
                         float run_speed, float seconds);

private:
    float airborne_ = 0.0f; // Seconds off the ground.
    bool jumped_ = false;   // Left the ground going up.
    float landing_ = 0.0f;  // Seconds of "land" left to play.
};

} // namespace openbl::game
