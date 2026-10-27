#pragma once

// Feeding (docs/scripting/feeding.md), as vampire.dll runs it: the feed key
// takes the character in front of the player (LookForGrappleVictim), the
// attempt may be resisted (AttemptFeed, ResistsFeeding), and while it lasts
// the victim's blood passes to the player in pulses that come faster and
// faster (FeedBegin, Feed), healing the player, the victim's health falling
// with its blood until it dies drained.

#include "openbl/sim/script_host.hpp"
#include "openbl/formats/bsp.hpp"

#include <random>

namespace openbl::sim {

class World;
class Player;

// The victim the feed key would take: the character a box 8 units each way,
// swept from the eyes to 32 units ahead and 32 below along the view, hits
// (alive, a character with a sheet); kNoEntity if none.
EntityId find_feed_victim(World& world, const Player& player, float pitch, float yaw);

enum class FeedAttempt {
    Fed,           // Feeding began.
    NoVictim,      // Nothing to feed on.
    NotFeedable,   // Not a victim (dead, drained, "NoBiting", already feeding).
    Sated,         // The player's blood is full (Feed_Failed_Sated).
    NotBlueblood,  // A Ventrue, and the victim no blue blood (Feed_Failed_Not_Blueblood).
    BadBlood,      // The victim's blood is bad (Feed_Failed_BadBlood).
    Resisted,      // It fought the player off (Feed_Attempt_Failed).
};

// The player tries to feed on `victim` (`fighting`: the victim fights the
// player, the only time an NPC resists). Out of a fight it always works;
// fighting, the victim rolls its Hacking feat (the original's NPC feed
// resistance) at difficulty 6 and holds the player off if its successes
// reach the player's Close_Combat_Brawl. Fed: the player feeds until
// Player::stop_feeding or the victim is drained.
FeedAttempt attempt_feed(World& world, Player& player, EntityId victim, bool fighting, std::mt19937& rng);

} // namespace openbl::sim
