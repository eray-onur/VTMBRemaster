#pragma once

// The player: a box that walks the map's collision, moved each frame by a
// command from the client (Source's ground movement: friction, acceleration
// towards the wished direction, gravity, sliding along walls, stepping up
// stairs and staying on the ground going down them, jumping and crouching).
//
// The numbers are vampire.dll's (sv_gravity 800, sv_friction 4,
// sv_accelerate 10, sv_stopspeed 16, sv_stepsize 18); the jump is rules.txt's; the walk,
// run and crouch speeds are the body's own animations', as vampire.dll
// reads them (PlayerPaces; docs/scripting/movement.md#speeds).

#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/entity.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {
struct SurfaceProperty;
}

namespace openbl::sim {

// One frame of the client's controls.
struct UserCommand {
    float forward = 0; // -1..1
    float side = 0;    // -1..1, right positive.
    float yaw = 0;     // Degrees; where "forward" points.
    float pitch = 0;   // Degrees, down positive (Source's); swimming and ladders follow it.
    bool jump = false;
    // The sneak key, held down or not. Its press changes the stance
    // (Player::move); holding it does nothing more.
    bool crouch = false;
    bool walk = false; // Slow walk instead of running.
    // +moveup and +movedown (-1..1): swimming straight up or down at
    // cl_upspeed, 320 units a second, as Source's water move adds the
    // command's upmove (client.dll's cl_upspeed, 0x101018b0).
    float up = 0;
    // An animation moving the player: its velocity over the ground is
    // this, whatever the controls.
    std::optional<std::array<float, 2>> driven;
    // With it, the motion's speed upward: `driven` is then a sequence's root
    // motion as the original moves a player by one (a melee attack, a
    // blocked blow's recoil), which is no faster than the player's fastest
    // pace. CPlayerMove::SetupMove (vampire.dll 0x10186120) makes the
    // motion over the frame the command's forward, side and up moves;
    // CGameMovement::CheckParameters (0x1011f140) scales the three so that
    // together they are within maxspeed (the fastest of the walk, run and
    // sneak paces); the walk (0x1012150b) takes the result as the velocity,
    // with no acceleration. So a lunge whose animation leaps at 1,500 units
    // a second carries the player at about 208. Unset: `driven` as it is
    // (the frenzy's run, which copies the shadow's own place).
    std::optional<float> driven_up;
    // The guard up: the player stands still while on the ground
    // (docs/scripting/melee.md#standing-in-the-guard).
    bool guard = false;
};

// The player's speeds the way vampire.dll has them (docs/scripting/movement.md#speeds;
// CVampirePlayer's tables, filled by 0x10350620, read by client.dll's
// CreateMove, 0x10102a50): for each of the eight ways the keys move, the
// velocity of the body's animation for that way. A pace's entries are its
// move blend's columns 0 to 7 (move_yaw -180 to 135: back, back-left, left,
// forward-left, forward, forward-right, right, back-right); `forward` is the
// velocity along the facing, `side` to its right.
struct Pace {
    std::array<float, 8> forward{}, side{};
};
struct PlayerPaces {
    Pace walk;  // ACT_WALK, times sv_walkscale (1).
    Pace run;   // ACT_RUN, times sv_runscale (1).
    Pace sneak; // ACT_SNEAK, crouched, times sv_sneakscale (2.3).
    float max = 0; // The fastest of them all: no wish is faster.
    // The column the keys pick: forward and side as the controls give them
    // (signs; right positive); -1 for none.
    static int column(float forward, float side);
};
// The activities the paces are read from, each tried in order until the
// model has one that is a nine-column move blend: the item in hand's
// translation of ACT_WALK, ACT_RUN and ACT_SNEAK (vampire.dll 0x10350620
// asks the player's translation, slots 0x5dc, 0x5f4 and 0x5e0, before it
// looks the sequence up: ACT_WALK_KATANA with a katana), the plain one last.
struct PaceActivities {
    std::vector<std::string> walk{"ACT_WALK"}, run{"ACT_RUN"}, sneak{"ACT_SNEAK"};
    bool operator==(const PaceActivities&) const = default;
};

struct MoveSettings {
    float gravity = 800; // sv_gravity, which fall damage reckons with.
    // The player falls at this much of it: measured in the original (600
    // units/s² as cl_showpos reads), rules.txt's JumpGravityMultiplier.
    float gravity_scale = 0.75f;
    float friction = 4;
    // sv_stopspeed: Bloodlines' 16 (vampire.dll 0x1042c8a0), not Source's 100,
    // under which the slow paces (a 24 units/s strafe) could not be reached.
    float stop_speed = 16;
    float accelerate = 10;
    float air_accelerate = 10;
    float air_speed_cap = 30; // How much the air control may add (Source's 30).
    float step_size = 18;
    // Without paces (a body model with no move blends, or none): one speed
    // each way, OpenBL's provisional ones. With paces these become their
    // forward speeds, for what asks for one number (the body's walk and
    // run, swimming).
    float run_speed = 190;
    float walk_speed = 90;
    float crouch_speed = 70;
    float back_scale = 0.6f; // sv_backspeed; not with paces, whose backward speeds are their own.
    std::optional<PlayerPaces> paces;
    // rules.txt's Jumping: BaseJumpVelocity, and JumpHoldTime, how long
    // holding the button keeps the jump rising at that speed (vampire.dll's
    // CheckJumpButton, 0x101226b0). Tapped: 0.62 s in the air, 28 units
    // high; held: 0.82 s, 65 units.
    float jump_speed = 185;
    float jump_hold = 0.2f;
    // Swimming (vampire.dll's WaterMove, 0x101200c0;
    // docs/scripting/movement.md#water): its share of the keys' speed, and
    // how fast an idle swimmer rises to the surface or settles back into it.
    // The friction and the acceleration are the ground's; vampire.dll reads
    // neither sv_waterfriction nor sv_wateraccelerate.
    float swim_scale = 0.8f;
    float water_drift = 40;
    // rules.txt's Ladder: LadderClimbSpeedVertical (forward and back, and
    // the push off at the foot) and LadderClimbSpeedHorizontal (left and
    // right); vampire.dll reads them at 0x101e68f9 (its defaults, 150 and
    // 75, are not the shipped file's). As for the jump, OpenBL takes the
    // shipped values rather than reading the file.
    float ladder_climb = 100;
    float ladder_strafe = 50;
};

// The paces of a body model (and the models it includes): its ACT_WALK,
// ACT_RUN and ACT_SNEAK sequences with move blends of nine columns. Nothing
// if it has none of them so.
// sv_walkscale, sv_runscale and sv_sneakscale (vampire.dll 0x103508b0) are
// what the sequences' own paces are taken times.
struct PaceScales {
    float walk = 1.0f, run = 1.0f, sneak = 2.3f;
    bool operator==(const PaceScales&) const = default;
};
std::optional<PlayerPaces> read_paces(const World& world, std::string_view model,
                                      const PaceActivities& activities = {}, const PaceScales& scales = {});

class Player final : public Entity {
public:
    Player(EntityId id, const formats::Vec3& feet);

    // Runs one command for `dt` seconds.
    void move(World& world, const UserCommand& cmd, float dt);
    // Puts the player at `feet`, lifted out of anything solid (up to 64
    // units); false if there was no room (it is then left at `feet`).
    bool teleport(World& world, const formats::Vec3& feet);
    // Stood in a grapple at `feet`, on its partner's spot, whether they fit
    // there or not (a feed, a stealth kill, a zombie's hold).
    void enter_grapple(World& world, const formats::Vec3& feet);
    // The grapple over (LeaveGrappleState, 0x10329a70): the player's hull is
    // swept from where they stood before it (`stood`) to where it holds them
    // and left where something stops it, on the floor there; back at `stood`
    // if they fit nowhere (docs/scripting/feeding.md#where-it-leaves-the-player).
    void leave_grapple(World& world, const formats::Vec3& stood, EntityId partner);
    // Whom the player holds in a stealth kill, as long as it lasts: no
    // frenzy begins meanwhile (sim::Frenzy).
    void set_stealth_victim(EntityId victim) { stealth_victim_ = victim; }
    EntityId stealth_victim() const { return stealth_victim_; }

    // Put where the player's controller NPC is, facing as it faces
    // (World::follow_controller): no lifting out of anything, no falling.
    void follow(World& world, const formats::Vec3& feet, float yaw);
    // ImmobilizePlayer (events_player): the player looks about but does not
    // walk or jump, until MobilizePlayer.
    bool immobile = false;

    // A teleport that turns the view too (point_teleport): the yaw to look
    // along, until the client takes it.
    // `pitch`: how far down to look, as the maps' angles have it; none: as
    // they looked (a trigger_teleport's landmark).
    void turn_view(float yaw, std::optional<float> pitch = 0.0f) {
        view_yaw_ = yaw;
        turned_pitch_ = pitch;
    }
    std::optional<float> take_view_yaw() { return std::exchange(view_yaw_, std::nullopt); }
    std::optional<float> turned_pitch() const { return turned_pitch_; } // That turn's.

    const formats::Vec3& feet() const { return feet_; }
    const formats::Vec3& velocity() const { return velocity_; }
    // Stopped where it stands: no speed over the ground (a conversation
    // beginning; OpenBL's).
    void stop() {
        velocity_[0] = 0;
        velocity_[1] = 0;
    }
    // Thrown (a flying knockback): off the ground at this velocity.
    void launch(const formats::Vec3& velocity) {
        velocity_ = velocity;
        on_ground_ = false;
        jumping_ = false;
    }
    // Its velocity set outright (a trigger_push in water, or pushing once).
    void set_velocity(const formats::Vec3& velocity) { velocity_ = velocity; }
    // Stops where it stands, swims or climbs, as a window opens over the game
    // (docs/UI.md#windows-and-the-game). In the air it flies on.
    void halt() {
        if (on_ground_ || on_ladder() || water_level() > 1) {
            velocity_ = {};
        }
    }
    // A trigger_push's push (CTriggerPush::Touch, vampire.dll 0x101c8c40):
    // the base velocity (m_vecBaseVelocity, FL_BASEVELOCITY), added to what
    // others pushed it by since its last move. Pushed up while on the ground,
    // it leaves the ground a unit up. Its next move carries it along: the
    // flat part added to its velocity for the move and taken back out after
    // (Source's WalkMove and AirMove, 0x101204f6), the upward part added to
    // its velocity times the step (StartGravity, 0x10123eab). Not swimming
    // nor on a ladder, which take none; then it is gone, until pushed again.
    void add_base_velocity(World& world, const formats::Vec3& push);
    const formats::Vec3& base_velocity() const { return base_velocity_; }
    // A trigger_push in water sets the velocity. *OpenBL's:* several touched
    // in one step act together, along each axis the strongest of them; in
    // the original the last touched is the only one (TriggerPush, triggers.cpp).
    void push_in_water(const formats::Vec3& push);
    // The room type a trigger_environmental_audio gives it while touched
    // (CBasePlayer +0x1e08, set with the frame at +0x1e0c by 0x101753a0;
    // -1 none), and the room DSP it sends the client each update
    // (0x10175290): -1 again five frames after it was last set; above 0
    // itself; else the RoomDSP of the ambient_soundscheme that last faded in
    // (+0x1e04), 0 without one. The client makes it dsp_room.
    void set_room_type(const World& world, int room);
    int room_type() const { return room_type_; }
    int room_dsp(const World& world) const;
    // dsp_player as the player sends it each update (0x10175220): 140 in a
    // frenzy (driven by the frenzy's npc_VFrenzyShadow), 16 while the
    // Sheriff's bat screech holds it (+0x2454 bit 1: set_deafened, which
    // game::ManBat keeps while its screech lasts; not saved), 40 while
    // Obfuscate is on and its cover holds (0x10146a80:
    // m_bMeetsObfuscateRules), 15 with its eyes under water; else 0.
    int player_dsp(const World& world) const;
    void set_deafened(bool on) { deafened_ = on; }
    bool deafened() const { return deafened_; }
    // The eyes: 64 above the feet standing and 28 in sneak mode, eased from
    // one to the other while the stance changes.
    formats::Vec3 eye() const {
        return {feet_[0] + lean_[0], feet_[1] + lean_[1], feet_[2] + 64.0f - 36.0f * duck_fraction_ + lean_[2]};
    }
    // *OpenBL's:* leaning out from a wall (game::WallCover,
    // docs/scripting/wall_cover.md): how far the eyes, and what NPCs aim at,
    // are from over the feet, which stay; and the way the body faces
    // meanwhile (none: the view's). Not saved.
    void set_lean(const formats::Vec3& lean) { lean_ = lean; }
    const formats::Vec3& lean() const { return lean_; }
    void set_stand_yaw(std::optional<float> yaw) { stand_yaw_ = yaw; }
    bool on_ground() const { return on_ground_; }
    // The brush entity it stands on (a lift, a fan's blade); kNoEntity for
    // the world or none.
    EntityId ground_entity() const { return ground_entity_; }
    // A moving brush that pinned the player (World::push_characters): their
    // moves pass through it until they are clear of it.
    void pass_through(EntityId brush) { pass_through_ = brush; }
    // Moved by a pusher (World::push_characters): to `feet`, keeping its speed.
    void shove(World& world, const formats::Vec3& feet);
    EntityId passing_through() const { return pass_through_; }
    // The loose props that ended up inside the player, as this move began:
    // their moves pass through these until clear (OpenBL's;
    // docs/scripting/physics.md#a-prop-inside-the-player).
    bool slips(EntityId prop) const {
        return std::find(overlapped_.begin(), overlapped_.end(), prop) != overlapped_.end();
    }
    // How deep in water (Source's water level): 0 dry, 1 the feet, 2 the
    // waist (swimming from here), 3 the eyes.
    int water_level() const { return water_level_; }
    // The steps heard so far (rungs' and landings' too), and whether the
    // last was the left foot's: for what the steps leave (OpenBL's wet
    // footprints; docs/RENDERING.md#wet-footsteps).
    std::uint32_t steps_taken() const { return steps_taken_; }
    bool stepped_left() const { return step_left_; }
    // Climbing a ladder brush (docs/scripting/movement.md#ladders).
    bool on_ladder() const { return on_ladder_; }
    // The ladder's face, toward the player (on_ladder()).
    const formats::Vec3& ladder_normal() const { return ladder_normal_; }
    // The way the body faces: the view's yaw, but into the ladder's face on
    // one (OpenBL's: the original's first person never shows the body there).
    float body_yaw() const;
    // Off the ground because it jumped (not stepped or fallen off something),
    // until it lands.
    bool jumping() const { return jumping_; }
    // The way the body faces: the yaw of the last command (degrees).
    float facing() const { return facing_; }
    // The entity's angles: the view's, the pitch held to 90 either way, the yaw
    // from -180 to 180 (CPlayerMove::FinishMove, vampire.dll 0x10186cd1; 0x1011f427).
    formats::Vec3 angles() const;
    // The way the view points: the last command's yaw and pitch, as a unit vector.
    formats::Vec3 view_direction() const;
    // In sneak mode (docs/scripting/movement.md#sneak-mode): the short hull
    // and the sneaking pace (the original's FL_DUCKING). A press of the
    // sneak key goes into it or out of it; going down it starts when the
    // change ends, standing up it lasts until the change ends.
    bool crouched() const { return crouched_; }
    // The stance is changing (m_bDucking): going down while not crouched(),
    // standing up while crouched().
    bool changing_stance() const { return ducking_; }
    // Crouched, or on the way down (not back up): what a player who goes to
    // another map arrives as.
    bool going_crouched() const { return crouched_ != ducking_; }
    // At once in the one stance or the other (arriving in a map).
    void take_stance(bool crouched);
    // The speed the controls ask for on the ground: the command's forward
    // and side moves together (vampire.dll +0x19ec, 0x10186446), which the
    // body's walk or run goes by (0 without movement keys).
    float wish_speed() const { return wish_speed_; }
    formats::Vec3 mins() const { return {-16, -16, 0}; }
    formats::Vec3 maxs() const { return {16, 16, crouched_ ? 36.0f : 72.0f}; }

    MoveSettings settings;
    // The item in hand's walk, run and sneak (PaceActivities), for the
    // paces: read again at the next move when they change.
    void set_pace_activities(PaceActivities activities) { pace_activities_ = std::move(activities); }

    // The character sheet, once the world has rules (World::spawn_player).
    using Entity::character;
    Character* character() override { return character_ ? &*character_ : nullptr; }
    void set_character(Character character) { character_.emplace(std::move(character)); }
    // The character inputs scripts and maps send: MoneyAdd, MoneyRemove,
    // ChangeMasqueradeLevel, HumanityAdd, Bloodgain, Bloodloss and
    // AwardExperience (an award's name in experience_table.txt).
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    // Moves a quest to `state`. A state reached for the first time pays its
    // experience and money and runs its event script. The state it is in
    // already, or one it has not, changes nothing. False if there is no such
    // quest.
    bool set_quest(World& world, std::string_view title, int state);
    int quest_state(std::string_view title) const;
    // Pays a named experience award once; false if unknown or already paid.
    // The hundredths awarded; nullopt: none (unknown, or had). With a
    // world, the award's description is a line of the HUD.
    std::optional<int> award_experience(std::string_view title, World* world = nullptr);

    // Damage (openbl/sim/damage.hpp): plain (trigger_hurt) or in dice
    // (falls). Either restarts the slow healing; the events_player entities
    // fire OnPlayerTookDamage, and OnPlayerKilled when it kills. Returns the
    // points taken.
    int hurt(World& world, float amount, int bits, EntityId attacker = kNoEntity);
    // `from`: where a blast went off, if it throws them away from there and
    // not from its attacker (World::BlastThrow).
    int hurt(World& world, const DiceDamage& damage, EntityId attacker = kNoEntity,
             const std::optional<formats::Vec3>& from = {});
    // Plain damage that nothing has soaked: a fire's, a door's, a zombie's
    // bite (hurt above is also for blows whose soak is off already). As
    // hurt, but for Fortitude's part of it (OpenBL's: braced,
    // sim::unsoaked_share), which one that takes the whole of Max_Health at
    // once, meant to kill, is let through without.
    int hurt_unsoaked(World& world, float amount, int bits, EntityId attacker = kNoEntity);
    // The end of every discipline on the player (0x10147a60): those in force
    // (end_all_disciplines) and the powers' hits, Blood Shield's too. F8's
    // (vdiscipline_endall), Elysium's and the maps' and scripts' inputs'.
    void end_disciplines(World& world);
    // OpenBL's: the level of Fortitude that holds the player up
    // (DisciplineHits::fortitude_beyond), 0 for none. A blow it soaks to
    // nothing neither staggers, throws nor ends a feed.
    int braced(const World& world) const;
    bool dead() const;
    // MakePlayerUnkillable (the tutorial): damage stops short of death.
    bool unkillable = false;

    // The console's cheats (docs/UI.md#cheats). They are kept in saves and
    // through level changes, as the original keeps the player's flags and
    // move type.
    //
    // god (FL_GODMODE): CBasePlayer::OnTakeDamage (vampire.dll 0x1016307e)
    // takes nothing, before anything else of the blow (no fade, no feed broken).
    bool god = false;
    // buddha (m_debugOverlays' OVERLAY_BUDDHA_MODE; 0x10163164): a blow that
    // would leave no health leaves one point and does nothing more.
    bool buddha = false;
    // notarget (FL_NOTARGET): NPCs do not see the player (CBaseEntity::FVisible,
    // 0x100a7017; the senses' check, 0x1030fa27) nor hear its footsteps (0x1016b4b8).
    bool notarget = false;
    // npc_ignore_player (vampire.dll 0x10088be0), a script's or the
    // console's: the same to NPCs, apart from the cheat. Not saved.
    bool npcs_ignore = false;
    bool unnoticed() const { return notarget || npcs_ignore; }
    PaceScales pace_scales;
    // noclip (MOVETYPE_NOCLIP): the player flies through everything, still
    // touching triggers (CGameMovement::FullNoClipMove, 0x10122190).
    // Turning it off moves it out of anything solid it is in (the noclip
    // command, 0x100d36db): along the view's forward, right, -right, up,
    // -up and -forward in turn, a unit at a time for up to 100, each try
    // going on from where the last stopped; where none finds room, it goes
    // back where it was and this returns false ("Can't find the world").
    bool noclip() const { return noclip_; }
    bool set_noclip(World& world, bool on);
    // The cheats of the player as the last map had it, at a level change.
    struct Cheats {
        bool god = false, buddha = false, notarget = false, noclip = false;
    };
    Cheats cheats() const { return {god, buddha, notarget, noclip_}; }
    void set_cheats(const Cheats& c);
    static constexpr float kNoclipSpeed = 2000.0f;     // sv_noclipspeed.
    static constexpr float kNoclipAccelerate = 15.0f;  // sv_noclipaccelerate.
    // kill (CBasePlayer::CommitSuicide, 0x10170d60): health gone and
    // Event_Killed at once, god or buddha or not; false (nothing done)
    // within 5 seconds of the last.
    bool kill(World& world);
    // Disciplines' sounds (stats.txt's Snd_ActivateUI, Snd_MaintainUI,
    // Snd_DeactivateUI): played as powers start, last and end (the world calls it each tick).
    void discipline_sounds(World& world);
    // The war form (Protean 5; docs/scripting/disciplines.md#the-war-form).
    // Fx_Model_Wolf going on or coming off starts a change of kWolfMorph
    // seconds (vampire.dll 0x101f88cd, 0x101f9177): the body fades out as a
    // double of what it changes into fades in over it, their skeletons
    // changing one into the other; at its end the body is the double's
    // model (the player's update, 0x1016be10). The world calls wolf_tick
    // each tick. The player does not move meanwhile (move()). The map's
    // events_player get OnWolfMorphBegin as each change starts, and
    // (OpenBL's: the original fires it nowhere) OnWolfMorphEnd as it ends.
    static constexpr double kWolfMorph = 2.0;
    static constexpr const char* kWolfModel =
        "models/character/monster/animalism_beastform/animalism_beastform.mdl";
    void wolf_tick(World& world);
    // m_bWolf: from the start of the change into the beast until the end of
    // the change back. The view is third person meanwhile (0x1015ff40) and
    // no frenzy is checked for (0x1033ed64: sim::Frenzy::check).
    bool wolf() const { return wolf_; }
    // Its body is the beast's (kWolfModel), not its own.
    bool wolf_body() const { return wolf_body_; }
    // The change under way: when it started (the world's time; below 0:
    // none) and whether what it changes into is the beast.
    double wolf_morph_start() const { return wolf_morph_start_; }
    bool wolf_morph_to_beast() const { return wolf_want_; }
    // The slow healing: a point every few seconds (UpdateVampHeal_HOT).
    void think(World& world) override;

    // OpenBL's own saves: also where it stands, how it moves, and its character.
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // Feeding (openbl/sim/feeding.hpp): on whom, kNoEntity if not.
    EntityId feeding() const { return feeding_ ? feeding_->victim : kNoEntity; }
    // Of the feed under way: the teeth are in; the points of blood gained.
    bool feeding_bitten() const { return feeding_ && feeding_->bitten; }
    int feeding_drunk() const { return feeding_ ? feeding_->drunk : 0; }
    // The item in hand (GetActiveWeapon), its classname: a readied gun, the
    // fists or a melee weapon readied, else item_w_unarmed (holstered). The
    // game keeps it (the scripts' HasWeaponEquipped reads it).
    const std::string& active_weapon() const { return active_weapon_; }
    void set_active_weapon(std::string item) { active_weapon_ = std::move(item); }
    // A feed (docs/scripting/feeding.md#the-bite) in its four beats:
    //  - begin_feeding: the victim taken hold of (StartGrappleAttack;
    //    attempt_feed calls it), the hold's sounds, no blood yet;
    //  - bite: the teeth in (FeedBegin, by the feeder's animation event
    //    4007): the pulses' clock, the loops, the victim's OnFedUponBegin;
    //  - stop_feeding: let go (FeedInterrupt: a key, a blow, or the release's
    //    animation event 4006), the victim drained dying of it;
    //  - end_feed: the embrace over (EndGrapple), what the blood costs.
    // `bonus` points of blood more with the first pulse. `seductive`: the
    // seductive embrace (sim::seductive_feed), which neither makes a noise
    // nor commits the pulses' acts.
    void begin_feeding(World& world, EntityId victim, int bonus = 0, bool seductive = false);
    // Nothing if there is no hold, or the teeth are in already.
    void bite(World& world);
    // The feed under way has reached the bite.
    bool feed_bitten() const { return feeding_ && feeding_->bitten; }
    // The feed under way has no more to drink: its victim alive, its blood gone.
    bool fed_dry(World& world) const;
    // The feed under way is the seductive embrace.
    bool feeding_seductively() const { return feeding_ && feeding_->seductive; }
    // The feed under way is on a rat (grapple type 6): no blow ends it
    // (struck_while_feeding), and OpenBL lets no key let go of it either.
    // The feed under way is one nobody noticed begin, in a safe area or
    // Elysium (sim::feeds_unnoticed).
    bool feeding_unnoticed() const { return feeding_ && feeding_->unnoticed; }
    bool feeding_rat() const { return feeding_ && feeding_->rat; }
    // Seconds from one pulse of the feed under way to the next
    // (m_flNextFeedDuration; the feeding bar drains a point over them); 0:
    // none, or not bitten yet.
    float feed_interval() const { return feeding_ ? feeding_->interval : 0.0f; }
    // Let go, or the victim gone: the sounds' ends, the victim's daze, or its
    // death if it is dry, its OnFedUponEnd. Before the bite, none of these.
    void stop_feeding(World& world);
    // The embrace over (its release played out; nothing while the player
    // still feeds): what the blood drunk costs, if any was (FeedEnd,
    // 0x10169660; docs/scripting/feeding.md#after-the-feed): a Ventrue who drank a
    // commoner's blood (no Is_Blueblood) of a Tramp is sick of it one time
    // in two (RandomInt(0, 100) < 50: Feed_Failed_Was_Lowborn), and bad blood
    // (Has_Badblood) sickens anyone else (Feed_Failed_BadBlood): the player
    // vomits the feed's blood. A rat drunk under Fx_Cannot_Rat_Feed says so
    // (Feed_Failed_Cannot_Rat_Feed).
    void end_feed(World& world);
    // Let go of whatever it holds or is held by (World::free_player).
    void free(World& world);
    // The pulses due, and the vomiting's progress (the world calls it each
    // tick).
    void feed_tick(World& world);
    // Vomiting the blood a feed gave (the original's SetAnimation(12), its
    // activities by 0x10164040): ACT_VOMIT_INTO (vomit_into), then
    // ACT_VOMIT_IDLE (vomit_idle) looping, each loop losing two points (one,
    // the last), until none are left and one loop more (unless the trait
    // effect Thaumaturgy_Purge holds), then ACT_VOMIT_GETOUT (vomit_getout).
    // The sequences' lengths are the body model's ("model"); a model without
    // them (the Gangrel's, the Nosferatu's) loses the blood at once.
    struct Vomit {
        enum class Phase { Into, Idle, Getout } phase = Phase::Into;
        int left = 0;            // Points still to lose.
        bool done = false;       // All lost: the next loop is the last.
        double until = 0;        // When the phase's sequence ends.
        std::uint32_t loops = 0; // Idle loops begun (the body restarts its sequence with each).
    };
    const std::optional<Vomit>& vomiting() const { return vomit_; }
    // An infobar message by type (World::infobar: its sound and the HUD's
    // message; `detail` a Data type's number).
    void infobar(World& world, std::string_view name, std::string_view detail = {});

    // Held by a zombie (docs/scripting/zombies.md#the-grab): the zombie's
    // lunge over, it has the player grab it (BeFedOnByZombie, 0x10168700,
    // the player's grapple of type 8). Refused in any grapple already,
    // crouched where there is no room to stand, or farther than
    // GrappleDistanceMax (64) from it over the ground
    // (CanStartGrappleAttack, 0x103285a0). The hold lasts BreakTime (9 s).
    bool begin_zombie_grab(World& world, EntityId zombie);
    // The zombie that has the player; kNoEntity if none. Until the release
    // has played out (end_zombie_grab), though the hold may be over.
    EntityId grabbed_by() const { return grab_ ? grab_->zombie : kNoEntity; }
    // Still held (the original's m_bFeeding, reused): not yet broken free,
    // and the zombie still there and alive.
    bool held() const { return grab_ && grab_->held; }
    // How much of the hold is left, 0 to 1, as the ProgBar message carries
    // it (0x10175400); nullopt once broken free, or with no grapple.
    std::optional<float> grab_left(const World& world) const;
    // Each frame while grabbed (0x10169960). `pressed`: attack, jump, a
    // movement or turn key or feed newly pressed this frame, which takes
    // BreakTimeSub (0.3 s) off the hold, once however many. The hold over,
    // the player is free; until then DamagePerTick (1) of claw damage every
    // DamageTimeStep (0.2 s) from DamageTimeInitial (1.3 s) in, plain (not
    // soaked).
    void grab_tick(World& world, bool pressed);
    // The release has played out (EndGrapple, 0x10329560).
    void end_zombie_grab() { grab_.reset(); }

    // Malkavian whispers (docs/scripting/whispers.md). The Whisper input
    // (pc.Whisper("Danger"), InputWhisper 0x10171da0) does nothing unless
    // the player is a Malkavian. In a conversation its category is held for
    // the NPC line being given; otherwise one plays at once.
    // In a conversation: the dialogue says so as it starts and ends (the
    // original's dialogue partner, +0xfe8).
    void set_talking(bool talking) { talking_ = talking; }
    bool talking() const { return talking_; }
    // The Holster input (CBaseCombatCharacter::InputHolster, vampire.dll
    // 0x1015f510: SelectItem item_w_unarmed; ch_dragon_1's elevator doors
    // send it as they open): asked of the game, which takes it once.
    // (Elysium asks it too: area_changed.)
    void request_holster() { holster_requested_ = true; }
    bool take_holster_request() { return std::exchange(holster_requested_, false); }
    // The held whisper, timed to the NPC line now given (CDialog::PlayWhisper,
    // 0x100e0a40, and 0x10182c40): half a second before the end of its voice
    // (`line_seconds` long), or a tenth of a second on without one. Nothing
    // if none is held.
    void play_held_whisper(World& world, std::optional<double> line_seconds);
    const std::string& held_whisper() const { return held_whisper_; }
    // A new conversation forgets one held from the last (Acquire and load,
    // 0x100e05f0, clear CDialog's +0x33ad).
    void forget_held_whisper() { held_whisper_.clear(); }
    // One of sound/whispers/<category>/'s .wav files at random, heard by the
    // player alone, at full volume (0x101f63b0, 0x101f6530). 0 if the
    // category has none.
    SoundId whisper(World& world, std::string_view category);
    // A whisper whose time has come plays (the world calls it each tick).
    void whisper_tick(World& world);

private:
    bool wolf_ = false, wolf_body_ = false, wolf_want_ = false;
    bool wolf_known_ = true; // False once loaded from a save: the form it is found in is taken with no change shown.
    double wolf_morph_start_ = -1;
    void categorize(World& world);
    // The movement's own (CategorizePosition): the water first, then the
    // ground probed further, and the player set down onto it.
    void categorize_moving(World& world);
    void check_water(World& world);                                // The water level and its material.
    void swim(World& world, const UserCommand& cmd, const formats::Vec3& base, float dt); // Waist-deep or more.
    float move_divisor(const World& world) const; // What a weight carried or a slowing power divides the move by.
    void water_sound(World& world);               // Into water, out of it, swimming up.
    void noclip_move(const UserCommand& cmd, float dt);            // noclip's flight.
    bool ladder_move(World& world, const UserCommand& cmd, float dt); // True while a ladder has the controls.
    void check_water_jump(World& world, const UserCommand& cmd);      // Waist-deep against an edge: out it goes.
    void slide(World& world, float dt); // TryPlayerMove: move, clipping velocity against what it hits.
    void walk(World& world, float dt);  // Slide, and also try it a step up; keep the farther.
    void stay_on_ground(World& world);
    // Back on the ground (CheckFalling): fall damage, and the landing's step.
    void land(World& world, const UserCommand& cmd, float dt);
    // After damage: healing starts over, the events fire.
    void hurt_events(World& world, int taken);
    // Damage that came through (more than 0) fades the screen
    // (docs/scripting/damage.md#the-damage-fade).
    void damage_fade(World& world);
    // A blow landed: a feed under way, not on a rat, ends (OnTakeDamage).
    void struck_while_feeding(World& world);
    float unsoaked_rest_ = 0; // hurt_unsoaked: the part of a point not taken yet.
    void note_blast(World& world, float points, int bits, EntityId attacker, const std::optional<formats::Vec3>& from);
    bool buddha_spares(float amount); // buddha: true if the blow is to leave one point instead.
    // Footsteps, as vampire.dll's step sound update times and voices them.
    void step_sounds(World& world, const UserCommand& cmd, float dt);
    // One step on a surface: the other foot's file, at that volume.
    void play_step(World& world, const formats::SurfaceProperty& surface, float volume);
    // What the player stands on: the floor's surface, also in water.
    const formats::SurfaceProperty& ground_surface(const World& world) const;
    // A physics prop the player walks into is shoved along (docs/scripting/physics.md).
    void push_props(World& world, const UserCommand& cmd);
    // The paces of the body model ("model"), read again when it or the
    // activities change.
    void update_paces(World& world);
    bool talking_ = false;
    bool holster_requested_ = false;
    std::string held_whisper_;   // CDialog's (+0x33ad), until an NPC line is given.
    std::string queued_whisper_; // +0x1ca4, playing at whisper_at_ (+0x1ca8).
    double whisper_at_ = 0;
    std::string paces_model_;
    PaceActivities pace_activities_, paces_read_for_;
    PaceScales paces_scaled_by_;

    formats::Vec3 feet_;
    formats::Vec3 velocity_{};
    formats::Vec3 base_velocity_{}; // Pushed since the last move (add_base_velocity).
    bool base_set_ = false;         // FL_BASEVELOCITY.
    bool water_pushed_ = false;     // Pushed in water since the last move (push_in_water).
    int room_type_ = -1;
    std::uint64_t room_frame_ = 0;
    bool deafened_ = false;
    bool on_ground_ = false;
    // Sneak mode (Duck, vampire.dll 0x10126fd0).
    void update_stance(World& world, bool key, float dt);
    bool room_to_stand(World& world) const;
    void finish_duck();
    void finish_stand();
    bool crouched_ = false;
    bool ducking_ = false;     // m_bDucking: the stance changing.
    float duck_time_ = 0;      // Seconds into the change (m_flDucktime).
    float duck_fraction_ = 0;  // The eyes' way down: 0 standing, 1 crouched.
    bool duck_held_ = false;   // The sneak key in the last command.
    float wish_speed_ = 0.0f;
    bool jump_held_ = false;
    float jump_time_ = 0;      // Seconds since the jump.
    bool jump_sustain_ = false; // The button still held since the jump.
    bool jumping_ = false;
    float facing_ = 0;
    formats::Vec3 lean_{};
    std::optional<float> stand_yaw_;
    float step_time_ = 0;          // Milliseconds to the next footstep.
    bool step_left_ = false;       // The foot that steps next.
    std::uint32_t steps_taken_ = 0;
    int wade_count_ = 0;           // Wading skips a step in four (0x1070b898).
    // m_flFallVelocity (+0x1ee8): the downward speed at the start of each
    // move off the ground, which a landing is reckoned by; 0 on the ground.
    float fall_speed_ = 0;
    bool noclip_ = false;
    double next_suicide_ = 0; // m_fNextSuicideTime.
    bool popped_ = false; // Off the ground rising, not by a jump.
    std::int32_t ground_texinfo_ = -1; // What the player stands on.
    EntityId ground_entity_ = kNoEntity;
    // The NPCs this move ran into (TryPlayerMove's AddToTouched), in the
    // order met, and those the last move did: a touch starts with the move
    // that first meets it (ProcessImpacts, PhysicsMarkEntitiesAsTouching).
    std::vector<EntityId> touching_, touched_;
    std::vector<formats::Vec3> touching_velocity_; // touching_'s: the velocity each was first struck at.
    EntityId pass_through_ = kNoEntity;
    std::vector<EntityId> overlapped_; // slips()'s.
    void slip_props(World& world);
    int water_level_ = 0;              // 0 dry, 1 the feet, 2 the waist, 3 the eyes.
    std::int32_t water_texinfo_ = -1;  // The water's surface material, for the steps.
    bool on_ladder_ = false;
    formats::Vec3 ladder_normal_{};    // The ladder's face, toward the player.
    int ladder_key_ = 0;               // Forward (1) or back (-1) held on the ladder; 0 neither.
    int ladder_way_ = 0;               // The way that key climbs (1 up, -1 down; ladder_move).
    // The water jump (climbing out onto an edge): seconds left of its push,
    // and the push over the ground meanwhile.
    float water_jump_time_ = 0;
    formats::Vec3 water_jump_velocity_{};
    float swim_sound_time_ = 0; // Until swimming up by the jump key sounds again.
    std::map<std::string, SoundId, std::less<>> maintain_sounds_; // Active powers' loops.
    bool obfuscate_loop_ = false; // Obfuscate's plays: its cover holds.
    struct Feeding {
        EntityId victim = kNoEntity;
        double next_pulse = 0;
        float interval = 0;  // Seconds to the next pulse (m_flNextFeedDuration).
        int bonus = 0;       // Points more with the next pulse; below 0, points the pulses skip.
        int per_pulse = 1;   // Points a pulse gives (3 from a rat with FX_Increased_Rat_Feed).
        bool rat = false;    // A rat: the Feed_On_Animal_ sounds.
        bool cannot_rat = false; // A rat under Fx_Cannot_Rat_Feed: its pulses give nothing.
        bool seductive = false;  // SeductiveFeed's embrace (StartGrappleAttack's type 2).
        bool bitten = false;     // The teeth are in (FeedBegin): the pulses run.
        bool unnoticed = false;  // Nobody saw the player as they went in (feeds_unnoticed).
        // A commoner to a Ventrue; a Tramp; Has_Badblood (end_feed).
        bool commoner = false, tramp = false, bad_blood = false;
        int drunk = 0;       // The points gained (m_iFedBlood, +0x14a0): what vomiting costs.
        int victim_full = 1; // The victim's blood when full.
        SoundId heartbeat = 0, loop = 0, victim_loop = 0;
    };
    std::optional<Feeding> feeding_;
    std::optional<Feeding> fed_; // The feed let go of, until the embrace is over (end_feed).
    struct Grab {
        EntityId zombie = kNoEntity;
        bool held = true;
        double break_at = 0;  // +0x1478.
        double damage_at = 0; // +0x147c.
        float break_time = 9.0f;
    };
    std::optional<Grab> grab_;
    EntityId stealth_victim_ = kNoEntity;
    std::optional<Vomit> vomit_;
    void start_vomit(World& world, int blood);
    std::optional<float> turned_pitch_;
    std::optional<float> view_yaw_;
    float view_pitch_ = 0; // Degrees, down positive.
    std::optional<Character> character_;
    std::mt19937 rng_{20040110}; // The dice; seeded so that runs repeat.
    std::string active_weapon_ = "item_w_unarmed";
};

} // namespace openbl::sim
