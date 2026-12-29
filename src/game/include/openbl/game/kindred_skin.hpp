#pragma once

// OpenBL's (docs/RENDERING.md#kindred-skin): whose skin is drawn a shade
// colder. The original has nothing of it. The template's "Kindred" is a
// fighting stat: the same person carries it on one map and a generic
// template on another (LaCroix, Therese, Nines), so the named ones go by
// their model, wherever they stand.

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>

namespace openbl::game {

// The named Kindred, by their model's file.
inline constexpr std::array<std::string_view, 37> kKindredModels{
    "andrei", "ash", "asianvampire", "barabus", "beckett", "bertram", "bishop_vick",
    "brother_kanker", "bruno", "chang1", "chang2", "copper", "damsel", "e", "imalia", "isaac",
    "jeanette", "jezebel_locke", "julius", "lacroix", "lily", "lilydamaged", "mitnick", "nines",
    "nines_damaged", "nosferatu_gary", "pisha", "regent", "rosa", "serial_killer", "sheriff",
    "skelter", "smiling_jack", "therese", "tourette", "tremere_guardian", "vv"};

// By the template's "Kindred", its name (a ghoul lives, whatever its
// template's stat says) and the model's path.
inline bool kindred_skin(bool template_kindred, std::string_view stat_template, std::string_view model) {
    const auto lower = [](std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    };
    std::string file = lower(model);
    if (const std::size_t slash = file.find_last_of("/\\"); slash != std::string::npos) {
        file.erase(0, slash + 1);
    }
    if (const std::size_t dot = file.rfind('.'); dot != std::string::npos) {
        file.erase(dot);
    }
    if (std::find(kKindredModels.begin(), kKindredModels.end(), file) != kKindredModels.end()) {
        return true;
    }
    return template_kindred && lower(stat_template).find("ghoul") == std::string::npos;
}

} // namespace openbl::game
