#pragma once

// A game being played: the character rules, the Python script host, and every
// map visited so far, each with its world as the player left it (the
// original keeps each visited map's state the same way, in its saves). Level
// changes move the player, with their character, from one map to the next.

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/camera_shot.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/game/dialogue.hpp"
#include "openbl/game/mod_events.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/group_rules.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <span>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::game {

// A map's name as doors and the console write it, in any of the forms the
// shipped maps use ("hw_hub_1", "hw_hub_1.bsp", "maps/la_hub_1.bsp"):
// "hw_hub_1", lowercase.
std::string map_name(std::string_view name);
// Whether `map` starts over each time it is entered, whatever it was left
// like: the endings' (OpenBL's, docs/UI.md#going-to-a-map). Such a map
// starts an ending by G.Story_State as it loads; entered again as it was
// left, the scene of the one seen before went on with it.
bool starts_over(std::string_view map);

// What loading a save (or entering a map it holds) did to the map's entities.
struct LoadedEntities {
    std::size_t restored = 0;        // Map entities given their saved state.
    std::size_t removed = 0;         // Map entities the save no longer has.
    std::size_t unmatched_saved = 0; // Saved entities not from the map: made while playing.
    std::size_t created = 0;         // Of those, made again: loose items, makers' NPCs, physics props.
    std::vector<std::string> left_out; // The rest, "classname name" (player_manager, NPCs without a maker, ...).
    std::size_t events = 0;          // Queued inputs and statements restored.
    std::size_t dead = 0;            // NPCs the save has dead or dying, laid dead.
};

struct SessionOptions {
    // The player's character at the start: a new character of this clan.
    std::string clan = "Brujah";
    bool female = false;
    script::OutputSink output; // Script output; standard output if empty.
    // The files the scripts may open; none if empty.
    std::function<std::unique_ptr<vfs::ScriptFiles>()> script_files;
    // Called for each map's world when it is first created, before it
    // starts (to trace its I/O, for example).
    std::function<void(sim::World&)> on_new_world;
    // Called as a level change is about to load or enter a map it can (the
    // loading screen), the world still the one being left.
    std::function<void()> on_level_change;
    // What the player has set of the mods (docs/MODS.md#settings), if not all
    // is as they come.
    std::optional<vfs::ModSettings> mod_settings;
};

class Session {
public:
    // Loads the rules and starts the script host. Throws std::invalid_argument
    // for an unknown clan.
    explicit Session(const vfs::GameFileSystem& files, SessionOptions options = {});
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Starts a new game on `map` ("sm_hub_1"), as the console's map command:
    // the player a new character. Throws std::runtime_error if there is no
    // such map.
    void start(std::string_view map);
    // The same with a character already made (character creation; made
    // with this session's rules()).
    void start(std::string_view map, sim::Character character);
    // The character creation made, given to the player of the game under
    // way: New Game's sp_genesisdevice_1 runs creation (ccmd.createplayer)
    // while its player waits there as a default character. It spends
    // experience by AutoLevel, as at a spawn.
    void give_player_character(sim::Character character);
    // Loads a save of the original game (.sav): its current map, the player
    // where it stood with its character sheet (money, quests at their
    // states, items, the guns' magazines and ammunition), the scripts'
    // global variables (G), the map's entities as saved (names, hidden,
    // doors where they were, triggers, relays and timers disabled, the ones
    // gone removed, loose items, makers' NPCs and physics props made while
    // playing made again; loaded_entities()) and its queued inputs and
    // statements. The other maps the save holds come back as saved when a
    // level change enters them. Returns the player's view (pitch, yaw). The
    // save must be loaded over the map it was made on (with the mod it was
    // made with). Throws std::runtime_error (or formats::FormatError) for a
    // save it cannot use.
    std::array<float, 2> load_save(std::span<const std::byte> sav);
    const LoadedEntities& loaded_entities() const { return loaded_; }
    // After load_game: how the mods now played differ from the save's
    // (saved_mod_changes); none if they are the same.
    const std::vector<std::string>& mod_changes() const { return mod_changes_; }
    // OpenBL's own saves (docs/formats/openbl_saves.md): every visited map's
    // world as it is, which one the player is in, the player's view (pitch,
    // yaw) and the scripts' global variables (G). `title` is what a load
    // menu would list.
    std::string save_game(std::array<float, 2> view, std::string_view title = {});
    // Loads one: the current map again with its saved state, the player in it;
    // the others as a level change enters them (wake). Returns the view. Throws std::runtime_error for text that
    // is not one of these saves, or a map that does not exist.
    std::array<float, 2> load_game(std::string_view text);
    // Runs the current map's clock, then carries out a level change it asked
    // for. True if the map changed.
    bool advance(double seconds);
    // Carries out a pending level change now; true if the map changed. A
    // change to a map that does not exist is reported and dropped.
    bool change_level();
    // The console's `map` while a game is played (OpenBL's: the original's
    // starts a new game, docs/UI.md#console): a level change to that map's
    // player start, whatever the player is in the midst of. The character,
    // the scripts' G and the maps visited stay as they are; `anew`: but that
    // map, which is as if never visited, and so the endings' (starts_over).
    // The dead get up, unhurt. No
    // autosave is asked for. False if there is no such map; throws
    // std::runtime_error if it cannot be loaded.
    bool travel(std::string_view map, bool anew = false);

    const std::string& map() const { return current_->name; }
    const formats::BspFile& bsp() const { return *current_->bsp; }
    sim::World& world() { return *current_->world; }
    script::PythonHost& scripts() { return *scripts_; }
    const sim::Rules& rules() const { return rules_; }
    // The mods' settings, for their group rules and their scripts
    // (ModSetting), and new ones: at once, for those already met too.
    const vfs::ModSettings& mod_settings() const { return group_rules_.settings(); }
    void set_mod_settings(vfs::ModSettings settings);
    // The interface elements of the mods played (docs/MODS.md#interface).
    ModInterface& mod_interface() { return mod_events_->elements(); }
    void deliver_mod_windows() { mod_events_->deliver_windows(play_time_); }
    // Text for the console and the HUD's message lines, as scripts print
    // (SessionOptions::output; standard output if none).
    void print(std::string_view text) const;

    // Starts talking with an NPC that has a dialogue file ("dialogname").
    // False if it has none, the file is missing, or it has neither a
    // starting condition that holds nor a line 1 to open on. The NPC turns to face the player while the conversation lasts
    // (advance()), at kTalkTurnSpeed; the first tenth of a second at once,
    // as vampire.dll's LookAtEntity steps it.
    bool start_dialogue(sim::EntityId npc);
    // Degrees per second: Source's MaxYawSpeed (45 in a disposition stance)
    // times 10 (vampire.dll's UpdateYaw, 0x102e1e20).
    static constexpr float kTalkTurnSpeed = 450.0f;
    // The conversation going on, or null; it is dropped once it ends, and
    // the NPC fires OnDialogEnd (as it fired OnDialogBegin at the start:
    // vampire.dll 0x102c0270, 0x102c0360), the player its activator.
    // Conversations NPCs start (StartPlayerDialog) begin in advance().
    Dialogue* dialogue();
    // NPCs walking up to talk (SCHED_TROIKA_START_PLAYER_DIALOG;
    // docs/formats/dialogue.md#talkers-inputs-and-outputs): with walk-ups
    // on (the program, which walks them there), an NPC that starts a
    // conversation (not by the Remote input) farther than its reach from
    // the player is held as approaching until it is within it of where the
    // player stood as it set off (approach_reach, Approach::goal), then the
    // conversation begins. Dropped if it can no
    // longer talk or another conversation begins; begun where it stands
    // once it has got no nearer for kApproachStall seconds, or after
    // kApproachGiveUp (OpenBL's: a walker stuck behind someone; the
    // original's paths round them). Off (the tests, the tools),
    // the conversation begins at once.
    void set_walk_ups(bool on) { walk_ups_ = on; }
    struct Approach {
        sim::EntityId npc = sim::kNoEntity;
        float distance = 0; // The input's: within it the NPC walks, else runs.
        float reach = 0;    // Within this of the goal it stops and talks (dialog_reach).
        // Where it heads: the player's feet as it set off, kept
        // (TASK_GET_PATH_TO_PLAYER_FOR_DIALOG's goal is a place, GOALTYPE_LOCATION
        // at the player's origin, 0x102a4c7a, not the player: the path's goal,
        // 0x1030b990, does not follow them). *OpenBL's:* set anew once they
        // are farther from it than the reach.
        formats::Vec3 goal{};
        // It walks (ACT_WALK), set off within its distance, else runs, the
        // choice made as it sets off (TASK_WALK_RUN_PATH_FOR_DIALOG's start,
        // 0x102a4db7).
        bool walk = false;
        double since = 0;   // World time it set off.
        float nearest = 1e30f; // The nearest it has got to the goal,
        double nearest_at = 0; // and when.
        bool blocked = false;  // No way there at the last look (approach_blocked).
        bool followed = false; // The player went off, and it after them (OpenBL's: advance).
    };
    const std::optional<Approach>& approach() const { return approach_; }
    // How near its goal an approach ends (dialog_reach).
    float approach_reach() const { return approach_ ? approach_->reach : 0.0f; }
    // How near its goal an NPC walking up to talk stops and talks, its
    // path's tolerance: half its hull's width and DIST:DIALOG, 160 units
    // (TASK_SET_TOLERANCE_DISTANCE, vampire.dll 0x102a4289; 0x102702d0), so
    // 173 for a human, whatever distance the input gave. Measured across
    // the ground, and only within kDialogHeight up or down (the Troika
    // TASK_WAIT_FOR_MOVEMENT's test, 0x102f2ea0, run as it starts and each
    // think: 0x102a1e42, 0x102aafac).
    static float dialog_reach(const sim::Entity& npc);
    // The height within which the reach counts (the NPC's 0x828, 0x101a6b40).
    static constexpr float kDialogHeight = 18.0f;
    // The NPC is there: the conversation begins.
    void end_approach();
    // It has no way there. As the original's schedule, whose failure runs it
    // again, it asks anew, each time for where the player stands now: the
    // player may be elsewhere by then (Prelude II's nurse is asked half a
    // second before a teleport brings them to her floor). *OpenBL's:* one
    // that sees the player talks from where it stands, and so does any after
    // kApproachStall; the original's never would.
    void approach_blocked();
    void approach_open(); // It has a way there (again).
    // A conversation the NPC starts (StartPlayerDialog's, at once or once
    // walked up): only if it will talk now (World::talk_refusal).
    void start_npc_dialogue(sim::EntityId npc);
    static constexpr float kDialogDistance = 160.0f;
    static constexpr double kApproachGiveUp = 30.0;
    static constexpr double kApproachStall = 3.0;
    // The camera shot an NPC's "default_camera" names: a shot
    // ("DialogDefault") or a file ("vdata/CameraShots/Cabbie.txt", its first
    // shot). DialogDefault for a name no file defines (a few maps name shots
    // that were never written); null only if that is missing too. `strict`:
    // null for such a name (a map's camera_cinematic: the original makes no
    // camera, 0x10070470).
    const formats::CameraShot* camera_shot(std::string_view name, bool strict = false);
    // vdata/system/dispositiontable.txt, read at the first call.
    const std::vector<formats::Disposition>& dispositions();
    // An NPC's disposition now: the one a script set (npc.SetDisposition),
    // else its "default_disposition" (level 1), else Neutral.
    std::pair<std::string, int> disposition_of(sim::EntityId npc);
    std::size_t maps_visited() const { return maps_.size(); }
    std::size_t level_changes() const { return level_changes_; }
    // The console's vskip_intro (vampire.dll 0x10081e00): the next level
    // change goes to the tutorial, G.Story_State -3, in place of where it
    // would (from character creation: the theatre, the Embrace).
    void skip_intro() { skip_intro_ = true; }
    // Seconds played since the game started (advance()'s), kept in OpenBL's saves.
    double play_time() const { return play_time_; }

private:
    struct Map {
        std::string name;
        std::unique_ptr<formats::BspFile> bsp;
        std::unique_ptr<sim::World> world;
        // One of a loaded save's, not entered since: its state there; the
        // map and its world are built only as it is entered (wake).
        std::optional<formats::KvNode> asleep;
    };
    Map* find(std::string_view name);
    // A level change carried out (change_level, travel), into a map loaded
    // already; `fresh`: never entered yet.
    void go_to(const sim::LevelChange& change, Map& next, bool fresh);
    // `saved`: the state it is about to be given, a save's
    // (World::arrange_for_save): the map, asleep until now, is built in its place.
    Map& load(std::string_view name, const formats::KvNode* saved = nullptr);
    // A map as a loaded save has it, built, started and given its state, and
    // entered. The scripts' G stays as it is, whatever its start runs.
    void wake(Map& map);
    void enter(Map& map); // Binds the scripts and imports the level script.
    // The level script's own function for the map, "<map>_patch()", once
    // the map is as it is to be (LevelInitPostEntity, vampire.dll
    // 0x1019a7a5), each time it is entered or loaded.
    void patch(const Map& map);
    // The player's `model`, which mods' scripts read as a map starts (Clan
    // Quest Mod's OnEnterMap): the game's own look at it comes a frame later.
    static void dress_player(sim::World& world);

    const vfs::GameFileSystem& files_;
    SessionOptions options_;
    sim::Rules rules_;
    sim::GroupRules group_rules_;
    std::vector<std::unique_ptr<Map>> maps_; // In the order first visited.
    // After the maps: it goes first, while the worlds it is bound to exist.
    std::unique_ptr<script::PythonHost> scripts_;
    std::unique_ptr<ModEvents> mod_events_; // Of the mods' own scripts (docs/MODS.md#events).
    Map* current_ = nullptr;
    std::unique_ptr<Dialogue> dialogue_;
    bool walk_ups_ = false;
    std::optional<Approach> approach_;
    // An NPC asked to talk as it fights, until its fight is seen to be over.
    struct WaitingTalk {
        sim::EntityId npc = sim::kNoEntity;
        double since = 0; // World time.
        // A map's camera began after it asked, in the same step.
        bool shot_since = false;
    };
    std::optional<WaitingTalk> waiting_talk_;
    bool keep_shot_ = false; // The conversation being started leaves the map's shot on.
    static constexpr double kThinkWait = 0.2; // Seconds: by then it has thought (every 0.1 s).
    // The NPC talked to, turning to the facing it turns to.
    std::optional<std::pair<sim::EntityId, float>> turning_;
    sim::EntityId talker_ = sim::kNoEntity; // Whom the conversation is with, for OnDialogEnd.
    std::uint64_t shot_checked_ = 0;        // The world's shot_serial() when its shot was last looked up.
    void turn_talker(double seconds);
    // The conversation is over: OnDialogEnd, and it is dropped.
    void end_dialogue();
    // vdata/camerashots, read at the first camera_shot(): every shot, and
    // each file's first.
    std::vector<formats::CameraShot> shots_;
    std::vector<std::pair<std::string, std::size_t>> shot_files_;
    bool shots_loaded_ = false;
    std::optional<std::vector<formats::Disposition>> dispositions_;
    std::size_t level_changes_ = 0;
    bool skip_intro_ = false;
    double play_time_ = 0;
    LoadedEntities loaded_;
    std::vector<std::string> mod_changes_;
    // The original save's state for every map it holds (<map>.HL1), by map
    // name, for the maps not yet entered since it was loaded.
    std::map<std::string, std::vector<std::byte>> saved_maps_;
};

} // namespace openbl::game
