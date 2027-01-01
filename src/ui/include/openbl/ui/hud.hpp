#pragma once

// The in-game HUD (docs/UI.md): the health bar on the left and the blood bar
// on the right in their frames, with their emblems below; the crosshair, which
// turns into the use cursor over something the player can use; the sneak
// gauge up the left edge while the player sneaks; and a few lines of
// messages at the top left (script prints, events), which fade.
//
// The art is the game's (materials/hud/new_ui, materials/hud/crosshairs); its
// placement is measured from footage of the original at 1280x720 and scales
// with the screen height (the sneak gauge's is the original's own, in its
// 1024x768 units).

#include "openbl/game/mod_interface.hpp"
#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/discipline_art.hpp"
#include "openbl/sim/visage_radar.hpp"
#include "openbl/sim/world.hpp"

#include <deque>
#include <map>
#include <vector>
#include <string>
#include <string_view>

namespace openbl::ui {

class Hud {
public:
    explicit Hud(render::UiRenderer& ui) : ui_(ui) {}

    // The disciplines' pictures (scripts/640_hud.txt), of the game and the
    // mods played.
    void set_discipline_art(sim::DisciplineArt art) { discipline_art_ = std::move(art); }

    // What mods make of its parts (docs/MODS.md#the-games-hud), for what is
    // drawn from now on; empty: all as the game has it.
    void set_looks(const game::HudLooks& looks) { looks_ = looks; }

    // Adds message lines (split at newlines; empty lines dropped), shown from
    // `now` (seconds) for a few seconds.
    void message(std::string_view text, double now);
    // An infobar message (sim::World::InfobarMessage; docs/UI.md#messages): a
    // HudMsg one joins the lines at the top left in its type's colour; the
    // rest show one at a time at the top centre between two of their icon.
    void infobar(const sim::World::InfobarMessage& m, double now);

    // What it shows at the top and the foot of the screen now, apart from the
    // bars at the sides, for the mods' own elements to keep clear of
    // (docs/MODS.md#interface): as last drawn.
    std::vector<render::UiRect> taken(double now) const;

    // Draws the HUD for the player of `world` (none if null) at time `now`.
    // `use_target`: what the player is looking at within use reach.
    // `crosshair`: false at a computer, whose screen has the view.
    void draw(const sim::World* world, sim::EntityId use_target, double now, bool crosshair = true);
    // The centred notice ("Quest Log Updated"), which shows whether or not
    // a conversation has faded the rest away.
    void draw_notices(double now);
    // The message lines at the top left, which draw() leaves out: they show
    // while a cutscene's camera has hidden the rest, and through a
    // conversation. With no world, without the status line of the powers on.
    void draw_lines(const sim::World* world, double now);

    // The weapon menus (F1 melee, F2 ranged, F3 clothes; docs/UI.md#weapon-menus):
    // the items offered, by class, `highlighted` framed, under the menu's
    // emblem (`icon`: hud/catagory_icons/meleeweapons...), `active` the one
    // in use (in hand, or worn) on its own frame; empty: no menu.
    // An `icon` of "d_<clan>" makes it the disciplines' (slot1): `items`
    // their names, each one in use on the frame of its own.
    void set_item_menu(std::vector<std::string> items, std::size_t highlighted, std::string icon = "meleeweapons",
                       std::string active = {});
    // toggleuiside: the side the wheel now goes through (`weapons`, else the
    // disciplines) lights its bar's ring for four seconds.
    void flash_side(bool weapons, double now) {
        side_weapons_ = weapons;
        side_flash_ = now;
    }
    // The gun readied (empty: none), shown in the health bar's emblem with
    // the rounds in its magazine over its size, and those carried below.
    void set_readied_gun(std::string item, int rounds, int size, int carried) {
        gun_ = std::move(item);
        gun_rounds_ = rounds;
        gun_size_ = size;
        gun_carried_ = carried;
    }
    // The melee weapon in hand (item_w_fists for readied fists; empty with
    // the hands empty, which show nothing), shown in the
    // emblem while no gun is readied.
    void set_wielded(std::string item) { wielded_ = std::move(item); }
    // The options' Auto Renew Disciplines (vdiscipline_allow_renewables): a
    // renewable discipline that is on dims in the blood ring.
    void set_allow_renewables(bool on) { allow_renewables_ = on; }
    // Rounds in the guns' magazines, by class (a gun not in it: full).
    void set_magazines(std::map<std::string, int> rounds) { magazines_ = std::move(rounds); }
    // An NPC the player could stealth kill now (docs/scripting/stealth_kills.md):
    // the use icon shows stealth_succeed (the original's icon 19) for it
    // before anything else; kNoEntity: none.
    void set_stealth_target(sim::EntityId npc) { stealth_target_ = npc; }
    // The sneak HUD's state (sim::Perception::sneak_reading; docs/UI.md#sneaking),
    // set each frame: the light gauge, the threat orb, Obfuscate's mask.
    void set_sneak(const sim::SneakReading& reading) { sneak_ = reading; }
    // The warning of a monstrous visage (docs/UI.md#the-visage-warning): the
    // one nearest whom the player's face would frighten; nullopt: nobody.
    // Set each frame. `visage_radar` holds its distances (the console's).
    void set_visage_threat(const std::optional<sim::VisageRadar::Reading>& threat) { visage_threat_ = threat; }
    sim::VisageRadar visage_radar;
    // The bosses fought (docs/UI.md#boss-health-bars; game::BossBars): their
    // names and health in hundredths, the top bar first, two at most; set
    // each frame, empty for none.
    struct BossBar {
        std::string name;
        int percent = 0;
    };
    void set_bosses(std::vector<BossBar> bars, double now) {
        if (bosses_.empty() && !bars.empty()) {
            bosses_since_ = now; // The element fades in as it comes on.
        }
        bosses_ = std::move(bars);
    }
    // The frenzy's counter (10 as it begins, down to 0 as it ends), as the
    // FrenzyBar message carries it whenever it changes (docs/UI.md#the-frenzy-bar).
    void set_frenzy_count(int count, double now);
    // The feeding bar (docs/UI.md#the-feeding-bar): the victim of the feed
    // under way, its blood and its blood when full, and the seconds from
    // one pulse to the next; nullopt: no feed (no message, so the bar
    // hides 3 s after the last).
    struct FeedReading {
        int blood = 0, full = 0;
        float interval = 0;
        bool bitten = false; // The teeth are in: it drains from here on.
    };
    void set_feed(const std::optional<FeedReading>& feed, double now);
    // In a zombie's grapple (docs/scripting/zombies.md#the-grab): the hold's
    // time left, 0 to 1 (0 once broken free, until the release is over), as
    // the server's ProgBar message carries it each frame; nullopt: the
    // grapple is over (the message's hide). The client's CProgBar shows it.
    void set_grab(std::optional<float> left) { grab_ = left; }
    // The crosshair (docs/UI.md#crosshair), set each frame from the weapon
    // in hand: a sprite one (item_w_unarmed's ring), a gun's accuracy
    // crosshair, or none (the fists and melee weapons have none).
    struct Crosshair {
        std::string sprite;   // A sprite crosshair; empty: none (unless `accuracy`).
        // Its "crosshair2" (item_w_unarmed's green unarmed_lit), drawn in
        // its place while lit (client.dll 0x1009bb81): `aimed` (the use
        // target, something that can be used, under a 160-unit trace along
        // the view, 0x1005e720), or a use icon of Use_Bomb, dance_male or
        // dance_female (0x1005e974).
        std::string lit;
        bool aimed = false;
        // The server's m_bDrawCrosshair cleared (vampire.dll 0x10174a89):
        // no crosshair at all. The talk icons clear it too (0x10174988),
        // which draw_crosshair tests itself.
        bool hidden = false;
        // *OpenBL's:* the empty hands' ring in third person, shown only with
        // `choice`: several things to use close together, or a discipline
        // chosen that is aimed (docs/UI.md#the-ring-in-third-person).
        bool sparing = false;
        bool choice = false;
        bool accuracy = false; // uses_accuracycursors: the guns'.
        // Its sprites: Crosshair_X (the middle), Crosshair_UP (the four
        // pieces), Crosshair_Zero (the middle alone).
        std::string middle, piece, zero;
        // Interactive_Crosshair (the red target, hud/crosshairs/
        // crosshair_interactive): drawn in place of the middle, whichever
        // it is, while the gun has a target (sim::gun_target; client.dll
        // 0x10064456). Empty: none.
        std::string interactive;
        int size = 0;          // m_iCurrentRangedAccuracy, 0 to 99 (sim::RangedAccuracy::shown).
        bool zoomed = false;   // The fov under default_fov: the middle alone.
        // m_targetIFF: what the character the player looks at thinks of
        // them (vampire.dll 0x10174580): 1 friend (green), 2 foe (red),
        // else none (grey).
        int iff = 0;
    };
    void set_crosshair(Crosshair c) { crosshair_ = std::move(c); }
private:
    Crosshair crosshair_;
    struct Line {
        std::string text;
        double shown;
        render::UiColor colour{1, 1, 1, 1};
        std::string type; // The infobar type's, for ResetTimer; empty: a print.
    };
    // A centred infobar notice waiting its turn (shown < 0) or showing.
    struct Notice {
        std::string type, text;
        double shown = -1;
    };
    void draw_notice(double now);
    // client.dll's CBossHealthBar (its paint: 0x1004d890).
    void draw_boss_bars(double now);
    std::vector<BossBar> bosses_;
    double bosses_since_ = 0;
    void draw_bars(const sim::World& world, double now);
    void draw_crosshair(const sim::World& world, sim::EntityId use_target, double now);
    // The use icon (client.dll's CHudUseIcon): what the player can use, in
    // its frame at the foot of the screen, fading in and out.
    void draw_use_icon(const sim::World& world, sim::EntityId use_target, double now);
    // CProgBar (client.dll): the bar a zombie's grab and a lock being
    // picked fill (docs/UI.md#the-progress-bar).
    void draw_progress_bar(const sim::World& world, double now);
    // The hud_timers' countdown (client.dll's C_HudTimer): MM:SS:hh at the
    // top of the screen, fading in as shown and out as hidden.
    void draw_timers(const sim::World& world, double now);
    std::map<sim::EntityId, float> timer_alpha_; // Each timer's fade, 0 to 210.
    double timer_clock_ = -1;
    // The sneak HUD (client.dll's VStealth element): the light gauge, the
    // orb in its ring for the nearest threat, Obfuscate's mask.
    void draw_sneak(const sim::World& world, double now);
    void draw_messages(const sim::World* world, double now);
    void draw_item_menu(const sim::World& world);
    std::vector<std::string> menu_;
    std::size_t menu_highlight_ = 0;
    std::string menu_icon_, menu_active_;
    std::map<std::string, int> magazines_;
    std::string gun_, wielded_;
    bool allow_renewables_ = false;
    int gun_rounds_ = 0, gun_size_ = 0, gun_carried_ = 0;
    // The weapon in hand in the health bar's emblem: the readied gun with
    // its rounds, else the melee weapon or the fists.
    void draw_readied_gun(const sim::World& world);

    render::UiRenderer& ui_;
    game::HudLooks looks_;
    const sim::World* world_ = nullptr; // The one last drawn (only compared).
    sim::DisciplineArt discipline_art_;
    std::deque<Line> lines_;
    std::deque<Notice> notices_;
    float notice_alpha_ = 0;
    double notice_clock_ = 0;
    std::map<std::string, double> recent_; // When each HudMsg type last joined the lines (FilterMultiple).
    std::string partial_; // Text after the last newline, waiting for the rest of its line.
    float shown_health_ = -1; // The health bar's level, in percent (-1: not drawn yet).
    double bars_clock_ = 0;
    int area_shown_ = -1;    // The area icon drawn (-1: none yet), and how far it is faded in.
    float area_alpha_ = 1;
    float shown_blood_ = -1; // The blood bar's level, in points (-1: not drawn yet).
    int last_blood_ = 0;
    double blood_spent_ = -10; // When blood last went down.
    bool side_weapons_ = false; // toggleuiside's side and when it was taken.
    double side_flash_ = -10;
    std::optional<sim::World::UseIcon> use_icon_; // The one shown (fading out once gone).
    float use_alpha_ = 0;
    sim::EntityId stealth_target_ = sim::kNoEntity;
    double use_clock_ = 0;
    void draw_visage_radar(double now);
    std::optional<sim::VisageRadar::Reading> visage_threat_;
    double visage_clock_ = 0;
    sim::SneakReading sneak_;
    float sneak_alpha_ = 0, mask_alpha_ = 0; // The gauge's and the mask's fades, 0..1.
    float gauge_level_ = -1;                 // The gauge's eased light level times 10, 0 (lit) to 100 (dark); -1: not shown yet.
    double sneak_clock_ = 0;
    std::optional<float> grab_;
    // CProgBar's state (client.dll 0x1005fa90): shown, fading in or out, its
    // alpha (0 to 255), and the last message's four bytes (the flags, the
    // percent, then the lock's difficulty and the player's Lockpicking);
    // the world's last lock message, to tell a new one.
    bool bar_shown_ = false, bar_in_ = false, bar_out_ = false;
    float bar_alpha_ = 0;
    int bar_flags_ = 0, bar_percent_ = 0, bar_difficulty_ = 0, bar_skill_ = 0;
    std::optional<sim::World::ProgressBarMessage> bar_lock_;
    double bar_time_ = -1;
    // CFrenzyBar's state (client.dll 0x10050ba0): the last counter sent, the
    // fill in percent, and when it hides (3 s after the last message).
    int frenzy_count_ = 0, frenzy_fill_ = 0;
    double frenzy_bar_until_ = -1;
    void draw_frenzy_bar(double now);
    // CFeedBar's state (client.dll 0x100503d0): the last blood sent, the
    // fill in percent, the full blood it is a part of, when the last
    // message came and when it hides; the feed's pulse time while one runs.
    int feed_sent_ = -1, feed_fill_ = 0, feed_full_ = 15;
    double feed_at_ = 0, feed_until_ = -1;
    float feed_interval_ = 0;
    bool feed_bitten_ = false;
    float feed_alpha_ = 0;     // Faded in and out (the original's 5 a paint).
    double feed_clock_ = -1;   // The last paint's time, for the fade.
    void draw_feed_bar(double now);
};

} // namespace openbl::ui
