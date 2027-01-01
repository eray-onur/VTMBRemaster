#include "openbl/game/weapon_stances.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <memory>

namespace openbl::game {
namespace {

bool same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// The weapon classes behind the player's items, by the suffix their tables
// give (vampire.dll's ActivityList tables, read from each class's virtuals
// at +0x5a8 and +0x5ac; docs/CAMERA.md#weapon-stances). The suffix's
// fallbacks are weapon_tables()'s, but for the severed arm's, which falls on
// the baseball bat's before the shared one-hand table.
struct ItemTable {
    std::string_view item;
    std::string_view suffix;
    bool gun; // Its ACT_AIM is ACT_AIM_<suffix>; a melee weapon's is ACT_READY_<suffix>.
    // The suffix its rows for the view model's activities (ACT_VM_RELOAD...)
    // carry, where it is not `suffix`: the SMGs share one table for the
    // body but name the hands' sequences apart (ACT_VM_RELOAD_MAC10,
    // ACT_VM_RELOAD_UZI), and the grenade's are the pineapple's.
    std::string_view view = {};
};
constexpr ItemTable kItems[] = {
    {"item_w_fists", "FISTS", false},
    // The Shin Gunto, Chang's blade and the Sheriff's sword are no loot in
    // vanilla; mods give them (Prelude II the first). CWeaponMelee_AVampBlade's
    // table (0x10677020) is the katana's, row for row.
    {"item_w_avamp_blade", "KATANA", false},
    {"item_w_chang_blade", "CHANG_BLADE", false},
    {"item_w_chang_claw", "CHANG_CLAW", false}, // The Unofficial Patch's Tiger's Claws.
    {"item_w_sheriff_sword", "SHERIFFSWORD", false},
    {"item_w_baseball_bat", "BASEBALLBAT", false},
    {"item_w_baton", "TIREIRON", false},
    {"item_w_bush_hook", "BUSHHOOK", false},
    {"item_w_claws", "CLAWS", false},
    {"item_w_claws_ghoul", "CLAWS", false},
    {"item_w_claws_protean4", "CLAWS", false},
    {"item_w_claws_protean5", "CLAWS", false},
    {"item_w_fireaxe", "SLEDGEHAMMER", false},
    {"item_w_katana", "KATANA", false},
    {"item_w_knife", "KNIFE", false},
    {"item_w_occultblade", "KATANA", false},
    {"item_w_severed_arm", "TIREIRON", false},
    {"item_w_sledgehammer", "SLEDGEHAMMER", false},
    {"item_w_tire_iron", "TIREIRON", false},
    {"item_w_torch", "TIREIRON", false},
    {"item_w_colt_anaconda", "ANACONDA", true},
    {"item_w_crossbow", "CROSSBOW", true},
    {"item_w_crossbow_flaming", "CROSSBOW", true},
    {"item_w_deserteagle", "DESERTEAGLE", true},
    {"item_w_glock_17c", "GLOCK", true},
    {"item_w_ithaca_m_37", "M37", true},
    {"item_w_mac_10", "SUBMACHINEGUN", true, "MAC10"},
    {"item_w_rem_m_700_bach", "REM700", true},
    {"item_w_remington_m_700", "REM700", true},
    {"item_w_steyr_aug", "STEYR", true},
    {"item_w_supershotgun", "SUPERSHOTGUN", true},
    {"item_w_thirtyeight", "SMITH", true},
    {"item_w_uzi", "SUBMACHINEGUN", true, "UZI"},
    {"item_w_flamethrower", "FLAMETHROWER", true},
    {"item_w_grenade_frag", "GRENADE", true, "GRENADE_PINEAPPLE"},
    {"item_w_throwing_star", "THROWING_STAR", true}, // Cut content (OpenBL builds it).
};

// Entries a table has before its suffixed ones (their rows, in order): the
// fists' relaxed walk and run, and their sneak, are the plain ones; the
// claws' relaxed walk and run are their own combat ones; and the hands
// (item_w_unarmed) relax into the plain walk and run.
struct Special {
    std::string_view item, from, to;
};
constexpr Special kSpecials[] = {
    {"item_w_fists", "ACT_RUN_RELAXED", "ACT_RUN"},
    {"item_w_fists", "ACT_WALK_RELAXED", "ACT_WALK"},
    {"item_w_fists", "ACT_SNEAK", "ACT_SNEAK"},
    {"item_w_claws", "ACT_RUN_RELAXED", "ACT_RUN_CLAWS"},
    {"item_w_claws", "ACT_WALK_RELAXED", "ACT_WALK_CLAWS"},
    {"item_w_claws_ghoul", "ACT_RUN_RELAXED", "ACT_RUN_CLAWS"},
    {"item_w_claws_ghoul", "ACT_WALK_RELAXED", "ACT_WALK_CLAWS"},
    {"item_w_claws_protean4", "ACT_RUN_RELAXED", "ACT_RUN_CLAWS"},
    {"item_w_claws_protean4", "ACT_WALK_RELAXED", "ACT_WALK_CLAWS"},
    {"item_w_claws_protean5", "ACT_RUN_RELAXED", "ACT_RUN_CLAWS"},
    {"item_w_claws_protean5", "ACT_WALK_RELAXED", "ACT_WALK_CLAWS"},
    {"item_w_unarmed", "ACT_WALK_RELAXED", "ACT_WALK"},
    {"item_w_unarmed", "ACT_RUN_RELAXED", "ACT_RUN"},
};

// The activities the tables cover for the body (each table has a row for
// each; other activities pass untranslated here). ACT_RELOAD_LAYER is the
// reload laid over the stance (SetAnimation's PLAYER_RELOAD, 0x10164e62),
// ACT_RANGE_ATTACK1_LAYER the shot (its PLAYER_ATTACK1 with a gun,
// 0x10164dfc): only the guns' and the thrown weapons' tables have rows for
// them, the shot's named ACT_RANGE_ATTACK_LAYER_GLOCK (no 1).
constexpr std::string_view kStanceActivities[] = {"ACT_IDLE",         "ACT_AIM",         "ACT_WALK",   "ACT_RUN",
                                                  "ACT_WALK_RELAXED", "ACT_RUN_RELAXED", "ACT_SNEAK",  "ACT_CROUCH",
                                                  "ACT_RELOAD_LAYER", "ACT_RANGE_ATTACK1_LAYER"};

// The player's own translation (NPC_TranslateActivity, 0x101647a0).
std::string player_translate(std::string_view activity) {
    if (same(activity, "ACT_WALK_RELAXED")) {
        return "ACT_WALK";
    }
    if (same(activity, "ACT_RUN_RELAXED")) {
        return "ACT_RUN";
    }
    return std::string(activity);
}

} // namespace

bool ActivityLess::operator()(std::string_view a, std::string_view b) const {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
    });
}

std::vector<std::string> player_weapon_activities(std::string_view item, std::string_view activity) {
    std::vector<std::string> out;
    const auto add = [&](std::string a) {
        a = player_translate(a);
        if (std::none_of(out.begin(), out.end(), [&](const std::string& o) { return same(o, a); })) {
            out.push_back(std::move(a));
        }
    };
    for (const Special& s : kSpecials) {
        if (same(s.item, item) && same(s.from, activity)) {
            add(std::string(s.to));
        }
    }
    const bool covered = std::any_of(std::begin(kStanceActivities), std::end(kStanceActivities),
                                     [&](std::string_view a) { return same(a, activity); });
    for (const ItemTable& t : kItems) {
        if (!covered || !same(t.item, item)) {
            continue;
        }
        std::vector<std::string> tables = same(item, "item_w_severed_arm")
                                              ? std::vector<std::string>{"TIREIRON", "BASEBALLBAT", "MELEESHARED_ONEHAND"}
                                              : weapon_tables(t.suffix);
        for (const std::string& table : tables) {
            if (same(activity, "ACT_AIM")) {
                add((t.gun ? "ACT_AIM_" : "ACT_READY_") + table);
            } else if (same(activity, "ACT_RANGE_ATTACK1_LAYER")) {
                add("ACT_RANGE_ATTACK_LAYER_" + table);
            } else {
                add(std::string(activity) + "_" + table);
            }
        }
        break;
    }
    add(std::string(activity));
    return out;
}

std::vector<std::string> player_weapon_tables(std::string_view item) {
    for (const ItemTable& t : kItems) {
        if (t.gun && same(t.item, item)) {
            return weapon_tables(t.suffix);
        }
    }
    return {};
}

std::vector<std::string> player_view_activities(std::string_view item, std::string_view activity) {
    std::vector<std::string> out;
    for (const ItemTable& t : kItems) {
        if (!same(t.item, item)) {
            continue;
        }
        for (const std::string& table : weapon_tables(t.view.empty() ? t.suffix : t.view)) {
            out.push_back(std::string(activity) + "_" + table);
        }
        break;
    }
    out.emplace_back(activity);
    return out;
}

float sequence_seconds(const vfs::GameFileSystem& files, const std::string& model, std::string_view activity) {
    std::vector<std::string> stack{formats::normalize_game_path(model)}, seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = files.model(path);
        if (!file) {
            continue;
        }
        for (const formats::MdlSequence& s : file->sequences) {
            if (s.animation >= 0 && (same(s.activity_name, activity) || same(s.label, activity))) {
                return anim::sequence_duration(*file, s);
            }
        }
        for (auto inc = file->include_models.rbegin(); inc != file->include_models.rend(); ++inc) {
            stack.push_back(formats::normalize_game_path(*inc));
        }
    }
    return 0.0f;
}

std::string weighted_sequence(const vfs::GameFileSystem& files, const std::string& model, std::string_view activity,
                              std::uint32_t& seed) {
    std::vector<std::string> labels;
    std::vector<int> weights;
    std::vector<std::string> stack{formats::normalize_game_path(model)}, seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = files.model(path);
        if (!file) {
            continue;
        }
        for (const formats::MdlSequence& s : file->sequences) {
            if (s.animation < 0 || !same(s.activity_name, activity) ||
                std::any_of(labels.begin(), labels.end(), [&](const std::string& l) { return same(l, s.label); })) {
                continue;
            }
            labels.push_back(s.label);
            weights.push_back(s.activity_weight);
        }
        for (auto inc = file->include_models.rbegin(); inc != file->include_models.rend(); ++inc) {
            stack.push_back(formats::normalize_game_path(*inc));
        }
    }
    return labels.empty() ? std::string() : labels[anim::pick_weighted(weights, seed)];
}

ActivitySet model_activities(const vfs::GameFileSystem& files, const std::string& model) {
    ActivitySet out;
    std::vector<std::string> stack{formats::normalize_game_path(model)}, seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = files.model(path);
        if (!file) {
            continue;
        }
        for (const formats::MdlSequence& s : file->sequences) {
            if (!s.activity_name.empty()) {
                out.insert(s.activity_name);
            }
            out.insert(s.label);
        }
        for (auto inc = file->include_models.rbegin(); inc != file->include_models.rend(); ++inc) {
            stack.push_back(formats::normalize_game_path(*inc));
        }
    }
    return out;
}

std::string first_present(const std::vector<std::string>& candidates, const ActivitySet& have) {
    for (const std::string& c : candidates) {
        if (have.contains(c)) {
            return c;
        }
    }
    return {};
}

} // namespace openbl::game
