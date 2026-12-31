#pragma once

// Rules for groups of NPCs (docs/MODS.md#group-rules): a mod for OpenBL says
// in its openbl/rules.txt what everyone who fits is given, whichever mod
// brought them. OpenBL's own; without such a mod there are none.

#include "openbl/sim/character.hpp"
#include "openbl/vfs/mod_settings.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {

struct GroupRule {
    // A number, or "$name": the mod's setting of that name.
    using Amount = std::string;
    struct Change {
        enum class Kind { Set, Add, AtLeast, AtMost } kind;
        std::string stat;
        Amount amount;
    };
    std::size_t mod = 0; // Its index in GameFileSystem::mods().
    std::string mod_id, name;
    std::size_t line = 0;
    // Who: one of each kind that is there must fit. '*' stands for any text.
    std::vector<std::string> templates, clans, classes, maps, names;
    std::vector<std::pair<std::string, bool>> flags; // General's "Kindred", "Supernatural", "Boss".
    std::vector<std::pair<std::string, Amount>> has; // A stat of the template's, at least this.
    // What they are given.
    std::vector<Change> changes;
    std::string weapon, second_weapon;
    Amount chance;         // Of a hundred who fit; empty for all.
    std::string only_if;   // A setting that must be on ("!name": off).
};

class GroupRules {
public:
    struct Npc {
        std::string_view stat_template, classname, targetname, map;
        std::int64_t place = 0; // Its own in the map: who a chance falls on stays the same.
    };

    GroupRules() = default;
    explicit GroupRules(const vfs::GameFileSystem& files, std::vector<vfs::ModFileProblem>* problems = nullptr);

    bool empty() const { return rules_.empty(); }
    const std::vector<GroupRule>& rules() const { return rules_; }
    void set_settings(vfs::ModSettings settings) { settings_ = std::move(settings); }
    const vfs::ModSettings& settings() const { return settings_; }

    // The stats the rules change for this NPC, each at its new value; `plain`
    // is its character as its template makes it. A rule that says who by class,
    // name, map or chance fits nobody `npc` leaves these empty for.
    std::map<std::string, int, ILess> stats(const Rules& rules, const Npc& npc, const Character& plain) const;
    // The weapons it is given in place of its own; empty for none.
    struct Weapons {
        std::string first, second;
    };
    Weapons weapons(const Rules& rules, const Npc& npc, const Character& plain) const;

    // Whether a rule fits the NPC; `anywhere`: whatever its map, class, name
    // and luck and the rule's "if", for saying who it could be about.
    bool fits(const GroupRule& rule, const Rules& rules, const Npc& npc, const Character& plain, bool anywhere = false) const;
    // The templates it could be about.
    std::vector<std::string> about(const GroupRule& rule, const Rules& rules) const;

private:
    double amount(const GroupRule& rule, const std::string& text) const;

    std::vector<GroupRule> rules_;
    vfs::ModSettings settings_;
};

} // namespace openbl::sim
