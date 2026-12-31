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

#include "openbl/game/interface_assets.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/vfs/mod_settings.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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
        enum class Kind { Column, Row, Grid, Text, Picture, Bar, Dial, Space };
        Kind kind = Kind::Column;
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
        std::vector<Box> children;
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
    };

    // Those of the mods mounted that are made for OpenBL.
    ModInterface() = default;
    explicit ModInterface(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems = nullptr);

    const std::vector<Element>& elements() const { return elements_; }
    std::vector<std::string> names(std::string_view mod) const; // The ids of a mod's.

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
    struct Frame {
        std::vector<InterfaceDraw> draws;
        std::vector<Placed> placed;
        std::vector<Complaint> complaints;
    };
    // Laid out for a screen of this size at `now` (seconds, for the fades).
    // `taken`: what the game's HUD shows there now. The same as the last while
    // nothing has changed.
    const Frame& frame(InterfaceAssets& assets, float width, float height, double now, std::span<const InterfaceRect> taken = {});
    // For the mod check: these alone, whole, with the values they begin with.
    Frame try_out(InterfaceAssets& assets, float width, float height, std::span<const std::size_t> elements) const;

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

    Frame lay_out(InterfaceAssets& assets, float width, float height, std::vector<State>& states, float dt,
                  std::span<const InterfaceRect> taken, bool& moves) const;
};

} // namespace openbl::game
