#include "openbl/sim/discipline_art.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <utility>

namespace openbl::sim {

namespace {

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// The game's own pictures by the discipline's name; `buff` is Blood Buff's,
// which the tiles spell in their own way.
std::string named(std::string_view discipline, std::string_view buff) {
    const std::pair<std::string_view, std::string_view> art[] = {
        {"blood_healing", "bloodheal"}, {"corpus_vampirus", buff},     {"shield_of_faith", "shieldoffaith"},
        {"divine_vision", "holysight"}, {"holy_light", "divinelight"}, {"mind_shield", "mindshield"},
    };
    const std::string name = lower(discipline);
    const auto* own = std::find_if(std::begin(art), std::end(art), [&](const auto& a) { return a.first == name; });
    return "hud/disciplines/" + (own != std::end(art) ? std::string(own->second) : name);
}

} // namespace

DisciplineArt::DisciplineArt(const formats::KvDocument& hud_script) {
    for (const formats::KvNode& root : hud_script.roots) {
        const formats::KvNode* sprites = root.find("SpriteData");
        if (!sprites) {
            continue;
        }
        for (const formats::KvNode& s : sprites->children) {
            // By the screen's width; the game's has the one, "640".
            const formats::KvNode* at = s.find("640");
            if (!at && !s.children.empty()) {
                at = &s.children.front();
            }
            const formats::KvNode* file = at ? at->find("file") : nullptr;
            if (file && !file->value.empty()) {
                files_.emplace(lower(s.key), lower(file->value));
            }
        }
    }
}

DisciplineArt DisciplineArt::load(const vfs::GameFileSystem& files) {
    const auto data = files.read("scripts/640_hud.txt");
    if (!data) {
        return {};
    }
    return DisciplineArt(
        formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size())));
}

std::string DisciplineArt::sprite(const Rules& rules, std::string_view discipline, std::string_view kind) const {
    for (const formats::StatCategory& category : rules.stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        for (std::size_t i = 0; i < category.stats.size(); ++i) {
            if (formats::iequals(category.stats[i].internal_name, discipline)) {
                const auto found = files_.find(std::string(kind) + std::to_string(i));
                return found != files_.end() ? found->second : std::string();
            }
        }
    }
    return {};
}

std::string DisciplineArt::orb(const Rules& rules, std::string_view discipline) const {
    if (const formats::StatDef* d = rules.stat(discipline)) {
        if (const auto own = formats::vdata_field(d->fields, "Gfx_Orb"); !own.empty()) {
            return lower(own);
        }
    }
    if (std::string own = sprite(rules, discipline, "discipline_"); !own.empty()) {
        return own;
    }
    return named(discipline, "blood_strength") + "_hud";
}

std::string DisciplineArt::tile(const Rules& rules, std::string_view discipline, bool selected) const {
    if (std::string own = sprite(rules, discipline, selected ? "discipline_sel_" : "discipline_unsel_"); !own.empty()) {
        return own;
    }
    return named(discipline, "bloodstregth") + (selected ? "_sel" : "");
}

} // namespace openbl::sim
