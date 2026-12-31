#include "legacy_mods.hpp"

#include <algorithm>
#include <fstream>
#include <string>

namespace openbl::vfs {

namespace {

namespace fs = std::filesystem;

struct Known {
    std::string_view folder; // As its installer names it, in lower case.
    const char* has;         // A file or folder of its own: another may have taken the name.
    const char* name;
    const char* author;
    const char* description;
    // Where its version is told: a readme, from the mod's folder, and the
    // words it comes after.
    const char* readme;
    std::string_view after;
};

// Read in the mods and their readmes, 2026-12-31.
constexpr Known kKnown[] = {
    {"unofficial_patch", "python/vamputil.py", "Unofficial Patch", "Werner Spahl (Wesp5)",
     "Fixes the game and brings back things cut from it.", "../VTMBup-readme.txt", "Version Changelog:"},
    {"cqm", "python/cqm_brujah.py", "Clan Quest Mod", "Burgermeister01", "New quests, many of them for one clan alone.",
     "cqm-readme.txt", "Clan Quest Mod "},
    {"tfn", "dlg/the_final_nights", "The Final Nights", "Zer0morph",
     "Seven new clans in place of the game's own, new disciplines and quests.", "../tfn-readme.txt", "The Final Nights Patch. "},
    {"antitribu_mod", "python/castkoldunism.py", "Antitribu Mod", "the Antitribu Mod Team",
     "New clans and disciplines, and the game's places changed.", "../vtmbatm-readme.txt", "Version "},
    {"bloodlines_prelude_i", "python/bp_bunker", "Bloodlines Prelude I", "EntenSchreck, Hareishan, Marius217 and Wesp5",
     "What came before the game's story. You start as a human hunter of the Society of Leopold.", "../Bloodlines_Prelude_I.txt",
     "Changelog Prelude I:"},
    {"bloodlines_prelude_ii", "python/empire_hotel", "Bloodlines Prelude II", "EntenSchreck and others",
     "The Prelude's second chapter, from the Embrace on.", "../Bloodlines_Prelude_II.txt", "Bloodlines Prelude v"},
};

// The version after the words, with at most a line or two between them.
std::string version_in(const fs::path& readme, std::string_view after) {
    std::ifstream in(readme, std::ios::binary);
    std::string text(64 * 1024, '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(in.gcount()));
    const std::size_t words = text.find(after);
    if (words == std::string::npos) {
        return {};
    }
    const std::size_t begin = text.find_first_of("0123456789", words + after.size());
    if (begin == std::string::npos || begin - words - after.size() > 60) {
        return {};
    }
    std::string version = text.substr(begin, text.find_first_not_of("0123456789.", begin) - begin);
    while (!version.empty() && version.back() == '.') {
        version.pop_back();
    }
    return version;
}

} // namespace

void name_legacy_mod(ModInfo& mod) {
    const auto known = std::find_if(std::begin(kKnown), std::end(kKnown), [&](const Known& k) { return k.folder == mod.id; });
    std::error_code ec;
    if (known == std::end(kKnown) || !fs::exists(mod.dir / known->has, ec)) {
        return;
    }
    mod.name = known->name;
    mod.author = known->author;
    mod.description = known->description;
    mod.readme_version = version_in((mod.dir.has_filename() ? mod.dir : mod.dir.parent_path()) / known->readme, known->after);
}

} // namespace openbl::vfs
