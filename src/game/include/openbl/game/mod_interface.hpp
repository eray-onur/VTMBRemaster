#pragma once

// Interface elements of mods' own (docs/MODS.md#interface; OpenBL's): a mod's
// openbl/interface.txt says what they look like and where they go, its script
// what they show. Laid out here for any screen, without a renderer;
// ui::draw_interface paints what comes out.
//
// Lengths are in units, 768ths of the screen's height, as the game's own HUD
// is laid out, or in parts of the width. An element hangs on a corner, an edge
// or the middle of the screen, or on another element. Those of one place stack
// and keep clear of each other and of the game's HUD.
//
// An element may be a window: over the game, one at a time, with boxes that
// are pressed (docs/MODS.md#windows). It is laid out by the same rules, and
// takes the pointer and the keys here, so that it needs no renderer either.

#include "openbl/game/interface_assets.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/vfs/mod_settings.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::game {

inline constexpr std::string_view kModInterface = "openbl/interface.txt";

struct InterfaceRect {
    float x = 0, y = 0, w = 0, h = 0;
};

struct InterfaceColour {
    float r = 1, g = 1, b = 1, a = 1;
};

// The parts of the game's own HUD that a mod can change
// (docs/MODS.md#the-games-hud).
struct HudPart {
    std::string_view name;
    // Where the game has it, in units: `x` from the left edge, from the right
    // one (across 1: to its right side), or from the middle (across 0.5). It
    // grows from that side: `down` 0 its top, 1 its foot. No width: half the
    // screen's.
    float across = 0, down = 0;
    float x = 0, y = 0, w = 0, h = 0;
    bool moves = true;       // Else only larger, tinted or hidden: what aims.
    std::string_view within; // The part it goes with.
};
std::span<const HudPart> hud_parts();
const HudPart* hud_part(std::string_view name);

// How one is drawn: a pixel at x goes to x * scale + dx.
struct HudLook {
    bool hidden = false;
    bool moved = false; // Not only larger or smaller where it is.
    bool alone = false; // It has a place of its own: the part it goes with is nothing to it.
    float scale = 1, dx = 0, dy = 0;
    InterfaceColour colour;
    InterfaceRect at; // In pixels, as HudPart has it.
};
using HudLooks = std::map<std::string, HudLook, std::less<>>; // Only those that are changed.

// What to paint, in order, in pixels.
struct InterfaceDraw {
    enum class Kind { Fill, Picture, Text };
    Kind kind = Kind::Fill;
    InterfaceRect at; // A Text's: its x, and its baseline at y.
    InterfaceColour colour;
    InterfaceRect part{0, 0, 1, 1}; // Of the picture.
    float turned = 0;               // Degrees clockwise.
    std::optional<std::size_t> mod; // A picture of a mod's own: InterfaceAssets::Picture.
    std::string name;               // The picture's, or the font's file.
    std::string text;
    float scale = 1; // The font's.
    std::optional<InterfaceRect> clip; // Only what is in it shows.
};

class ModInterface {
public:
    using Values = script::PythonHost::ShownValues;

    // A box of the layout: an element is one itself.
    struct Length {
        enum class Kind { Auto, Units, Percent, Fill };
        Kind kind = Kind::Auto;
        float value = 0;
    };
    struct Box {
        enum class Kind { Column, Row, Grid, Text, Picture, Bar, Dial, Space, Button, Tick, Slider, Scroll };
        Kind kind = Kind::Column;
        Kind lay = Kind::Column; // How what is in it is laid out: Column, Row or Grid.
        std::size_t line = 0;
        Length width, height;
        float min_width = 0, max_width = 0, max_height = 0; // Units; 0: none. (max_height: a Picture's.)
        float padding[4] = {0, 0, 0, 0};                    // Left, top, right, bottom.
        float gap = 4;
        int align = -1;       // Of what is in it, across: -1 left or top, 0 middle, 1 right or bottom.
        bool wrap = true;     // A Row goes on in a new line.
        int columns = 0;      // A Grid's; 0: as many as `cell` leaves room for.
        float cell = 64;
        std::string items;    // Its content once for each entry of this list.
        int most = 100;       // Entries at most.
        std::string condition; // "if": what has to hold for it to be there.
        float wider = 0, narrower = 0; // Only on screens wider or narrower than this (their width over their height).
        // Texts with {values} in them.
        std::string background, border, frame, colour;
        float slice = 0;      // Of the frame's picture, its corners' size.
        std::string text;     // A Text's.
        std::string font = "text";
        float size = 14;
        int lines = 0;        // A Text's at most.
        bool shadow = true;
        std::string picture;  // A Picture's, what fills a Bar, a Dial's face.
        std::string empty;    // A Bar's behind it.
        std::string needle;   // A Dial's.
        float turn_from = -120, turn_to = 120;
        std::string value = "0", of = "1";
        int direction = 0;    // A Bar's: 0 right, 1 left, 2 up, 3 down.
        bool smooth = true;
        // What can be pressed, in windows.
        std::string press;    // What the script is told.
        std::string enabled;  // "if": what has to hold for it to work.
        std::string hover, hover_frame; // A Button's while it is pointed at.
        std::string mark;     // The colour of a Tick's mark, a Slider's and a Scroll's grip.
        std::string from = "0", to = "100", step = "1"; // A Slider's.
        bool closes = false;  // A Button's: the window with it.
        std::vector<Box> children;

        bool holds() const { // Other boxes.
            return kind == Kind::Column || kind == Kind::Row || kind == Kind::Grid || kind == Kind::Button || kind == Kind::Tick ||
                   kind == Kind::Scroll;
        }
    };
    enum class Place { TopLeft, TopRight, BottomLeft, BottomRight, Top, Bottom, Left, Right, Middle };
    enum class Beside { None, Below, Above, Left, Right };
    struct Element {
        std::string id;
        std::size_t mod = 0; // Its index in the file system's mods().
        std::string mod_id;
        Box box;
        Place place = Place::TopRight;
        Beside beside = Beside::None;
        std::string neighbour; // The element of the same mod it is beside.
        float margin = 16;     // Units from the screen's edge.
        int order = 0;
        bool at_once = false;  // There from the start; else when the script shows it.
        float fade = 0.25f;
        float stays = 0;       // Seconds; 0: until it is hidden.
        std::string scale;     // Everything's in it, a number: "{$size}".
        Values values;         // Until the script says otherwise.
        bool window = false;
        std::string key;       // A window's, by the original's name of it: opens and closes it. "{$key}" too.
        bool pauses = true;    // The game while a window is up; else it only holds the player.
        std::string dim = "0 0 0 120"; // Over what is behind a window.
    };

    // Those of the mods mounted that are made for OpenBL.
    ModInterface() = default;
    explicit ModInterface(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems = nullptr);

    const std::vector<Element>& elements() const { return elements_; }
    std::vector<std::string> names(std::string_view mod) const; // The ids of a mod's; "game" if it changes the HUD.

    // What the mods make of the game's HUD on a screen of this size, each key
    // of a part as the last of them has it.
    const HudLooks& hud(float width, float height);
    // Pictures of the game's interface that a mod's own PNG is drawn for.
    struct Swap {
        std::string material; // In lower case.
        std::size_t mod = 0;
        std::string picture; // In its openbl/interface/.
        std::size_t line = 0;
    };
    const std::vector<Swap>& swaps() const { return swaps_; } // In load order; the last of one name counts.
    // A block for a part, as one mod has it: an empty text is not said.
    struct HudChange {
        std::size_t mod = 0;
        std::string mod_id, part;
        std::size_t line = 0;
        std::string condition, hide, scale, move, colour;
        std::optional<Place> place;
        float margin = 16, wider = 0, narrower = 0;
    };
    const std::vector<HudChange>& hud_changes() const { return hud_changes_; }
    // Where two mods want something of the same key or picture: the one whose
    // is used, and the other.
    struct Clash {
        std::string what;
        std::size_t winner = 0, loser = 0;
    };
    std::vector<Clash> clashes() const;

    // As a game begins: nothing shown but what is there from the start.
    void reset();
    void set_settings(const vfs::ModSettings& settings);
    // What a script asked for: `values` over those it had.
    void show(std::string_view mod, std::string_view element, const Values& values);
    void hide(std::string_view mod, std::string_view element);

    struct Placed {
        std::size_t element = 0; // In elements().
        InterfaceRect at;
    };
    // What a layout could not do as it was asked.
    struct Complaint {
        std::size_t element = 0;
        std::string message;
    };
    // What of a window can be pressed or dragged, in the order it is drawn.
    struct Hit {
        std::uint64_t path = 0; // Which box, the same from one frame to the next.
        Box::Kind kind = Box::Kind::Button; // Or Tick, Slider, Scroll (its bar).
        InterfaceRect at, seen;             // All of it; and what of it shows.
        std::uint64_t scroll = 0;           // The Scroll it is in; 0: none.
        std::string press, value;
        std::string own, list;  // The value it changes itself; the list whose entry `index` has it.
        std::size_t index = 0;
        float from = 0, to = 0, step = 0; // A Slider's.
        float grip = 0;                   // How long what is dragged is, in pixels.
        bool closes = false;
    };
    struct Scroller {
        std::uint64_t path = 0;
        InterfaceRect at;
        float offset = 0, most = 0, unit = 1; // Units down from its top, now and at most; pixels a unit.
    };
    struct Frame {
        std::vector<InterfaceDraw> draws;
        std::vector<Placed> placed;
        std::vector<Complaint> complaints;
        std::vector<Hit> hits;
        std::vector<Scroller> scrollers;
    };
    // Laid out for a screen of this size at `now` (seconds, for the fades).
    // `taken`: what the game's HUD shows there now. The same as the last while
    // nothing has changed.
    const Frame& frame(InterfaceAssets& assets, float width, float height, double now, std::span<const InterfaceRect> taken = {});
    // For the mod check: these alone, whole, with the values they begin with.
    Frame try_out(InterfaceAssets& assets, float width, float height, std::span<const std::size_t> elements) const;

    // The windows. One that a script or its key has asked for is up while the
    // program lets it (`allowed`: no menu, conversation or other window), and
    // else waits.
    void allow_window(bool allowed);
    bool window_up() const { return window_ && allowed_; }
    bool window_pauses() const { return window_up() && elements_[*window_].pauses; }
    void close_window();
    // The keys gone down, by the original's names: the one of a window opens
    // it, or closes it if it is up. False: they are nobody's.
    bool window_key(std::span<const std::string> names);
    enum class Step { Next, Previous, Up, Down, Left, Right, Press, PageUp, PageDown };
    void step(Step step); // The keyboard's: from one box to the next, and pressed.
    void point(float x, float y, bool down, bool pressed, float wheel); // In pixels of the last window_frame.
    // The window as window_up() has it; `now` goes on while the game is paused.
    const Frame& window_frame(InterfaceAssets& assets, float width, float height, double now);
    // What a mod's script is to be told, in order.
    struct Told {
        enum class Kind { Opened, Closed, Pressed };
        Kind kind = Kind::Opened;
        std::string mod, window, button, value;
    };
    std::vector<Told> take_told() { return std::exchange(told_, {}); }
    // Sounds for the program to play: another box is pointed at; one was pressed.
    struct Sounds {
        bool over = false, press = false;
    };
    Sounds take_sounds() { return std::exchange(sounds_, {}); }

    // The boxes the pointer and the keyboard are on; 0: none.
    struct Live {
        std::uint64_t hover = 0, held = 0, focus = 0;
    };

private:
    struct State {
        bool on = false;
        Values values;
        std::optional<double> since; // When it was last shown (stays); none: not drawn since.
        float alpha = 0;
        std::map<std::uint64_t, float> eased; // Bars and dials, by their place in the layout.
        std::optional<float> shift;           // How far it stands from where it would without `taken`.
    };
    std::vector<Element> elements_;
    std::vector<State> states_;
    std::map<std::string, std::map<std::string, std::string>> settings_; // By mod and key.
    double clock_ = -1;
    float width_ = 0, height_ = 0;
    Frame last_;
    std::vector<InterfaceRect> last_taken_;
    bool changed_ = true; // Since `last_` was laid out; or something in it still moves.

    std::optional<std::size_t> window_; // Asked for.
    bool allowed_ = false, opened_ = false; // `opened_`: its script was told.
    std::optional<double> window_since_;
    double window_clock_ = -1;
    float pointer_x_ = -1, pointer_y_ = -1;
    Live live_;
    std::uint64_t dragging_ = 0;
    std::map<std::uint64_t, float> scrolls_; // Units.
    std::vector<Told> told_;
    Sounds sounds_;
    Frame last_window_;
    float window_width_ = 0, window_height_ = 0;
    bool window_changed_ = true;

    std::vector<HudChange> hud_changes_;
    std::vector<Swap> swaps_;
    struct Game {
        bool on = true;
        Values values, standard;
    };
    std::map<std::string, Game, std::less<>> game_; // By mod.
    HudLooks hud_;
    float hud_width_ = 0, hud_height_ = 0;
    bool hud_changed_ = true;
    HudLooks looks(float width, float height) const;

    void open_window(std::size_t element);
    void activate(const Hit& hit, float x);
    void drag(const Hit& hit, float x);
    void change(const Hit& hit, const std::string& value);
    void scroll_to(const Scroller& scroller, float offset);
    Frame lay_out_window(InterfaceAssets& assets, float width, float height, std::size_t element, State& state, const Live& live,
                         const std::map<std::uint64_t, float>& scrolls, float dt, bool& moves) const;

    Frame lay_out(InterfaceAssets& assets, float width, float height, std::vector<State>& states, float dt,
                  std::span<const InterfaceRect> taken, bool& moves) const;
};

} // namespace openbl::game
