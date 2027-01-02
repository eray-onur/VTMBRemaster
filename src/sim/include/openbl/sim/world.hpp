#pragma once

// The server's view of one map: its entities, its clock and the queue of
// inputs on their way (entity I/O). Single-player runs this as a local
// server; the client draws what it reports (hidden entities, switchable light
// styles) instead of reading the map directly.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/cops.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/entity.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/frenzy.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/script_host.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/squads.hpp"
#include "openbl/formats/particle_impact_table.hpp"
#include "openbl/formats/surface_properties.hpp"
#include "openbl/formats/zip.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openbl::sim {

class Player;
class Trigger;
class GroupRules;

// Light styles 32..63 belong to switchable lights; the map compiler gives each
// named light (or group of lights with one name) its own.
constexpr std::size_t kLightStyleCount = 64;
constexpr std::size_t kFirstSwitchableStyle = 32;

struct WorldStats {
    std::size_t entities = 0;
    std::size_t outputs = 0;   // Connections, over all entities.
    std::size_t inputs = 0;    // Inputs delivered so far.
    std::size_t unhandled = 0; // Inputs no class or common input understood.
    std::size_t scripts = 0;   // Python statements handed to the script host.
    // Classes without their own behaviour yet, with how many entities each.
    std::map<std::string, std::size_t> generic_classes;
    // Inputs nobody handled, by "class.Input", for finding what to add next.
    std::map<std::string, std::size_t> unhandled_inputs;
};

// One delivered input or script statement, for tools that show the I/O as it runs.
// NPC classes that are characters, with sheets, struck by blows (not the
// makers, cameras, payphones or newscasters).
// (Whether it is an npc_ at all is asked first, where it is called: every
// entity of a map is.)
bool npc_character_name(std::string_view classname);
inline bool npc_character_class(std::string_view classname) {
    return classname.starts_with("npc_") && npc_character_name(classname);
}
// Those standing in the way (not rats, the prone, or taxi drivers in their
// cars): an upright hull, Source's human one.
bool npc_solid_class(std::string_view classname);
constexpr formats::Vec3 kNpcHullMins{-13, -13, 0}, kNpcHullMaxs{13, 13, 72};
// The rats' (npc_VRat, npc_VScurrying): CNPC_VScurrying's RAT_HULL, hull
// 19, 12 by 12 by 10 (vampire.dll 0x103abb00, the hull table 0x1060a750).
constexpr formats::Vec3 kRatHullMins{-6, -6, 0}, kRatHullMaxs{6, 6, 10};
constexpr std::size_t kRatHull = 19; // Its index in the node graphs' hulls.
// The first Tzimisce creation's (npc_VTzimisce): TZIMISCE1_HULL, hull 10,
// 70 by 70 by 100 (the hull table, 0x10925628).
constexpr formats::Vec3 kTzimisceHullMins{-35, -35, 0}, kTzimisceHullMaxs{35, 35, 100};
constexpr std::size_t kTzimisceHull = 10; // Its index in the node graphs' hulls.
// The second's (npc_VTzimisceHeadClaw): TZIMISCE2_HULL, hull 11, 50 by 50
// by 100 (the hull table, 0x102d52b0).
constexpr formats::Vec3 kTzimisce2HullMins{-25, -25, 0}, kTzimisce2HullMaxs{25, 25, 100};
constexpr std::size_t kTzimisce2Hull = 11; // Its index in the node graphs' hulls.
// Ming Xiao's once she is the monster (npc_VMingXiao; TASK_VMING_XIAO_SET_AS_MONSTER
// sets it): MING_XIAO_HULL, hull 15, 68 by 68 by 100 (0x102d5800).
constexpr formats::Vec3 kMingXiaoHullMins{-34, -34, 0}, kMingXiaoHullMaxs{34, 34, 100};
constexpr std::size_t kMingXiaoHull = 15; // Its index in the node graphs' hulls.
// Zygaena's from the start of his change (npc_VHengeyokai, 0x103831f0):
// HENGEYOKAI_HULL, hull 18, 60 by 60 by 100 (0x102d5be0).
constexpr formats::Vec3 kHengeyokaiHullMins{-30, -30, 0}, kHengeyokaiHullMaxs{30, 30, 100};
constexpr std::size_t kHengeyokaiHull = 18; // Its index in the node graphs' hulls.
// The Gargoyle's (npc_VGargoyle): GARGOYLE_HULL, hull 14, 30 by 30 by 100.
constexpr formats::Vec3 kGargoyleHullMins{-15, -15, 0}, kGargoyleHullMaxs{15, 15, 100};
constexpr std::size_t kGargoyleHull = 14; // Its index in the node graphs' hulls.
struct NpcHull {
    formats::Vec3 mins, maxs;
};
// The hull an NPC of `classname` moves with: a rat's, the werewolf's, a
// runner's, a Tzimisce creation's, the Gargoyle's, else a human's.
NpcHull npc_hull(std::string_view classname);
class Entity;
// The hull NPC `e` moves with now: its class's, or the werewolf's or a
// runner's small one while it is set to ("small_hull" 1), or Ming Xiao's
// once she has changed, or Zygaena's as he changes.
NpcHull npc_hull(const Entity& e);
// CNPC_VScurrying and the rats derived from it (docs/scripting/animals.md).
bool scurrying_class(std::string_view classname);
// npc_VDog (docs/scripting/animals.md#the-dog); and one that is a dog: the
// Unofficial Patch gives the class a pack of rats' model too, which has none
// of a dog's animations.
bool dog_class(std::string_view classname);
// Any of CNPC_VAnimal's: the rats, the dogs (and the cats, which are dogs by
// class), npc_VAnimal itself.
bool animal_npc_class(std::string_view classname);
// One of those, or one that a map makes of a person's class with a rat's, a
// cat's or a dog's model (Prelude II's rat_spawner2, npc_VPedestrian).
bool animal(const Entity& e);
bool dog(const Entity& e);
// npc_VWerewolf (docs/scripting/werewolf.md): its hull is WEREWOLF_HULL, hull
// 12, 80 by 80 by 110 (0x102d5400).
bool werewolf_class(std::string_view classname);
constexpr formats::Vec3 kWerewolfHullMins{-40, -40, 0}, kWerewolfHullMaxs{40, 40, 110};
constexpr formats::Vec3 kWerewolfSmallHullMins{-20, -20, 0}, kWerewolfSmallHullMaxs{20, 20, 60};
// npc_VTzimisceRunner: TZIMISCERUNNER_HULL, hull 13, 24 by 24 by 24, and 6 by
// 6 by 24 small (0x102d5550); small while it is set to ("small_hull" 1:
// in a trigger_small_hull, NotifyChangeSizeSmall).
constexpr formats::Vec3 kRunnerHullMins{-12, -12, 0}, kRunnerHullMaxs{12, 12, 24};
constexpr formats::Vec3 kRunnerSmallHullMins{-3, -3, 0}, kRunnerSmallHullMaxs{3, 3, 24};
constexpr std::size_t kRunnerHull = 13; // Its index in the node graphs' hulls.
// A hud_timer as the HUD shows it (docs/UI.md#the-countdown): whether it is
// shown, and the seconds it reads (counting up or down by its count_type).
struct HudTimerReading {
    EntityId id = kNoEntity;
    bool shown = false;
    float seconds = 0;
    float elapsed = 0; // count_time less what is left.
};
class World;
std::vector<HudTimerReading> hud_timers(const World& world);

struct TraceEntry {
    double time = 0;
    bool script = false;
    EntityId entity = kNoEntity; // Who received the input (kNoEntity: its target named nothing).
    std::string_view target;     // As the connection named it.
    std::string_view input;      // Or the statement.
    std::string_view parameter;
    EntityId caller = kNoEntity;
    bool handled = false;        // Some class or common input understood it.
    bool ignored = false;        // Dropped: its entity is hidden (World::fire_input).
};

// A level change an entity asked for (trigger_changelevel): the map, the
// landmark both maps have, and where the player stood relative to it.
struct LevelChange {
    std::string map;
    std::string landmark;
    formats::Vec3 offset{};
    // The cops the player brings along (kept on the player in the original;
    // docs/scripting/reactions.md#cops): how many wait outside the cop wait
    // area just left, whether any were chasing, and how much of a
    // heightened alert is left (below 0: none).
    int cops_outside = 0;
    bool cops_pursuing = false;
    double cop_alert_left = -1;
    // Arrives at the map's player start, not a landmark (Session::travel).
    bool at_start = false;
    // Arrives at the landmark itself, facing as it does, whatever its flags
    // say; without one of that name at the map's player start (the places
    // mods add to the travel maps, docs/MODS.md#travel).
    bool at_landmark = false;
};

// How damage came to an NPC (World::hurt_npc), for the damage code that asks
// (Ming Xiao's, docs/scripting/ming_xiao.md#her-damage).
struct HurtFrom {
    // A melee weapon's blow (the weapon's flags 0x18000, vtable +0x5a0).
    bool melee = false;
    // The hit group the blow's trace met (TraceAttack's m_LastHitGroup); none
    // for damage that traces nothing (the last one stays).
    std::optional<std::int32_t> group;
    // Where it struck (the damage position); none: the victim's middle.
    std::optional<formats::Vec3> at;
    // A death the game has decided on, not a wound: mods' scripts are not
    // asked about it (World::Rulings).
    bool certain = false;
    // A blast's dice as they reached it, which throw it whatever it soaked
    // of them (World::BlastThrow); 0: its points throw it, if any.
    float blast_dice = 0;
};

// A model's collision shape for traces: its .phy's pieces (VPhysics), else
// its box.
struct PropShape {
    bool loaded = false;
    std::vector<formats::PhyConvex> pieces; // Model space.
    std::optional<std::pair<formats::Vec3, formats::Vec3>> box;
};

// A brush entity in the way of sounds (World::sound_blockers).
struct SoundBlocker {
    std::size_t model = 0;       // Its brush model, and
    Transform pose;              // where it is: model space to the world.
    formats::Vec3 lo{}, hi{};    // The box about it there.
    float open = 0;              // A door: how far open, 0 to 1 (its pose is the shut one).
};

class World {
public:
    // Creates an entity per map entity; `scripts` (may be null) runs the
    // Python statements outputs carry. `bsp` must outlive the world.
    explicit World(const formats::BspFile& bsp, ScriptHost* scripts = nullptr);
    const formats::BspFile& bsp() const { return bsp_; }
    ~World();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // Spawns every entity, then activates them (logic_auto fires). new_game:
    // the map starts a game rather than being reached by a level change.
    void start(bool new_game = true);
    bool new_game() const { return new_game_; }
    // The map restored: entered again after a level change, or loaded from
    // a save (level_change false). vampire.dll's LevelInit (0x1011a86d)
    // restores the entities, then calls each one's restore hook (vtable
    // 0x208, from 0x1011a681) with whether the load is a level change.
    void revisit(bool level_change = true);

    // Level changes: an entity asks for one (the first request until it is
    // taken counts); the game takes it, keeps this world for a later visit,
    // and brings the player into the next map with arrive(): as `character`,
    // at the landmark plus the offset (the player start if it lacks the
    // landmark).
    void request_level_change(std::string_view map, std::string_view landmark);
    // The console's teleport_player NAME (vampire.dll 0x101803a0): the player
    // to the first entity of that name, its feet at the entity's origin,
    // facing its angles, the view too; triggers are touched at its next
    // move. False if there is no player or no such entity. Character
    // creation's Accept sends "teleport_player firetrans" (client.dll
    // 0x10174344), into sp_genesisdevice_1's trigger to sp_theatre.
    bool teleport_player(std::string_view name);
    // Whatever has hold of the player lets go, as they are taken off in the
    // midst of it (Session::travel): a feed, a zombie's grip, sickness, a
    // lock, bomb or dance, a frenzy, a scene's camera and its puppet.
    void free_player();
    std::optional<LevelChange> take_level_change() {
        if (level_change_) {
            fades_.clear(); // The map is left: its fades with it.
        }
        return std::exchange(level_change_, std::nullopt);
    }
    // Screen fades (docs/scripting/props.md#screen-fades-env_fade), as
    // client.dll's CViewEffects keeps them (Fade, 0x10196fe0; FadeCalculate,
    // 0x10197195): a colour over the picture, to its alpha over `duration`
    // seconds and held `hold` more, then gone. Out: up from nothing. OutIn:
    // up, held, then down over the duration again (the flag 0x20 env_fade's
    // spawnflag 8 sends). In: held, then down to nothing. Stay: up, and
    // there until the map is left.
    struct Fade {
        enum class Kind { Out, OutIn, In, Stay } kind = Kind::Out;
        std::array<float, 3> color{0, 0, 0}; // 0..1.
        float alpha = 1.0f;                  // 0..1.
        float duration = 0, hold = 0;
        bool modulate = false; // Added to the picture (FFADE_MODULATE: engine/modulatesinglecolor, $additive).
        double start = 0;      // The world's clock when it began (screen_fade sets it).
    };
    void screen_fade(Fade fade) {
        fade.start = time_;
        std::erase_if(fades_, [&](const Fade& f) { return fade_over(f); });
        fades_.push_back(fade);
    }
    // The screen fades to black over `seconds` from now and stays so
    // (scripts' ChangeMap, before it changes the map).
    void fade_out(float seconds) { screen_fade(Fade{Fade::Kind::Stay, {0, 0, 0}, 1.0f, seconds, 0.0f}); }
    // A trigger_teleport's `crossfade`: the place left behind still seen
    // from where the view stood in it, over the new one, going in `seconds`
    // (CTriggerTeleport 0x101c958a sends it, client.dll's CViewRender draws
    // it, 0x10192550; docs/scripting/triggers.md#a-teleports-crossfade).
    // `from` in the place left is `to` in the new one, turned by `yaw`.
    struct Crossfade {
        formats::Vec3 from{}, to{};
        float yaw = 0;
        float share = 0; // How much of the old place shows now: 1 to 0, evenly.
    };
    void start_crossfade(const formats::Vec3& from, const formats::Vec3& to, float yaw, float seconds) {
        crossfade_ = Crossfade{from, to, yaw, 1.0f};
        crossfade_start_ = time();
        crossfade_seconds_ = seconds;
        carried_ = crossfade_;
    }
    // Such a teleport since last asked, faded or not: what follows the
    // player from behind goes with them (game::ThirdPersonCamera::carry).
    std::optional<Crossfade> take_carried() { return std::exchange(carried_, std::nullopt); }
    std::optional<Crossfade> crossfade() const {
        if (!crossfade_ || crossfade_seconds_ <= 0.0f) {
            return std::nullopt;
        }
        const float share = 1.0f - static_cast<float>(time() - crossfade_start_) / crossfade_seconds_;
        if (share <= 0.0f) {
            return std::nullopt;
        }
        Crossfade now = *crossfade_;
        now.share = share < 1.0f ? share : 1.0f;
        return now;
    }
    // The fades under way are dropped (FFADE_PURGE, which the console's
    // fadeout and fadein send before their own).
    void purge_fades() { fades_.clear(); }
    // The picture's fade now: the fades' colours averaged, the most opaque
    // one's alpha, added if any modulates (FadeCalculate).
    struct FadeView {
        std::array<float, 3> color{0, 0, 0};
        float alpha = 0;
        bool modulate = false;
    };
    FadeView screen_fade_view() const;
    // How covered the screen is now: 0 not at all, 1 wholly.
    float screen_fade() const { return screen_fade_view().alpha; }
    // `crouched`: in the stance they left the last map in.
    Player& arrive(const LevelChange& change, Character character, bool crouched = false);
    // Camera shots scripts ask for (pc.SetCamera("tTherese") on a dialogue
    // line): the last one until the game takes it.
    void request_camera(std::string shot) { camera_request_ = std::move(shot); }
    std::optional<std::string> take_camera_request() { return std::exchange(camera_request_, std::nullopt); }
    // A map's camera_cinematic given the player's view (vampire.dll's
    // CBaseCineCam: StartShot 0x10070780, EndShot 0x10070990). See
    // docs/formats/camera_shots.md#the-maps-cameras.
    struct CinematicShot {
        EntityId camera = kNoEntity; // The camera_cinematic that started it.
        std::string shot;            // Its shotname: a shot, or a file standing for its base name.
        // The entities its Named points follow, found by name as it starts:
        // startent, endent, target1, target2 (kNoEntity: none of that name).
        std::array<EntityId, 4> named{kNoEntity, kNoEntity, kNoEntity, kNoEntity};
        bool draw_player = false;  // Spawnflag 2 (m_bDrawPlayer): the player's body is drawn.
        bool was_immobile = false; // The player's legs before it, should it not start.
    };
    // StartShot: the shot is the player's camera, in place of any other, and
    // the player is held (m_bIsImmobilized: no walking, jumping or attacks).
    void start_shot(EntityId camera);
    // EndShot, from any camera_cinematic: the player's camera is taken away,
    // whatever it is, and the player let go; a camera with spawnflag 4 is
    // then removed.
    void end_shot(EntityId camera);
    // The player's camera deleted and the player let go, as a conversation
    // ends (0x10178400).
    void drop_shot();
    // A shot that cannot be found: as if StartShot had never come (no
    // camera is made, the player is not held).
    void cancel_shot();
    // *OpenBL's:* the map has an NPC speak to the player who has just come to
    // it (a StartPlayerDialog of the landmark's OnEnterMapHere, some seconds
    // on), and has not had it speak yet: no key does anything till then, but
    // for a player who is hurt meanwhile. By Hallowbrook's door Ming Xiao
    // speaks three seconds after the player comes out (one in vanilla), in
    // which she could be struck, fed on or held by a power, and never spoke
    // (the owner's report).
    bool awaits_talk() const;
    // The player's camera given another shot (a conversation's, 0x1017d020):
    // no map shot runs any more; the player stays as held as they are.
    void shot_replaced() { cinematic_shot_.reset(); }
    const std::optional<CinematicShot>& cinematic_shot() const { return cinematic_shot_; }
    // Bumped by each of the above, for the game to follow them.
    std::uint64_t shot_serial() const { return shot_serial_; }
    // An aiscripted_schedule's order to its NPC (sim::AiScriptedSchedule),
    // for the game to carry out: walk (1) or run (2) to `goal`, make it its
    // enemy (3), walk (4) or run (5) along the path from it; and the state
    // to put it in (0 none, 1 idle, 2 alert, 3 combat).
    struct ScheduleRequest {
        EntityId npc = kNoEntity, goal = kNoEntity, script = kNoEntity;
        int schedule = 0, state = 0;
    };
    void request_schedule(const ScheduleRequest& r) { schedule_requests_.push_back(r); }
    std::vector<ScheduleRequest> take_schedule_requests() { return std::exchange(schedule_requests_, {}); }

    // An NPC that starts a conversation with the player (StartPlayerDialog):
    // the last until the game takes it. `approach`: it walks up to within
    // `distance` of the player first (StartPlayerDialog, _Unforced; not
    // _Remote).
    struct DialogueRequest {
        EntityId npc = kNoEntity;
        float distance = 0;
        bool approach = false;
        std::uint64_t shot = 0; // shot_serial() as it asked.
    };
    // It ends the line the NPC is voicing (FinishTalking, 0x102c0ca0, which
    // the inputs call): the sound goes on, but it is talking no more, and
    // may talk to the player (talk_refusal). Yukie, whom Zygaena's death has
    // say a line and then ask for the talk.
    void request_dialogue(EntityId npc, float distance = 0, bool approach = false) {
        lines_.erase(npc);
        dialogue_request_ = DialogueRequest{npc, distance, approach, shot_serial_};
    }
    std::optional<DialogueRequest> take_dialogue_request() { return std::exchange(dialogue_request_, std::nullopt); }
    // Barter a script opened (npc.StartBarter(G.Story_State, 0) on a
    // dialogue line): with whom, at which story stage and vendor state.
    struct BarterRequest {
        EntityId npc = kNoEntity;
        int stage = 0, vendor_state = 0;
        int restrict_flags = 0; // StartBarter's second argument.
    };
    void request_barter(BarterRequest b) { barter_request_ = b; }
    std::optional<BarterRequest> take_barter_request() { return std::exchange(barter_request_, std::nullopt); }
    // The travel map a script brought up (npc.WorldMap(G.WorldMap_State),
    // the cab driver's; pc.SewerMap(...), the sewers'): which. What it offers
    // is game::TravelScreen's (the G.*_Open flags). docs/scripting/travel.md.
    struct MapScreenRequest {
        bool sewer = false;
    };
    void request_map_screen(MapScreenRequest r) { map_screen_request_ = r; }
    std::optional<MapScreenRequest> take_map_screen_request() { return std::exchange(map_screen_request_, std::nullopt); }
    // The game asked to be saved (trigger_autosave's "autosave" command):
    // whoever runs the world writes the autosave.
    void request_autosave() { autosave_ = true; }
    bool take_autosave() { return std::exchange(autosave_, false); }
    // A kick to the player's view the map gave (trigger_impact's
    // CBasePlayer::ViewPunch): Source's pitch (down positive) and yaw.
    void request_view_kick(float pitch, float yaw) { view_kicks_.push_back({pitch, yaw}); }
    std::vector<std::array<float, 2>> take_view_kicks() { return std::exchange(view_kicks_, {}); }
    // The player's buttons, as Source's IN_ bits (kButton*), held now and
    // pressed since the last step: whoever runs the world sets them each
    // frame before advancing it (game_ui reads them). The pressed ones are
    // cleared as each step ends.
    static constexpr std::uint32_t kButtonAttack = 0x1, kButtonJump = 0x2, kButtonDuck = 0x4, kButtonForward = 0x8,
                                   kButtonBack = 0x10, kButtonUse = 0x20, kButtonMoveLeft = 0x200,
                                   kButtonMoveRight = 0x400, kButtonAttack2 = 0x800, kButtonReload = 0x2000,
                                   kButtonFeed = 0x400000;
    void set_player_buttons(std::uint32_t held, std::uint32_t pressed) {
        buttons_held_ = held;
        buttons_pressed_ |= pressed;
    }
    std::uint32_t player_buttons_held() const { return buttons_held_; }
    // The ship's waves under the player's view (env_floating_camera's
    // StartWaves; game::floating_camera gives the view's rise and roll):
    // when they began, and the entity's keys and yaw. None: still.
    struct FloatingCamera {
        double start = 0;
        float amplitude = 0, frequency = 0, duration = 0, yaw = 0;
    };
    void set_floating_camera(std::optional<FloatingCamera> waves) { floating_camera_ = waves; }
    const std::optional<FloatingCamera>& floating_camera() const { return floating_camera_; }
    std::uint32_t player_buttons_pressed() const { return buttons_pressed_; }
    // The player's info window (client.dll's CHudInfo, the server's
    // "InfoCtrl" message): a game_text's DisplayWindow opens it with its
    // text, CloseWindow fades it away (ui::InfoWindow draws it).
    struct InfoWindowMessage {
        bool open = false;
        std::string text;
    };
    void info_window(bool open, std::string text = {}) { info_windows_.push_back({open, std::move(text)}); }
    std::vector<InfoWindowMessage> take_info_windows() { return std::exchange(info_windows_, {}); }
    // game_texts whose text goes on the screen (Display, Source's "HudText"
    // message; ui::HudText draws it), until taken.
    void show_text(EntityId game_text) { hud_texts_.push_back(game_text); }
    std::vector<EntityId> take_texts() { return std::exchange(hud_texts_, {}); }
    // The credits file events_world's PlayEndCredits plays, until taken
    // (ui::Credits runs it, then ends the game: docs/UI.md#the-credits).
    void play_credits(std::string file) { credits_ = std::move(file); }
    std::optional<std::string> take_credits() { return std::exchange(credits_, std::nullopt); }
    // A destination picked on it (client.dll's "worldmap_transition
    // <landmark> <trigger> <map>"): the trigger_changelevel named `trigger`
    // takes the player to `map` at `landmark`. False without that trigger.
    bool map_transition(std::string_view landmark, std::string_view trigger, std::string_view map);
    // The same where a mod has changed the travel maps (OpenBL's): out of a
    // map without that trigger too. `at_landmark`, or without the trigger: at
    // the landmark itself, or the map's start if it has none of that name.
    void travel_to(std::string_view landmark, std::string_view trigger, std::string_view map, bool at_landmark);
    // The cutscene camera (openbl/sim/camera_track.hpp; docs/scripting/camera_tracks.md):
    // the camera_tracks the player's camera is on, one for where it is and
    // one for what it looks at, and how much of the view they have.
    struct CameraOverride {
        std::optional<formats::Vec3> position; // nullopt: the player's eyes.
        std::optional<formats::Vec3> target;   // nullopt: as the player looks.
        float fov = 0;    // Degrees, horizontal at 4:3; 0: the player's.
        float roll = 0;   // Degrees.
        float weight = 1; // 0 the player's view, 1 the tracks'; the client smooths it (w²(3 - 2w)).
    };
    // nullopt: the camera is the player's.
    std::optional<CameraOverride> camera_override() const;
    // A track runs as the camera's position: a cutscene, in which the
    // player is held (*OpenBL's*; docs/scripting/camera_tracks.md). Over
    // once the chain has come to its end, though the camera may stay there.
    bool camera_track_running() const;
    // A track takes a role (PlayAsCameraPosition, PlayAsCameraTarget) and
    // starts; coming from the player's view, over its "FromPlayerTime".
    void play_camera(EntityId track, bool as_target);
    // An NPC takes the target's role instead of a track (its inputs
    // SetBodyAsCameraTarget, SetHeadAsCameraTarget and the two Fade...): the
    // camera looks at the middle of its hull, or at its head, coming from
    // what it looked at before over `fade` seconds (0: at once).
    void look_camera_at(EntityId npc, bool head, float fade);
    // The camera back to the player (RestoreCameraToPlayerControl): at once,
    // or over the longest of `seconds` and the tracks' "ToPlayerTime".
    void restore_camera(float seconds);
    bool camera_plays(EntityId track, bool as_target) const {
        return camera_[as_target ? 1 : 0].track == track && track != kNoEntity;
    }
    // The console's camera_kill ("Kills all cinematic cameras", vampire.dll
    // 0x10071970): every camera_cinematic is removed, one that has the
    // player's view ending its shot first, then every camera_track. The
    // keyframes stay. A removed track has no role any more (remove), so the
    // view is the player's again at once.
    void kill_cameras();
    // The player's controller NPC (docs/scripting/scripted_sequences.md#the-players-puppet):
    // an unseen npc_VPlayerController named "playercontroller" where the
    // player stands, with the player's model, for scripts to move in the
    // player's place. While there is one the player takes no commands and
    // is wherever it is, facing as it faces. kNoEntity: none.
    EntityId player_controller() const;
    // events_player's CreateControllerNPC: the one there is, or a new one.
    EntityId create_player_controller();
    // RemoveControllerNPC: the player stays where it stood; it is gone.
    void remove_player_controller();
    // The player to where its controller is now (the game calls it after
    // moving NPCs; the world as its clock advances).
    void follow_controller();
    // Where an info_landmark is now (one may ride on a cable car), by name.
    std::optional<formats::Vec3> landmark(std::string_view name) const;
    // Runs the clock `seconds` forward: queued inputs and thinks due by then,
    // in time order (inputs queued with no delay run in the same step).
    void advance(double seconds);
    double time() const { return time_; }
    // How far what the player stands on, or what pushes them, took them in
    // the last advance (a lift, a cable car): the view, placed before it,
    // goes along (docs/scripting/movement.md#between-two-steps).
    const formats::Vec3& player_carried() const { return player_carried_; }
    // How long the last advance was (Source's gpGlobals->frametime, for the
    // touches at its end: a trigger_push's force on a prop).
    double frame_seconds() const { return frame_seconds_; }
    // How many advances have run (the engine's frame count, which the
    // player's room type is timed by).
    std::uint64_t frames() const { return frames_; }
    // Inputs and statements queued and not yet due.
    std::size_t pending_events() const { return events_.size(); }

    // Sounds (openbl/sim/sound.hpp, docs/AUDIO.md): what the map has
    // playing, for the client to play. Sound files are read from `files`
    // (the game's, outliving the world): scheme files and the lengths that
    // end one-shots. Without files schemes are empty and a one-shot is over
    // at once.
    void set_files(const vfs::GameFileSystem* files) {
        files_ = files;
        surface_properties_.reset(); // Read again from these files.
        particle_impact_table_.reset();
        texinfo_surfaces_.clear();
        game_sounds_.reset();
        prop_shapes_.clear();
        physics_shapes_.clear();
    }
    const vfs::GameFileSystem* files() const { return files_; }
    SoundId start_sound(Sound sound);
    // Every NPC of the map that is dead, put in the scripts' list of them
    // (mark_dead): for saves made before OpenBL kept it.
    void mark_all_dead();
    void set_sound_volume(SoundId id, float volume);
    void set_sound_pitch(SoundId id, float pitch);
    void set_sound_partner(SoundId id, std::optional<Sound::Partner> partner);
    void stop_sound(SoundId id);
    bool sound_playing(SoundId id) const { return sounds_.contains(id); }
    const std::map<SoundId, Sound>& sounds() const { return sounds_; }
    // An NPC's voice outside a conversation (PlayDialogFile): from it, cutting
    // short what it was saying, as the original's voice channel (CHAN_VOICE)
    // holds one sound an entity.
    SoundId say(EntityId speaker, Sound sound);
    // What `speaker` is saying now; 0: nothing.
    SoundId voice(EntityId speaker) const;
    // A line `speaker` voices outside a conversation (PlayDialogFile, the
    // NPC's speech 0x102c0520): say()'s, and while it plays the NPC is
    // talking (m_bIsTalking, +0x64c0) and will not talk to the player
    // (talk_refusal). Barks and scenes' lines are no such line.
    SoundId say_line(EntityId speaker, Sound sound);
    bool saying_line(EntityId speaker) const;
    // A sound on `source`'s channel `channel` (CHAN_BODY 4, ...). The
    // original's engine gives an entity one sound a channel
    // (SND_PickDynamicChannel, engine.dll 0x20119250): a new one stops the
    // last, unless the last is the same sound still playing, which goes on
    // (and is returned).
    SoundId play_on_channel(EntityId source, int channel, std::string path, float volume = 1.0f,
                            int soundlevel = 75);
    // The last thing each speaker said (over or not: voice() tells).
    const std::map<EntityId, SoundId>& voices() const { return voices_; }
    // What NPCs see and hear of the player (openbl/sim/perception.hpp), run
    // as the world advances.
    Perception& perception() { return perception_; }
    const Perception& perception() const { return perception_; }
    // A noise NPCs may hear (sound_volume_table.txt's kind of noise).
    void make_noise(NoiseType type, const formats::Vec3& origin, EntityId owner = kNoEntity) {
        perception_.make_noise(*this, type, origin, owner);
    }
    // The player's criminal and supernatural acts, and what NPCs make of
    // them (openbl/sim/reactions.hpp; docs/scripting/reactions.md).
    PlayerActs& acts() { return acts_; }
    const PlayerActs& acts() const { return acts_; }
    Reactions& reactions() { return reactions_; }
    // The player's frenzy (openbl/sim/frenzy.hpp).
    Frenzy& frenzy() { return frenzy_; }
    // The physics props' bodies (openbl/sim/physics.hpp), made by
    // load_prop_collision.
    PhysicsProps& physics() { return physics_; }
    const PhysicsProps& physics() const { return physics_; }
    // Whether `id` is a loose thing for the hand to lift: one with a body
    // that is no item (a dropped weapon has a body too, but is picked up).
    bool grab_prop(EntityId id) const;
    const Frenzy& frenzy() const { return frenzy_; }
    // The player's powers aimed at others, in force (docs/scripting/disciplines.md#powers-aimed-at-others).
    DisciplineHits& discipline_hits() { return discipline_hits_; }
    const DisciplineHits& discipline_hits() const { return discipline_hits_; }
    // The cops' response to the crimes NPCs saw (docs/scripting/reactions.md#cops).
    CopResponse& cops() { return cops_; }
    const CopResponse& cops() const { return cops_; }
    // The NPCs' squads and what each remembers of its enemies
    // (openbl/sim/squads.hpp; docs/scripting/squads.md).
    Squads& squads() { return squads_; }
    const Squads& squads() const { return squads_; }
    void criminal_act(int level, double seconds = -1, std::string_view name = {}) {
        acts_.criminal_act(time_, level, seconds, name);
    }
    void supernatural_act(int level, double seconds = -1, std::string_view name = {}) {
        acts_.supernatural_act(time_, level, seconds, name);
    }
    // A supernatural act witnessed by `witness` (0x1017f4a0): in a safearea,
    // a Masquerade violation (the player's ChangeMasqueradeLevel 1), at most
    // one every debug_masquerade_timer (300) seconds. True when it cost one.
    bool masquerade_violation(EntityId witness);
    // The player's Masquerade level moved a step to `level` (vampire.dll
    // 0x1022dea0): events_world fires OnMasqueradeLevel<level> with the level
    // as its parameter, then OnMasqueradeLevelChanged; the fifth violation
    // ends the game on sp_masquerade_1 (docs/scripting/reactions.md).
    void masquerade_changed(int level, bool violation);
    double masquerade_grace_until() const { return masquerade_grace_until_; }
    // Where a sound is now: its source entity's place (a brush entity's
    // middle), else its origin.
    formats::Vec3 sound_position(const Sound& sound) const;
    // A sound file (under sound/), from its headers: how long it plays and
    // whether it marks a loop (it then loops until stopped); empty if it
    // cannot be read.
    struct SoundFile {
        float seconds = 0;
        bool loops = false;
    };
    std::optional<SoundFile> sound_file(std::string_view path) const;
    // A model's sequence by its label, from the model's file: how long one
    // pass takes (0 for a single frame), and whether it loops. nullopt
    // without files, or if the model has no such sequence. "#0" is its
    // first sequence, whatever its label (the renderer's too).
    std::optional<float> sequence_seconds(std::string_view model, std::string_view label) const;
    // The label (lowercase) of a model's sequence by its index, as the
    // original numbers them (CBaseAnimating's m_nSequence, as saves keep
    // it): the model's own sequences, then its includes', depth first, a
    // label already numbered given none again. nullopt past the last, or
    // without files.
    std::optional<std::string> sequence_label(std::string_view model, int index) const;
    bool sequence_loops(std::string_view model, std::string_view label) const;
    // A screen shake (env_shake) for the client to play (docs/scripting/effects.md#shakes):
    // those asked for until taken.
    struct Shake {
        formats::Vec3 origin{};
        float amplitude = 0, frequency = 0, duration = 0;
        float radius = 0;    // 0: felt everywhere.
        bool in_air = false; // Felt off the ground too.
        bool stop = false;   // Ends the shakes under way instead.
    };
    void request_shake(const Shake& shake) { shakes_.push_back(shake); }
    std::vector<Shake> take_shakes() { return std::exchange(shakes_, {}); }
    // An explosion's sights for the client (a params_explosion's light and
    // particle effect; docs/scripting/physics.md#params_explosion): those
    // set off until taken.
    struct ExplosionEffect {
        formats::Vec3 origin{};
        bool light = false;
        int r = 255, g = 255, b = 255, exponent = 0; // te->DynamicLight's.
        float radius = 0, seconds = 0, decay = 0;
        std::string particle; // A particle definition; empty: none.
        float particle_seconds = 5.0f; // How long it plays.
    };
    void request_explosion_effect(ExplosionEffect e) { explosion_effects_.push_back(std::move(e)); }
    std::vector<ExplosionEffect> take_explosion_effects() { return std::exchange(explosion_effects_, {}); }
    // A particle effect that follows an entity (the original's SetParent and
    // MOVETYPE_FOLLOW): the client plays it at the entity's middle (its
    // body's, a physics prop's) wherever it moves, until detached or the
    // entity is gone; then it stops emitting where it is, and what it gave
    // off lingers for `linger` seconds. Changes for the client, until taken.
    struct AttachedParticle {
        std::uint32_t key = 0;
        EntityId entity = kNoEntity;
        std::string particle; // A particle definition (attach); empty on a detach.
        bool detach = false;
        float linger = 0;
    };
    std::uint32_t attach_particle(EntityId entity, std::string particle) {
        attached_particles_.push_back({++attached_particle_key_, entity, std::move(particle), false, 0});
        return attached_particle_key_;
    }
    // An AI schedule a script or a map puts an NPC on (FleeAndDie,
    // ChangeSchedule), by its name, for the game's loop; until taken.
    struct NamedSchedule {
        EntityId npc = kNoEntity;
        std::string schedule;
    };
    void change_schedule(EntityId npc, std::string schedule) { schedules_.push_back({npc, std::move(schedule)}); }
    std::vector<NamedSchedule> take_schedules() { return std::exchange(schedules_, {}); }
    // An NPC the player fed on and let go of with blood left (or a blow
    // parted them), for the game's loop; until taken
    // (docs/scripting/feeding.md#the-daze).
    void note_let_go(EntityId npc) { let_go_.push_back(npc); }
    std::vector<EntityId> take_let_go() { return std::exchange(let_go_, {}); }
    void detach_particle(std::uint32_t key, float linger) {
        attached_particles_.push_back({key, kNoEntity, {}, true, linger});
    }
    std::vector<AttachedParticle> take_attached_particles() { return std::exchange(attached_particles_, {}); }
    // A discipline particle on a character's bone (CDisciplineParticle::
    // Create, 0x10050ba5, attach type 2: the bone as one point), playing
    // `seconds` then stopping, what it gave off finishing. Until taken.
    struct BoneParticle {
        EntityId entity = kNoEntity;
        std::string particle;
        std::string bone;
        float seconds = 5.0f;
    };
    std::vector<BoneParticle> take_bone_particles() { return std::exchange(bone_particles_, {}); }
    // A params_explosion set off at `origin` by `inflictor`
    // (docs/scripting/physics.md#params_explosion): its light, damage,
    // particles, shake and sound as its spawnflags choose. False if `params`
    // names no params_explosion.
    bool explode(std::string_view params, const formats::Vec3& origin, EntityId inflictor);
    // A blast: the game rules' RadiusDamage (0x10128850), which a
    // params_explosion and an energy ball set off
    // (docs/scripting/damage.md#blasts).
    struct Blast {
        formats::Vec3 origin{};
        float radius = 0;
        float dice = 0; // Its damage: dice (a params_explosion's dmg_amount may have a fraction).
        DamageKind kind = DamageKind::Lethal;
        int bits = 0;
        EntityId inflictor = kNoEntity; // What went off (not hurt by it).
        EntityId attacker = kNoEntity;  // Whose blast it is.
        bool players = true, npcs = true, breakables = true; // What it may hurt.
        bool through_walls = false;     // Its last argument: no line needed.
    };
    // Hurts each thing the blast may hurt whose bounds meet its sphere and
    // whose body target (BodyTarget, noisy) a line through the world alone
    // reaches from it (unless through walls), skipping the dry for a blast
    // in water and those under water for one out of it: the dice less the
    // distance to that target times the dice over the radius, at least 1,
    // truncated. The dice the player is to take (none: the blast misses
    // them); with `hurt_player` false, the caller hurts them.
    std::optional<int> radius_damage(const Blast& blast, bool hurt_player = true);
    // What an env_physexplosion's Explode (0x1004ec60) reaches: what takes
    // damage and is MOVETYPE_VPHYSICS or has a physics object, the player
    // aside (docs/scripting/physics.md#env_physexplosion). Here: a physics
    // body; a living NPC (its shadow hull); a solid prop (CDynamicProp's
    // static object, 0x101907e0); a func_breakable or func_breakable_surf
    // (theirs, 0x1010d880, 0x10114bb0). The box it is found by and its body
    // target (BodyTarget, noisy: an NPC's drawn as for a blast).
    struct PhysBlastTarget {
        formats::Vec3 lo{}, hi{}, target{};
        bool npc = false;
    };
    std::optional<PhysBlastTarget> phys_blast_target(EntityId id);
    SoundSchemes& sound_schemes() { return sound_schemes_; }
    const SoundSchemes& sound_schemes() const { return sound_schemes_; }
    // The game says the player is fighting (striking, struck, or an NPC
    // after them): the schemes' combat music plays until
    // soundscheme_combat_music_time (15 s) after the last time.
    // `seen`: false while everyone after them has lost sight of them, which
    // is the same to the mood and tells OpenBL's Hunted Music.
    void note_combat(bool seen = true) {
        last_combat_ = time_;
        if (seen) {
            last_seen_fighting_ = time_;
        }
    }
    // Someone who does not fight the player is looking for them (Hunted Music).
    void note_search() { last_search_ = time_; }
    // Damage as it lands on a character (an NPC, or the player), for the
    // client's damage effects (docs/scripting/damage.md#damage-effects): who,
    // how much arrived, its bits. The latest 64 are kept until taken.
    struct DamageEvent {
        EntityId victim = kNoEntity;
        float points = 0;
        int bits = 0;
        EntityId attacker = kNoEntity;
    };
    void note_damage(const DamageEvent& event) {
        if (damage_events_.size() >= 64) {
            damage_events_.erase(damage_events_.begin());
        }
        damage_events_.push_back(event);
        tell({Happening::Kind::Hurt, event.victim, event.attacker, event.points, event.bits, {}});
        discipline_hits_.on_damage(*this, event.victim); // ShouldRemove_OnTakeDamage.
    }
    std::vector<DamageEvent> take_damage_events() { return std::exchange(damage_events_, {}); }
    // Someone a blast (DMG_BLAST) struck, soaked whole or not, to be thrown
    // (CreateDamageEffects, 0x1033113c, before the dice are rolled;
    // docs/scripting/damage.md#thrown-by-a-blast): away from `from` (none:
    // backward), as hard as its dice, `points`, make it.
    struct BlastThrow {
        EntityId victim = kNoEntity;
        std::optional<formats::Vec3> from;
        float points = 0;
    };
    void note_blast_throw(const BlastThrow& thrown) {
        if (blast_throws_.size() < 64) {
            blast_throws_.push_back(thrown);
        }
    }
    std::vector<BlastThrow> take_blast_throws() { return std::exchange(blast_throws_, {}); }
    // What mods' scripts may hear of (docs/MODS.md#events; OpenBL's), for
    // game::ModEvents: kept only while a mod listens (set_telling), the
    // latest step's, in order.
    struct Happening {
        // Power: a discipline of the player's, `who` the one aimed at.
        enum class Kind { Hurt, Died, Used, Made, Power } kind = Kind::Hurt;
        EntityId who = kNoEntity, by = kNoEntity;
        float amount = 0; // Hurt: the points; Power: its level.
        int bits = 0;     // Hurt: the damage's.
        std::string name; // Power: the discipline's internal name.
    };
    void set_telling(bool on) {
        telling_ = on;
        happenings_.clear();
    }
    bool telling() const { return telling_; }
    void tell(Happening h) {
        if (telling_ && happenings_.size() < 1024) {
            happenings_.push_back(std::move(h));
        }
    }
    // What mods' scripts decide (docs/MODS.md#deciding; OpenBL's), asked
    // before it happens: whether the player may use `target`, and the points
    // of health a blow is to take. Neither set, nobody is asked.
    struct Rulings {
        std::function<bool(EntityId target)> may_use;
        std::function<float(EntityId victim, EntityId attacker, float points, int bits)> change_damage;
    };
    void set_rulings(Rulings r) { rulings_ = std::move(r); }
    bool may_use(EntityId target) const { return !rulings_.may_use || rulings_.may_use(target); }
    float change_damage(EntityId victim, EntityId attacker, float points, int bits) const {
        return points > 0 && rulings_.change_damage ? rulings_.change_damage(victim, attacker, points, bits) : points;
    }
    std::vector<Happening> take_happenings() { return std::exchange(happenings_, {}); }
    // A number to float over an NPC (docs/UI.md#damage-floaters): the
    // server's queue (0x1023e4b0), which the base damage code fills with the
    // points taken and a boss's code with its own (Ming Xiao's tentacles).
    // The latest 64 are kept until taken.
    struct Floater {
        EntityId victim = kNoEntity;
        int points = 0;
    };
    void note_floater(const Floater& floater) {
        if (floaters_.size() >= 64) {
            floaters_.erase(floaters_.begin());
        }
        floaters_.push_back(floater);
    }
    std::vector<Floater> take_floaters() { return std::exchange(floaters_, {}); }
    // A character that died burning to ash (Character::burning_death;
    // CBaseCombatCharacter::CreateCorpse, vampire.dll 0x1032c0e0, and
    // CBaseAnimating::BurnModel, 0x10090580; docs/scripting/damage.md#burning-death),
    // for the client: whose body, and the skeleton that stands in it
    // (GetSkeletonModelName, 0x103408e0: by its sex). Kept until taken.
    struct Burning {
        EntityId body = kNoEntity;
        std::string skeleton;
        bool alive = false; // burn_model's: the body goes on playing as it burns.
    };
    std::vector<Burning> take_burnings() { return std::exchange(burnings_, {}); }
    // The NPCs that have died (die(): hurt_npc's and kill_npc's), whatever
    // killed them, for the client to show the deaths no code of its own
    // shows: a script's TakeDamage, a trigger_hurt's, a blast's
    // (docs/scripting/melee.md#ragdolls). Kept until taken.
    std::vector<EntityId> take_deaths() { return std::exchange(deaths_, {}); }
    // A spray of shards for the client to throw (the server's
    // te->ShatterSurface, which the client's C_TEShatterSurface turns into
    // its particles: docs/scripting/props.md#func_breakable_surf): a
    // rectangle `width` by `height` from `origin` along the right and up of
    // `angles`, cut into squares of `shard_size`, flung from `force_origin`
    // by `force`. The latest 512 are kept until taken.
    struct Shatter {
        formats::Vec3 origin{}, angles{}, force{}, force_origin{};
        float width = 0, height = 0, shard_size = 4.0f;
        int surface_type = 0; // 0 glass, 1 tile.
        std::array<std::uint8_t, 3> front{255, 255, 255}, back{255, 255, 255};
    };
    void note_shatter(const Shatter& shatter) {
        if (shatters_.size() >= 512) {
            shatters_.erase(shatters_.begin());
        }
        shatters_.push_back(shatter);
    }
    std::vector<Shatter> take_shatters() { return std::exchange(shatters_, {}); }
    // Pieces for the client to throw as a func_breakable breaks (the
    // server's te->BreakModel in CBreakable::Die, vampire.dll 0x1010eb8e,
    // which the client's CTempEnts::BreakModel, client.dll 0x1003bca0, makes
    // into temporary models: game::BreakShards): `model`'s pieces from a box
    // `size` across about `origin`, at `velocity` scattered by
    // `randomization`, living `life` seconds and up to 2 more; `count` 0 for
    // one each 432 square units of the box's faces, at most 100. `flags`
    // are the break's material: 1 glass, 2 metal, 4 flesh, 8 wood, 0x40
    // concrete. The latest 64 are kept until taken.
    struct BreakModel {
        formats::Vec3 origin{}, size{}, velocity{};
        std::string model;
        float randomization = 100.0f, life = 2.5f;
        int count = 0, flags = 0;
        // What broke, and the blow, shot or blast that broke it, if one did:
        // where it struck and its push, as a func_breakable_surf's (for
        // OpenBL's realistic glass; the original sends neither).
        EntityId source = kNoEntity;
        std::optional<formats::Vec3> struck;
        formats::Vec3 force{};
    };
    void note_break_model(BreakModel b) {
        if (break_models_.size() >= 64) {
            break_models_.erase(break_models_.begin());
        }
        break_models_.push_back(std::move(b));
    }
    std::vector<BreakModel> take_break_models() { return std::exchange(break_models_, {}); }
    // `id` has just died: if it burns to ash, "vampire burning death.wav"
    // plays on it (volume 1, attenuation 0.8, pitch 100) and the client is
    // told; an NPC's body is removed 10 seconds later (the corpse's
    // SUB_Remove). The player's stays for the death sign. True if it burns.
    bool burn_body(EntityId id, const Character& character);
    // A living NPC's BurnModel (TASK_BURN_MODEL, the pestilence's
    // SCHED_TROIKA_D_PESTILENCE: the troika's start case 0x145, vtable 0x3cc
    // with GetSkeletonModelName, 0x3d0): it burns to ash as it goes on, its
    // skeleton within, with neither the death's sound nor its removal. A
    // kindred's death later still sounds and removes the body, but draws no
    // second burn (OpenBL's: the original's CreateCorpse burns it again;
    // what shows then was not checked).
    void burn_model(EntityId id);
    // A living character about to take damage, whatever it will come to
    // (the top of CBaseCombatCharacter::OnTakeDamage_Alive, vampire.dll
    // 0x103302e0; docs/scripting/disciplines.md#fortitude). With Fortitude
    // at work (impact_fortitude_soak: a kindred's Active_Fortitude, anyone
    // else's Active_Shield_of_Faith, 0x103300c0) its body shows hard for a
    // fifth of a second (render fx 0x1a, which UpdateCharacter takes off 0.2 s
    // on, 0x1032487e) and one of Fortitude's three soak sounds plays
    // (stats.txt's Snd_Extra1UI to 3UI, picked evenly; volume 1,
    // attenuation 0.8). Else, with a Blood Shield up, the shield shows
    // brighter for as long (render fx 0x25, back to 0x24).
    enum class StruckFlash { None, Fortitude, BloodShield };
    static constexpr double kStruckFlash = 0.2;
    void note_struck(EntityId victim);
    // How the body of `id` shows a blow just taken: nothing once the fifth
    // of a second is over, or what gave it has ended meanwhile.
    StruckFlash struck_flash(EntityId id) const;
    // Those showing one now.
    std::vector<EntityId> struck_flashing() const;
    // A character struck jerks (CBaseCombatCharacter::DamageFlinch,
    // vampire.dll 0x103229d0; docs/scripting/melee.md#the-flinch): the pose
    // of a hit to the head or to the body, picked evenly, by the way it was
    // struck, `along` (from what struck it to it), over whatever it plays.
    // Every blow neither dodged nor blocked, every shot that meets one (once,
    // however many of its pellets do) and every blast makes one (their
    // TraceAttacks), hurting or not, and a discipline's hit with a Flinch.
    // The dead do not, nor does Ming Xiao (m_bNoFlinch, 0x10390f92); nor
    // the Gargoyle for a bullet or a shotgun's (`bits`), a blow of no points
    // or as he dies (his DamageFlinch, 0x10378cb0). Three at once; one more
    // takes the oldest's place.
    struct Flinch {
        bool head = false;  // ACT_HIT_HEAD, else ACT_HIT_TORSO.
        float yaw = 0;      // hit_yaw: the way struck against the facing, up to 30 degrees off (degrees).
        double start = -1;  // World time.
        std::uint32_t serial = 0; // Its own number, from 1.
    };
    static constexpr std::size_t kFlinches = 3;
    static constexpr double kFlinchSeconds = 0.4; // 0.1 in, 0.3 out.
    void flinch(EntityId id, const formats::Vec3& along, int bits = 0, float points = 1.0f);
    // Those `id` shows now.
    std::vector<Flinch> flinches(EntityId id) const;
    // Before `attacker` does `victim` damage by dice: what is carried against
    // its like (sim::special_damage) makes itself heard on the carrier (its
    // SoundFX) and marks them for the impact (Character::kSpecialHit), or the
    // mark is taken off (0x1022fcda, ApplySpecialDamageModifier 0x1033db30).
    // Returns the percent of the damage that counts; 0, all of it.
    int special_damage(EntityId victim, EntityId attacker);
    std::optional<double> last_combat() const { return last_combat_; }
    std::optional<double> last_seen_fighting() const { return last_seen_fighting_; }
    std::optional<double> last_search() const { return last_search_; }
    // Surfaces (scripts/surfaceproperties.txt): what a trace's texinfo is
    // made of, by its material's "$surfaceprop" ("default" if it has none,
    // or without files).
    const formats::SurfaceProperty& surface(std::int32_t texinfo) const;
    const formats::SurfaceProperties& surface_properties() const;
    // The impact effects (vdata/system/particleimpacttable.txt); empty
    // without files.
    const formats::ParticleImpactTable& particle_impact_table() const;
    // A game sound by its name (case-insensitive); null if no sound script
    // has it, or without files.
    const GameSound* game_sound(std::string_view name) const;
    // Plays one: one of its waves, at its volume times `volume`, its pitch
    // and sound level, from `source`. 0 if there is no such sound.
    SoundId play_game_sound(EntityId source, std::string_view name, float volume = 1.0f);
    // One of a surface's or scheme's sound files, picked at random (empty if
    // the list is).
    std::string pick_sound(const std::vector<std::string>& files);
    std::mt19937& sound_rng() { return sound_rng_; }
    // A folder scheme's sound (vampire.dll's SndScheme tables): under
    // sound/<folder>, "<name>.wav" or one of "<name>_1.wav", "<name>_2.wav",
    // ...; a folder lacking it falls back to its parent's
    // (weapons/melee/baton: weapons/melee/swish_N). Empty if none has it.
    std::string scheme_sound(std::string_view folder, std::string_view name);
    // The same with numbered variants capped at `max_range` (the Character
    // scheme's MaxRange: 1 to that many, not the folder's every one).
    std::string scheme_sound(std::string_view folder, std::string_view name, int max_range);
    // sndscheme_char.txt's sounds: each one's MaxRange (3 if not given;
    // Float's 12), and the activities that play it (CVSoundActivityTable),
    // by name without case.
    struct CharacterSound {
        int max_range = 3;
        std::vector<std::string> activities;
    };
    const std::map<std::string, CharacterSound, ILess>& character_sounds() const;
    // scripts/sentences.txt's groups: each name less its number (SPI_DIES
    // for SPI_DIES0 and SPI_DIES1) and the sounds of its sentences, in order.
    const std::map<std::string, std::vector<std::string>, ILess>& sentence_groups() const;
    // Plays a sound from an entity (volume 0..1; Source's ATTN_NORM, 75 dB,
    // unless given); 0 if `path` is empty.
    SoundId play_sound(EntityId source, std::string path, float volume = 1.0f, int soundlevel = 75);

    Entity* entity(EntityId id);
    const Entity* entity(EntityId id) const;
    std::size_t entity_count() const { return entities_.size(); }
    // The ids of the entities that are a T, in order. The table only grows
    // and an entity keeps its class, so each is cast once rather than on
    // every loop over the whole table. Loop by index: an entity created in
    // the loop may lengthen the list.
    template <class T>
    const std::vector<EntityId>& ids_of() const {
        ClassIds& c = class_ids_[std::type_index(typeid(T))];
        for (; c.cast < entities_.size(); ++c.cast) {
            if (dynamic_cast<const T*>(entities_[c.cast].get())) {
                c.ids.push_back(static_cast<EntityId>(c.cast));
            }
        }
        return c.ids;
    }
    // Entities whose targetname matches `name` (case-insensitive; a trailing
    // '*' matches any ending), else those of that classname.
    std::vector<EntityId> find(std::string_view name) const;
    // Only by targetname, or only by classname (as scripts look them up).
    std::vector<EntityId> find_by_name(std::string_view name) const;
    std::vector<EntityId> find_by_class(std::string_view classname) const;
    // The events_player entities that tell of the player's events now:
    // those enabled (CPlayerEvents' "enabled" key, on unless 0, and its
    // EnableOutputs and DisableOutputs; the fire at 0x102271d0 asks it).
    std::vector<EntityId> player_events() const;
    // The player's four "viewmodel" entities (CreateViewModel, vampire.dll
    // 0x1015d6d0). Scripts set the models of the third, the weapon in first
    // person, and the fourth, its hands. Made when a script first asks for
    // them (OpenBL's); none before.
    void make_view_models();
    const std::vector<EntityId>& view_models() const { return view_models_; }

    // Creates an entity once the map runs (scripts' CreateEntityNoSpawn): of
    // the class `pairs` names, not yet spawned. spawn() then spawns and
    // activates it. Scripts create point entities (keys, inspection nodes);
    // created brush entities would neither block nor be touched yet.
    EntityId create(formats::BspEntityPairs pairs);
    void spawn(EntityId id);

    // Queues `input` on every entity `target` names, after `delay` seconds.
    // Keywords: !self and !caller (the caller), !activator, !player (the
    // player, once spawned) and !playercontroller (the player's controller
    // NPC: nobody when there is none).
    void queue_input(std::string_view target, std::string_view input, std::string_view parameter, double delay,
                     EntityId activator, EntityId caller);
    // As queue_input, delivered through call_input: what the original does
    // to the entity directly, not as an input (scripts' ChangeMap).
    void queue_direct_input(std::string_view target, std::string_view input, std::string_view parameter,
                            double delay, EntityId activator, EntityId caller);
    // Delivers `input` to one entity now (scripts calling inputs as methods);
    // the outputs it fires are queued as usual. False if neither its class
    // nor the common inputs understood it, or the entity is gone. `named`:
    // how the sender named it, for the trace (default: its targetname).
    //
    // CBaseEntity::AcceptInput's (vampire.dll 0x100abc90), which the map's
    // I/O and the scripts' input methods go through: a hidden entity
    // (Entity::script_hidden: ScriptHide, StartHidden) takes no input but ScriptUnhide. The rest
    // are dropped, counting as handled ("IGNORED by ScriptHidden() entity").
    bool fire_input(EntityId target, std::string_view input, std::string_view parameter, EntityId activator,
                    EntityId caller, std::string_view named = {});
    // fire_input without the hidden entity's refusal: for what the original
    // does to an entity by calling its class directly.
    bool call_input(EntityId target, std::string_view input, std::string_view parameter, EntityId activator,
                    EntityId caller, std::string_view named = {});
    // Queues a Python statement for the script host, after `delay` seconds.
    void queue_script(std::string_view statement, double delay, const ScriptContext& context);
    // Evaluates a Python expression now (logic_pythoncheck): its truth, or
    // nullopt without a script host or if it raised.
    std::optional<bool> check_script(std::string_view expression, const ScriptContext& context) {
        return scripts_ ? scripts_->check(expression, context) : std::nullopt;
    }
    void remove(EntityId id);
    // Drops the queued inputs and statements an entity's outputs sent (logic_relay's CancelPending).
    void cancel_pending(EntityId caller);

    // Switchable light styles (32..63): on or off. Styles below 32 are not
    // switched here (0 is always on, 1..12 animate on their own).
    bool light_style_on(std::size_t style) const { return style < kLightStyleCount && style_on_[style]; }
    void set_light_style(std::size_t style, bool on);
    // A switchable style's pattern (a light's "pattern", SetPattern): its
    // brightness letter by letter, ten a second, 'a' dark, 'm' as lit, 'z'
    // twice as bright; empty: steady.
    std::string_view light_pattern(std::size_t style) const {
        return style < kLightStyleCount ? std::string_view(style_patterns_[style]) : std::string_view();
    }
    void set_light_pattern(std::size_t style, std::string_view pattern);
    // What a style shows at `time`: 0 off, 1 as lit.
    float light_style_value(std::size_t style, double time) const;
    // Where an entity is drawn relative to its map pose: the turn the map
    // gives its own brushes (Entity::rest), its own motion, then its
    // parents' (a knob turns with its door); empty if there is none.
    std::optional<Transform> render_transform(EntityId id) const;
    // It has the player for a parent, or for a parent's parent.
    bool rides_player(EntityId id) const;
    // Where an entity is now, whatever carries it (GetAbsOrigin, vt +0x364,
    // 0x100b31b0): its map place, moved as render_transform says. The
    // origin of one with no such id is 0 0 0.
    formats::Vec3 abs_origin(EntityId id) const;
    // Its middle there (WorldSpaceCenter, vt +0x300): its body's, else its
    // box's (prop_box, entity_box), else its abs_origin.
    formats::Vec3 world_center(EntityId id) const;
    // The same without its own rest: what its children are carried by, and
    // what its motion adds up to.
    std::optional<Transform> carried_transform(EntityId id) const;
    // A door the map has standing open, as it spawns: what the map ties to
    // it takes its place from it as it stands now (docs/scripting/locks.md
    // #a-door-the-map-turns).
    void tie_open(EntityId door);
    // The same as it is drawn: a physics body's motion (and what its
    // children are carried by) as PhysicsProps::drawn_motion draws it,
    // between its last tick's places. For drawing only; the game goes by
    // render_transform.
    std::optional<Transform> drawn_transform(EntityId id) const;

    // Sweeps a box through the world and the solid brush entities in their
    // current pose (doors, walls, breakables); hidden and removed ones let it
    // through. With contents::Monster in the mask, also the hulls of NPCs
    // standing (npc_solid_class; not the dead), unless the box starts in one.
    // `ignore`, `ignore2`: entities not to collide with; with `ignore2` the
    // whole of its family too (what shares its topmost parent: a fan's hub
    // and its blades). contents::SkipProps in the mask leaves the props out.
    Trace trace(const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& mins,
                const formats::Vec3& maxs, std::int32_t mask = contents::PlayerSolid,
                EntityId ignore = kNoEntity, EntityId ignore2 = kNoEntity) const;
    // Whether what a trace met is climbed as a ladder (CGameMovement::OnLadder,
    // vampire.dll 0x101234d0: a brush of CONTENTS_LADDER, or a surface that
    // is climbable, which no shipped one is), or, *OpenBL's*, a brush that
    // moves with a door the map marks climbable: the bars of the crypt's
    // trap grates (docs/scripting/movement.md#ladders).
    bool climbs(const Trace& t) const;
    // The loose physics props a box stands in: with a body not frozen, not
    // debris, not what the player carries.
    std::vector<EntityId> props_overlapping(const formats::Vec3& at, const formats::Vec3& mins,
                                            const formats::Vec3& maxs) const;
    // The topmost parent of an entity (itself if it has none).
    EntityId family(EntityId id) const;
    // Until unfocus_traces, trace looks only at the brush entities, props
    // and characters whose bounds meet the box [lo, hi] (a body's points
    // swept over a substep: thirty-two traces at the few things near them
    // rather than at every one of the map). Traces must stay inside the box.
    // Between begin_trace_focus and end_trace_focus, the entities' poses do
    // not change (a physics substep's collisions): each is read once, at
    // the beginning, rather than at each focus.
    void focus_traces(const formats::Vec3& lo, const formats::Vec3& hi);
    void unfocus_traces() {
        focus_.active = false;
        collision_->unfocus();
    }
    void begin_trace_focus();
    void end_trace_focus() { focus_.table = false; }
    // In the focus, what a box starting in it is not stopped by: a
    // displacement (a surface, not a solid) or a character (a box overlapping
    // one is let out of it). A box trace finding nothing does not show the
    // focus empty then.
    bool focus_has_surfaces() const;
    // In the focus: the edges of the map, the brush entities and the props
    // that stand still, for body `id` (in the world; `entity`
    // as Trace's). Not those of props that move, but for an item's, which
    // those asleep hold up too.
    struct SolidEdge : Collision::Edge {
        std::int32_t entity = -1;
    };
    void solid_edges(EntityId id, const formats::Vec3& lo, const formats::Vec3& hi, std::int32_t mask, EntityId family,
                     std::vector<SolidEdge>& out) const;
    // Collision::cut_group of body `id`'s hulls posed by `now`, the edge in
    // the world; a step before the body was posed by `before`.
    std::optional<Collision::Cut> cut_body(EntityId id, const Transform& now, const Transform& before,
                                           const SolidEdge& edge) const;
    // The collision shape of a model's body (its .phy), read once.
    const PhysicsShape* physics_shape(std::string_view model);
    // A point swept against prop entity `id` alone, as it is posed now (as
    // trace finds the props); fraction 1 if it has no hull.
    Trace trace_prop(EntityId id, const formats::Vec3& start, const formats::Vec3& end) const;
    // The entities of the NPC classes that stand in the way, found once
    // (entities are only ever added; their classes do not change): the dead,
    // hidden and removed ones too.
    const std::vector<EntityId>& npc_solids() const;
    const Collision& collision() const { return *collision_; }
    // Static props stand in the way (docs/formats/physics.md#static-props): each solid
    // one's collision hulls, from its model's .phy (solid 6, VPhysics), or
    // its model's box (solid 2), placed as the map places the prop. Prop
    // entities (prop_physics, prop_dynamic, ...; not "solid" "0", not door
    // knobs) likewise, in their own space, traced as they are posed now
    // (hidden and removed ones let traces through). Returns how many props
    // were made solid, static and entities.
    std::size_t load_prop_collision(const vfs::GameFileSystem& files);
    // A prop entity made while the map runs (a broken prop's gibs) made
    // solid the same way, with a body if it is a prop_physics. False
    // without files, or if its model has no hull.
    bool add_prop_collision(EntityId id);
    // A prop entity whose model changed (a prop_destructable's next damage
    // model) made solid by its new model's hulls in place of its old ones.
    // False if the new model has none (it is then not solid).
    bool reshape_prop_collision(EntityId id);
    // Damage done to an entity that is not a character (Entity::take_damage;
    // one phys_convert made physical is pushed by it): false if it takes none.
    bool damage(EntityId id, const Entity::Damage& damage);
    // phys_convert's ConvertTarget (docs/scripting/physics.md#phys_convert):
    // a brush entity (a door, a func_brush) or a model entity (a
    // prop_dynamic) made a physics object where it stands, awake; debris if
    // `debris`. Its class's own behaviour stops (only the inputs every
    // entity has reach it), its parent no longer carries it. False if it is
    // one already or has no collision. `restoring`: from a save, which holds
    // its pose already.
    bool convert_to_physics(EntityId id, bool debris, bool restoring = false);
    bool converted(EntityId id) const { return converted_.count(id) != 0; }
    // The scripts' SetModel, SetOrigin and SetAngles (docs/scripting/README.md#entities).
    // Its model, if that model loads (vampire.dll 0x101977a0 precaches it
    // and sets nothing when it does not); false if not.
    bool set_model(EntityId id, std::string_view model);
    // Where it is and how it is turned in the world (0x101975e0, 0x101976b0:
    // CBaseEntity's SetAbsOrigin and SetAbsAngles), by its motion, under its
    // parents' if they carry it; a physics body goes with it. The player is
    // moved (its feet), or turned (its view).
    bool set_origin(EntityId id, const formats::Vec3& origin);
    bool set_angles(EntityId id, const formats::Vec3& angles);
    // Its angles in the world now: its map angles turned by its motion (a
    // brush entity's as the map has them: its "angles" do not turn its model);
    // the player's, the way it looks (Player::angles).
    formats::Vec3 world_angles(EntityId id) const;
    // The entities whose models changed since last asked (the renderers').
    std::vector<EntityId> take_model_changes() { return std::exchange(model_changes_, {}); }
    // Entities the Color or Alpha input changed: their rendercolor and
    // renderamt are the inputs' now (send_input), for the drawing.
    const std::vector<EntityId>& recolored() const { return recolored_; }

    // The player, created at the first info_player_start (a unit above it,
    // lifted out of anything solid) the first time it is asked for. With
    // rules set, it is the character given to set_player_character, or one
    // with every stat at its default.
    Player& spawn_player();
    // The character rules from the game data; must outlive the world.
    void set_rules(const Rules* rules) { rules_ = rules; }
    const Rules* rules() const { return rules_; }
    // The mods' rules for groups of NPCs (openbl/sim/group_rules.hpp) and this
    // map's name, by which they may say who; both outlive the world. The map's
    // NPCs are given their weapons now, each its stats as its sheet is made.
    void set_group_rules(const GroupRules* rules, std::string map);
    // The map's name, where a rule of the original's asks for it.
    void set_map_name(std::string map) { map_name_ = std::move(map); }
    // The rules or what they are set to have changed: NPCs whose sheets are
    // made take what they give now, where a stat is still as it was given.
    void take_group_rules();
    void set_player_character(Character character) { player_character_.emplace(std::move(character)); }
    Player* player() { return player_; }
    const Player* player() const { return player_; }
    // An NPC's character sheet (docs/scripting/melee.md#resolution), made
    // the first time it is asked for from the NPC's "stattemplate"
    // (NPCGeneric when that names none the rules have). nullptr without
    // rules, or for an entity that is not one (npc_character_class).
    Character* character(EntityId id);
    // Damage done to an NPC: its whole points onto its sheet (take_damage).
    // Hurt, the NPC fires OnDamaged (itself the activator); an invincible one
    // takes nothing and fires it all the same; killed, OnDeath (`attacker` the activator)
    // and drops its weapon (drop_weapon).
    // Returns whether it died of it; nothing happens to an NPC already dead.
    // `from` says how it came, for Ming Xiao's damage code (HurtFrom).
    bool hurt_npc(EntityId id, float points, int bits, EntityId attacker, const HurtFrom& from = {});
    // Catching fire (docs/scripting/damage.md#catching-fire): a burn on an
    // NPC that can be set on fire (can_be_set_on_fire) lights it for 4 to
    // 5.5 s and is held back, not dealt (CreateDamageEffects, 0x10330d00,
    // flags it and OnTakeDamage stops at 0x1033050b); its SCHED_TROIKA_ONFIRE
    // (game::NpcFires) deals it at the burning loop's end (end_burning).
    struct Ignition {
        EntityId npc = kNoEntity;
        float seconds = 0; // How long its fire burns unless put out.
    };
    std::vector<Ignition> take_ignitions() { return std::exchange(ignitions_, {}); }
    // The NPCs whose fire was put out (end_burning): it stops, and what it
    // gave off is gone 2 s on.
    std::vector<EntityId> take_fires_out() { return std::exchange(fires_out_, {}); }
    // Its fire burns (COND_ON_FIRE, which the troika's GatherConditions,
    // 0x102b2d0e, sets while any of its hitboxes' fires is on).
    bool npc_on_fire(EntityId id) const;
    // CAI_BaseNPCTroika::CanBeSetOnFire (0x102ad0c0): a class that takes it
    // (catches_fire_class), alive, not on fire, and 15 s since its last fire
    // was put out.
    bool can_be_set_on_fire(EntityId id) const;
    // OpenBL's (docs/scripting/melee.md#staking): a stake can hold it, being
    // a vampire with less than kStakeBelow of its health left, neither a
    // boss nor one with a conversation, not on fire and not staked already.
    bool can_be_staked(EntityId id) const;
    // TASK_ON_FIRE_LOOP's end (0x102abffe): the burns held back dealt; then,
    // alive, its fire put out and 15 s before it can catch again (vtable
    // +0x9a0, 0x102ad110).
    void end_burning(EntityId id);
    // The burns held back dealt now, the fire left burning (OpenBL's: for
    // an NPC whose schedule cannot start).
    void deal_held_burns(EntityId id);
    // An NPC killed outright, as the original's stealth kill kills
    // (CBasePlayer 0x10165d90: Event_Killed, then Event_Dying, never
    // TakeDamage): its death as hurt_npc's (OnDeath, the death sound, the
    // body's act, the player's kill, its weapon dropped, its loot, a
    // burning death), but no damage (no OnDamaged, no pain, no damage
    // event, no noise of it). False for one already dead or not an NPC,
    // and for the Gargoyle, whose death it only begins (Npc::Stone), but
    // `gibbed`, as that death ends: he bursts (Event_Gibbed).
    bool kill_npc(EntityId id, EntityId attacker, bool gibbed = false);
    // An NPC dead: the weapon it held ("additionalequipment"), when one to
    // drop (droppable, a weapon not hidden, with a world model), made to lie
    // on the floor by it, an item_* the player picks up; a gun with 1 to its
    // Dropped_Ammo rounds in it (Weapon_Drop, 0x1032ce40). Its id, or kNoEntity.
    EntityId drop_weapon(EntityId id);
    // An item let go of by `who` (docs/scripting/physics.md#items), as
    // CBaseCombatWeapon's OnDrop has it (0x10252910): from 35 units over
    // their feet, the player's thrown along the view at 64 to 128 units a
    // second, anyone else's falling; turning at 200 degrees a second about
    // each axis (Drop, 0x10252a90). `rounds` as lay_item's. Where it cannot
    // be a body (no collision model) it is laid at their side.
    EntityId drop_item(std::string_view item, EntityId who, int rounds = -1);
    // An item of the map's own, just shown, that hangs more than 30 units
    // over what is under it: it gets a body and falls (docs/scripting/
    // physics.md#items). In the original every item is one from the start;
    // OpenBL's others stay where the map has them. True if it does.
    bool settle_item(EntityId id);
    // An item laid on the floor under `at` (an item_* the player picks up,
    // facing `yaw`), a gun with `rounds` in it ("rounds"; -1: full); its id,
    // or kNoEntity for an item with no world model.
    EntityId lay_item(std::string_view item, const formats::Vec3& at, float yaw, int rounds = -1,
                      EntityId ignore = kNoEntity);
    // The player takes `item` from a container's or a body's loot screen
    // (docs/scripting/containers.md#guns-and-their-rounds): a gun holding
    // `rounds` as Character::take_gun takes it, with
    // weapons/misc/ammo_pickup.wav (GiveAmmo's) when its rounds join their
    // ammunition; what did not fit stays in the gun, laid at their feet
    // (OpenBL's). Anything else joins their items.
    void take_loot(std::string_view item, int rounds);
    // Whether the player may not take `item`, told so with Cant_Get_Weapon's
    // notice ("You already have this weapon."): a melee weapon of a kind
    // they carry. The original's pickup (BumpWeapon, 0x10173f90, a loot
    // screen's Take too) asks the player's virtual 0x5f8 (0x10177210): a
    // weapon whose flags have 0x18000, every CWeaponMelee's, and
    // Weapon_OwnsThisType. Guns, thrown weapons and the rest pass, and melee
    // weapons a mod's files make stackable, as the Unofficial Patch's do
    // (its loader's bStackableWeapons lifts the refusal in the original).
    bool refuse_second_weapon(std::string_view item);
    // Item_Gained's notice for `item`, new to the player: "Item Gained: "
    // and its PrintName (UIHudFeedbackStrs' Name3, cut at 63 characters), as
    // the original's pickup sends it (vampire.dll 0x10174245). Picking up and
    // scripts' GiveItem (GiveNamedItem, the same pickup) send it.
    void item_gained(std::string_view item);
    // Whether an NPC can dodge or block a melee blow from `from`
    // (WasMeleeBlocked): alive, holding a melee weapon (its
    // "additionalequipment" a sim::melee_item), and facing it.
    bool can_block(EntityId id, const formats::Vec3& from);
    // Fires the touch triggers the player has entered, is in, or has left
    // (after each move).
    void update_touches();
    // NPCs touch the triggers that let them (spawnflag 2) as the player
    // does: checked as the clock advances, for the NPCs moved since
    // (Entity::place tells) and those inside one already. retouch_npcs:
    // every NPC is checked anew (a trigger was enabled, an NPC shown).
    void note_moved(EntityId id) {
        if (!npc_triggers_.empty()) {
            moved_npcs_.push_back(id);
        }
    }
    void retouch_npcs() { retouch_npcs_ = true; }
    // A trigger's flags changed (EnableFlagNPC, DisableFlagClient...): it
    // joins those NPCs are checked against if they touch it now.
    void trigger_flags_changed(Trigger& trigger);
    // Who is in a trigger now: the player if it touches it, and the NPCs.
    std::vector<EntityId> touchers(const Trigger& trigger) const;
    // `activator` presses use looking from `eye` along unit `direction`: the
    // nearest usable thing within reach, a brush entity the ray hits or a
    // small prop it passes close to. Returns what was used, or kNoEntity.
    EntityId use(EntityId activator, const formats::Vec3& eye, const formats::Vec3& direction);
    // What use would reach from `eye` along `direction`, used or not: the
    // nearest brush entity, door volume or small prop; kNoEntity if nothing.
    EntityId use_target(EntityId activator, const formats::Vec3& eye, const formats::Vec3& direction) const;
    // Whether something else to use stands close by `target` (their middles
    // within 24 units) in sight of `eye`: a lift's buttons, things on a
    // shelf. *OpenBL's*, for the crosshair in third person
    // (docs/UI.md#the-ring-in-third-person). Doors, their knobs and people
    // are left out, and two things the player could only pick up and carry
    // are no choice.
    bool use_choice(EntityId activator, EntityId target, const formats::Vec3& eye) const;
    // What the HUD shows for something the player can use (docs/UI.md#use-icons):
    // client.dll's CHudUseIcon, its icon in the frame at the foot of the
    // screen; the thing itself glowing (highlights/*).
    struct UseIcon {
        std::string material;  // hud/Context_Icons/... or an item's picture.
        std::string label;     // An item's name, under it.
        std::string highlight; // What it glows with; empty: none.
        bool talk = false;     // Someone to talk to: no crosshair then.
    };
    std::optional<UseIcon> use_icon(EntityId target) const;
    // Why an NPC that talks will not talk to the player now, empty when it
    // will: the troika NPC's notice (CanTalk, its vt+0x49c, vampire.dll
    // 0x102c21c0), which the use icon (0x102c0220), the player's use
    // (CBasePlayer::PlayerUse, 0x10167a87: refused, nothing is used) and the
    // talk search (0x10167470) and an NPC starting a conversation
    // (TASK_START_PLAYER_DIALOG, 0x102a4e98) ask: dead ("dead"),
    // unconscious (MiscFlags bit 0, "unconscious"), hidden by a script
    // (+0xf4, ScriptHide: "hidden"); voicing a line (PlayDialogFile:
    // "talking"); fighting, busy with a discipline or what the game says
    // (npc_refuses_talk: fleeing, cowering, suspicious, held), the
    // states whose mask (+0x5b64, 0x1026e3e0) has bit 4, and NO_DIALOG
    // ("busy"); the player hidden by Obfuscate ("does not notice the
    // player") or in frenzy (driven by npc_VFrenzyShadow, whose class is 3:
    // "the player is in frenzy"); a level change on its way (the game
    // rules' +0x4ac: "the level is changing"); fearing the player
    // ("afraid"; hating them is talks'). docs/scripting/perception.md#its-notice.
    // `player_asks`: it is the player's use key that would begin the talk,
    // which hides from nobody (OpenBL's: Perception::talking_breaks_cover).
    std::string_view talk_refusal(EntityId npc, bool player_asks = false) const;
    // The game's part of that: an NPC in a state of the game layer's that
    // refuses (NpcReactions' flight, cowering and suspicion).
    void set_npc_refuses_talk(std::function<bool(EntityId)> refuses) { npc_refuses_talk_ = std::move(refuses); }
    // Busy with a discipline (IsBusyWithDiscipline, 0x1033e2b0: the
    // D_IS_BUSY flag the powers' hits' schedules set): no talk, and a
    // StartPlayerDialog sent it is dropped (0x1029efc3).
    void set_npc_busy_with_discipline(std::function<bool(EntityId)> busy) { npc_disciplined_ = std::move(busy); }
    bool npc_busy_with_discipline(EntityId id) const { return npc_disciplined_ && npc_disciplined_(id); }
    // An infobar message for the player (infobartypes.txt by name, its text
    // strings.txt's Infobar_Strings at `index`, then `detail`): its sound
    // (Interface/Infobar/<name>.wav) now, the message for the HUD to take
    // (docs/UI.md#messages). Disabled types say nothing.
    struct InfobarMessage {
        std::string type; // infobartypes.txt's InternalName, as asked.
        std::string text;
        bool hud = true; // HudMsg: a line at the top left in its colour; else the centred notice with its icon.
        bool filter_multiple = false, reset_timer = false;
        int r = 230, g = 230, b = 255;
    };
    void infobar(std::string_view name, int index, std::string_view detail = {});
    // The same, the type's place in infobartypes.txt its index. `detail` is
    // the text of a Passed_Str type, what follows the string of the others
    // (a Data type's number).
    void infobar(std::string_view name, std::string_view detail = {});
    // The same, with `text` as its line: one the client builds itself
    // (Obfuscate's failures, UIHudObfFeedbackStrs' "Level Two Obfuscate
    // Failed: " before the type's string).
    void infobar_text(std::string_view name, std::string text);
    // OpenBL's: a line of a mod's own (docs/MODS.md#events), silent.
    void notice(std::string text);
    // OpenBL's: for the next `seconds` of this map's time the centred
    // notices (the types that are not HudMsg) are neither shown nor heard.
    // The game asks it as a session begins, a new game's Accept or a loaded
    // save: what a start script hands the character it sets up (Prelude
    // II's import: humanity, money, experience, four quests) would stand in
    // a row over the game's first minute, as it does in the original.
    void hush_notices(double seconds) { notices_hushed_until_ = time_ + seconds; }
    // A prop entity's box in the world (the bounds of its collision hulls,
    // posed where it is now); a brush entity's, the bounds of its brush
    // model where it is now (what melee swings and blasts find a
    // func_breakable by: CBreakable's flag 0x20000000); nullopt for one
    // without (load_prop_collision).
    std::optional<std::pair<formats::Vec3, formats::Vec3>> prop_box(EntityId id) const;
    // An entity's box in the world, its middle WorldSpaceCenter (what an
    // inspection_node's glint fills, client.dll's EntityBox, 0x100b01a0: its
    // parent's render bounds, as posed): a brush entity's as prop_box; any
    // other's, its drawn model's hull (an item's world model) as posed now.
    // nullopt for one without a model that reads. *OpenBL's:* the box about
    // the posed one, along the world's axes.
    std::optional<std::pair<formats::Vec3, formats::Vec3>> entity_box(EntityId id) const;
    // A brush entity made solid or not, as SOLID_BSP or FSOLID_NOT_SOLID
    // makes it: traces go through one that is not (a func_breakable_surf
    // once broken). Only those the map made solid (solid_brushes_).
    void set_brush_solid(EntityId id, bool solid);
    // The solid brush entities as they stand in the way of a sound (OpenBL's;
    // game::SoundWays): doors as they are shut, with how far open they are;
    // the rest where they are now. Not hidden or removed ones.
    std::vector<SoundBlocker> sound_blockers() const;
    // A model's bounds, the header's hull; nullopt if it cannot be read.
    std::optional<std::pair<formats::Vec3, formats::Vec3>> model_bounds(std::string_view model) const;
    // A container opened: the game shows its loot screen (docs/scripting/containers.md).
    void request_loot(EntityId container) { loot_request_ = container; }
    std::optional<EntityId> take_loot_request() { return std::exchange(loot_request_, std::nullopt); }
    // A computer used: the game opens its terminal (docs/scripting/computers.md).
    void request_terminal(EntityId computer) { terminal_request_ = computer; }
    std::optional<EntityId> take_terminal_request() { return std::exchange(terminal_request_, std::nullopt); }
    // Signs (game_sign, prop_sign: docs/scripting/signs.md): the one the
    // player reads, opened or closed; the game shows or hides its window
    // (vampire.dll's SignUI message: shown, the fade, the sign; shown, also
    // whether it pauses the game and its file).
    struct SignRequest {
        EntityId sign = kNoEntity;
        bool show = false;
        std::string file;  // vdata/signs/..., a NewspaperData's pick made.
        float fade = 0.5f; // Seconds, in or out.
        bool pause = false;
        // While the game runs: a game_sign with spawnflag 1 closes on the
        // attack button from this long after it opened; a prop_sign on any
        // button pressed.
        std::optional<float> close_on_attack_after;
        bool close_on_press = false;
    };
    void request_sign(SignRequest r) { sign_requests_.push_back(std::move(r)); }
    std::vector<SignRequest> take_sign_requests() { return std::exchange(sign_requests_, {}); }
    // The sign the player is using (the player's use entity), if any.
    EntityId sign_in_use() const { return sign_in_use_; }
    // The player stops reading it (player_stopuse, or CloseWindow): its use ends.
    void stop_sign_use();
    // The player begins to read `sign`, stopping the one read before.
    void begin_sign_use(EntityId sign, EntityId player);
    std::vector<InfobarMessage> take_infobars() { return std::exchange(infobars_, {}); }
    // A sequence a script plays over a character as a gesture (Python's
    // SetGesture), for the game to play.
    struct ScriptGesture {
        EntityId entity = kNoEntity;
        std::string sequence;
    };
    void script_gesture(EntityId entity, std::string sequence) {
        script_gestures_.push_back({entity, std::move(sequence)});
    }
    std::vector<ScriptGesture> take_script_gestures() { return std::exchange(script_gestures_, {}); }
    // The HUD's progress bar as the last of the original's ProgBar messages
    // left it (docs/UI.md#the-progress-bar; vampire.dll's lock sends it at
    // 0x102252f0 and 0x10225140, client.dll's handler 0x1005fe40): its flags
    // (kBarShown while it shows, kBarHidden as it goes, kBarLockpick for a
    // lock's, kBarSuccess for a lock picked), the percent done, the lock's
    // difficulty and the player's Lockpicking. Nullopt before any.
    struct ProgressBarMessage {
        int flags = 0;
        int percent = 0;
        int difficulty = 0;
        int skill = 0;
    };
    // kBarExplosive for a bomb site's, kBarArmed for one planted.
    static constexpr int kBarShown = 1, kBarHidden = 2, kBarLockpick = 4, kBarSuccess = 8, kBarExplosive = 0x20,
                         kBarArmed = 0x40;
    void send_progress_bar(const ProgressBarMessage& m) { progress_bar_ = m; }
    const std::optional<ProgressBarMessage>& progress_bar() const { return progress_bar_; }
    // The lock the player is picking (docs/scripting/locks.md: the player's
    // skill entity, 0x1040 on CBasePlayer, while the lockpick is in hand),
    // or kNoEntity.
    EntityId lockpicking() const { return lockpicking_; }
    void set_lockpicking(EntityId lock) { lockpicking_ = lock; }
    // The trigger_bomb_site the player stands in (the player's +0x1cb8,
    // set as it touches one and cleared as it leaves: docs/scripting/triggers.md#bomb-sites),
    // or kNoEntity. Use with nothing else to use uses it.
    EntityId bomb_site() const { return bomb_site_; }
    void set_bomb_site(EntityId site) { bomb_site_ = site; }
    // The bomb site the player is planting at (its use entity, +0x1040),
    // or kNoEntity: the player is held, its attack does nothing and its
    // body plays the site's ACT_PLACE_BOMB.
    EntityId planting() const { return planting_; }
    void set_planting(EntityId site) { planting_ = site; }
    // The trigger_electric_bugaloo the player stands on (the player's
    // +0x1cbc: docs/scripting/triggers.md#dance-floors), or kNoEntity. Use
    // with nothing else to use, and no bomb site, uses it.
    EntityId dance_floor() const { return dance_floor_; }
    void set_dance_floor(EntityId floor) { dance_floor_ = floor; }
    // The dance floor the player is dancing on (its use entity), or
    // kNoEntity: the player is held, its attack does nothing and its body
    // plays ACT_DANCE.
    EntityId dancing() const { return dancing_; }
    void set_dancing(EntityId floor) { dancing_ = floor; }
    // Where an entity's model attachment ("camera_position") is now, in the
    // world: where the model's bones rest (its first sequence's first frame;
    // the bind pose without animation), placed as the entity is (its
    // origin and "angles", then its and its parents' motion); nullopt if its
    // model has no such attachment. An item lying about has the model it is
    // drawn with (its playermodel).
    std::optional<formats::Vec3> attachment_position(EntityId id, std::string_view name) const;
    // Where a lock's camera is while it is picked and what it looks at: its
    // model's camera_position and camera_target. *OpenBL's:* a model with
    // neither (the antique knobs' _static, doorknoba, the safe's handle) is
    // seen from 20 units before it and 3 up, as the round brass knob is:
    // out from the face of the door it hangs on (docs/scripting/locks.md).
    struct LockView {
        formats::Vec3 from{}, to{};
    };
    std::optional<LockView> lock_view(EntityId id) const;
    // The same with the attachment's axes in the world (x forward, y left,
    // z up, unit).
    struct AttachmentFrame {
        formats::Vec3 origin{};
        std::array<formats::Vec3, 3> axes{};
    };
    std::optional<AttachmentFrame> attachment_frame(EntityId id, std::string_view name) const;
    // A model's eye position (its header's, above its origin); nullopt if
    // it has none (zero) or cannot be read.
    std::optional<formats::Vec3> model_eye(const std::string& model) const;

    // Area portals by portalnumber: open or closed (func_areaportal, and the
    // doors they name as their target).
    bool portal_open(int portal) const;
    void set_portal_open(int portal, bool open);
    const std::map<int, bool>& portals() const { return portals_; }

    // Changes every time a switchable style or an entity's visibility changes.
    std::uint64_t revision() const { return revision_; }
    void touch() { ++revision_; }

    // OpenBL's own saves (docs/formats/openbl_saves.md): the clock, the
    // queued inputs and statements, switchable styles, portals, the triggers
    // the player is in, and each entity's state; entities created while
    // playing with what they were created from, the player by its place.
    void save_state(formats::KvNode& out) const;
    // Onto a world of the same map, started (start(false)): drops what
    // starting queued, creates again the entities created while playing (the
    // player too), then gives each its saved state.
    void load_state(const formats::KvNode& in);
    // Lays a map's entities out as a save's world knew them, before the world
    // is made of them, so that every id the save holds means the same entity
    // though mods have since added entities to the map or taken them away
    // (docs/formats/openbl_saves.md#maps-that-changed): the map's own stay,
    // those mods added go where the save had them (an empty one where a mod
    // no longer adds it), empty ones keep the places of those created while
    // playing, which load_state fills, and what mods added since goes last.
    static void arrange_for_save(formats::BspFile& bsp, const formats::KvNode& saved);

    const WorldStats& stats() const { return stats_; }
    // Something a map asked for that is not built, counted with the inputs
    // nobody handled ("scripted_sequence.!playercontroller").
    void note_unbuilt(std::string what) { ++stats_.unhandled_inputs[std::move(what)]; }
    // Whether an NPC is too taken up for a scripted_sequence that does not
    // override (fighting, fleeing, talking): the game's to say. Nobody is,
    // without it.
    void set_npc_busy(std::function<bool(EntityId, bool)> busy) { npc_busy_ = std::move(busy); }
    // A cutscene hides what would be in its way (events_world's
    // HideCutsceneInterferingEntities): the makers make nothing meanwhile.
    void set_cutscene_hiding(bool hiding) { cutscene_hiding_ = hiding; }
    bool cutscene_hiding() const { return cutscene_hiding_; }
    // How wet the world is, 0 (dry) to 1, now: the materials' GlobalWetness
    // (docs/scripting/reactions.md#wetness). CWorld's m_flWetnessFadeTarget
    // (worldspawn's "wetness_fadetarget"; events_world's FadeGlobalWetness,
    // vampire.dll 0x1023e1c0, through 0x1023b5b0) and client.dll's C_World
    // step (0x100ca750): it goes toward the target by the seconds passed over
    // "wetness_fadein" (5 by default) while rising, over "wetness_fadeout"
    // (10) while falling; none: there at once. Dry as the map starts.
    float wetness() const;
    float wetness_target() const { return wetness_.target; }
    // FadeGlobalWetness: a new target (clamped to 0..1), from where it is now.
    void fade_wetness(float target);
    // The server cvar vdiscipline_allow_renewables, the options' Auto Renew
    // Disciplines (0 by default): renewable disciplines restart as they run
    // out and are turned off when used while on (docs/scripting/disciplines.md#using-one).
    void set_allow_renewables(bool on) { allow_renewables_ = on; }
    bool allow_renewables() const { return allow_renewables_; }
    bool npc_busy(EntityId id, bool only_turns = false) const { return npc_busy_ && npc_busy_(id, only_turns); }
    void set_trace(std::function<void(const TraceEntry&)> trace) { trace_ = std::move(trace); }

private:
    // An NPC's death, once it is dead on its sheet: hurt_npc's and
    // kill_npc's shared tail (Event_Killed's outputs, the body, the loot).
    // Gibbed (gibs_on_death), it is blown apart (gib_corpse) and leaves no
    // body to burn or loot: Event_Gibbed in place of Event_Dying.
    void die(EntityId id, Entity& entity, const Character& character, EntityId attacker, bool gibbed = false);
    // An NPC that dies is put in the scripts' list of the dead at once, by
    // its name (Event_Killed, vampire.dll 0x102bf3e4: MarkAsDead("Zygaena"),
    // vamputil's G.morgue): IsDead asks it in some 50 places of the story.
    void mark_dead(EntityId id);

    struct Event {
        double time;
        std::uint64_t order;  // Ties run in the order they were queued.
        bool script;          // A Python statement instead of an input.
        std::string target;   // Resolved when the event runs, as in Source.
        std::string input;    // Or the statement.
        std::string parameter;
        EntityId activator;
        EntityId caller;
        bool direct = false; // Delivered through call_input (queue_direct_input).
    };
    struct Later {
        bool operator()(const Event& a, const Event& b) const {
            return a.time != b.time ? a.time > b.time : a.order > b.order;
        }
    };
    std::vector<EntityId> resolve(std::string_view target, EntityId activator, EntityId caller) const;
    void deliver(const Event& event);
    // fire_input (accept: the hidden entity's refusal) and call_input.
    bool send_input(EntityId target, std::string_view input, std::string_view parameter, EntityId activator,
                    EntityId caller, std::string_view named, bool accept);
    // fire false: only notes which doors to other maps the player stands in.
    void touch_volumes(bool fire);
    // A map entity's object: its class's, or a plain Entity.
    std::unique_ptr<Entity> make_entity(EntityId id, formats::BspEntityPairs pairs);
    // trace's NPC hulls, onto what it found among the brushes.
    void trace_npcs(const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& mins,
                    const formats::Vec3& maxs, EntityId ignore, EntityId ignore2, Trace& best) const;
    mutable std::vector<EntityId> npc_solids_;
    mutable std::size_t npc_solids_scanned_ = 0;
    struct TraceFocus {
        bool active = false;
        // The brush entities and props near, each posed once for the traces
        // that follow, and the characters standing near.
        struct Brush {
            EntityId id = 0;
            std::size_t model = 0;
            Transform pose;         // Its model space to the world.
            formats::Vec3 centre{}; // Its model's sphere ...
            float radius = 0;       // ... about here, this big.
            EntityId family = 0;
            bool debris = false;
        };
        struct Prop {
            EntityId id = 0;
            std::size_t group = 0;
            Transform pose;            // Its hull group's space to the world.
            formats::Vec3 centre{};    // Its hull's sphere ...
            float radius = 0;          // ... about here, this big.
            EntityId family = 0;
            bool debris = false, light = false; // Light: an NPC shoves it.
        };
        struct Npc {
            EntityId id = 0;
            formats::Vec3 at{};
            NpcHull hull{kNpcHullMins, kNpcHullMaxs};
        };
        std::vector<Brush> brushes;
        std::vector<Prop> props;
        std::vector<Npc> npcs;
        bool player = false; // The player's box meets the focus.
        // All of them, as begin_trace_focus found them.
        bool table = false;
        std::vector<Brush> all_brushes;
        std::vector<Prop> all_props;
        std::vector<Npc> all_npcs;
    };
    TraceFocus focus_;
    void build_trace_focus();
    // The props' shapes for traces (add_prop_collision) and their bodies'
    // (physics_shape), each model's read once from files_.
    std::map<std::string, PropShape> prop_shapes_;
    std::map<std::string, std::optional<PhysicsShape>, std::less<>> physics_shapes_;
    // A prop entity's pose in the map (its origin and angles), read once.
    mutable std::unordered_map<EntityId, Transform> prop_map_poses_;
    const Transform& prop_map_pose(EntityId id) const;

    const formats::BspFile& bsp_;
    std::vector<std::unique_ptr<Entity>> entities_;
    struct ClassIds {
        std::vector<EntityId> ids;
        std::size_t cast = 0; // Entities looked at so far.
    };
    mutable std::unordered_map<std::type_index, ClassIds> class_ids_; // ids_of's.
    mutable std::unordered_map<std::string, ClassIds, IHash, IEqual> class_lists_; // find_by_class's, the removed too.
    std::map<int, bool> portals_;
    std::unique_ptr<Collision> collision_;
    Player* player_ = nullptr; // Owned by entities_.
    const Rules* rules_ = nullptr;
    std::optional<Character> player_character_;
    std::map<EntityId, Character> npc_characters_;
    bool telling_ = false;
    std::vector<Happening> happenings_;
    Rulings rulings_;
    const GroupRules* group_rules_ = nullptr;
    std::string group_map_;
    void take_group_rules(EntityId id, Character& c);
    void give_weapons(Entity& e);
    std::optional<LevelChange> level_change_;
    struct AwaitedTalk {
        double until = 0;
        int damage = 0; // The player's as they came.
    };
    std::optional<AwaitedTalk> awaited_talk_; // awaits_talk().
    void await_talk(EntityId landmark);
    std::vector<Fade> fades_;
    bool fade_over(const Fade& f) const;
    float fade_alpha(const Fade& f) const;
    std::optional<std::string> camera_request_;
    std::optional<CinematicShot> cinematic_shot_;
    std::uint64_t shot_serial_ = 0;
    std::optional<DialogueRequest> dialogue_request_;
    bool cutscene_hiding_ = false;
    struct Wetness {
        float from = 0.0f, target = 0.0f; // From `from` at `since`, toward `target`.
        double since = 0.0;
        float fade_in = 5.0f, fade_out = 10.0f; // Seconds for the whole way up, down.
    };
    Wetness wetness_;
    bool allow_renewables_ = false;
    std::vector<ScheduleRequest> schedule_requests_;
    std::optional<BarterRequest> barter_request_;
    std::optional<MapScreenRequest> map_screen_request_;
    bool autosave_ = false;
    std::vector<std::array<float, 2>> view_kicks_;
    std::uint32_t buttons_held_ = 0, buttons_pressed_ = 0;
    std::optional<FloatingCamera> floating_camera_;
    std::vector<InfoWindowMessage> info_windows_;
    struct CameraRole {
        EntityId track = kNoEntity; // A camera_track; the target's may be an NPC.
        double since = 0; // When it took the role.
        float fade = 0;   // Seconds from the player's view to it.
        bool head = false; // An NPC as the target: its head, not its middle.
    };
    std::array<CameraRole, 2> camera_; // The position's track, the target's.
    std::string map_name_;
    void cut_cameras_together();
    std::optional<Crossfade> crossfade_; // The last teleport's.
    std::optional<Crossfade> carried_;   // The same, until take_carried.
    double crossfade_start_ = 0;
    float crossfade_seconds_ = 0;
    // The look crossing from the target before to the one now.
    struct CameraCross {
        EntityId from = kNoEntity;
        bool head = false;
        formats::Vec3 held{}; // Where the old target was, should it be gone.
        double start = 0;
        float seconds = 0;
    };
    std::optional<CameraCross> camera_cross_;
    std::optional<formats::Vec3> camera_target_point(EntityId id, bool head) const;
    struct CameraRestore {
        double start = 0;
        float seconds = 0;
        float from = 1; // The weight it had.
    };
    std::optional<CameraRestore> camera_restore_;
    float camera_weight() const;
    EntityId controller_ = kNoEntity;
    EntityId restore_slot_ = kNoEntity; // load_state: the place the next entity created takes.
    bool new_game_ = true;
    // Touch triggers with their brush models, and whether the player is in each.
    struct TouchVolume {
        Trigger* trigger;
        std::size_t model;
        bool touched = false;
    };
    std::vector<TouchVolume> triggers_;
    // Those NPCs can touch, and the NPCs in each.
    struct NpcTouchVolume {
        Trigger* trigger;
        std::size_t model;
        std::vector<EntityId> inside;
    };
    std::vector<NpcTouchVolume> npc_triggers_;
    // Those physics objects can touch (spawnflag 8), and the bodies in each.
    std::vector<NpcTouchVolume> prop_triggers_;
    void touch_props();
    // Those moving brushes can touch (spawnflag 4), and the brushes in each.
    std::vector<NpcTouchVolume> mover_triggers_;
    void touch_mover(EntityId mover);
    std::vector<EntityId> moved_npcs_;
    bool retouch_npcs_ = true;
    void touch_npcs();
    // Solid brush entities and their brush models, found when the map starts.
    std::vector<std::pair<EntityId, std::size_t>> solid_brushes_;
    std::vector<std::pair<EntityId, std::size_t>> unsolid_brushes_; // Those set_brush_solid took out.
    std::vector<std::pair<EntityId, std::size_t>> solid_props_; // Prop entities and their hull groups.
    // trace's broad phase: the solid brush entities and props filed in a
    // grid over the map's x and y by the sphere trace tests each with, so a
    // trace looks only at those filed where its sweep goes, in the lists'
    // order: the ones the sphere test would let through, and in the same
    // order, as when it looked at them all. One that moves (Entity::note_pose)
    // is filed again before the next trace; one with a parent, which moves
    // with it, is looked at by every trace. Laid out again when the lists or
    // the parents change.
    struct SolidGrid {
        bool built = false;
        float x0 = 0, y0 = 0;
        int nx = 0, ny = 0; // 0: no grid (no world model), all looked at.
        struct Entry {
            EntityId id = 0;
            bool prop = false;
            bool always = false;          // A parent's, or nowhere a cell can say.
            std::array<int, 4> range{};   // Cells filed in: x0, y0, x1, y1.
        };
        std::vector<Entry> entries;       // The brushes, then the props, as the lists have them.
        std::vector<std::vector<std::uint32_t>> cells;
        std::vector<std::uint32_t> always;
        std::unordered_map<EntityId, std::vector<std::uint32_t>> of; // An entity's entries.
        std::vector<EntityId> moved;      // Entity::note_pose's.
        std::vector<std::uint32_t> seen;  // Per entry: the last query that took it.
        std::uint32_t query = 0;
        std::vector<std::uint32_t> found; // The last query's, in order.
    };
    mutable SolidGrid solid_grid_;
    void lay_out_solids() { solid_grid_.built = false; }
    void file_solids() const;
    void file_solid(std::uint32_t entry) const;
    void unfile_solid(std::uint32_t entry) const;
    // The entries a sweep from `start` to `end` with that reach may meet, in
    // the lists' order; nullptr for every one (no grid, or a sweep across
    // much of the map).
    const std::vector<std::uint32_t>* solids_near(const formats::Vec3& start, const formats::Vec3& end,
                                                  float sweep) const;
    std::map<EntityId, std::size_t> prop_groups_;                // The same, by entity.
    // Brush entities with a body (func_physbox, a converted door), by their brush model.
    std::map<EntityId, std::size_t> brush_bodies_;
    // Those phys_convert made physical, and whether as debris.
    std::map<EntityId, bool> converted_;
    // Pushers (docs/scripting/movement.md#moving-brushes): each solid brush
    // entity's motion when last looked at; push_characters moves the player
    // with those that moved into them or carry them.
    std::map<EntityId, Transform> brush_poses_;
    // When each last crushed whom: 66 times a second at most, however often
    // it is moved (Entity::glide).
    std::map<std::pair<EntityId, EntityId>, double> crushed_at_;
    formats::Vec3 player_carried_{}; // player_carried().
    void push_characters(double seconds);
    // The NPCs' part of it for one brush that moved; adds those it could
    // not push clear to `pinned` and those it leaves inside to `inside`.
    void push_npcs(EntityId brush, std::size_t model, const Transform& before, const Transform& now,
                   std::vector<EntityId>& carried, std::vector<std::pair<EntityId, EntityId>>& pinned,
                   std::vector<std::pair<EntityId, EntityId>>& crushed);
    std::priority_queue<Event, std::vector<Event>, Later> events_;
    std::uint64_t next_order_ = 0;
    double time_ = 0.0;
    double frame_seconds_ = 0.0;
    std::uint64_t frames_ = 0;
    ScriptHost* scripts_ = nullptr;
    std::array<bool, kLightStyleCount> style_on_{};
    std::array<std::string, kLightStyleCount> style_patterns_;
    std::uint64_t revision_ = 0;
    WorldStats stats_;
    std::function<void(const TraceEntry&)> trace_;
    std::function<bool(EntityId, bool)> npc_busy_;
    std::function<bool(EntityId)> npc_refuses_talk_;
    std::function<bool(EntityId)> npc_disciplined_;
    std::vector<Shake> shakes_;
    std::vector<ExplosionEffect> explosion_effects_;
    std::vector<NamedSchedule> schedules_;
    std::vector<EntityId> let_go_;
    std::vector<EntityId> hud_texts_;
    std::optional<std::string> credits_;
    std::vector<AttachedParticle> attached_particles_;
    std::vector<BoneParticle> bone_particles_;
    std::uint32_t attached_particle_key_ = 0;
    std::vector<EntityId> model_changes_;
    std::vector<EntityId> recolored_;
    std::vector<EntityId> view_models_;
    // How its map pose turns it (none for a brush entity's model).
    static Transform map_turn(const Entity& e);
    // A brush entity's own turn (Entity::rest), from its keys.
    static void lay_brush(Entity& e);
    // Where the player stands and faces: what rides them (SetParent !player)
    // is carried by it, as any entity by its parent in the original. The
    // player has no motion of their own (Entity::motion).
    Transform player_pose() const;
    // What a child of `parent` is carried by.
    std::optional<Transform> carrying_transform(EntityId parent) const;
    // What carries it: its parents' motions, and how it is tied to them.
    std::optional<Transform> carrier(const Entity& e) const;
    // Its motion as `motion_of` has it, then its parents'.
    template <typename Motion>
    std::optional<Transform> compose(EntityId id, const Motion& motion_of) const;
    // After set_origin and set_angles: a body taken along, triggers told.
    void moved_by_script(EntityId id);
    struct ModelSequence {
        float seconds = 0;
        bool loops = false;
    };
    // By model path, then lowercase label: its own sequences and its
    // includes' (depth first, the first of a label kept, as the renderer
    // finds them); an unreadable model has none.
    mutable std::map<std::string, std::map<std::string, ModelSequence, std::less<>>, std::less<>> model_sequences_;
    // Each file's own sequences in order, and the models it includes (read
    // once, the includes shared by many models).
    struct ModelFile {
        std::vector<std::pair<std::string, ModelSequence>> sequences;
        std::vector<std::string> includes;
        // Its attachments in the model, bind pose: by lowercase name, where
        // and their x, y and z axes.
        struct Attachment {
            std::string name;
            formats::Vec3 origin{};
            std::array<formats::Vec3, 3> axes{};
        };
        std::vector<Attachment> attachments;
        formats::Vec3 hull_min{}, hull_max{}; // Its bounds (the header's hull).
        formats::Vec3 eye{};                  // Its eye position (zero: none).
    };
    mutable std::map<std::string, std::shared_ptr<const ModelFile>, std::less<>> model_files_;
    std::shared_ptr<const ModelFile> model_file(const std::string& path) const;
    const ModelSequence* model_sequence(std::string_view model, std::string_view label) const;
    // Sounds.
    void update_sounds(double dt);
    const vfs::GameFileSystem* files_ = nullptr;
    std::map<SoundId, Sound> sounds_;
    std::map<EntityId, SoundId> voices_; // say()'s, by speaker.
    std::map<EntityId, SoundId> lines_;  // say_line()'s, by speaker.
    std::map<std::pair<EntityId, int>, SoundId> channels_; // play_on_channel()'s.
    Perception perception_;
    PlayerActs acts_;
    Reactions reactions_;
    CopResponse cops_;
    Squads squads_;
    Frenzy frenzy_;
    PhysicsProps physics_;
    DisciplineHits discipline_hits_;
    double masquerade_grace_until_ = -1;
    std::vector<InfobarMessage> infobars_;
    double notices_hushed_until_ = -1; // hush_notices.
    std::vector<ScriptGesture> script_gestures_;
    std::optional<ProgressBarMessage> progress_bar_;
    EntityId lockpicking_ = kNoEntity;
    EntityId bomb_site_ = kNoEntity;
    EntityId planting_ = kNoEntity;
    EntityId dance_floor_ = kNoEntity;
    EntityId dancing_ = kNoEntity;
    std::optional<EntityId> terminal_request_;
    std::vector<SignRequest> sign_requests_;
    EntityId sign_in_use_ = kNoEntity;
    std::optional<EntityId> loot_request_;
    SoundSchemes sound_schemes_;
    mutable std::map<std::string, std::optional<SoundFile>, std::less<>> sound_files_;
    mutable std::uint64_t sound_files_turn_ = 0; // vfs::GameFileSystem::changed_since.
    std::optional<double> last_combat_, last_seen_fighting_, last_search_;
    std::vector<DamageEvent> damage_events_;
    std::vector<BlastThrow> blast_throws_;
    struct NpcFire {
        double out_at = 0; // When it goes out by itself.
        bool lit = false;
        bool dealing = false; // end_burning dealing the held burns: they light nothing.
        struct Held {
            float points = 0;
            int bits = 0;
            EntityId attacker = kNoEntity;
            HurtFrom from;
        };
        std::vector<Held> held;
    };
    std::map<EntityId, NpcFire> npc_fires_;
    std::map<EntityId, double> fire_cooldowns_; // +0x65bc: none catches before.
    std::vector<Ignition> ignitions_;
    std::vector<EntityId> fires_out_;
    std::mt19937 fire_rng_{0x65bc};
    std::vector<Floater> floaters_;
    std::vector<Burning> burnings_;
    std::set<EntityId> burnt_; // Burnt away alive (burn_model).
    std::vector<EntityId> deaths_;
    std::vector<Shatter> shatters_;
    std::vector<BreakModel> break_models_;
    std::map<EntityId, std::pair<double, StruckFlash>> struck_; // When, and how (note_struck).
    std::map<EntityId, std::array<Flinch, kFlinches>> flinches_;
    std::uint32_t flinch_serial_ = 0;
    std::map<EntityId, double> refused_at_; // An invincible NPC: when a blow last had it fire OnDamaged.
    mutable std::optional<formats::SurfaceProperties> surface_properties_;
    mutable std::optional<formats::ParticleImpactTable> particle_impact_table_;
    mutable std::optional<std::map<std::string, GameSound, std::less<>>> game_sounds_; // By lowercase name.
    mutable std::map<std::int32_t, const formats::SurfaceProperty*> texinfo_surfaces_;
    mutable std::optional<formats::ZipArchive> pak_; // The map's pakfile, for its own materials.
    std::mt19937 sound_rng_{20031116}; // Bloodlines' release date.
    std::map<std::string, std::vector<std::string>, std::less<>> scheme_sounds_; // By "folder|name".
    mutable std::optional<std::map<std::string, CharacterSound, ILess>> character_sounds_;
    mutable std::optional<std::map<std::string, std::vector<std::string>, ILess>> sentence_groups_;
};

// The NPC classes a burn sets on fire with their own schedule
// (SCHED_TROIKA_ONFIRE): the troika's humans and vampires, whose
// CanBeSetOnFire is the troika's (0x102ad0c0). *OpenBL's* choice of
// classes: the bosses, zombies and Tzimisce creations, whose classes take
// it too, are left out, as are those that refuse it (the werewolf's and the
// rat's 0x103ca6b0, 0x103ad790 return false, and so does the gargoyle's; the
// ghoul croucher's and hengeyokai's own are not read).
bool catches_fire_class(std::string_view classname);

// Builds the entity for one map entity; the class registry maps classnames
// to these (classes without one become plain Entity objects).
using EntityFactory = std::function<std::unique_ptr<Entity>(EntityId, formats::BspEntityPairs)>;
using EntityClasses = std::map<std::string, EntityFactory, std::less<>>; // By lowercase classname.
const EntityClasses& entity_classes();

// Makes an NPC from npc_maker `maker` now (its Spawn), `force` ignoring its
// MaxLiveChildren and MaxNPCCount (the cops' CopGenerator). kNoEntity if
// `maker` is no npc_maker or its limits forbid.
EntityId spawn_from_maker(World& world, EntityId maker, bool force);
// Andrei's summon in hw_609_1 (TASK_VANDREIBLOOD_SUMMON_HEADRUNNER,
// 0x1035d547): the npc_maker_fleshpile nearest `from` under 1024 units makes
// a runner if it may (docs/scripting/andrei_blood.md#the-summon-the-piles-the-runners).
// kNoEntity if none is that near or it may not.
EntityId summon_from_fleshpile(World& world, const formats::Vec3& from);
// The flesh piles' runners alive (Andrei's m_iActiveRunnerCount).
int fleshpile_runners(World& world);
// A point gib (Source's CGib; the class "gib") of `model` thrown from
// `origin` at `velocity`, turning by `spin` (degrees a second about its
// pitch and yaw), fading out after `life` seconds.
EntityId throw_point_gib(World& world, std::string_view model, const formats::Vec3& origin,
                         const formats::Vec3& velocity, const formats::Vec3& spin, float life);
// An NPC a maker made has been killed: the maker's OnNPCDied (hurt_npc calls it).
void maker_child_died(World& world, EntityId child);

} // namespace openbl::sim
