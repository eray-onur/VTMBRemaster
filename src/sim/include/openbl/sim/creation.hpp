#pragma once

// Character creation (docs/scripting/characters.md#creation): a new
// character of a clan and the points it has to spend, as client.dll keeps
// them. Each attribute group (Physical, Social, Mental), ability group
// (Talents, Skills, Knowledges) and the disciplines has a pool: rules_tables'
// Subpool_<group> for the clan (0, but 1 for the disciplines), plus, by the
// template's Attrib_Order and Ability_Order, 2, 1 and 0 attribute points and
// 3, 2 and 1 ability points for its first, second and third group. A point
// raises a stat in the group by one; lowering gives it back, down to the
// template's value. The wizard spends them with the clan's leveling template
// (CharGen_AutoLevel_Template).

#include "openbl/sim/character.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace openbl::sim {

enum class Pool { Physical, Social, Mental, Talents, Skills, Knowledges, Disciplines };
inline constexpr std::size_t kPoolCount = 7;

// The character screen's attribute and ability groups, in its order.
struct StatGroup {
    Pool pool;
    const char* title;
    std::array<const char*, 4> stats; // Internal names; null past the end.
};
extern const std::array<StatGroup, 6> kStatGroups;

// Not on the character sheet, so no points go to it there either: a stat
// with a Force_Ordering (CVStatInfo_t::HiddenInCharEditor, client.dll
// 0x1015be50; read at 0x1015b81d). In vanilla that is Blood Healing, Blood
// Buff and Shield of Faith; Prelude I leaves it off Holy Sight.
bool hidden_on_sheet(const formats::StatDef& stat);

// The pool that pays for a stat: its group, or Disciplines for a discipline
// the character has (not the blood powers Corpus Vampirus and Blood Healing);
// nullopt for anything else.
std::optional<Pool> pool_of(const Character& character, std::string_view stat);

// A clan template's field (its general ones, as Kindred, then its
// attributes, as CharGen_AutoLevel_Template); empty if it has none.
std::string template_field(const Rules& rules, const std::string& template_name, std::string_view key);

// A leveling template's "<Trait> <comparison> <value>" ("Attrib_Order ==
// Physical_Mental_Social"; the value a number or a name in the stat's name
// table), on the character's current values. Empty holds.
bool dependency_holds(const Character& character, std::string_view dependency);

class Creation {
public:
    // A new character from a clan template ("Player_Brujah"), every point
    // unspent. gender: 0 female, 1 male. Throws as Character::from_template.
    Creation(const Rules& rules, std::string template_name, int gender);

    const Character& character() const { return character_; }
    Character& character() { return character_; }
    const std::string& template_name() const { return template_; }

    int points(Pool pool) const { return points_[static_cast<std::size_t>(pool)]; }
    // Every pool's points left (CharEditStatsPanel's 0x1017dc00).
    int points_left() const;
    // Points spent since the start or the last reset, less those given back
    // (the panel's +0x2e4, counted by its buy and sell, 0x10180af2 and
    // 0x10180ba0, and by spend_rest).
    int spent() const { return spent_; }
    // What is left in every pool goes, counted as spent (0x1017dbc0): as the
    // wizard ends on a clan without resetting the stats ("[CharGenWiz]:
    // Spending Player Stat Points", 0x10144be0, from the dialog's 0x10173200)
    // and after Auto-Spend Points (0x1018131c), whatever the leveling
    // template left unspent.
    void spend_rest();
    // Whether the sheet offers Reset Stats in Auto-Spend Points' place
    // (0x1017f290): once a point is spent; and from the wizard's end until
    // the first reset even with nothing spent, since the panel is made with
    // Reset Stats shown (0x1017f034) and looks again only when a point moves
    // or the stats are reset (Prelude II's blank sheet for an import).
    bool offers_reset() const { return spent_ > 0 || wizard_spent_; }
    // Raises a stat by one with a point of its pool; false if it cannot.
    bool raise(std::string_view stat);
    // Lowers it by one and gives the point back; false below the template's value.
    bool lower(std::string_view stat);
    // The template again, every point unspent (the screen's Reset Stats).
    void reset();
    // Another clan or gender, from the start.
    void set_template(std::string template_name, int gender);

    // A history (its place in Rules::histories; -1: none), from the start:
    // some change what the points are (their Attrib_Order). Another clan or
    // gender forgets it.
    void set_history(int index);

    // The sheet's Turn AutoLevel On and Off in creation (client.dll
    // 0x10181b80, 0x10181bf0): only noted while creating (the dialog's
    // +0xed0), the clan's Default_AutoLevel_Template as it is then, or -1;
    // creation's Accept hands it to the new character (accept_autolevel).
    // Neither another clan nor Reset Stats forgets it.
    bool autolevel() const { return autolevel_; }
    void set_autolevel(bool on);
    // The new character as Accept leaves it: if the choice differs from its
    // own AutoLevel_Template, set to it and levelled by it at once
    // ("vautolvl %d", 0x10174217).
    void accept_autolevel(Character& made) const;

    // The clan's CharGen_AutoLevel_Template ("Brujah_CharGen"), if any.
    const formats::LevelingTemplate* chargen_template() const;
    // Spends points as a leveling template lists them: each Level, in order,
    // raises its stat to its value (those in a LevelGroup only if the group's
    // Dependency holds, as "Attrib_Order == Physical_Mental_Social"),
    // stopping at the first it cannot pay for.
    void auto_level(const formats::LevelingTemplate& levels);

private:
    const Rules* rules_;
    std::string template_;
    Character character_;
    Character start_; // As the template made it.
    std::array<int, kPoolCount> points_{};
    int spent_ = 0;
    bool wizard_spent_ = false;
    bool autolevel_ = false;
    int autolevel_template_ = -1;
};

} // namespace openbl::sim
