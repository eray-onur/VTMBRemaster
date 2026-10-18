#include "openbl/sim/character.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <limits>
#include <stdexcept>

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
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
    });
}

std::string Character::power_name(std::string_view discipline, int level) const {
    static constexpr std::pair<std::string_view, std::string_view> targeting[] = {
        {"Animalism", "UI_Animalism_Targeting"},
        {"Dementation", "UI_Dem_Targeting"},
        {"Dominate", "UI_Dom_Targeting"},
        {"Thaumaturgy", "UI_Thaum_Targeting"},
    };
    for (const auto& [name, table] : targeting) {
        if (formats::iequals(name, discipline)) {
            if (const auto it = rules().name_tables.find(table);
                it != rules().name_tables.end() && level >= 1 && static_cast<std::size_t>(level) <= it->second.size()) {
                return it->second[static_cast<std::size_t>(level - 1)];
            }
        }
    }
    const formats::StatDef* stat = rules().stat(discipline);
    if (!stat) {
        return std::string(discipline);
    }
    if (level >= 1 && static_cast<std::size_t>(level) <= stat->level_help.size()) {
        std::string_view h = stat->level_help[static_cast<std::size_t>(level - 1)];
        if (const auto colon = h.find(':'); colon != std::string_view::npos) {
            h.remove_prefix(colon + 1);
        }
        while (!h.empty() && (h.front() == ' ' || h.front() == '\t')) {
            h.remove_prefix(1);
        }
        if (!h.empty()) {
            return std::string(h);
        }
    }
    return stat->name;
}

std::optional<DisciplinePower> Character::shown_discipline() const {
    for (const formats::StatCategory& category : rules().stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        for (const formats::StatDef& d : category.stats) {
            if (d.disabled || formats::iequals(d.internal_name, "Fortitude")) {
                continue;
            }
            if (const int level = current(d.internal_name); level >= 1) {
                return DisciplinePower{d.internal_name, level, power_name(d.internal_name, level)};
            }
        }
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

Rules Rules::load(const vfs::GameFileSystem& files) {
    auto text = [&](const std::string& path) {
        const auto data = files.read(path);
        return data ? std::string(reinterpret_cast<const char*>(data->data()), data->size()) : std::string();
    };
    auto doc = [&](const std::string& path) {
        return formats::parse_keyvalues(text(path), formats::KvOptions{.escaped_quotes = true});
    };
    Rules r;
    r.stats = formats::parse_stats(doc("vdata/system/stats.txt"));
    r.items = formats::parse_item_tables(doc("vdata/system/items.txt"));
    r.feats = formats::parse_feats(doc("vdata/system/feats.txt"));
    r.experience = formats::parse_experience_table(text("vdata/system/experience_table.txt"));
    r.vendors = formats::parse_vendors(doc("vdata/system/vendors.txt"));
    r.tables = formats::parse_rule_tables(doc("vdata/system/rules_tables.txt"));
    r.leveling = formats::parse_leveling_templates(doc("vdata/system/levelingtemplate_000.txt"));
    for (const std::string& path : files.list_files()) {
        if (path.starts_with("vdata/items/") && path.ends_with(".txt")) {
            r.item_names.insert(path.substr(12, path.size() - 16));
            r.item_defs.emplace(path.substr(12, path.size() - 16), formats::parse_item_def(doc(path)));
        }
        if (!path.starts_with("vdata/system/") || !path.ends_with(".txt")) {
            continue;
        }
        const std::string_view file = std::string_view(path).substr(13);
        if (file.starts_with("clandoc") || file.starts_with("npctemplate")) {
            auto t = formats::parse_char_templates(doc(path));
            r.templates.insert(r.templates.end(), t.begin(), t.end());
        } else if (file.starts_with("quests_")) {
            auto q = formats::parse_quests(doc(path));
            for (auto& quest : q) {
                quest.region = file.substr(7, file.size() - 7 - 4); // quests_<region>.txt
            }
            r.quests.insert(r.quests.end(), q.begin(), q.end());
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
    return r;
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

float Rules::table(std::string_view name, int index, float fallback) const {
    for (const auto& t : tables) {
        if (iequals(t.internal_name, name) && !t.values.empty()) {
            return t.values[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(t.values.size()) - 1))];
        }
    }
    return fallback;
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

void Character::save_state(formats::KvNode& out) const {
    formats::KvNode& stats = formats::add_block(out, "stats");
    for (const auto& [name, v] : stats_) {
        formats::add_value(stats, name, std::to_string(v.base) + " " + std::to_string(v.current));
    }
    formats::add_number(out, "money", money);
    formats::add_number(out, "experience_hundredths", experience_hundredths);
    formats::KvNode& q = formats::add_block(out, "quests");
    for (const auto& [title, state] : quests) {
        formats::add_number(q, title, state);
    }
    formats::KvNode& it = formats::add_block(out, "items");
    for (const auto& [item, count] : items) {
        formats::add_number(it, item, count);
    }
    formats::KvNode& am = formats::add_block(out, "ammo");
    for (const auto& [weapon, count] : ammo) {
        formats::add_number(am, weapon, count);
    }
    formats::KvNode& aw = formats::add_block(out, "awarded");
    for (const std::string& award : awarded) {
        formats::add_value(aw, "award", award);
    }
}

void Character::load_state(const formats::KvNode& in) {
    if (const formats::KvNode* stats = formats::block_of(in, "stats")) {
        for (const formats::KvNode& s : stats->children) {
            Value v;
            if (std::sscanf(s.value.c_str(), "%d %d", &v.base, &v.current) == 2) {
                stats_[s.key] = v;
            }
        }
    }
    money = static_cast<int>(formats::number_of(in, "money"));
    experience_hundredths = static_cast<int>(formats::number_of(in, "experience_hundredths"));
    auto counts = [&](std::string_view block, std::map<std::string, int, ILess>& out) {
        out.clear();
        if (const formats::KvNode* b = formats::block_of(in, block)) {
            for (const formats::KvNode& c : b->children) {
                out[c.key] = static_cast<int>(std::strtol(c.value.c_str(), nullptr, 10));
            }
        }
    };
    counts("quests", quests);
    counts("items", items);
    counts("ammo", ammo);
    awarded.clear();
    if (const formats::KvNode* b = formats::block_of(in, "awarded")) {
        for (const formats::KvNode& c : b->children) {
            awarded.insert(c.value);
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
    // Starting_Equipment and Excluded_Equipment name a kit in items.txt.
    if (s.internal_name.find("Equipment") != std::string::npos) {
        for (std::size_t i = 0; i < items.starting_equipment.size(); ++i) {
            if (iequals(items.starting_equipment[i].internal_name, name)) {
                return static_cast<int>(i);
            }
        }
    }
    return std::nullopt;
}

// --- Character --------------------------------------------------------------

Character::Character(const Rules& rules) : rules_(&rules) {
    for (const auto& category : rules.stats) {
        for (const auto& s : category.stats) {
            stats_.emplace(s.internal_name, Value{s.default_value, s.default_value});
        }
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
                c.stats_[s.internal_name] = {-1, -1};
            }
        }
    }
    for (const auto* fields : {&t.attributes, &t.abilities, &t.disciplines}) {
        for (const auto& [key, value] : *fields) {
            const formats::StatDef* s = rules.stat(key);
            if (!s) {
                continue; // CharGen_AutoLevel_Template and other non-stats.
            }
            if (const auto v = parse_int(value) ? parse_int(value) : rules.value_of_name(*s, value)) {
                c.stats_[s->internal_name] = {*v, *v};
            }
        }
    }
    if (const auto clan = clan_number(formats::vdata_field(t.general, "Clan"))) {
        c.set("Clan", *clan);
    }
    c.set("Gender", gender);
    const int kit = c.current("Starting_Equipment");
    if (kit >= 0 && kit < static_cast<int>(rules.items.starting_equipment.size())) {
        const auto& equipment = rules.items.starting_equipment[static_cast<std::size_t>(kit)];
        c.money = equipment.money;
        for (const std::string& item : equipment.items) {
            ++c.items[item];
        }
    }
    return c;
}

std::optional<Character::Value> Character::stat(std::string_view internal_name) const {
    const auto it = stats_.find(internal_name);
    return it == stats_.end() ? std::nullopt : std::optional<Value>(it->second);
}

int Character::current(std::string_view internal_name) const {
    const auto v = stat(internal_name);
    return v ? v->current : 0;
}

void Character::set(std::string_view internal_name, int value) {
    if (const formats::StatDef* s = rules_->stat(internal_name); s && s->max > s->min) {
        value = std::clamp(value, s->min, s->max);
    }
    stats_[std::string(internal_name)] = {value, value};
}

int Character::add(std::string_view internal_name, int amount) {
    const auto it = stats_.find(internal_name);
    if (it == stats_.end()) {
        return 0;
    }
    int lo = std::numeric_limits<int>::min(), hi = std::numeric_limits<int>::max();
    if (const formats::StatDef* s = rules_->stat(internal_name); s && s->max > s->min) {
        lo = s->min;
        hi = s->max;
    }
    if (iequals(internal_name, "BloodPool")) {
        hi = std::min(hi, current("BloodPool_Max"));
    }
    it->second.current = std::clamp(it->second.current + amount, lo, hi);
    it->second.base = std::clamp(it->second.base + amount, lo, hi);
    return it->second.current;
}

std::optional<int> Character::trait(std::string_view name) const {
    for (const auto& feat : rules_->feats) {
        if (iequals(feat.internal_name, name)) {
            int sum = 0;
            for (const std::string& base : feat.bases) {
                sum += std::max(0, current(base)); // Unknown bases ("Armor_Rating / 2") count nothing.
            }
            return sum;
        }
    }
    const auto v = stat(name);
    return v ? std::optional<int>(v->current) : std::nullopt;
}

std::optional<int> Character::field(std::string_view name) const {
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
    const bool base = name.size() > 5 && iequals(name.substr(0, 5), "base_");
    if (base) {
        name.remove_prefix(5);
    }
    for (const auto& [alias, stat_name] : kFieldAliases) {
        if (iequals(name, alias)) {
            name = stat_name;
        }
    }
    const auto it = stats_.find(name);
    if (it == stats_.end()) {
        return false;
    }
    (base ? it->second.base : it->second.current) = value;
    return true;
}

} // namespace openbl::sim
