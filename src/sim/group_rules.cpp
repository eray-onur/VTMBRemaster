#include "openbl/sim/group_rules.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace openbl::sim {

namespace {

constexpr std::string_view kPath = "openbl/rules.txt";

char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// '*' stands for any text, none too; case does not matter.
bool like(std::string_view text, std::string_view pattern) {
    std::size_t t = 0, p = 0, star = std::string_view::npos, from = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            from = t;
        } else if (p < pattern.size() && low(pattern[p]) == low(text[t])) {
            ++p;
            ++t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++from;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

bool any_like(const std::vector<std::string>& patterns, std::string_view text) {
    return patterns.empty() || std::any_of(patterns.begin(), patterns.end(), [&](const std::string& p) { return like(text, p); });
}

bool is_number(const std::string& s) {
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return !s.empty() && *end == '\0' && std::isfinite(v);
}

// 0 to 99, the same for one NPC and rule however often it is asked.
int luck(const GroupRule& rule, const GroupRules::Npc& npc) {
    std::uint32_t h = 2166136261u; // FNV-1a.
    const auto take = [&](std::string_view s) {
        for (const char c : s) {
            h = (h ^ static_cast<unsigned char>(low(c))) * 16777619u;
        }
        h = (h ^ 0xffu) * 16777619u;
    };
    take(rule.mod_id);
    take(rule.name);
    take(npc.map);
    take(std::to_string(npc.place));
    h ^= h >> 15; // Neighbours in the map differ in the low bits alone.
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return static_cast<int>(h % 100u);
}

} // namespace

GroupRules::GroupRules(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems) : settings_(files) {
    for (std::size_t mod = 0; mod < files.mods().size(); ++mod) {
        const auto data = files.read_own(mod, kPath);
        if (!data) {
            continue;
        }
        const std::string& id = files.mods()[mod].id;
        const auto wrong = [&](std::size_t line, std::string message) {
            if (problems) {
                problems->push_back({mod, std::string(kPath), line, std::move(message)});
            }
        };
        const auto doc =
            formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
        for (const auto& d : doc.diagnostics) {
            wrong(d.line, d.message);
        }
        const auto root = std::find_if(doc.roots.begin(), doc.roots.end(), [](const formats::KvNode& n) {
            return n.is_block && formats::iequals(n.key, "Rules");
        });
        if (root == doc.roots.end()) {
            wrong(0, "no \"Rules\" block");
            continue;
        }
        for (const formats::KvNode& n : root->children) {
            if (!n.is_block) {
                wrong(n.line, "\"" + n.key + "\" is no rule: it needs a block");
                continue;
            }
            GroupRule r;
            r.mod = mod;
            r.mod_id = id;
            r.name = n.key;
            r.line = n.line;
            bool good = true;
            const auto bad = [&](std::size_t line, const std::string& message) {
                wrong(line, r.name + ": " + message);
                good = false;
            };
            // An amount: a number, or a setting there is.
            const auto amount = [&](const formats::KvNode& v) {
                if (v.is_block || (v.value.starts_with('$') ? !settings_.find(id, v.value.substr(1)) : !is_number(v.value))) {
                    bad(v.line, "\"" + v.value + "\" is neither a number nor \"$\" and one of the mod's settings");
                }
                return v.value;
            };
            bool who = false;
            for (const formats::KvNode& c : n.children) {
                const auto is = [&](std::string_view key) { return formats::iequals(c.key, key); };
                const auto changes = [&](GroupRule::Change::Kind kind) {
                    for (const formats::KvNode& v : c.children) {
                        r.changes.push_back({kind, v.key, amount(v)});
                    }
                };
                if (is("who") && c.is_block) {
                    who = true;
                    for (const formats::KvNode& w : c.children) {
                        const auto by = [&](std::string_view key) { return formats::iequals(w.key, key); };
                        if (by("has") && w.is_block) {
                            for (const formats::KvNode& v : w.children) {
                                r.has.emplace_back(v.key, amount(v));
                            }
                        } else if (w.is_block) {
                            bad(w.line, "\"" + w.key + "\" says nothing about who");
                        } else if (by("template")) {
                            r.templates.push_back(w.value);
                        } else if (by("clan")) {
                            r.clans.push_back(w.value);
                        } else if (by("class")) {
                            r.classes.push_back(w.value);
                        } else if (by("map")) {
                            r.maps.push_back(w.value);
                        } else if (by("name")) {
                            r.names.push_back(w.value);
                        } else if (by("kindred") || by("supernatural") || by("boss")) {
                            r.flags.emplace_back(w.key, std::atoi(w.value.c_str()) != 0);
                        } else {
                            bad(w.line, "\"" + w.key + "\" says nothing about who");
                        }
                    }
                } else if (is("set") && c.is_block) {
                    changes(GroupRule::Change::Kind::Set);
                } else if (is("add") && c.is_block) {
                    changes(GroupRule::Change::Kind::Add);
                } else if (is("at_least") && c.is_block) {
                    changes(GroupRule::Change::Kind::AtLeast);
                } else if (is("at_most") && c.is_block) {
                    changes(GroupRule::Change::Kind::AtMost);
                } else if (is("weapon") && !c.is_block) {
                    r.weapon = c.value;
                } else if (is("second_weapon") && !c.is_block) {
                    r.second_weapon = c.value;
                } else if (is("chance") && !c.is_block) {
                    r.chance = amount(c);
                } else if (is("if") && !c.is_block) {
                    r.only_if = c.value;
                    if (!settings_.find(id, std::string_view(c.value).substr(c.value.starts_with('!') ? 1 : 0))) {
                        bad(c.line, "the mod has no setting \"" + c.value + "\"");
                    }
                } else {
                    bad(c.line, "\"" + c.key + "\" is not known");
                }
            }
            // One that forgot who would be about everyone in the game.
            if (!who || (r.templates.empty() && r.clans.empty() && r.classes.empty() && r.maps.empty() && r.names.empty() &&
                         r.flags.empty() && r.has.empty())) {
                bad(n.line, "it does not say who");
            }
            if (r.changes.empty() && r.weapon.empty() && r.second_weapon.empty()) {
                bad(n.line, "it gives nothing");
            }
            if (good) {
                rules_.push_back(std::move(r));
            }
        }
    }
}

double GroupRules::amount(const GroupRule& rule, const std::string& text) const {
    return text.starts_with('$') ? settings_.number(rule.mod_id, std::string_view(text).substr(1)).value_or(0)
                                 : std::strtod(text.c_str(), nullptr);
}

bool GroupRules::fits(const GroupRule& rule, const Rules& rules, const Npc& npc, const Character& plain, bool anywhere) const {
    if (!anywhere && !rule.only_if.empty()) {
        const bool off = rule.only_if.starts_with('!');
        if ((settings_.number(rule.mod_id, std::string_view(rule.only_if).substr(off ? 1 : 0)).value_or(0) != 0) == off) {
            return false;
        }
    }
    if (!any_like(rule.templates, npc.stat_template) ||
        (!anywhere && (!any_like(rule.classes, npc.classname) || !any_like(rule.names, npc.targetname) || !any_like(rule.maps, npc.map)))) {
        return false;
    }
    const formats::CharTemplate t = formats::resolve_char_template(rules.templates, npc.stat_template);
    const auto flag = [&](std::string_view key) {
        // Two with a boss's fight whose templates say they are none.
        return (formats::iequals(key, "Boss") &&
                (formats::iequals(npc.stat_template, "Bach") || formats::iequals(npc.stat_template, "AndreiBlood"))) ||
               std::atoi(std::string(formats::vdata_field(t.general, key)).c_str()) != 0;
    };
    if (!any_like(rule.clans, formats::vdata_field(t.general, "Clan"))) {
        return false;
    }
    // A boss only if it is named, or bosses are meant.
    bool boss_meant = std::any_of(rule.templates.begin(), rule.templates.end(),
                                  [](const std::string& s) { return s.find('*') == std::string::npos; });
    for (const auto& [key, wanted] : rule.flags) {
        if (flag(key) != wanted) {
            return false;
        }
        boss_meant = boss_meant || formats::iequals(key, "Boss");
    }
    if (!boss_meant && flag("Boss")) {
        return false;
    }
    for (const auto& [stat, least] : rule.has) {
        if (plain.current(stat) < amount(rule, least)) {
            return false;
        }
    }
    return anywhere || rule.chance.empty() || luck(rule, npc) < amount(rule, rule.chance);
}

std::map<std::string, int, ILess> GroupRules::stats(const Rules& rules, const Npc& npc, const Character& plain) const {
    std::map<std::string, int, ILess> out;
    for (const GroupRule& rule : rules_) {
        if (rule.changes.empty() || !fits(rule, rules, npc, plain)) {
            continue;
        }
        for (const GroupRule::Change& c : rule.changes) {
            const formats::StatDef* def = rules.stat(c.stat);
            if (!def) {
                continue; // The check says so.
            }
            const auto before = out.find(c.stat);
            // One without a discipline has it at -1.
            const int was = before != out.end() ? before->second : plain.current(c.stat);
            const int by = static_cast<int>(std::lround(amount(rule, c.amount)));
            using Kind = GroupRule::Change::Kind;
            int now = c.kind == Kind::Set       ? by
                      : c.kind == Kind::Add     ? std::max(was, 0) + by
                      : c.kind == Kind::AtLeast ? std::max(was, by)
                                                : std::min(was, by);
            if (now <= 0 && was < 0) {
                continue; // It stays without.
            }
            if (def->max > def->min) {
                now = std::clamp(now, def->min, def->max);
            }
            if (now != was) {
                out[c.stat] = now;
            }
        }
    }
    return out;
}

std::vector<std::string> GroupRules::about(const GroupRule& rule, const Rules& rules) const {
    std::vector<std::string> out;
    for (const formats::CharTemplate& t : rules.templates) {
        if (!t.template_name.empty() &&
            fits(rule, rules, {t.template_name, {}, {}, {}}, Character::from_template(rules, t.template_name, 1), true)) {
            out.push_back(t.template_name);
        }
    }
    return out;
}

GroupRules::Weapons GroupRules::weapons(const Rules& rules, const Npc& npc, const Character& plain) const {
    Weapons out;
    for (const GroupRule& rule : rules_) {
        if ((rule.weapon.empty() && rule.second_weapon.empty()) || !fits(rule, rules, npc, plain)) {
            continue;
        }
        if (!rule.weapon.empty() && rules.item_names.contains(rule.weapon)) {
            out.first = rule.weapon;
        }
        if (!rule.second_weapon.empty() && rules.item_names.contains(rule.second_weapon)) {
            out.second = rule.second_weapon;
        }
    }
    return out;
}

} // namespace openbl::sim
