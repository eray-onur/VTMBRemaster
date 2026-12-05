#pragma once

// The impact effects table (vdata/system/particleimpacttable.txt): the
// particle effect a hit plays, by the material struck and the weapon. Each
// "Material" block names its surface ("flesh"), its "Default_Effect", and a
// "Weapon" block of overrides keyed by the weapon's item name without
// "item_w_". The engine files a row under its material's letter (its own
// table of names, engine.dll 0x201a8b88; the file's comments give stale
// letters for some), so a lookup is by a surface's "gamematerial".
// See docs/scripting/damage.md#impact-effects.

#include "openbl/formats/keyvalues.hpp"

#include <map>
#include <string>
#include <string_view>

namespace openbl::formats {

class ParticleImpactTable {
public:
    ParticleImpactTable() = default;
    explicit ParticleImpactTable(const KvDocument& doc);

    // The engine's letter for a material name ("flesh": 'F'); 0 for a name it
    // does not know (whose row it drops).
    static char material_code(std::string_view name);

    // The effect for a hit on `material` (a surface's gamematerial) with
    // `weapon` (an item name, with or without "item_w_"): the row's override
    // for the weapon, else its Default_Effect. Empty if no row has the letter
    // (GetImpactParticle, engine.dll 0x200cacc0).
    std::string_view effect(char material, std::string_view weapon) const;
    std::size_t size() const { return rows_.size(); }

private:
    struct Row {
        std::string fallback;
        std::map<std::string, std::string, std::less<>> weapons; // By lowercase name.
    };
    std::map<char, Row> rows_;
};

} // namespace openbl::formats
