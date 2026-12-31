#pragma once

// Feeding (docs/scripting/feeding.md), as vampire.dll runs it: the feed key
// takes the character in front of the player (LookForGrappleVictim), the
// attempt may be resisted (AttemptFeed, ResistsFeeding), and while it lasts
// the victim's blood passes to the player in pulses that come faster and
// faster (FeedBegin, Feed), healing the player, the victim's health falling
// with its blood until it dies drained.

#include "openbl/sim/script_host.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/vdata.hpp"

#include <random>

namespace openbl::sim {

class World;
class Player;
class Character;

// An entity's character template: the player's clan's, an NPC's
// stattemplate (else NPCGeneric).
formats::CharTemplate template_of(const World& world, EntityId id);

// The victim the feed key would take: the character a box 8 units each way,
// swept from the eyes to 32 units ahead and 32 below along the view, hits
// (alive, a character with a sheet); failing that, the nearest living rat
// (npc_VRat) within rat_feed_radius (120 units) and rat_feed_arc (90
// degrees, 45 each side of the view's yaw) that the eyes can see; kNoEntity
// if none.
EntityId find_feed_victim(World& world, const Player& player, float pitch, float yaw);

// A rat (the original's Classify 13): fed on with the ACT_RAT_FEED_
// activities, as grapple type 6.
bool rat_victim(const World& world, EntityId victim);

// FeedBegin's bonus: the points the first pulse gives over its one, the sum
// of the player's "Damage N" trait effects on BloodPool (History (Lowborn)'s
// 2, History (Blunt Fangs)' -2), where the player's Fx_Feed_Bonus_Opp_Gender
// asks a victim of the other sex and Fx_Feed_Bonus_Tramps a victim whose
// template is a "Tramp" (bums, hookers) or else gives nothing. A penalty
// skips that many points of the pulses to come, never past the victim's
// last (bonus + its blood >= 1). The shipped Perv and Slut histories set
// the sex gate over no bonus at all: OpenBL gives them the point the gate
// implies, the original none.
int feed_bonus(const Character& me, const Character& them, const formats::CharTemplate& theirs);

// The grapple update's choice of release (CBasePlayer virtual 0x6a8,
// 0x10165790): the player is thrown off (RELEASE_PC_FLYBACK) when a hull the
// victim's size, swept from where it stands to 100 units behind its facing,
// is blocked (or starts in something): with its back near a wall the victim
// shoves the player away instead of stumbling back.
bool thrown_back(const World& world, EntityId victim, EntityId player);

enum class FeedAttempt {
    Fed,         // Feeding began.
    NoVictim,    // Nothing to feed on.
    NotFeedable, // Not a victim (dead, drained, "NoBiting"), or the player feeding or vomiting already.
    Resisted,    // It fought the player off (Feed_Attempt_Failed).
    Refused,     // Its way into the grapple refused it (a burning ghoul croucher, Npc::enter_grapple).
};

// SeductiveFeed (the characters' Python method, 0x10198150;
// docs/scripting/feeding.md#seduction): the player takes `victim` in the
// seductive embrace (StartGrappleAttack's type 2) and feeds, unless either
// is in an embrace already: the player feeding or vomiting (OpenBL's NPCs
// feed on no one). No resisting and no NoBiting: the original asks neither
// (AttemptFeed is not called). The feed then goes as any other (the
// pulses, the key letting go), but the grab is no criminal act, the pulses
// neither criminal nor supernatural ones (StartGrappleAttack, 0x10329061;
// Feed, 0x1033a762), and it makes no noise.
FeedAttempt seductive_feed(World& world, Player& player, EntityId victim);

// Whether `id` is someone alive with blood the player can take: no vampire,
// no animal, and not a template's "NoBiting". For OpenBL's Hungry Hearts
// (docs/AUDIO.md#hungry-hearts).
bool prey(World& world, EntityId id);

// Blood packs (item_type "bloodpack": item_g_bloodpack, item_g_bluebloodpack;
// docs/scripting/feeding.md#blood-packs), drunk as their PrimaryAttack drinks
// them (CBloodPack 0x103fc060, CBlueBloodPack 0x103fc4e0): not while the pool
// is full and the character unhurt (IsBloodPoolFull, no Health damage); else
// their bloodpoints_restored points, each a point of blood (up to the pool's
// Max) that heals VampFeedingHeal_Info's BloodToHealthRatio, until the pool
// is full; the pack is used up. Elder Vitae (item_g_eldervitaepack,
// CElderVitaePack 0x103fc940; its file names no points) fills the pool and
// heals 250. False (nothing done) if it cannot be drunk.
bool can_drink_blood_pack(const Character& character);
bool drink_blood_pack(World& world, Character& character, std::string_view item);

// The Odious Chalice (item_p_occult_regen, occult_power "regen";
// docs/scripting/characters.md#occult-items). Carried, each kill of the
// character's counts down (Event_TookLife, vampire.dll 0x1017fb30, through
// 0x1032c580 to COccultRegen's 0x103f9160): at 0 it starts again from
// Occult_Regen_Kill_Count (5) and holds a blood point more, up to
// Occult_Regen_Max_Blood (10). It starts at 0, so the first kill fills one.
void chalice_kill(Character& character);
// Its Use (the inventory's, occult_regen_trigger, 0x103f9240, 0x103f91d0):
// each point it holds a point of blood (IncBloodPool) that heals
// BloodToHealthRatio. *OpenBL's:* only while the pool is not full or the
// character is hurt (blood packs' test), the rest kept; the original pours
// every point, wasted past the pool's top. False (nothing) when it holds
// none, is not carried, or nothing would take it.
bool can_drink_chalice(const Character& character);
bool drink_chalice(World& world, Character& character);

// The player tries to feed on `victim` (`fighting`: the victim fights the
// player, the only time an NPC resists). Out of a fight it always works;
// fighting, the victim rolls its Hacking feat (the original's NPC feed
// resistance) at difficulty 6 and holds the player off if its successes
// reach the player's Close_Combat_Brawl. Fed: the player feeds until
// Player::stop_feeding or the victim is drained. Neither a Ventrue nor bad
// blood refuses it: what they cost comes as the feed ends
// (docs/scripting/feeding.md#after-the-feed; Player::stop_feeding).
FeedAttempt attempt_feed(World& world, Player& player, EntityId victim, bool fighting, std::mt19937& rng);

} // namespace openbl::sim
