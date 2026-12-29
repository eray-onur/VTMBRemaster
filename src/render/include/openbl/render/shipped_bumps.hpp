#pragma once

// OpenBL's (docs/RENDERING.md#the-shipped-normal-maps): the normal maps the
// game ships for models' materials that do not name them: commented out in the
// .vmt, or, for the hands, never named at all. One by one, each looked at on
// its picture: left out are those that do not lie on it (the green pipes, the
// red pipe ends), those of world surfaces, whose maps hold no directional
// light for them, and those of models no map has.

#include <algorithm>
#include <array>
#include <string_view>

namespace openbl::render {

struct ShippedBump {
    std::string_view material; // As the .vmt's path under materials/, lower case, forward slashes.
    std::string_view map;      // The texture's, likewise.
    float depth;               // How much of the map's slope is kept.
    int soften = 0;            // Times the slopes are averaged over their neighbours (1 2 1 each way).
};

inline constexpr std::array kShippedBumps = {
    // The men's hands and the Nosferatu's (both sexes have one set). The
    // women's ship none, and the men's do not fit their pictures. The men's
    // is steep: whole, it reads as cracked marble.
    ShippedBump{"models/hands/fphandtop", "models/hands/fphandtop_normal", 0.5f},
    ShippedBump{"models/hands/fphandbottom", "models/hands/fphandbottom_normal", 0.5f},
    ShippedBump{"models/hands/male/nosferatu/nosmhandtop", "models/hands/male/nosferatu/nosmhandtop_normal", 1.0f},
    ShippedBump{"models/hands/male/nosferatu/nosmhandbottom", "models/hands/male/nosferatu/nosmhandbottom_normal", 1.0f},
    // Trees: a mean slope of 38 degrees, which whole reads as crumpled foil.
    ShippedBump{"models/scenery/plants/bark_1", "models/scenery/plants/bark_1_normal", 0.35f},
    ShippedBump{"models/scenery/plants/tree/bark_1", "models/scenery/plants/bark_1_normal", 0.35f},
    ShippedBump{"models/scenery/plants/bonzai/bark_1", "models/scenery/plants/bark_1_normal", 0.35f},
    ShippedBump{"models/scenery/plants/bonzai/bark_2", "models/scenery/plants/bark_1_normal", 0.35f},
    ShippedBump{"models/scenery/furniture/computer_new/keyboard",
                "models/scenery/furniture/computer_new/keyboard_normal", 1.0f},
    ShippedBump{"models/scenery/furniture/computer_new/keyboard2",
                "models/scenery/furniture/computer_new/keyboard_normal", 1.0f},
    // The lamp's glass mirrors the room: unsoftened, the map's compression
    // blocks show in it as a mosaic.
    ShippedBump{"models/scenery/furniture/tiffanylamp/shade_1",
                "models/scenery/furniture/tiffanylamp/shade_1_normal", 1.0f, 8},
    ShippedBump{"models/scenery/street/trashcan1/trashcanlid_clr",
                "models/scenery/street/trashcan1/trashcanlid_normal", 1.0f},
    ShippedBump{"models/scenery/street/trashcan1/trashcanside_clr",
                "models/scenery/street/trashcan1/trashcanside_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewer/la_sewer_surface_gate",
                "models/scenery/structural/sewer/la_sewer_surface_gate_normal", 1.0f},
    // The sewers' arches, of the brick the walls beside them have with this map.
    ShippedBump{"models/scenery/structural/sewerparts/warrwlla", "brick/warrwlla_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipegrey1",
                "models/scenery/structural/sewerpipes/pipe2_alpha_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipegrey2",
                "models/scenery/structural/sewerpipes/pipe2_alpha_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipered2",
                "models/scenery/structural/sewerpipes/pipe2_alpha_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipeendgrey",
                "models/scenery/structural/sewerpipes/pipeends_alpha_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipemidgrey",
                "models/scenery/structural/sewerpipes/pipemid_alpha_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipemidred",
                "models/scenery/structural/sewerpipes/pipemid_alpha_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipegreybigcap",
                "models/scenery/structural/sewerpipes/pipebigcap_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/pipegreenbigcap",
                "models/scenery/structural/sewerpipes/pipebigcap_normal", 1.0f},
    ShippedBump{"models/scenery/structural/sewerpipes/piperedbigcap",
                "models/scenery/structural/sewerpipes/pipebigcap_normal", 1.0f},
};

// The one of a material (its name as above), or null.
inline const ShippedBump* shipped_bump(std::string_view material) {
    const auto it = std::find_if(kShippedBumps.begin(), kShippedBumps.end(),
                                 [&](const ShippedBump& b) { return b.material == material; });
    return it == kShippedBumps.end() ? nullptr : &*it;
}

} // namespace openbl::render
