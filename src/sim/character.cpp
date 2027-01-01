#include "openbl/sim/character.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace openbl::sim {

namespace {

using formats::iequals;

std::optional<int> parse_int(std::string_view text) {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
    }
    int v = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc() || end != text.data() + text.size() || text.empty()) {
        return std::nullopt;
    }
    return v;
}

// Keyvalue names that are not the stat's own name in lowercase.
constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kFieldAliases{{
    {"computers", "Computer"},
    {"intimidate", "Intimidation"},
    {"vhealth", "Health"},
    {"vmax_health", "Max_Health"},
    {"health_buffer", "HealthBuffer"},
}};

// The original's clan numbers (vamputil.IsClan; a saved Malkavian holds 4).
// 1 is not used by any shipped clan.
constexpr std::array<std::string_view, 9> kClans{"None", "",         "Brujah",  "Gangrel", "Malkavian",
                                                 "Nosferatu", "Toreador", "Tremere", "Ventrue"};

} // namespace

bool ILess::operator()(std::string_view a, std::string_view b) const {
    // ASCII's letters only (the C library's tolower goes through the
    // locale; this runs several times for every stat read).
    const auto lower = [](char c) {
        return static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    };
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char x = lower(a[i]), y = lower(b[i]);
        if (x != y) {
            return x < y;
        }
    }
    return a.size() < b.size();
}

std::size_t IHash::operator()(std::string_view s) const {
    std::size_t h = 14695981039346656037ull; // FNV-1a.
    for (const char c : s) {
        h = (h ^ static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
    }
    return h;
}

bool IEqual::operator()(std::string_view a, std::string_view b) const {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i])) {
            return false;
        }
    }
    return true;
}

bool Character::has_powers(std::string_view discipline) const {
    const formats::StatDef* stat = rules().stat(discipline);
    return stat && formats::vdata_field(stat->fields, "Is_Instant") == "0";
}

int Character::power_count(std::string_view discipline) const {
    if (!has_powers(discipline)) {
        return 0;
    }
    // The ones the player may start: those that cost blood (the loader's
    // UserActivatable, 0x101e0839; no file sets the key itself).
    int offered = 0;
    for (const formats::DisciplineTarget& t : rules().discipline_targets) {
        if (t.blood_cost > 0 && formats::iequals(t.discipline, discipline)) {
            ++offered;
        }
    }
    return std::min(std::max(current(discipline), 0), offered);
}

std::string Character::power_name(std::string_view discipline, int level) const {
    const formats::StatDef* stat = rules().stat(discipline);
    if (!stat) {
        return std::string(discipline);
    }
    if (has_powers(discipline)) {
        if (const formats::DisciplineTarget* power = rules().discipline_power(discipline, level);
            power && !power->name.empty()) {
            return power->name;
        }
    }
    return stat->name;
}

void Character::init_hotkeys() {
    // The types: fists, the .38, six disciplines, two blood packs (0x10583630).
    constexpr HotkeyType kTypes[10] = {HotkeyType::Melee,      HotkeyType::Ranged,     HotkeyType::Discipline,
                                       HotkeyType::Discipline, HotkeyType::Discipline, HotkeyType::Discipline,
                                       HotkeyType::Discipline, HotkeyType::Discipline, HotkeyType::Bloodpack,
                                       HotkeyType::BlueBloodpack};
    for (std::size_t i = 0; i < hotkeys.size(); ++i) {
        hotkeys[i] = Hotkey{kTypes[i], {}, 0};
    }
    hotkeys[0].name = "item_w_fists";
    hotkeys[1].name = "item_w_thirtyeight";
    // The character's first three disciplines (its clan's: those it may
    // have, in stats.txt's order), each filling the next two slots; a
    // missing one leaves its slots (the original's id 0 with no power,
    // which OpenBL leaves unnamed).
    std::size_t out = 2;
    int found = 0;
    for (const formats::StatCategory& category : rules().stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        for (const formats::StatDef& d : category.stats) {
            if (found >= 3 || d.disabled || current(d.internal_name) < 0) {
                continue;
            }
            ++found;
            int a = 0, b = 0;
            if (formats::vdata_field(d.fields, "Is_Passive") != "1") {
                a = 1;
                b = current(d.internal_name) > 1 ? 2 : 1;
            }
            hotkeys[out++] = Hotkey{HotkeyType::Discipline, d.internal_name, a};
            hotkeys[out++] = Hotkey{HotkeyType::Discipline, d.internal_name, b};
        }
    }
}

namespace {
// The standard reflected CRC-32, as the original's (vampire.dll 0x10001645,
// 0x100143b7, 0x10003c65): over the classname's bytes, case kept.
std::uint32_t crc32(std::string_view s) {
    std::uint32_t c = 0xffffffffu;
    for (const char ch : s) {
        c ^= static_cast<std::uint8_t>(ch);
        for (int k = 0; k < 8; ++k) {
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}
} // namespace

void Character::set_saved_hotkeys(const std::array<std::int32_t, 10>& types, const std::array<std::int32_t, 10>& data) {
    for (std::size_t i = 0; i < hotkeys.size(); ++i) {
        Hotkey h;
        h.type = types[i] >= 0 && types[i] <= 6 ? static_cast<HotkeyType>(types[i]) : HotkeyType::None;
        const auto d = static_cast<std::uint32_t>(data[i]);
        if (h.type == HotkeyType::Discipline) {
            if (d != 0) { // The init's leftovers: id 0 with no power.
                h.name = discipline_at(static_cast<int>(d & 0xffffu));
                h.level = static_cast<int>(d >> 16);
            }
        } else if (h.type == HotkeyType::Melee || h.type == HotkeyType::Ranged) {
            for (const std::string& item : rules().item_names) {
                if (crc32(item) == d) {
                    h.name = item;
                }
            }
        }
        hotkeys[i] = h;
    }
}

int Character::discipline_index(std::string_view name) const {
    for (const formats::StatCategory& category : rules().stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        for (std::size_t i = 0; i < category.stats.size(); ++i) {
            if (formats::iequals(category.stats[i].internal_name, name)) {
                return static_cast<int>(i);
            }
        }
    }
    return -1;
}

std::string Character::discipline_at(int index) const {
    for (const formats::StatCategory& category : rules().stats) {
        if (formats::iequals(category.key, "Disciplines") && index >= 0 &&
            static_cast<std::size_t>(index) < category.stats.size()) {
            return category.stats[static_cast<std::size_t>(index)].internal_name;
        }
    }
    return {};
}

std::optional<DisciplinePower> Character::shown_discipline() const {
    // One whose powers are chosen: the chosen one, held to those it offers;
    // the others at their dots.
    const auto at = [&](const std::string& name, int chosen) {
        const int level = has_powers(name) ? std::clamp(chosen, 1, std::max(power_count(name), 1)) : current(name);
        return DisciplinePower{name, level, power_name(name, level)};
    };
    if (!selected_discipline.empty() && current(selected_discipline) >= 1) {
        return at(selected_discipline, selected_level);
    }
    if (const std::vector<std::string> usable = usable_disciplines(*this); !usable.empty()) {
        return at(usable.front(), 1);
    }
    return std::nullopt;
}

std::optional<int> clan_number(std::string_view clan) {
    for (std::size_t i = 0; i < kClans.size(); ++i) {
        if (!kClans[i].empty() && iequals(kClans[i], clan)) {
            return static_cast<int>(i);
        }
    }
    return std::nullopt;
}

std::string_view clan_name(int number) {
    return number >= 0 && number < static_cast<int>(kClans.size()) ? kClans[static_cast<std::size_t>(number)]
                                                                     : std::string_view();
}

// --- Rules ------------------------------------------------------------------

std::optional<int> Rules::clan_number(std::string_view clan) const {
    if (const auto n = sim::clan_number(clan)) {
        return n;
    }
    for (std::size_t i = 0; i < added_clans.size(); ++i) {
        if (iequals(added_clans[i].name, clan)) {
            return kFirstAddedClan + static_cast<int>(i);
        }
    }
    return std::nullopt;
}

std::string_view Rules::clan_name(int number) const {
    const int added = number - kFirstAddedClan;
    return added >= 0 && added < static_cast<int>(added_clans.size())
               ? std::string_view(added_clans[static_cast<std::size_t>(added)].name)
               : sim::clan_name(number);
}

std::string Rules::clan_template(int number) const {
    const int added = number - kFirstAddedClan;
    return added >= 0 && added < static_cast<int>(added_clans.size())
               ? added_clans[static_cast<std::size_t>(added)].template_name
               : "Player_" + std::string(sim::clan_name(number));
}

std::optional<int> Rules::clan_of_template(std::string_view template_name) const {
    for (std::size_t i = 0; i < added_clans.size(); ++i) {
        if (iequals(added_clans[i].template_name, template_name)) {
            return kFirstAddedClan + static_cast<int>(i);
        }
    }
    return template_name.size() > 7 && iequals(template_name.substr(0, 7), "Player_")
               ? sim::clan_number(template_name.substr(7))
               : std::nullopt;
}

std::string Rules::clan_effect(int number) const {
    const int added = number - kFirstAddedClan;
    return added >= 0 && added < static_cast<int>(added_clans.size())
               ? added_clans[static_cast<std::size_t>(added)].effect
               : "Clan (" + std::string(sim::clan_name(number)) + ")";
}

std::vector<int> Rules::playable_clans() const {
    std::vector<int> out;
    for (int n = 2; n < kFirstAddedClan; ++n) { // Player_Brujah to Player_Ventrue (client.dll 0x10176ab9).
        out.push_back(n);
    }
    for (std::size_t i = 0; i < added_clans.size(); ++i) {
        if (added_clans[i].playable) {
            out.push_back(kFirstAddedClan + static_cast<int>(i));
        }
    }
    return out;
}

namespace {

// *OpenBL's:* how far the game's guns keep their damage, in units, some 39 to
// a metre (docs/scripting/melee.md#range): the .38's and the Anaconda's from
// their own WeaponRanges, which the original reads and never uses (its
// neutral distance, and its last); the others' WeaponRanges are placeholders,
// or, in mods, copies of another gun's, so theirs are chosen. A file's own
// DamageRange (a mod's) goes before.
void give_damage_range(std::string_view item, formats::ItemDef& def) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 7> kRanges{{
        {"item_w_thirtyeight", "750 1200"},
        {"item_w_colt_anaconda", "700 1500"},
        {"item_w_glock_17c", "600 1200"},
        {"item_w_deserteagle", "600 1200"},
        {"item_w_mac_10", "500 1000"},
        {"item_w_uzi", "500 1000"},
        {"item_w_steyr_aug", "1600 3200"},
    }};
    for (const auto& [name, range] : kRanges) {
        if (name != item) {
            continue;
        }
        for (formats::VdataFields& a : def.activations) {
            if (formats::vdata_field(a, "DamageRange").empty()) {
                a.emplace_back("DamageRange", range);
            }
        }
    }
}

} // namespace

Rules Rules::load(const vfs::GameFileSystem& files) {
    auto text = [&](const std::string& path) {
        const auto data = files.read(path);
        return data ? std::string(reinterpret_cast<const char*>(data->data()), data->size()) : std::string();
    };
    auto doc = [&](const std::string& path) {
        return formats::parse_keyvalues(text(path), formats::KvOptions{.escaped_quotes = true});
    };
    Rules r;
    r.health = HealthRules::from_rules_txt(doc("vdata/system/rules.txt"));
    r.zombie_grab = ZombieGrabRules::from_rules_txt(doc("vdata/system/rules.txt"));
    r.followers = FollowerRules::from_rules_txt(doc("vdata/system/rules.txt"));
    r.ming_xiao = MingXiaoRules::from_rules_txt(doc("vdata/system/rules.txt"));
    {
        // The file writes `Hand_Damping"` with a stray quote, which throws
        // the reading of the Strength_1 block after it off. OpenBL reads the
        // block as it was meant (as the Unofficial Patch's copy writes it);
        // how vanilla's parser takes the line was not read
        // (docs/scripting/physics.md#the-physics-hand).
        std::string rules_txt = text("vdata/system/rules.txt");
        if (const auto at = rules_txt.find("Hand_Damping\""); at != std::string::npos) {
            rules_txt.erase(at + 12, 1);
        }
        r.hand = PhysicsHandRules::from_rules_txt(
            formats::parse_keyvalues(rules_txt, formats::KvOptions{.escaped_quotes = true}));
    }
    r.stats = formats::parse_stats(doc("vdata/system/stats.txt"));
    r.items = formats::parse_item_tables(doc("vdata/system/items.txt"));
    r.feats = formats::parse_feats(doc("vdata/system/feats.txt"));
    r.experience = formats::parse_experience_table(text("vdata/system/experience_table.txt"));
    r.vendors = formats::parse_vendors(doc("vdata/system/vendors.txt"));
    r.tables = formats::parse_rule_tables(doc("vdata/system/rules_tables.txt"));
    for (const formats::FeatDef& feat : r.feats) {
        r.tables.insert(r.tables.end(), feat.tables.begin(), feat.tables.end());
    }
    r.stealth = formats::parse_stealth_tables(doc("vdata/system/stealth.txt"));
    r.sound_volumes = formats::parse_sound_volume_table(doc("vdata/system/sound_volume_table.txt"));
    r.stealth_kill = formats::parse_stealth_kill_rules(doc("vdata/system/stealthkillrules.txt"));
    r.leveling = formats::parse_leveling_templates(doc("vdata/system/levelingtemplate_000.txt"));
    r.histories = formats::parse_histories(doc("vdata/system/histories000.txt"));
    r.trait_effects = formats::parse_trait_effects(doc("vdata/system/traiteffects000.txt"));
    r.infobar_types = formats::parse_infobar_types(doc("vdata/system/infobartypes.txt"));
    // The targeted disciplines' files, numbered from 000 (the original loads
    // DisciplineTgt_%d until one is missing).
    for (int n = 0; n < 1000; ++n) {
        char path[48];
        std::snprintf(path, sizeof(path), "vdata/system/disciplinetgt_%03d.txt", n);
        const std::string source = text(path);
        if (source.empty()) {
            break;
        }
        std::vector<formats::DisciplineTarget> powers = formats::parse_discipline_targets(doc(path));
        r.discipline_targets.insert(r.discipline_targets.end(), std::make_move_iterator(powers.begin()),
                                    std::make_move_iterator(powers.end()));
    }
    // The journal's four files and no other (QuestJournal::PreCache,
    // vampire.dll 0x10221068): Prelude II also has a "quests_downtown -
    // Kopie.txt", an old copy of its table.
    for (const std::string_view region : formats::kQuestRegions) {
        for (formats::Quest& quest : formats::parse_quests(doc("vdata/system/quests_" + std::string(region) + ".txt"))) {
            quest.region = region;
            r.quests.push_back(std::move(quest));
        }
    }
    int clan_templates = 0; // Read so far.
    for (const std::string& path : files.list_files()) {
        if (path.starts_with("vdata/items/") && path.ends_with(".txt")) {
            r.item_names.insert(path.substr(12, path.size() - 16));
            const std::string name = path.substr(12, path.size() - 16);
            formats::ItemDef def = formats::parse_item_def(doc(path));
            def.equip_mask = formats::equip_mask(name, def.equip_mask_text);
            give_damage_range(name, def);
            if (name == "item_w_throwing_star") {
                // Cut content, built by OpenBL (docs/scripting/melee.md#throwing-stars):
                // its file names models with no .mdl, and of them only the
                // projectile's star_proj.mdl was shipped, so that one stands
                // for the ground, wield and info models too; its view model
                // was never shipped either, and none is drawn.
                const std::string star = "models/weapons/projectile/star_proj.mdl";
                for (std::string* model :
                     {&def.world_model, &def.wield_model_m, &def.wield_model_f, &def.info_model, &def.projectile_model}) {
                    std::string file = formats::normalize_game_path(*model);
                    if (!file.empty() && !file.ends_with(".mdl")) {
                        file += ".mdl";
                    }
                    *model = files.exists(file) ? file : star;
                }
                if (!files.exists(formats::normalize_game_path(def.view_model))) {
                    def.view_model.clear();
                }
            }
            // The baton's file says "baton", which no model has a sequence
            // for: its class's activity table (CWeaponMelee_Baton's, vampire.dll
            // 0x10673b48) is the tire iron's (ACT_MELEE_ATTACK is
            // ACT_MELEE_ATTACK_TIREIRON, required), row for row.
            if (name == "item_w_baton" && formats::iequals(def.anim_prefix, "baton")) {
                def.anim_prefix = "tireiron";
            }
            // The tiger's claws (CWeaponMelee_ChangClaw, whose activity table
            // falls back on the claws'): the game's file says "claw"; the
            // Unofficial Patch's, which gives them to the player, nothing,
            // as the original goes by the class alone.
            if (name == "item_w_chang_claw" && def.anim_prefix.empty()) {
                def.anim_prefix = "claw";
            }
            if (!def.equip_effect.empty()) {
                r.equip_effects.insert(def.equip_effect);
            }
            r.item_defs.emplace(name, std::move(def));
        }
        if (!path.starts_with("vdata/system/") || !path.ends_with(".txt")) {
            continue;
        }
        const std::string_view file = std::string_view(path).substr(13);
        if (file.starts_with("clandoc") || file.starts_with("npctemplate")) {
            auto t = formats::parse_char_templates(doc(path));
            if (file.starts_with("clandoc")) {
                // (list_files is sorted: clandoc000.txt, then any others.)
                for (const formats::CharTemplate& c : t) {
                    if (clan_templates++ >= Rules::kFirstAddedClan) {
                        r.added_clans.push_back({c.template_name, std::string(formats::vdata_field(c.general, "Clan")),
                                                 std::string(formats::vdata_field(c.general, "ClanEffect")),
                                                 formats::vdata_field(c.general, "Playable") == "1"});
                    }
                }
            }
            r.templates.insert(r.templates.end(), t.begin(), t.end());
        } else if (file.starts_with("disciplinetgt_") &&
                   !std::all_of(file.begin() + 14, file.end() - 4, [](char ch) { return ch >= '0' && ch <= '9'; })) {
            // *OpenBL's:* a mod's powers in a file of its own name
            // (disciplinetgt_<name>.txt), so that no two mods want one number.
            std::vector<formats::DisciplineTarget> powers = formats::parse_discipline_targets(doc(path));
            r.discipline_targets.insert(r.discipline_targets.end(), std::make_move_iterator(powers.begin()),
                                        std::make_move_iterator(powers.end()));
        } else if (file == "strings.txt" || file == "strings_internal.txt") {
            // StringData/Strings/<table>/Name0, Name1, ...
            for (const auto& root : doc(path).roots) {
                if (const auto* strings = root.find("Strings")) {
                    for (const auto& table : strings->children) {
                        if (!table.is_block) {
                            continue;
                        }
                        auto& names = r.name_tables[table.key];
                        for (int i = 0;; ++i) {
                            const auto* n = table.find("Name" + std::to_string(i));
                            if (!n) {
                                break;
                            }
                            names.push_back(n->value);
                        }
                    }
                }
            }
        }
    }
    // The ammunition's caps: skill1.cfg's cvars ("sk_max_thirtyeight_round"
    // "128"), each type's named by vampire.dll's ammunition table (0x10355810).
    {
        static constexpr std::pair<std::string_view, std::string_view> kAmmo[] = {
            {"MediumRound", "sk_max_medium_round"},
            {"FragGrenade", "sk_max_grenade"},
            {"AnacondaRound", "sk_max_anaconda_round"},
            {"CrossbowBolt", "sk_max_crossbow_bolt"},
            {"DesertEagle_Round", "sk_max_deserteagle_round"},
            {"Glock_17cRound", "sk_max_glock_17c_round"},
            {"Ithica_M37Round", "sk_max_ithica_m37_round"},
            {"Mac_10Round", "sk_max_mac10_round"},
            {"Remington_M_700Round", "sk_max_remington_round"},
            {"Steyr_AugRound", "sk_max_steyr_round"},
            {"Super_ShotgunRound", "sk_max_supershotgun_round"},
            {"UziRound", "sk_max_uzi_round"},
            {"FlameThrowerRound", "sk_max_flamethrower_round"},
            {"ThirtyeightRound", "sk_max_thirtyeight_round"},
            {"BloodRound", "sk_max_bloodpack_round"},
            {"BlueBloodRound", "sk_max_bluebloodpack_round"},
            {"VitaeRound", "sk_max_eldervitaepack_round"},
            // skill1.cfg says 10; vampire.dll defines the cvar and reads it
            // nowhere, registering no ThrowingStar ammunition (*OpenBL's*).
            {"ThrowingStar", "sk_max_throwing_star"},
        };
        std::map<std::string, int, ILess> cvars;
        const std::string cfg = text("cfg/skill1.cfg");
        std::size_t at = 0;
        while (at < cfg.size()) {
            const std::size_t end = std::min(cfg.find('\n', at), cfg.size());
            std::string_view line(cfg.data() + at, end - at);
            at = end + 1;
            if (const auto comment = line.find("//"); comment != std::string_view::npos) {
                line = line.substr(0, comment);
            }
            // A cvar's name, then its value, quoted or not.
            std::size_t i = 0;
            const auto token = [&]() -> std::string_view {
                while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
                    ++i;
                }
                if (i < line.size() && line[i] == '"') {
                    const std::size_t start = ++i;
                    while (i < line.size() && line[i] != '"') {
                        ++i;
                    }
                    const std::string_view t = line.substr(start, i - start);
                    i = std::min(i + 1, line.size());
                    return t;
                }
                const std::size_t start = i;
                while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i]))) {
                    ++i;
                }
                return line.substr(start, i - start);
            };
            const std::string_view name = token(), value = token();
            if (!name.empty()) {
                cvars[std::string(name)] = std::atoi(std::string(value).c_str());
            }
        }
        for (const auto& [type, cvar] : kAmmo) {
            const auto it = cvars.find(cvar);
            r.ammo_caps[std::string(type)] = it == cvars.end() ? 0 : it->second;
        }
        // A mod's ammunition (an Ammo_Type the original has not): capped by
        // the cvar sk_max_ and its name.
        for (const auto& [name, def] : r.item_defs) {
            if (!def.ammo_type.empty() && !r.ammo_caps.contains(def.ammo_type)) {
                if (const auto it = cvars.find("sk_max_" + def.ammo_type); it != cvars.end()) {
                    r.ammo_caps[def.ammo_type] = it->second;
                }
            }
        }
    }
    return r;
}

bool keeps_rounds(const formats::ItemDef& def) {
    return def.magazine > 0 && !def.stackable && def.type.starts_with("weapon") &&
           def.type.find("hidden") == std::string::npos;
}

int Rules::ammo_cap(std::string_view gun) const {
    const auto def = item_defs.find(gun);
    if (def == item_defs.end()) {
        return 0;
    }
    const auto cap = ammo_caps.find(def->second.ammo_type);
    return cap == ammo_caps.end() ? 0 : cap->second;
}

bool Character::can_carry_one_more(std::string_view item) const {
    const auto def = rules().item_defs.find(std::string(item));
    if (def == rules().item_defs.end() || !def->second.stackable) {
        return true;
    }
    const auto had = items.find(std::string(item));
    return had == items.end() || had->second < def->second.stack_limit;
}

bool goes_on_keyring(std::string_view item) {
    constexpr std::string_view kKey = "item_k_";
    return item.size() > kKey.size() && formats::iequals(item.substr(0, kKey.size()), kKey) &&
           !formats::iequals(item, "item_k_sarcophagus_key");
}

void Character::add_item(std::string_view item, int count) {
    int& had = items[std::string(item)];
    if (!goes_on_keyring(item)) {
        had += count;
        return;
    }
    had = 1;
    if (rules().item_defs.contains(std::string(kKeyring))) {
        int& ring = items[std::string(kKeyring)];
        ring = std::max(ring, 1);
    }
}

std::vector<std::string> Character::keys_on_ring() const {
    std::vector<std::string> out;
    if (const auto ring = items.find(std::string(kKeyring)); ring == items.end() || ring->second <= 0) {
        return out;
    }
    for (const auto& [item, count] : items) {
        if (count > 0 && goes_on_keyring(item)) {
            out.push_back(item);
        }
    }
    return out;
}

Character::GunTaken Character::take_gun(std::string_view gun, int rounds) {
    GunTaken out;
    rounds = std::max(rounds, 0);
    const std::string name(gun);
    if (const auto had = items.find(name); had == items.end() || had->second <= 0) {
        ++items[name];
        magazines[name] = rounds;
        out.kept = true;
        return out;
    }
    out.ammo = give_ammo(gun, rounds);
    out.left = rounds - out.ammo;
    return out;
}

int Character::give_ammo(std::string_view gun, int rounds) {
    int& carried = ammo[std::string(gun)];
    const int given = std::clamp(rules().ammo_cap(gun) - carried, 0, std::max(rounds, 0));
    carried += given;
    return given;
}

const formats::DisciplineTarget* Rules::discipline_power(std::string_view discipline, int level) const {
    for (std::size_t i = 0; i < discipline_targets.size(); ++i) {
        if (!formats::iequals(discipline_targets[i].discipline, discipline)) {
            continue;
        }
        // The original adds the index to the discipline's first and takes
        // whatever is there; OpenBL asks that it be the discipline's.
        const std::size_t at = i + static_cast<std::size_t>(std::max(level - 1, 0));
        return level >= 1 && at < discipline_targets.size() &&
                       formats::iequals(discipline_targets[at].discipline, discipline)
                   ? &discipline_targets[at]
                   : nullptr;
    }
    return nullptr;
}

const formats::InfobarType* Rules::infobar_type(std::string_view internal_name) const {
    for (const auto& t : infobar_types) {
        if (iequals(t.internal_name, internal_name)) {
            return &t;
        }
    }
    return nullptr;
}

const formats::StatDef* Rules::stat(std::string_view internal_name) const {
    for (const auto& category : stats) {
        for (const auto& s : category.stats) {
            if (iequals(s.internal_name, internal_name)) {
                return &s;
            }
        }
    }
    return nullptr;
}

bool Rules::among_first_stats(std::string_view internal_name, std::size_t count) const {
    std::size_t at = 0;
    for (const auto& category : stats) {
        for (const auto& s : category.stats) {
            if (at++ >= count) {
                return false;
            }
            if (iequals(s.internal_name, internal_name)) {
                return true;
            }
        }
    }
    return false;
}

std::shared_ptr<const Rules::StatLayout> Rules::stat_layout(bool again) const {
    std::size_t count = 0;
    for (const auto& category : stats) {
        count += category.stats.size();
    }
    if (!stat_layout_ || again || stat_layout_->stat_count != count) {
        auto layout = std::make_shared<StatLayout>();
        layout->stat_count = count;
        for (const auto& category : stats) {
            for (const auto& s : category.stats) {
                if (layout->slots.emplace(s.internal_name, static_cast<std::uint32_t>(layout->names.size())).second) {
                    layout->names.push_back(s.internal_name);
                }
            }
        }
        for (const auto& category : stats) {
            if (iequals(category.key, "ActiveDisciplines")) {
                for (const auto& s : category.stats) {
                    layout->active_disciplines.push_back(layout->slots.find(s.internal_name)->second);
                }
            }
        }
        const auto place = [&](std::string_view name) {
            const auto it = layout->slots.find(name);
            return it == layout->slots.end() ? StatLayout::kNone : it->second;
        };
        layout->health = place("Health");
        layout->max_health = place("Max_Health");
        for (const auto& category : stats) {
            for (const auto& s : category.stats) {
                const std::uint32_t least = s.min_stat.empty() ? StatLayout::kNone : place(s.min_stat);
                if (least != StatLayout::kNone && least != place(s.internal_name)) {
                    layout->floors.emplace_back(place(s.internal_name), least);
                }
            }
        }
        stat_layout_ = std::move(layout);
    }
    return stat_layout_;
}

float Rules::table(std::string_view name, int index, float fallback) const {
    for (const auto& t : tables) {
        if (iequals(t.internal_name, name) && !t.values.empty()) {
            return t.values[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(t.values.size()) - 1))];
        }
    }
    return fallback;
}

std::string Rules::weapon_kind(std::string_view item) const {
    const auto def = item_defs.find(std::string(item));
    return def != item_defs.end() && item_defs.contains(def->second.like) ? def->second.like : std::string(item);
}

const formats::Vendor* Rules::vendor(std::string_view name) const {
    for (const auto& v : vendors) {
        if (iequals(v.internal_name, name) || iequals(v.name, name)) {
            return &v;
        }
    }
    return nullptr;
}

const formats::Quest* Rules::quest(std::string_view title) const {
    for (const auto& q : quests) {
        if (iequals(q.title, title)) {
            return &q;
        }
    }
    return nullptr;
}

std::optional<int> Rules::experience_award(std::string_view title) const {
    for (const auto& row : experience.rows) {
        if (iequals(row.title, title)) {
            return row.experience;
        }
    }
    return std::nullopt;
}

void Character::see_quests(std::string_view region) {
    quest_region = region;
    std::erase_if(quests_new, [&](const std::string& title) {
        const formats::Quest* q = rules().quest(title);
        return !q || formats::iequals(q->region, region);
    });
}

void Character::save_state(formats::KvNode& out) const {
    formats::KvNode& stats = formats::add_block(out, "stats");
    std::vector<std::pair<std::string_view, Value>> sorted;
    for (std::size_t i = 0; i < values_.size(); ++i) {
        sorted.emplace_back(layout_->names[i], values_[i]);
    }
    for (const auto& [name, v] : extra_stats_) {
        sorted.emplace_back(name, v);
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return ILess{}(a.first, b.first); });
    for (const auto& [name, v] : sorted) {
        formats::add_value(stats, std::string(name), std::to_string(v.base) + " " + std::to_string(v.current));
    }
    formats::add_value(out, "name", player_name);
    if (current("Clan") >= Rules::kFirstAddedClan) {
        formats::add_value(out, "clan", clan_template()); // Its number is by the mods played.
    }
    if (history_ >= 0) {
        formats::add_number(out, "history", history_);
    }
    formats::add_number(out, "money", money);
    formats::add_number(out, "experience_hundredths", experience_hundredths);
    // With the world's record of the volumes it stands in, so a load inside
    // one neither loses the bonus nor adds it again (docs/ORIGINAL_ISSUES.md).
    formats::add_number(out, "stealth_bonus", stealth_bonus);
    formats::add_number(out, "chalice_kills", chalice_kills);
    formats::add_number(out, "chalice_blood", chalice_blood);
    if (!by_rules.empty()) {
        formats::KvNode& given = formats::add_block(out, "by_rules");
        for (const auto& [stat, value] : by_rules) {
            formats::add_number(given, stat, value);
        }
    }
    formats::KvNode& q = formats::add_block(out, "quests");
    for (const auto& [title, state] : quests) {
        formats::add_number(q, title, state);
    }
    formats::KvNode& qo = formats::add_block(out, "quest_order");
    for (const auto& [title, order] : quest_order) {
        formats::add_number(qo, title, order);
    }
    formats::add_value(out, "quest_region", quest_region);
    formats::KvNode& qn = formats::add_block(out, "quests_new");
    for (const std::string& title : quests_new) {
        formats::add_value(qn, "quest", title);
    }
    formats::KvNode& it = formats::add_block(out, "items");
    for (const auto& [item, count] : items) {
        formats::add_number(it, item, count);
    }
    formats::KvNode& am = formats::add_block(out, "ammo");
    for (const auto& [weapon, count] : ammo) {
        formats::add_number(am, weapon, count);
    }
    formats::KvNode& mg = formats::add_block(out, "magazines");
    for (const auto& [weapon, count] : magazines) {
        formats::add_number(mg, weapon, count);
    }
    formats::KvNode& fm = formats::add_block(out, "fire_modes");
    for (const auto& [weapon, mode] : fire_modes) {
        formats::add_number(fm, weapon, mode);
    }
    // (An NPC's sheet has none.)
    if (hands.now.kind != 0 || hands.last.kind != 0 || hands.before || hands.melee != Hands{}.melee) {
        formats::KvNode& hd = formats::add_block(out, "hands");
        const auto held = [&](const char* name, const InHand& h) {
            formats::KvNode& n = formats::add_block(hd, name);
            formats::add_number(n, "kind", h.kind);
            formats::add_value(n, "item", h.item);
        };
        held("now", hands.now);
        held("last", hands.last);
        formats::add_value(hd, "melee", hands.melee);
        if (hands.before) {
            held("before", *hands.before);
            formats::add_value(hd, "melee_before", hands.melee_before);
        }
    }
    formats::KvNode& aw = formats::add_block(out, "awarded");
    for (const std::string& award : awarded) {
        formats::add_value(aw, "award", award);
    }
    formats::KvNode& hk = formats::add_block(out, "hotkeys");
    for (const Hotkey& h : hotkeys) {
        formats::KvNode& k = formats::add_block(hk, "key");
        formats::add_number(k, "type", static_cast<int>(h.type));
        formats::add_value(k, "name", h.name);
        formats::add_number(k, "level", h.level);
    }
    formats::add_value(out, "selected_discipline", selected_discipline);
    formats::add_number(out, "selected_level", selected_level);
    formats::add_number(out, "health_buffer_block_percent", health_buffer_block_percent);
    formats::add_number(out, "misc_flags", static_cast<double>(misc_flags));
    formats::add_value(out, "armor", armor_);
    formats::KvNode& ef = formats::add_block(out, "effects");
    for (const std::string& effect : effects_) {
        formats::add_value(ef, "effect", effect);
    }
    formats::KvNode& ge = formats::add_block(out, "global_email");
    for (const auto& [name, flags] : global_email) {
        std::string text;
        for (const int f : flags) {
            text += (text.empty() ? "" : " ") + std::to_string(f);
        }
        formats::add_value(ge, name, text);
    }
    formats::KvNode& dt = formats::add_block(out, "discipline_time");
    for (const auto& [active, time] : discipline_time) {
        char text[64];
        std::snprintf(text, sizeof(text), "%.17g %.17g %d", time.remaining, time.duration, time.order);
        formats::add_value(dt, active, text);
    }
}

void Character::load_state(const formats::KvNode& in) {
    if (const formats::KvNode* stats = formats::block_of(in, "stats")) {
        for (const formats::KvNode& s : stats->children) {
            Value v;
            if (std::sscanf(s.value.c_str(), "%d %d", &v.base, &v.current) == 2) {
                stat_entry(s.key) = v;
            }
        }
    }
    player_name = std::string(formats::value_of(in, "name"));
    if (const std::string_view clan = formats::value_of(in, "clan"); !clan.empty()) {
        set("Clan", rules_->clan_of_template(clan).value_or(0)); // None, without its mod.
    }
    history_ = formats::value_of(in, "history").empty() ? -1 : static_cast<int>(formats::number_of(in, "history"));
    money = static_cast<int>(formats::number_of(in, "money"));
    experience_hundredths = static_cast<int>(formats::number_of(in, "experience_hundredths"));
    stealth_bonus = static_cast<int>(formats::number_of(in, "stealth_bonus"));
    chalice_kills = static_cast<int>(formats::number_of(in, "chalice_kills"));
    chalice_blood = static_cast<int>(formats::number_of(in, "chalice_blood"));
    auto counts = [&](std::string_view block, std::map<std::string, int, ILess>& out) {
        out.clear();
        if (const formats::KvNode* b = formats::block_of(in, block)) {
            for (const formats::KvNode& c : b->children) {
                out[c.key] = static_cast<int>(std::strtol(c.value.c_str(), nullptr, 10));
            }
        }
    };
    counts("by_rules", by_rules);
    counts("quests", quests);
    counts("quest_order", quest_order);
    for (const auto& [title, state] : quests) {
        order_quest(title); // (A save from before the order was kept: after the rest.)
    }
    quest_region = std::string(formats::value_of(in, "quest_region"));
    if (quest_region.empty()) {
        // A save from before it was kept: the region of the quest given last.
        quest_region = formats::kQuestRegions.front();
        int newest = 0;
        for (const auto& [title, order] : quest_order) {
            if (const formats::Quest* quest = rules().quest(title); quest && order > newest) {
                newest = order;
                quest_region = quest->region;
            }
        }
    }
    quests_new.clear();
    if (const formats::KvNode* b = formats::block_of(in, "quests_new")) {
        for (const formats::KvNode& c : b->children) {
            quests_new.insert(c.value);
        }
    }
    counts("items", items);
    counts("ammo", ammo);
    counts("magazines", magazines);
    counts("fire_modes", fire_modes);
    hands = {};
    if (const formats::KvNode* b = formats::block_of(in, "hands")) { // (Absent before 2026-12-25.)
        const auto held = [&](std::string_view name) -> std::optional<InHand> {
            const formats::KvNode* n = formats::block_of(*b, name);
            return n ? std::optional(InHand{static_cast<int>(formats::number_of(*n, "kind")),
                                            std::string(formats::value_of(*n, "item"))})
                     : std::nullopt;
        };
        hands.now = held("now").value_or(InHand{});
        hands.last = held("last").value_or(InHand{});
        hands.before = held("before");
        hands.melee_before = std::string(formats::value_of(*b, "melee_before"));
        if (const std::string_view melee = formats::value_of(*b, "melee"); !melee.empty()) {
            hands.melee = std::string(melee);
        }
    }
    awarded.clear();
    if (const formats::KvNode* b = formats::block_of(in, "awarded")) {
        for (const formats::KvNode& c : b->children) {
            awarded.insert(c.value);
        }
    }
    if (const formats::KvNode* b = formats::block_of(in, "hotkeys")) {
        std::size_t i = 0;
        for (const formats::KvNode& k : b->children) {
            if (i < hotkeys.size()) {
                hotkeys[i++] = Hotkey{static_cast<HotkeyType>(static_cast<int>(formats::number_of(k, "type"))),
                                      std::string(formats::value_of(k, "name")),
                                      static_cast<int>(formats::number_of(k, "level"))};
            }
        }
    }
    selected_discipline = std::string(formats::value_of(in, "selected_discipline"));
    selected_level = static_cast<int>(formats::number_of(in, "selected_level"));
    health_buffer_block_percent = static_cast<int>(formats::number_of(in, "health_buffer_block_percent"));
    misc_flags = static_cast<std::uint32_t>(formats::number_of(in, "misc_flags"));
    // The effects in force (the armour's among them): the saved current
    // values already hold them, and the items they gave are among the items.
    armor_ = std::string(formats::value_of(in, "armor"));
    global_email.clear();
    if (const formats::KvNode* b = formats::block_of(in, "global_email")) {
        for (const formats::KvNode& c : b->children) {
            std::vector<int>& flags = global_email[c.key];
            const char* p = c.value.c_str();
            char* end = nullptr;
            for (long f = std::strtol(p, &end, 10); end != p; f = std::strtol(p, &end, 10)) {
                flags.push_back(static_cast<int>(f));
                p = end;
            }
        }
    }
    effects_.clear();
    if (const formats::KvNode* b = formats::block_of(in, "effects")) {
        for (const formats::KvNode& c : b->children) {
            effects_.push_back(c.value);
        }
    }
    const auto saved = values_;
    const auto saved_extra = extra_stats_;
    apply_effects();
    values_ = saved;
    extra_stats_ = saved_extra;
    discipline_time.clear();
    if (const formats::KvNode* b = formats::block_of(in, "discipline_time")) {
        for (const formats::KvNode& c : b->children) {
            DisciplineTime t;
            std::sscanf(c.value.c_str(), "%lf %lf %d", &t.remaining, &t.duration, &t.order);
            discipline_time[c.key] = t;
        }
    }
}

int Character::award_experience(int hundredths) {
    experience_hundredths += hundredths;
    const int points = experience_hundredths / 100;
    if (points <= 0) {
        return 0;
    }
    experience_hundredths -= points * 100;
    add("Experience", points);
    return points;
}

std::optional<int> Rules::value_of_name(const formats::StatDef& s, std::string_view name) const {
    if (const auto it = name_tables.find(s.name_mapping); !s.name_mapping.empty() && it != name_tables.end()) {
        for (std::size_t i = 0; i < it->second.size(); ++i) {
            if (iequals(it->second[i], name)) {
                return static_cast<int>(i);
            }
        }
    }
    // Excluded_Equipment names one of items.txt's ExcludedEquip tables
    // (its NameFunc, ExcludedEquipFunc), Starting_Equipment a kit there.
    if (iequals(s.internal_name, "Excluded_Equipment")) {
        for (std::size_t i = 0; i < items.excluded_equipment.size(); ++i) {
            if (iequals(items.excluded_equipment[i].internal_name, name)) {
                return static_cast<int>(i);
            }
        }
        return std::nullopt;
    }
    if (s.internal_name.find("Equipment") != std::string::npos) {
        for (std::size_t i = 0; i < items.starting_equipment.size(); ++i) {
            if (iequals(items.starting_equipment[i].internal_name, name)) {
                return static_cast<int>(i);
            }
        }
    }
    return std::nullopt;
}

const formats::TraitEffectGroup* Rules::trait_effect(std::string_view internal_name) const {
    for (const auto& g : trait_effects) {
        if (iequals(g.internal_name, internal_name)) {
            return &g;
        }
    }
    return nullptr;
}

// --- Character --------------------------------------------------------------

Character::Character(const Rules& rules) : rules_(&rules), layout_(rules.stat_layout()) {
    // Each name at its first stat's default. A name the layout lacks (a
    // stat renamed since it was laid out): laid out again.
    for (bool again = false;; again = true) {
        values_.assign(layout_->names.size(), Value{});
        std::vector<bool> set(values_.size());
        bool known = true;
        for (const auto& category : rules.stats) {
            for (const auto& s : category.stats) {
                const auto it = layout_->slots.find(s.internal_name);
                if (it == layout_->slots.end()) {
                    known = false;
                } else if (!set[it->second]) {
                    set[it->second] = true;
                    values_[it->second] = {s.default_value, s.default_value};
                }
            }
        }
        if (known || again) {
            break;
        }
        layout_ = rules.stat_layout(true);
    }
}

Character::Value* Character::find_stat(std::string_view internal_name) {
    return const_cast<Value*>(std::as_const(*this).find_stat(internal_name));
}

const Character::Value* Character::find_stat(std::string_view internal_name) const {
    if (const auto it = layout_->slots.find(internal_name); it != layout_->slots.end()) {
        return &values_[it->second];
    }
    if (extra_stats_.empty()) {
        return nullptr;
    }
    const auto it = extra_stats_.find(internal_name);
    return it == extra_stats_.end() ? nullptr : &it->second;
}

Character::Value& Character::stat_entry(std::string_view internal_name) {
    if (Value* v = find_stat(internal_name)) {
        return *v;
    }
    return extra_stats_[std::string(internal_name)];
}

void Character::take_flags(const formats::CharTemplate& t) {
    // None named is 0, as all of the template's flags (its constructor,
    // vampire.dll 0x101d3895; read at 0x101d4716): the Unofficial Patch's
    // CDC, without a parent, whose crossbow target in the Fu lab burnt to
    // ash like a kindred. (A template not found leaves the character as is.)
    if (const std::string_view k = formats::vdata_field(t.general, "Kindred"); !k.empty()) {
        kindred = parse_int(k).value_or(1) != 0;
    } else if (!t.template_name.empty()) {
        kindred = false;
    }
    {
        const auto flag = [&](std::string_view key) {
            return parse_int(formats::vdata_field(t.general, key)).value_or(0) != 0;
        };
        burning_death = flag("Has_Burning_Death") || (kindred && !flag("Disallow_Kindred_Death"));
        supernatural = flag("Supernatural");
        boss = flag("Boss");
        firearms_to_bashing = !flag("Disallow_FirearmsToBashing");
        knockbacks = !flag("Disallow_Knockbacks");
        knockback_ranged_player = flag("KnockbackRangedPlayer");
    }
    static constexpr std::array<std::string_view, 4> kFilters{"DamageFilterBashing", "DamageFilterLethal",
                                                              "DamageFilterAggravated", "DamageFilterFlame"};
    for (std::size_t i = 0; i < kFilters.size(); ++i) {
        if (const std::string_view f = formats::vdata_field(t.general, kFilters[i]); !f.empty()) {
            damage_filter[i] = static_cast<float>(std::atof(std::string(f).c_str()));
        }
    }
}

void Character::take_clan_flags() {
    const auto t = formats::resolve_char_template(rules_->templates, clan_template());
    if (!t.template_name.empty()) {
        take_flags(t);
    }
}

Character Character::from_template(const Rules& rules, std::string_view template_name, int gender) {
    Character c(rules);
    const auto t = formats::resolve_char_template(rules.templates, template_name);
    if (t.template_name.empty()) {
        throw std::invalid_argument("no character template named " + std::string(template_name));
    }
    for (const auto& category : rules.stats) {
        if (iequals(category.key, "Disciplines")) {
            for (const auto& s : category.stats) {
                c.stat_entry(s.internal_name) = {-1, -1};
            }
        }
    }
    std::vector<std::tuple<std::string, int, int>> changed;
    for (const auto* fields : {&t.attributes, &t.abilities, &t.disciplines}) {
        for (const auto& [key, value] : *fields) {
            const formats::StatDef* s = rules.stat(key);
            if (!s) {
                continue; // CharGen_AutoLevel_Template and other non-stats.
            }
            if (const auto v = parse_int(value) ? parse_int(value) : rules.value_of_name(*s, value)) {
                Value& entry = c.stat_entry(s->internal_name);
                if (!s->actions.empty() && entry.current != *v) {
                    changed.emplace_back(s->internal_name, entry.current, *v);
                }
                entry = {*v, *v};
            }
        }
    }
    const auto own = rules.clan_of_template(template_name);
    if (const auto clan = own ? own : rules.clan_number(formats::vdata_field(t.general, "Clan"))) {
        c.set("Clan", *clan);
    }
    // The template's own ClanEffect (0x101d4566: "Clan (Nosferatu)":
    // Appearance capped, more blood from rats; "Clan (Ventrue)": none from
    // rats; the Tremere's physical caps, the Malkavian's Inspection), its
    // clan whatever it is: the shipped NPCs have none, the Blood Guardians
    // of Bloodlines Prelude I the shield's look.
    if (const std::string group(formats::vdata_field(t.general, "ClanEffect")); rules.trait_effect(group)) {
        c.add_effect(group);
    }
    c.set("Gender", gender);
    // What the template's values put in force by their stats' actions (a
    // mod's: Bloodlines Prelude II's Presence), once all of them, the clan
    // and the gender are in.
    for (const auto& [name, was, now] : changed) {
        c.stat_actions(name, was, now);
    }
    c.take_flags(t);
    const int kit = c.current("Starting_Equipment");
    if (kit >= 0 && kit < static_cast<int>(rules.items.starting_equipment.size())) {
        const auto& equipment = rules.items.starting_equipment[static_cast<std::size_t>(kit)];
        c.money = equipment.money;
        for (const std::string& item : equipment.items) {
            c.add_item(item);
        }
        // The kit's armour is worn (the original's m_hActiveIArmor names its
        // light clothing from the start).
        for (const std::string& item : equipment.items) {
            if (c.armor_.empty()) {
                c.wear(item);
            }
        }
    }
    return c;
}

std::optional<Character::Value> Character::stat(std::string_view internal_name) const {
    const Value* v = find_stat(internal_name);
    return v ? std::optional<Value>(*v) : std::nullopt;
}

int Character::current(std::string_view internal_name) const {
    const Value* v = find_stat(internal_name);
    if (!v) {
        return 0;
    }
    for (const auto& [place, least] : layout_->floors) {
        if (v == &values_[place]) {
            return std::max(v->current, values_[least].current);
        }
    }
    return v->current;
}

int Character::own(std::string_view internal_name) const {
    const Value* v = find_stat(internal_name);
    return v ? v->current : 0;
}

int Character::health() const {
    return layout_->health != Rules::StatLayout::kNone ? values_[layout_->health].current : current("Health");
}

int Character::max_health() const {
    return layout_->max_health != Rules::StatLayout::kNone ? values_[layout_->max_health].current
                                                            : current("Max_Health");
}

bool Character::any_active_discipline() const {
    return std::any_of(layout_->active_disciplines.begin(), layout_->active_disciplines.end(),
                       [&](std::uint32_t place) { return values_[place].current > 0; });
}

namespace {

// `stat` lowered to `value`: its Dec actions' functions whose Value that
// meets, noted once each until taken.
void note_lowered(Character& c, std::string_view stat, int value) {
    const formats::StatDef* def = c.rules().stat(stat);
    if (!def) {
        return;
    }
    for (const auto& a : def->actions) {
        if (formats::iequals(a.triggers, "Dec") && !a.function.empty() && action_value_holds(a.value, value) &&
            std::find(c.stat_functions.begin(), c.stat_functions.end(), a.function) == c.stat_functions.end()) {
            c.stat_functions.push_back(a.function);
        }
    }
}

} // namespace

// The update the original's stat system calls with a stat's old and new
// value (vampire.dll 0x1022ec20). From the last action back, a group whose
// Value held and no longer does comes off (0x1022f140; not an "Enter"
// action's, its bit 0x10); from the first on, one whose Value newly holds
// goes on (0x1022ee50), if its Triggers let it (Inc: not as the stat falls;
// Dec: not as it rises; Set: not at 0; Exit: never) and its Predependency
// holds. Vanilla has such actions on active disciplines only, which
// sim::activate and end_discipline see to; Bloodlines Prelude II puts them
// on the Presence discipline itself (its social feats) and on Level.
void Character::stat_actions(std::string_view internal_name, int was, int now) {
    const formats::StatDef* def = rules_->stat(internal_name);
    if (was == now || !def || def->actions.empty()) {
        return;
    }
    if (const auto slot = layout_->slots.find(internal_name);
        slot != layout_->slots.end() &&
        std::find(layout_->active_disciplines.begin(), layout_->active_disciplines.end(), slot->second) !=
            layout_->active_disciplines.end()) {
        return;
    }
    const auto has = [](const formats::StatAction& a, std::string_view trigger) {
        const auto at = std::search(a.triggers.begin(), a.triggers.end(), trigger.begin(), trigger.end(),
                                    [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) ==
                                                                std::tolower(static_cast<unsigned char>(y)); });
        return at != a.triggers.end();
    };
    for (auto a = def->actions.rbegin(); a != def->actions.rend(); ++a) {
        if (!a->effect.empty() && action_value_holds(a->value, was) && !action_value_holds(a->value, now) &&
            !has(*a, "Enter")) {
            remove_effect(a->effect);
        }
    }
    for (const formats::StatAction& a : def->actions) {
        if (a.effect.empty() || action_value_holds(a.value, was) || !action_value_holds(a.value, now)) {
            continue;
        }
        if ((has(a, "Dec") && was < now) || (has(a, "Inc") && was > now) || (has(a, "Set") && now == 0) ||
            has(a, "Exit") || !action_predependencies_hold(*this, a)) {
            continue;
        }
        add_effect(a.effect);
    }
}

void Character::set(std::string_view internal_name, int value) {
    const formats::StatDef* const s = rules_->stat(internal_name);
    if (s && s->max > s->min) {
        value = std::clamp(value, s->min, s->max);
    }
    const Value* had = find_stat(internal_name);
    const bool lowered = had && value < had->current;
    const std::optional<int> was = had ? std::optional<int>(had->current) : std::nullopt;
    stat_entry(internal_name) = {value, value};
    if (lowered) {
        note_lowered(*this, internal_name, value);
    }
    if (was && s && !s->actions.empty()) {
        stat_actions(internal_name, *was, value);
    }
}

int Character::add(std::string_view internal_name, int amount) {
    Value* const it = find_stat(internal_name);
    if (!it) {
        return 0;
    }
    int lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
    if (const formats::StatDef* s = rules_->stat(internal_name); s && s->max > s->min) {
        lo = s->min;
        hi = s->max;
    } else if (s && !s->max_stat.empty()) {
        // Up to another stat ("Health" up to "Max_Health").
        lo = s->min;
        hi = current(s->max_stat);
    }
    // (BloodPool too: up to its own Max, 15, as vampire.dll's IncBase and
    // IncBloodPool have it; BloodPool_Max, 10, is the blood a character
    // starts with, which nothing caps by.)
    const int was = it->current;
    it->current = std::clamp(it->current + amount, lo, hi);
    it->base = std::clamp(it->base + amount, lo, hi);
    if (it->current < was) {
        note_lowered(*this, internal_name, it->current);
    }
    const int now = it->current;
    stat_actions(internal_name, was, now);
    return now;
}

namespace {

// A trait effect's modifier on a value: "+1", "-2", "Min 5", "Max 4",
// "Value 3", "*2", "/2".
int modified(int value, std::string_view modifier) {
    std::string m(modifier);
    const auto word = [&](std::string_view w) {
        return m.size() > w.size() && formats::iequals(std::string_view(m).substr(0, w.size()), w);
    };
    const auto number = [&](std::size_t from) { return static_cast<int>(std::strtol(m.c_str() + from, nullptr, 10)); };
    if (word("Min")) {
        return std::max(value, number(3));
    }
    if (word("Max")) {
        return std::min(value, number(3));
    }
    if (word("Value")) {
        return number(5);
    }
    if (!m.empty() && m[0] == '*') {
        return value * number(1);
    }
    if (!m.empty() && m[0] == '/') {
        const int d = number(1);
        return d != 0 ? value / d : value;
    }
    return value + number(0); // "+1", "-2".
}

// The name a "Value" modifier gives in place of a number ("Value
// Clawed_Form": one of the stat's names); empty for a number.
std::string_view value_name(std::string_view modifier) {
    if (modifier.size() < 7 || !formats::iequals(modifier.substr(0, 5), "Value")) {
        return {};
    }
    std::string_view rest = modifier.substr(5);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) {
        rest.remove_prefix(1);
    }
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t')) {
        rest.remove_suffix(1);
    }
    const bool number =
        !rest.empty() && (std::isdigit(static_cast<unsigned char>(rest.front())) || rest.front() == '-' || rest.front() == '+');
    return number ? std::string_view() : rest;
}

} // namespace

bool Character::wear(std::string_view item) {
    const auto def = rules_->item_defs.find(item);
    const auto had = items.find(std::string(item));
    if (def == rules_->item_defs.end() || def->second.armor_index < 0 || had == items.end() || had->second <= 0) {
        return false;
    }
    if (iequals(armor_, item)) {
        return true;
    }
    if (const auto old = rules_->item_defs.find(armor_); old != rules_->item_defs.end() && !old->second.wield_effect.empty()) {
        remove_effect(old->second.wield_effect);
    }
    armor_ = def->first;
    if (!def->second.wield_effect.empty()) {
        add_effect(def->second.wield_effect);
    }
    return true;
}

bool Character::can_wield(std::string_view item) const {
    const auto def = rules_->item_defs.find(std::string(item));
    if (def == rules_->item_defs.end()) {
        return false;
    }
    const int table = current("Excluded_Equipment");
    const auto& tables = rules_->items.excluded_equipment;
    if (table < 0 || table >= static_cast<int>(tables.size())) {
        return true;
    }
    return tables[static_cast<std::size_t>(table)].allows(def->second.equip_mask);
}

std::string Character::next_best_weapon() const {
    std::string best;
    int weight = -1;
    for (const auto& [name, count] : items) {
        const auto def = rules_->item_defs.find(name);
        if (count <= 0 || def == rules_->item_defs.end() || def->second.activations.empty() || !can_wield(name) ||
            def->second.weight <= weight) {
            continue;
        }
        best = name;
        weight = def->second.weight;
    }
    return best;
}

int Character::armor_index() const {
    const auto def = rules_->item_defs.find(armor_);
    return def != rules_->item_defs.end() ? std::max(def->second.armor_index, 0) : 0;
}

void Character::add_effect(std::string_view group) {
    effects_.emplace_back(group);
    if (const formats::TraitEffectGroup* g = rules_->trait_effect(group)) {
        for (const auto& e : g->effects) {
            if (rules_->item_names.contains(e.trait)) {
                items[e.trait] += static_cast<int>(std::strtol(e.modifier.c_str(), nullptr, 10));
                if (items[e.trait] <= 0) {
                    items.erase(e.trait);
                }
            }
        }
    }
    apply_effects();
}

void Character::remove_effect(std::string_view group) {
    const auto it = std::find_if(effects_.begin(), effects_.end(), [&](const std::string& e) { return iequals(e, group); });
    if (it == effects_.end()) {
        return;
    }
    effects_.erase(it);
    if (const formats::TraitEffectGroup* g = rules_->trait_effect(group)) {
        for (const auto& e : g->effects) {
            if (rules_->item_names.contains(e.trait)) {
                items[e.trait] -= static_cast<int>(std::strtol(e.modifier.c_str(), nullptr, 10));
                if (items[e.trait] <= 0) {
                    items.erase(e.trait);
                }
            }
        }
    }
    apply_effects();
}

int Character::fx(std::string_view name) const {
    const auto it = fx_.find(name);
    return it == fx_.end() ? 0 : it->second;
}

int Character::damage_mod(std::string_view trait) const {
    return effect_value("Damage", trait, 0);
}

int Character::effect_percent(std::string_view kind, std::string_view trait) const {
    return effect_value(kind, trait, 100);
}

int Character::effect_value(std::string_view kind, std::string_view trait, int start) const {
    // Each effect in force, in the order they came, whose modifier is the
    // kind and whose trait is `trait`, replaces the value with its number,
    // with or without a "%" (Effect_ModInfo 0x101f9ff0 through 0x101f6e70).
    int value = start;
    for (const std::string& name : effects_) {
        const formats::TraitEffectGroup* g = rules_->trait_effect(name);
        if (!g) {
            continue;
        }
        for (const auto& e : g->effects) {
            const std::string_view m = e.modifier;
            if (!iequals(e.trait, trait) || m.size() <= kind.size() + 1 || !iequals(m.substr(0, kind.size()), kind) ||
                (m[kind.size()] != ' ' && m[kind.size()] != '\t')) {
                continue;
            }
            value = static_cast<int>(std::strtol(e.modifier.c_str() + kind.size(), nullptr, 10));
        }
    }
    return value;
}

void Character::set_history(int index) {
    const auto effect = [&](int i) -> const std::string* {
        const auto& all = rules_->histories;
        return i >= 0 && i < static_cast<int>(all.size()) && !all[static_cast<std::size_t>(i)].effect.empty()
                   ? &all[static_cast<std::size_t>(i)].effect
                   : nullptr;
    };
    if (const std::string* old = effect(history_)) {
        remove_effect(*old);
    }
    history_ = index >= 0 && index < static_cast<int>(rules_->histories.size()) ? index : -1;
    if (const std::string* now = effect(history_)) {
        add_effect(*now);
    }
}

bool Character::history_allowed(int index) const {
    if (index < 0 || index >= static_cast<int>(rules_->histories.size())) {
        return false;
    }
    const formats::HistoryDef& h = rules_->histories[static_cast<std::size_t>(index)];
    if (iequals(h.genders_disallowed, male() ? "Male" : "Female")) {
        return false;
    }
    // "ALL()", or "Kindred(Brujah, Gangrel)": those clans; "Kindred()": none.
    const std::string_view scope = h.critter_scope;
    const auto open = scope.find('('), close = scope.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
        return false;
    }
    if (iequals(scope.substr(0, 3), "ALL")) {
        return true;
    }
    if (!kindred || !iequals(scope.substr(0, 7), "Kindred")) {
        return false;
    }
    const std::string_view clan = rules_->clan_name(current("Clan"));
    std::string_view list = scope.substr(open + 1, close - open - 1);
    while (!list.empty()) {
        const auto comma = std::min(list.find(','), list.size());
        std::string_view one = list.substr(0, comma);
        while (!one.empty() && one.front() == ' ') {
            one.remove_prefix(1);
        }
        while (!one.empty() && one.back() == ' ') {
            one.remove_suffix(1);
        }
        if (!clan.empty() && iequals(one, clan)) {
            return true;
        }
        list.remove_prefix(std::min(comma + 1, list.size()));
    }
    return false;
}

void Character::change_clan(std::string_view template_name) {
    const int gender = current("Gender");
    const Character next = from_template(*rules_, template_name, gender);
    // The same clan: nothing (0x10206ad1).
    if (next.current("Clan") == current("Clan")) {
        return;
    }
    set_history(-1);
    const auto clan_group = [&](int clan) { return rules_->clan_effect(clan); };
    remove_effect(clan_group(current("Clan")));
    for (const auto& category : rules_->stats) {
        const bool disciplines = iequals(category.key, "Disciplines");
        if (!disciplines && !iequals(category.key, "Attributes") && !iequals(category.key, "Abilities")) {
            continue;
        }
        for (const auto& s : category.stats) {
            const auto to = next.stat(s.internal_name);
            if (!to || iequals(s.internal_name, "Clan") || iequals(s.internal_name, "Gender")) {
                continue;
            }
            // The template's value, whatever the stat was (a discipline the
            // clan has not is -1); what is in force over it stays over it.
            Value& v = stat_entry(s.internal_name);
            const int was = v.current;
            v = {to->base, to->base + (v.current - v.base)};
            stat_actions(s.internal_name, was, v.current);
        }
    }
    set("Clan", next.current("Clan"));
    if (const std::string group = clan_group(next.current("Clan")); rules_->trait_effect(group)) {
        add_effect(group);
    }
    take_flags(formats::resolve_char_template(rules_->templates, template_name));
    // The first power it has is the one shown.
    selected_discipline.clear();
    selected_level = 0;
}

void Character::sync_equip_effects() {
    // Wanted: each carried item's group, once for each one carried.
    std::map<std::string, int, ILess> wanted;
    for (const auto& [item, count] : items) {
        const auto def = rules_->item_defs.find(item);
        if (count > 0 && def != rules_->item_defs.end() && !def->second.equip_effect.empty()) {
            wanted[def->second.equip_effect] += count;
        }
    }
    // In force: the equip groups among the effects (no other source names
    // an "Item (Occult ...)" group).
    std::map<std::string, int, ILess> held;
    for (const std::string& e : effects_) {
        if (rules_->equip_effects.contains(e)) {
            ++held[e];
        }
    }
    for (const auto& [group, count] : held) {
        const auto w = wanted.find(group);
        for (int k = w == wanted.end() ? 0 : w->second; k < count; ++k) {
            remove_effect(group);
        }
    }
    for (const auto& [group, count] : wanted) {
        const auto h = held.find(group);
        for (int k = h == held.end() ? 0 : h->second; k < count; ++k) {
            add_effect(group);
        }
    }
}

void Character::apply_effects() {
    // Every stat an effect touched goes back to its base, then each effect
    // in force, in the order they came, modifies its traits.
    for (const std::string& s : effect_stats_) {
        if (Value* const v = find_stat(s)) {
            v->current = v->base;
        }
    }
    effect_stats_.clear();
    feat_mods_.clear();
    fx_.clear();
    for (const std::string& name : effects_) {
        const formats::TraitEffectGroup* g = rules_->trait_effect(name);
        if (!g) {
            continue;
        }
        for (const auto& e : g->effects) {
            if (e.modifier.empty() || rules_->item_names.contains(e.trait)) {
                continue; // Cost changes; items are given and taken.
            }
            if (Value* const it = find_stat(e.trait)) {
                int v = modified(it->current, e.modifier);
                const formats::StatDef* d = rules_->stat(e.trait);
                // A value by name: Excluded_Equipment's "Value Clawed_Form",
                // the table only the claws pass (Protean 2, a frenzy).
                if (const std::string_view named = value_name(e.modifier); d && !named.empty()) {
                    v = rules_->value_of_name(*d, named).value_or(it->current);
                }
                if (d && d->max > d->min) {
                    v = std::clamp(v, d->min, d->max);
                }
                it->current = v;
                effect_stats_.insert(e.trait);
            } else if (std::any_of(rules_->feats.begin(), rules_->feats.end(),
                                   [&](const formats::FeatDef& f) { return iequals(f.internal_name, e.trait); })) {
                feat_mods_[e.trait] = modified(feat_mods_[e.trait], e.modifier);
            } else {
                fx_[e.trait] = modified(fx_[e.trait], e.modifier);
            }
        }
    }
}

std::optional<int> Character::feat_or_stat(std::string_view name, bool stealth_volumes) const {
    for (const auto& feat : rules_->feats) {
        if (iequals(feat.internal_name, name)) {
            int sum = 0;
            if (const auto mod = feat_mods_.find(name); mod != feat_mods_.end()) {
                sum += mod->second; // Effects in force.
            }
            for (const std::string& base : feat.bases) {
                // A stat, or a stat divided ("Armor_Rating / 2": the soak
                // feats against falls).
                const auto slash = base.find('/');
                const std::string stat = base.substr(0, base.find_last_not_of(' ', slash - 1) + 1);
                const int divisor = slash == std::string::npos ? 1 : std::atoi(base.c_str() + slash + 1);
                // An attribute at nothing or less counts as 1 (Feats::FeatValue:
                // a base stat of the first ten, the Attributes category, whose
                // value is not above 0; vampire.dll 0x101e5601, client.dll
                // 0x1014b4f5). A mod's blank template shows its feats at 1 so.
                int value = current(stat);
                if (value <= 0 && rules_->among_first_stats(stat, 10)) {
                    value = 1;
                }
                sum += std::max(0, value) / std::max(divisor, 1);
            }
            // Presence about it, on the three feats blows and shots are
            // made with; and no feat is less than nothing (the original
            // holds each within 0 and its most, 0x101e5a08).
            if (iequals(name, "Close_Combat_Brawl") || iequals(name, "Close_Combat_Melee") ||
                iequals(name, "Ranged_Combat")) {
                sum += presence_benefit - presence_penalty;
            }
            // The stealth volumes' bonus, on Sneaking alone (feat 1: 0x101e5892).
            if (stealth_volumes && iequals(name, "Sneaking")) {
                sum += std::clamp(stealth_bonus, -10, 10);
            }
            return std::max(sum, 0);
        }
    }
    const auto v = stat(name);
    return v ? std::optional<int>(v->current) : std::nullopt;
}

std::optional<int> Character::trait(std::string_view name) const {
    return feat_or_stat(name, true);
}

namespace {

// A feat's base, "Armor_Rating / 2": the stat and what it is divided by.
std::pair<std::string, int> base_of(const std::string& base) {
    const auto slash = base.find('/');
    return {base.substr(0, base.find_last_not_of(' ', slash - 1) + 1),
            slash == std::string::npos ? 1 : std::max(std::atoi(base.c_str() + slash + 1), 1)};
}

} // namespace

std::optional<int> Character::feat_base(std::string_view name) const {
    for (const auto& feat : rules_->feats) {
        if (!iequals(feat.internal_name, name)) {
            continue;
        }
        int sum = 0;
        for (const std::string& base : feat.bases) {
            const auto [stat_name, divisor] = base_of(base);
            const auto v = stat(stat_name);
            int value = v ? v->base : 0;
            // The attribute at nothing counts as 1 here too (0x1014b33d).
            if (value <= 0 && rules_->among_first_stats(stat_name, 10)) {
                value = 1;
            }
            sum += value / divisor;
        }
        return feat.max_value > 0 ? std::min(sum, feat.max_value) : sum;
    }
    return std::nullopt;
}

int Character::feat_second(std::string_view name) const {
    int sum = 0;
    for (const auto& feat : rules_->feats) {
        if (iequals(feat.internal_name, name)) {
            for (const std::string& base : feat.second) {
                const auto [stat_name, divisor] = base_of(base);
                sum += current(stat_name) / divisor;
            }
        }
    }
    return sum;
}

std::optional<int> Character::shown_trait(std::string_view name) const {
    return feat_or_stat(name, false);
}

std::optional<int> Character::field(std::string_view name) const {
    if (iequals(name, "vhistory")) {
        return history_;
    }
    if (name == "health") {
        // The entity's hit points (m_iHealth, "health" in its datadesc): what
        // is left. The damage taken, the stat, is "vhealth".
        return std::max(0, max_health() - health());
    }
    const bool base = name.size() > 5 && iequals(name.substr(0, 5), "base_");
    if (base) {
        name.remove_prefix(5);
    }
    for (const auto& [alias, stat_name] : kFieldAliases) {
        if (iequals(name, alias)) {
            name = stat_name;
        }
    }
    const auto v = stat(name);
    if (!v) {
        return std::nullopt;
    }
    return base ? v->base : v->current;
}

bool Character::set_field(std::string_view name, int value) {
    if (iequals(name, "vhistory")) {
        set_history(value);
        return true;
    }
    const bool base = name.size() > 5 && iequals(name.substr(0, 5), "base_");
    if (base) {
        name.remove_prefix(5);
    }
    for (const auto& [alias, stat_name] : kFieldAliases) {
        if (iequals(name, alias)) {
            name = stat_name;
        }
    }
    Value* const v = find_stat(name);
    if (!v) {
        return false;
    }
    (base ? v->base : v->current) = value;
    return true;
}

} // namespace openbl::sim
