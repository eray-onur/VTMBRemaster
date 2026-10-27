#pragma once

// Surface properties (scripts/surfaceproperties.txt): what a material's
// "$surfaceprop" names. Bloodlines lists a surface's sounds as keys that
// repeat, one file each (four "stepleft" keys: four left steps to pick
// from), with its own melee and bullet impact keys ("blade_norm_impact",
// "fist_crit_impact", ...), and a "gamematerial" letter. "base" starts a
// surface from another's keys; "default"'s keys go into every surface that
// does not give them. See docs/AUDIO.md#footsteps.

#include "openbl/formats/keyvalues.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {

struct SurfaceProperty {
    std::string name; // As the file writes it.
    // Lowercase key -> its values in file order: the sound files under
    // sound/ ("Surfaces/Concrete/StepLeft1.wav"), or game sound names
    // ("concrete.Impact"), or the physics figures.
    std::map<std::string, std::vector<std::string>, std::less<>> values;
    char game_material = 'C'; // "gamematerial"; Source's concrete if none.

    // Every value of `key` (lowercase); empty if none.
    const std::vector<std::string>& all(std::string_view key) const;
};

class SurfaceProperties {
public:
    SurfaceProperties() = default;
    // Resolves "base" (a key a surface gives replaces the base's values of
    // it) and then "default".
    explicit SurfaceProperties(const KvDocument& doc);

    // By name, case-insensitive; "default" for a name the file lacks.
    const SurfaceProperty& find(std::string_view name) const;
    std::size_t size() const { return surfaces_.size(); }

private:
    std::map<std::string, SurfaceProperty, std::less<>> surfaces_; // By lowercase name.
    SurfaceProperty default_;
};

} // namespace openbl::formats
