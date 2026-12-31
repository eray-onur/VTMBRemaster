#pragma once

// The character creation wizard (docs/UI.md#character-creation): client.dll's
// CharGenWizard over vdata/system/charcreatewizard.txt. Pop-ups ask
// questions; each answer may set the gender, count a trait (Combat,
// Non-Combat, Social, Stealth, Intellect, Unarmed, Armed, Ranged) or pick a
// clan, and names the next pop-up. From the traits counted the wizard orders
// them, scores the clans and asks between the two best; then help pop-ups
// for that clan, and it ends. The screens are the UI's.

#include "openbl/formats/keyvalues.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace openbl::game {

class Wizard {
public:
    struct Rect {
        float x = 0, y = 0, w = 0, h = 0; // 1024x768 units.
    };
    struct Prereq {
        int trait = -1;
        std::optional<int> min, max;
    };
    struct Action {
        std::string text, next;
        int trait = -1;              // Counted when chosen.
        std::string char_template;   // The clan it picks.
        bool male = false, female = false;
        bool process_traits = false; // ProcessTraitChoices.
        bool end = false;            // EndCharGenWiz.
        bool check_box = false;      // IsCheckBox: acts when the pop-up goes, if ticked.
        bool reset_stats = false, cancel = false;
        bool multi_line = false, separator = false, border = false, centred = false;
        std::optional<int> key;      // KeyLookup: the number key (0 is 1) that picks it.
        std::string font;
        std::vector<Prereq> prereqs;
        Rect region;
    };
    struct Popup {
        std::string text, name, char_template, background;
        Rect region, text_region;
        std::vector<Prereq> prereqs;
        bool order_prereqs = false, clan_prereqs = false;
        std::vector<Action> actions;
        std::size_t section = 0;
        int shown = 0;
    };

    // Reads charcreatewizard.txt. `seed`: which pop-up of a name, when
    // several can show (the original picks at random).
    Wizard(const formats::KvDocument& doc, std::uint32_t seed = 1);

    // Starts at a pop-up ("Help_Popup0": answer questions, or go to the sheet).
    void start(const std::string& name = "Help_Popup0");
    bool running() const { return current_.has_value(); }
    const Popup* current() const { return current_ ? &popups_[*current_] : nullptr; }
    // The image behind it: its own, or the last one's when it has none.
    const std::string& background() const { return background_; }
    // The current pop-up's actions that show (with text, prerequisites met).
    std::vector<std::size_t> shown_actions() const;
    // The action shown at a point of the file's 1024x768 screen. Answers'
    // regions overlap (a line's words lie in the end of the one's above
    // it); the later action is on top, as in the original.
    std::optional<std::size_t> action_at(float x, float y) const;
    // Chooses an action of the current pop-up; `ticked`: its check boxes
    // that are ticked. Then the next pop-up, or the end.
    void choose(std::size_t action, const std::vector<std::size_t>& ticked = {});

    // What the answers decided.
    const std::string& clan() const { return clan_; } // Empty: none (the sheet's default).
    std::optional<int> gender() const { return gender_; } // 1 male.
    bool hide_help() const { return hide_help_; }
    bool reset_stats() const { return reset_; }
    bool cancelled() const { return cancel_; }
    int trait_count(std::string_view trait) const;
    // The two clans the traits point to, best first (empty if none yet).
    std::pair<std::string, std::string> picked_clans() const;

private:
    struct Trait {
        std::string name;
        int count = 0;
    };
    struct Combination {
        std::string name;
        std::vector<int> traits;
    };
    struct Ordering {
        int combination = -1, index = 0, trait = -1;
        std::vector<Prereq> prereqs;
        std::vector<std::pair<int, int>> slots; // Combination, index.
    };
    struct ClanNode {
        std::string char_template;
        std::array<std::vector<int>, 3> ranks; // Primary, Secondary, Tertiary traits.
        int score = 0;
    };
    struct Section {
        std::string name, next;
        int max_count = 99999;
        int count = 0;
    };

    int trait_index(std::string_view name) const;
    bool holds(const std::vector<Prereq>& prereqs) const;
    // A combination's traits, most counted first, ties as MSVC's qsort leaves them.
    std::vector<int> sorted(const std::vector<int>& traits) const;
    void order_traits();
    int rank_in_combination(int trait) const;
    bool can_display(const Popup& p, bool unseen_only) const;
    std::optional<std::size_t> lookup(const std::string& name, bool unseen_only);
    std::optional<std::size_t> find(std::string name);
    bool section_done(const Section& s, const std::string* next);
    void process_trait_choices(std::string& next);

    std::vector<Trait> traits_;
    std::vector<Combination> combinations_;
    std::vector<Ordering> orderings_;
    std::vector<ClanNode> clans_;
    std::array<std::array<int, 3>, 3> connection_{}; // [selection][clan rank].
    std::vector<Section> sections_;
    std::vector<Popup> popups_;
    std::mt19937 rng_;

    std::optional<std::size_t> current_;
    std::optional<std::size_t> section_; // The current pop-up's.
    std::string background_;
    std::array<int, 4> slots_{-1, -1, -1, -1}; // The ordered traits.
    int valid_slots_ = 0;
    std::pair<int, int> picked_{-1, -1}; // Clan nodes.
    std::string clan_;
    std::optional<int> gender_;
    bool hide_help_ = false, reset_ = false, cancel_ = false;
};

} // namespace openbl::game
