#pragma once

// Feeding's paired animation (docs/scripting/feeding.md#the-embrace), as
// vampire.dll's StartGrappleAttack sets it up: the player turns to the
// victim; from behind (the two facing within 90 degrees of each other) or
// in front, whichever both models have, the other side failing that; each
// plays its side of ACT_FEEDING_<phase>_ATTACKER_<TALL|SHORT>VICTIM_<FRONT|BACK>
// and ..._VICTIM_<TALL|SHORT>ATTACKER_..., a man being tall and a woman
// short (GetGrappleSize). Both stand on one origin: the victim's, less its
// first frame's Bip01 offset turned to the player's facing, so the victim's
// body stays where it was. The phases change as a sequence ends: engage,
// then the bite if the player feeds (else RELEASE); the bite and each round
// of the feed loop lead to the loop again while the player feeds, else to
// FEED_RELEASE. Either release is RELEASE_PC_FLYBACK, the victim throwing
// the player off, when its back is to a wall (sim::thrown_back); the
// player's feet follow where the body landed. A rat (grapple type 6) plays
// ACT_RAT_FEED_ENGAGE, _LOOP and _RELEASE instead, with no bite.
//
// The drinking keeps to the player's sequences' events, as the original's
// does (docs/scripting/feeding.md#the-bite): 4007 puts the teeth in
// (sim::Player::bite), 4006 lets go (stop_feeding), a victim drained dying
// there, partway through its release.
//
// A zombie's grab (docs/scripting/zombies.md#the-grab) is the same grapple,
// type 8, the player still its "attacker" (BeFedOnByZombie, 0x10168700):
// ACT_ZOMBIE_FEEDING_<phase>..., the phases as the feed's with "the player
// feeds" read as "the player is still held" (0x10165f20). Its activities'
// numbers run the other way round for the grab, the bite and the loop, so
// there the player plays the VICTIM side and the zombie the ATTACKER's; in
// the releases the player plays the ATTACKER side and the zombie the
// VICTIM's, whose motion carries it off.

#include "openbl/game/camera.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/player_view.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace openbl::game {

// The feeding camera (client.dll 0x100fe7f0 and its camfeed_ ConVars), `t`
// seconds after feeding began (the client's rate, 1): it turns from the
// player's yaw when it began at camfeed_yaw (50) degrees a second, its
// pitch rises as camfeed_pitch (80) x (1 - camfeed_pitch_pow1 (2) ^
// (camfeed_pitch_pow2 (-0.35) t)), held to camfeed_pitch_max (60), and it
// draws back from the eyes along its view by camfeed_forward_base (-50) x
// t ^ camfeed_forward_pow (0.5) units, looking at them.
CameraView feeding_view(const formats::Vec3& eye, float start_yaw, float t);
// The seduction camera (the same function's camseduct_ ConVars, 0x100fea97),
// `t` seconds after the seductive embrace began, times camseduct_speedmult
// (1): it turns from the player's yaw when it began by camseduct_yaw (-58)
// x t ^ camseduct_yaw_pow (1.2) degrees; level for camseduct_pitch_max1 (8)
// seconds, it then looks down camseduct_pitch (10) degrees a second, held
// to camseduct_pitch_max (60); it draws back from the eyes along its view
// by camseduct_forward_base (-40) x max(t + camseduct_forward_powm1 (-7),
// camseduct_forward_powm2 (1)) ^ camseduct_forward_pow (0.5) units.
CameraView seduction_view(const formats::Vec3& eye, float start_yaw, float t);
// The same camera when the player is dead (the player's flag 0x400): the
// same angles, drawn back by camdead_forward_base (-50) x t ^
// camdead_forward_pow (1).
CameraView death_view(const formats::Vec3& eye, float start_yaw, float t);
// The client's easing into such a camera and out of it (0x100fe600): a
// fraction moving 2 a second, smoothstepped ((3 - 2f) f^2); the camera's
// offset from the eyes eased in its angles (the yaw the short way) and its
// length, the view's angles likewise. f 0: `from`, 1: `to`.
CameraView blend_views(const formats::Vec3& eye, const CameraView& from, const CameraView& to, float f);

// *OpenBL's* (the owner's wish): what keeps those cameras out of the walls,
// where the original's go through them. The camera stays on the line from the
// eyes to where it would be, no further out than there is room for its box.
// A wall it is coming to has it draw in ahead, and once past it goes out
// again, both at kSpeed at most, so the picture does not jump.
class CircleRoom {
public:
    // `view` held in; `later(s)`: where it would be `s` seconds on.
    CameraView hold(const formats::Vec3& eye, CameraView view, const std::function<formats::Vec3(float)>& later,
                    float seconds, const CameraTrace& trace);
    void reset() { room_.reset(); }
    static constexpr float kSpeed = 160.0f; // Units a second.
    static constexpr float kAhead = 0.6f;   // How far ahead it looks, in seconds.

private:
    std::optional<float> room_; // How far out it may be.
};

class FeedAnimation {
public:
    // Reads its models through `models`' cache (the victim's are its too).
    explicit FeedAnimation(NpcActions& models) : models_(models) {}

    // Reads a model and its includes ahead (the player's body, so the
    // first embrace does not stop the game to read them).
    void preload(const std::string& model) { find(model, {}); }

    // The player (body model `player_model`) takes hold of `victim`: both
    // turned and placed, the engagement started. False (nothing done) if
    // the models lack the activities on both sides.
    // `seductive`: SeductiveFeed's embrace (StartGrappleAttack's type 2,
    // ACT_SEDUCTIVE_...): the grab, the loop while the player feeds, then
    // the release, the victim left mesmerized if it has blood left
    // (RELEASE_TO_MEZ), else plain (0x10165ae0).
    bool start(sim::World& world, NpcActions& actions, sim::Player& player, const std::string& player_model,
               sim::EntityId victim, float time, bool seductive = false);
    // A zombie has the player grab it (the grapple of type 8): both turned
    // and placed as for a feed, the engagement started. False (nothing done)
    // if the models lack the activities on both sides. update()'s `feeding`
    // is then whether the player is still held (sim::Player::held).
    bool start_zombie(sim::World& world, NpcActions& actions, sim::Player& player, const std::string& player_model,
                      sim::EntityId zombie, float time);
    // Each frame (`feeding`: the player still feeds): what the player's body
    // plays now; empty once the release is over. The player's bite and the
    // feed's end come of it (above); what the blood costs is left to the
    // caller, once it is over (sim::Player::end_feed).
    struct Body {
        std::string sequence;
        std::uint32_t restart = 0;
    };
    std::optional<Body> update(sim::World& world, NpcActions& actions, bool feeding, float time);
    bool active() const { return victim_ != sim::kNoEntity; }
    sim::EntityId victim() const { return victim_; }
    // The player's facing while it lasts.
    float yaw() const { return yaw_; }
    // A rat is being fed on.
    bool rat() const { return rat_; }
    // The seductive embrace.
    bool seductive() const { return seductive_; }
    // A zombie's grab.
    bool zombie() const { return zombie_; }
    // The release playing throws the player off.
    bool thrown() const { return thrown_; }

private:
    struct Found {
        std::string label;
        float duration = 0;
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t index = 0;
    };
    std::optional<Found> find(const std::string& model, const std::string& activity);
    // ACT_<FEEDING|RAT_FEED>_<phase>_<role>... for the side and sizes chosen.
    std::string attacker(std::string_view phase) const;
    std::string victim_activity(std::string_view phase) const;
    // `victim`: the victim plays its side too (moving by its root motion if
    // `moving`).
    void begin(std::string_view phase, sim::World& world, NpcActions& actions, float time, bool loop,
               bool victim = true, bool moving = false);
    // `plain`: the release when the victim keeps its feet (RELEASE,
    // FEED_RELEASE); thrown back, RELEASE_PC_FLYBACK.
    void release(std::string_view plain, bool dead, sim::World& world, NpcActions& actions, float time);
    // The next phase, the sequence playing being over. `drinks`: feeding on,
    // the victim with blood left.
    void advance(sim::World& world, NpcActions& actions, bool feeds, bool drinks, bool dead, float time);
    // The teeth in, or let go, if their time has come.
    void fire_events(sim::World& world, float time);
    // The fly-back over: the player stands where its body landed (the
    // sequence's last Bip01 offset from its first, turned to the facing),
    // if nothing is in the way.
    void land(sim::World& world);

    NpcActions& models_;
    sim::EntityId victim_ = sim::kNoEntity;
    std::string player_model_, victim_model_;
    std::string prefix_ = "FEEDING";                 // RAT_FEED for a rat, SEDUCTIVE for the seduction.
    std::string attacker_size_, victim_size_, side_; // TALLVICTIM, TALLATTACKER, BACK.
    float yaw_ = 0;
    formats::Vec3 stood_{}; // Where the player stood as it began.
    bool rat_ = false, thrown_ = false, seductive_ = false, zombie_ = false;
    bool partner_male_ = true, player_male_ = true;
    enum class Phase { Engage, Bite, Loop, Release } phase_ = Phase::Engage;
    float phase_start_ = 0, phase_length_ = 0;
    std::optional<float> bite_at_, let_go_at_; // When this sequence's events come; empty: none, or past.
    Body body_;
    std::optional<Found> body_found_; // The attacker's sequence playing.
    std::uint32_t number_ = 0x40000000u;
};

} // namespace openbl::game
