#pragma once

// The travel maps as they are with mods (docs/MODS.md#travel; OpenBL's): the
// game's map of Los Angeles with its twelve places (travel.hpp), and the maps
// and places mods add in openbl/travel.txt. Los Angeles comes first, unless a
// mod puts a map of its own in its place. Without such a mod the screen is the
// original's (docs/scripting/travel.md).

#include "openbl/game/mod_interface.hpp"
#include "openbl/game/travel.hpp"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::game {

inline constexpr std::string_view kModTravel = "openbl/travel.txt";

class TravelMaps {
public:
    // A PNG in a mod's openbl/interface/, or a material of the interface's.
    struct Picture {
        std::optional<std::size_t> mod; // Whose PNG: its index in the file system's mods().
        std::string name;               // Empty: none.
    };
    // When something is offered: every one of `open` is set in G, and none of
    // `closed` is.
    struct When {
        std::vector<std::string> open, closed;
    };
    struct Map {
        std::string id;                 // "main", or "example.mod/new_york".
        std::optional<std::size_t> mod; // Whose; none: the game's.
        std::string name;
        Picture background, sewer_background; // The sewers': the other's, if it has none.
        When when;
        std::vector<std::string> levels; // Maps of the game's kind that are in it, besides its places'.
        std::size_t line = 0;
    };
    struct Place {
        std::string id; // "game/museum", or "example.mod/harlem".
        std::optional<std::size_t> mod;
        std::string map = "main"; // A Map's id.
        std::string name;
        std::string level;  // "la_museum_1".
        std::string arrive; // The info_landmark there; empty: the cab's or the sewers'.
        When when;
        bool cab = true, sewers = false, hidden = false;
        bool own_way = false; // A mod says where it leads: arrived at the landmark itself.
        Picture picture, lit, sewer_picture, sewer_lit; // Without one its name is written.
        InterfaceRect at;                               // In the map's 1024 by 768. No size: its name's.
        std::optional<InterfaceRect> sewer_at;
        // How much of a picture shows, from its top left; 0: of a material a
        // pixel for a unit, as the game's. The sewers' apart: their 609's is wider.
        float part_w = 1, part_h = 1, sewer_part_w = 1;
        std::size_t line = 0;
    };

    TravelMaps(); // The game's alone.
    explicit TravelMaps(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems = nullptr);

    const std::vector<Map>& maps() const { return maps_; } // As they are listed; the first is always there.
    const std::vector<Place>& places() const { return places_; } // In the order they are drawn. Those of no map listed are not in it.

    bool changed() const { return changed_; } // A mod has something to say of them.

    // Where two mods want something of the same key: the one whose is used,
    // and the other.
    using Clash = ModInterface::Clash;
    const std::vector<Clash>& clashes() const { return clashes_; }

private:
    void add_game();
    std::vector<Map> maps_;
    std::vector<Place> places_;
    std::vector<Clash> clashes_;
    bool changed_ = false;
};

// The screen: one of the maps at a time, in 1024x768 units scaled by the
// screen's height and centred, its places lit under the pointer. With more
// than one map there, its name and an arrow to each side at the top.
class TravelScreen {
public:
    explicit TravelScreen(TravelMaps maps = {}) : maps_(std::move(maps)) {}
    const TravelMaps& maps() const { return maps_; }

    // Brings it up for the cab or the sewers: `set` says whether a variable of
    // G is, `level` is the map the player is on, which cannot be picked. The
    // map that has it is shown, else the first.
    void open(bool sewer, const std::function<bool(std::string_view)>& set, std::string level);
    void close() { open_ = false; }
    bool is_open() const { return open_; }

    void turn(int by); // To the next (1) or the last (-1) of the maps there, round.
    std::size_t maps_there() const { return shown_maps_.size(); }
    const TravelMaps::Map& map() const { return maps_.maps().at(shown_maps_.at(page_)); }
    // Those of the map shown that are offered.
    std::vector<const TravelMaps::Place*> offered() const;

    void point(float x, float y) { pointer_ = {x, y}; } // In pixels of the last frame().
    // A click where the pointer is: the place picked, if any; on an arrow, the
    // next map.
    std::optional<TravelTransition> click();

    std::vector<InterfaceDraw> frame(InterfaceAssets& assets, float width, float height);

    // For the mod check: where a place is in the map's units.
    static InterfaceRect place_of(const TravelMaps::Place& place, bool sewer, InterfaceAssets& assets);

private:
    struct Spot {
        InterfaceRect at;
        std::size_t place = 0; // In maps_.places().
    };
    void lay_out(InterfaceAssets& assets, float width, float height);
    std::optional<std::size_t> under_pointer() const; // In spots_: one that can be picked.

    TravelMaps maps_;
    bool open_ = false, sewer_ = false;
    std::string level_;
    std::vector<std::size_t> shown_maps_; // In maps_.maps().
    std::vector<bool> offered_;           // Each of maps_.places().
    std::size_t page_ = 0;
    std::pair<float, float> pointer_{-1.0f, -1.0f};
    std::vector<Spot> spots_;
    std::optional<InterfaceRect> back_, on_; // The arrows.
};

} // namespace openbl::game
