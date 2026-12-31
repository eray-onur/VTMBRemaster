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
// The same as the clan's table spells it, capitals and all: what scripts read
// as `pc.model`, and mods compare with the table's spelling (vampire.dll keeps
// the string as it is, 0x101d40e8).
std::string player_model_name(const sim::Rules& rules, const sim::Character& character, int armor = 0);

// What the body plays: a sequence (by label), the direction of travel
// relative to its facing (the move_yaw pose parameter, degrees, right
// positive), and its ground speed, which the sequence's playback follows.
struct BodyAnimation {
    std::string sequence;
    float move_yaw = 0.0f;
    float speed = 0.0f;
    // Changes when the sequence starts over (an attack again).
    std::uint32_t restart = 0;
    // How fast a sequence that does not keep pace with `speed` plays, before
    // Celerity (0: held, as a climb with the player still on the rungs).
    float rate = 1.0f;
};

// Picks the body's sequence from how the player moves: standing (idle01),
// walking, running, crouched (crouch, sneak while moving), leaping or hopping,
// falling and landing.
class BodyAnimator {
public:
    // `facing`: the body's yaw in degrees. `jumping`: off the ground by a
    // jump. `walk_speed`: the player's forward walk; `wish_speed`: the speed
    // the controls ask for (sim::Player::wish_speed). `water_level`: 0 dry
    // to 3 under (swimming from 2). `ladder`: non-zero on a ladder.
    // vampire.dll's choice (CVampirePlayer::SetAnimation, 0x10164870;
    // docs/CAMERA.md).
    BodyAnimation update(const formats::Vec3& velocity, float facing, bool on_ground, bool jumping, bool crouched,
                         float walk_speed, float wish_speed, float seconds, int water_level = 0, int ladder = 0);

private:
    // In the air, as vampire.dll's m_VAirMovement tells it: a leap (a
    // running jump), a hop going up then down (a standing one), or a fall;
    // flung higher than a jump goes, rising (Maintain) then coming down
    // (Descent), which are OpenBL's.
    enum class Air { None, Leap, HopUp, HopDown, Falling, Maintain, Descent };
    Air air_ = Air::None;
    bool was_on_ladder_ = false; // On a ladder at the last update.
    float airborne_ = 0.0f;    // Seconds off the ground.
    float fall_speed_ = 0.0f;  // Downwards, as it lands.
    bool hard_ = false;        // The landing is a hard one.
    bool moving_ = false;
    float move_yaw_ = 0.0f;
    float landing_ = 0.0f;  // Seconds of "land" left to play.
};

} // namespace openbl::game
