#pragma once

// The HUD's pictures of the disciplines (docs/UI.md, "Discipline"): the
// sprites of scripts/640_hud.txt, which go by the discipline's number, its
// place among stats.txt's Disciplines. A mod that makes other disciplines of
// the original's (Bloodlines Antitribu's Dominate is Animalism, its Blood
// Buff Shield_of_Faith) gives them their pictures there.

#include "openbl/formats/keyvalues.hpp"

#include <map>
#include <string>
#include <string_view>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::sim {

struct Rules;

class DisciplineArt {
public:
    DisciplineArt() = default;
    explicit DisciplineArt(const formats::KvDocument& hud_script);
    static DisciplineArt load(const vfs::GameFileSystem& files);

    // Materials, in lower case. The blood ring's orb: the stat's own
    // "Gfx_Orb" (OpenBL's, for mods' disciplines), else discipline_N, else
    // hud/disciplines/<name>_hud.
    std::string orb(const Rules& rules, std::string_view discipline) const;
    // The selection panel's tile: discipline_sel_N if `selected`, else
    // discipline_unsel_N, else hud/disciplines/<name>, with _sel.
    std::string tile(const Rules& rules, std::string_view discipline, bool selected) const;

private:
    std::string sprite(const Rules& rules, std::string_view discipline, std::string_view kind) const;

    std::map<std::string, std::string> files_; // By sprite name, both in lower case.
};

} // namespace openbl::sim
