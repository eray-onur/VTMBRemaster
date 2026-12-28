#include "openbl/ui/character_sheet.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

// All positions are the footage's, at 1280x720 (the screen's client area).
constexpr const char* kArt = "interface/charactermaintenance/";

const UiColor kTitle = UiColor::rgba8(238, 228, 196);  // Section and column titles.
const UiColor kLabel = UiColor::rgba8(206, 184, 146);  // Stat names, feats.
const UiColor kTab = UiColor::rgba8(240, 240, 240);
const UiColor kTabOn = UiColor::rgba8(110, 190, 236);  // The open tab.
const UiColor kLeader = UiColor::rgba8(150, 146, 136); // The line from a name to its bubbles.
const UiColor kButton = UiColor::rgba8(140, 140, 140);
// The journal's entries: a new quest's title and text in green, a seen
// one's white (client.dll's formats, 0x102d39bc and 0x102d39dc).
const UiColor kQuestNewTitle = UiColor::rgba8(95, 255, 95);
const UiColor kQuestNewText = UiColor::rgba8(15, 255, 15);
const UiColor kQuestSeen = UiColor::rgba8(255, 255, 255);
const UiColor kText = UiColor::rgba8(236, 236, 236);
// What a stat lights and what lights a stat (the scheme's VReferencedText).
const UiColor kReferenced = UiColor::rgba8(255, 210, 50);
// A feat an effect has changed (measured in the original: 0, 0, 255).
const UiColor kChanged = UiColor::rgba8(0, 0, 255);

// The tabs: their names' left edges and baseline.
struct TabPlace {
    CharacterSheet::Tab tab;
    const char* text;
    float x;
};
constexpr TabPlace kTabs[] = {{CharacterSheet::Tab::Sheet, "Sheet", 65},
                              {CharacterSheet::Tab::Info, "Info", 240},
                              {CharacterSheet::Tab::QuestLog, "Quest Log", 387}};
// In creation: Base and Sheet.
constexpr TabPlace kCreationTabs[] = {{CharacterSheet::Tab::Base, "Base", 71}, {CharacterSheet::Tab::Sheet, "Sheet", 236}};
constexpr float kTabBaseline = 85;
// The quest log's regions (client.dll's buttons QB1 to QB4: a click picks
// that region, 0x101892d0), their names 250 apart on the baseline 120.
constexpr std::pair<const char*, const char*> kQuestRegions[] = {
    {"santamonica", "Santa Monica"}, {"downtown", "Downtown"}, {"hollywood", "Hollywood"}, {"chinatown", "Chinatown"}};
constexpr float kQuestRegionX = 54, kQuestRegionStep = 250, kQuestRegionBaseline = 120;
const UiColor kNameLabel = UiColor::rgba8(248, 216, 56); // "Name:" in creation.
// The Base tab's lists: OpenBL's darker take on the original's white
// Windows-style lists, in the sheet's beige.
const UiColor kListBack = UiColor::rgba8(16, 12, 10, 235);
const UiColor kListEdge = UiColor::rgba8(120, 100, 70);
const UiColor kListText = UiColor::rgba8(232, 218, 186);
const UiColor kListChosen = UiColor::rgba8(96, 14, 14, 240); // The chosen entry, dark blood red.

// The Base tab (footage): the clan and gender lists and Next.
constexpr float kListX0 = 71, kListX1 = 618, kListH = 23;
// The lists' tops: with a history to choose as well (vchar_edit_histories),
// the clan's and the gender's are 30 of 768 higher (client.dll 0x10176a60)
// and the history's is under them.
struct ListPlace {
    const char* title;
    float y;
};
constexpr ListPlace kLists[] = {{"Clan", 194}, {"Gender", 288}, {"History", 382}};
constexpr float kListsRaised = 28;
// The Base tab's description: its first baseline and the last there is room
// for, inside infowindow3; and its scroll bar at the right, between the
// frame's corners, with an arrow at each end.
constexpr float kBaseTextTop = 469, kBaseTextBottom = 700;
constexpr float kBarX = 636, kBarW = 14, kBarTop = 454, kBarBottom = 692, kBarArrow = 14;
// Creation's buttons, above the game's places (footage).
constexpr float kButtonsX0 = 1000, kButtonsX1 = 1259, kAcceptX1 = 1122, kCancelX0 = 1136;
constexpr float kSkipIntroY = 494; // 527 of 768.
constexpr float kAutoLevelY = 622, kResetY = 652, kAcceptY = 682, kButtonH = 23;
// The game's: AutoLevel, then Accept and Cancel.
constexpr float kGameAutoLevelY = 650, kGameAcceptY = 680;

// The quest log's boxes (Active, Completed, Failed): where their text runs
// (the first line's baseline to the last's), and their scroll buttons.
struct QuestBox {
    float x, top, bottom, width;
    float button_x, up_y, down_y;
};
constexpr QuestBox kQuestBoxes[] = {{43, 186, 676, 700, 762, 182, 679},
                                    {815, 186, 389, 410, 1242, 182, 392},
                                    {815, 475, 676, 410, 1242, 470, 679}};

// The sheet's three columns: their left edges; the first bubble's middle
// is 206.5 in, the next ones 21.9 apart; the name's baseline is 8 below the
// bubbles' middle.
constexpr float kColumns[] = {27, 342, 657};
constexpr float kFirstBubble = 206.5f, kBubbleStep = 21.9f, kLeaderEnd = 193;
constexpr float kBubbleW = 20, kBubbleH = 15; // 16x16 art at 1.25 x 0.9375.

// Where an open list's first choice is: under the list, or as much higher as
// lets the last one stay on the screen (Prelude I has fifteen histories).
float choices_top(float list_top, std::size_t count) {
    return std::max(0.0f, std::min(list_top + kListH, 716.0f - kListH * static_cast<float>(count)));
}

struct Group {
    const char* title;
    std::array<const char*, 4> stats; // Internal names; null past the end.
};
constexpr Group kAttributes[] = {{"Physical", {"Strength", "Dexterity", "Stamina", nullptr}},
                                 {"Social", {"Charisma", "Manipulation", "Appearance", nullptr}},
                                 {"Mental", {"Perception", "Intelligence", "Wits", nullptr}}};
constexpr Group kAbilities[] = {{"Talents", {"Brawl", "Dodge", "Intimidation", "Subterfuge"}},
                                {"Skills", {"Firearms", "Melee", "Security", "Stealth"}},
                                {"Knowledges", {"Computer", "Finance", "Investigation", "Academics"}}};

// The feats window's groups: name and the feats (internal names).
struct FeatGroup {
    const char* title;
    std::vector<std::pair<std::string, std::string>> feats; // Shown name, internal name.
};
const FeatGroup kFeats[] = {
    {"Combat",
     {{"Unarmed", "Close_Combat_Brawl"}, {"Melee", "Close_Combat_Melee"}, {"Ranged", "Ranged_Combat"},
      {"Defense", "Defensive_Maneuvers"}}},
    {"Covert",
     {{"Lockpicking", "Intrusion"}, {"Sneaking", "Sneaking"}, {"Hacking", "Hacking"}, {"Inspection", "Inspection"},
      {"Research", "Research"}}},
    {"Mental", {{"Haggle", "Haggle"}, {"Intimidate", "Intimidate"}, {"Persuasion", "Persuasion"}, {"Seduction", "Seduction"}}},
    {"Soak", {{"Bashing", "Soak_vs_Bashing"}, {"Lethal", "Soak_vs_Lethal"}, {"Aggravated", "Soak_vs_Aggravated"}}},
};
constexpr float kFeatTitles[] = {148, 251, 378, 481};
constexpr float kFeatStep = 19.7f;
constexpr float kFeatsBottom = 600; // The last baseline with feats of a mod's.

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

const render::UiFont* CharacterSheet::font(std::string_view face, int tall_at_720) const {
    return ui_.face(face, static_cast<int>(std::lround(tall_at_720 * ui_.height() / 720.0f)));
}

std::optional<CharacterSheet::Tab> CharacterSheet::tab_at(float x, float y) const {
    const render::UiFont* f = font("Vamp_Small", 14);
    if (!f || y < Y(kTabBaseline - 14) || y > Y(kTabBaseline + 4)) {
        return std::nullopt;
    }
    for (const TabPlace& t : creation ? std::span<const TabPlace>(kCreationTabs) : std::span<const TabPlace>(kTabs)) {
        if (x >= X(t.x) - 4 && x <= X(t.x) + ui_.text_width(*f, t.text) + 4) {
            return t.tab;
        }
    }
    return std::nullopt;
}

CharacterSheet::Action CharacterSheet::click(float x, float y) {
    auto in = [&](float x0, float y0, float x1, float y1) { return x >= X(x0) && x <= X(x1) && y >= Y(y0) && y <= Y(y1); };
    if (const auto t = tab_at(x, y)) {
        tab = *t;
        open_list_.reset();
        return Action::None;
    }
    if (!creation) {
        if (tab == Tab::QuestLog) {
            // A region's name: its quests, the boxes from their tops.
            if (const render::UiFont* f = font("Vamp_Small", 14);
                f && y >= Y(kQuestRegionBaseline - 14) && y <= Y(kQuestRegionBaseline + 4)) {
                for (std::size_t i = 0; i < std::size(kQuestRegions); ++i) {
                    const float x0 = X(kQuestRegionX + kQuestRegionStep * static_cast<float>(i));
                    if (x >= x0 - 4 && x <= x0 + ui_.text_width(*f, kQuestRegions[i].second) + 4) {
                        if (region != kQuestRegions[i].first) {
                            region = kQuestRegions[i].first;
                            quest_scroll_ = {};
                        }
                        return Action::None;
                    }
                }
            }
            // A box's scroll buttons: a line up or down.
            for (std::size_t box = 0; box < std::size(kQuestBoxes); ++box) {
                const QuestBox& b = kQuestBoxes[box];
                if (in(b.button_x - 9, b.up_y - 8, b.button_x + 9, b.up_y + 8)) {
                    quest_scroll_[box] = std::max(0, quest_scroll_[box] - 1);
                } else if (in(b.button_x - 9, b.down_y - 8, b.button_x + 9, b.down_y + 8) && quest_more_[box]) {
                    ++quest_scroll_[box];
                }
            }
            return Action::None;
        }
        if (tab != Tab::Sheet) {
            return Action::None;
        }
        if (in(kButtonsX0, kGameAutoLevelY, kButtonsX1, kGameAutoLevelY + kButtonH)) {
            return Action::AutoLevel;
        }
        if (in(kButtonsX0, kGameAcceptY, kAcceptX1, kGameAcceptY + kButtonH)) {
            return Action::Accept;
        }
        if (in(kCancelX0, kGameAcceptY, kButtonsX1, kGameAcceptY + kButtonH)) {
            return Action::Cancel;
        }
        click_bubble(x, y);
        return Action::None;
    }
    typing_name = in(215, 22, 640, 52);
    if (typing_name) {
        // OpenBL's: the field's "unnamed" goes at the click (the original
        // leaves it for the player to erase).
        if (formats::iequals(name, "unnamed")) {
            name.clear();
        }
        return Action::None;
    }
    const int gender = creation->character().current("Gender");
    if (tab == Tab::Base) {
        // An open list: a choice, or closing it.
        if (open_list_) {
            const std::vector<Choice> choices = list_choices(*open_list_, creation->character());
            const float top = choices_top(list_top(*open_list_), choices.size());
            for (std::size_t i = 0; i < choices.size(); ++i) {
                const float y0 = top + kListH * static_cast<float>(i);
                if (in(kListX0, y0, kListX1, y0 + kListH)) {
                    if (*open_list_ == 0) {
                        creation->set_template(choices[i].name, gender);
                    } else if (*open_list_ == 1) {
                        creation->set_template(creation->template_name(), choices[i].value);
                    } else {
                        creation->set_history(choices[i].value);
                    }
                    described_.reset();
                }
            }
            open_list_.reset();
            return Action::None;
        }
        for (int l = 0; l < (edit_histories ? 3 : 2); ++l) {
            if (in(kListX0, list_top(l), kListX1, list_top(l) + kListH)) {
                open_list_ = l;
            }
        }
        if (in(1126, 675, 1262, 699)) {
            tab = Tab::Sheet; // Next.
        }
        // The description's scroll bar: an arrow is a line, the thumb is
        // taken hold of, the track beside it is most of a box.
        if (base_last_ > 0 && in(kBarX, kBarTop, kBarX + kBarW, kBarBottom)) {
            const Thumb t = base_thumb();
            if (y < Y(kBarTop + kBarArrow)) {
                scroll(-1);
            } else if (y > Y(kBarBottom - kBarArrow)) {
                scroll(1);
            } else if (y < Y(t.top)) {
                scroll(-10);
            } else if (y > Y(t.top + t.length)) {
                scroll(10);
            } else {
                base_drag_ = Drag{y, base_first_};
            }
        }
        return Action::None;
    }
    if (tab != Tab::Sheet) {
        return Action::None;
    }
    if (skip_intro && in(kButtonsX0, kSkipIntroY, kButtonsX1, kSkipIntroY + kButtonH)) {
        skip_intro = !*skip_intro;
        return Action::None;
    }
    if (creation->points_left() <= 0 && in(kButtonsX0, kAutoLevelY, kButtonsX1, kAutoLevelY + kButtonH)) {
        return Action::AutoLevel;
    }
    if (in(kButtonsX0, kResetY, kButtonsX1, kResetY + kButtonH)) {
        return creation->offers_reset() ? Action::ResetStats : Action::AutoSpend;
    }
    if (in(kButtonsX0, kAcceptY, kAcceptX1, kAcceptY + kButtonH)) {
        return Action::Accept;
    }
    if (in(kCancelX0, kAcceptY, kButtonsX1, kAcceptY + kButtonH)) {
        return Action::Cancel;
    }
    click_bubble(x, y);
    return Action::None;
}

bool CharacterSheet::clicks(float x, float y) const {
    const auto in = [&](const auto& r) { return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1; };
    // The rows are the Sheet tab's (kept from its last drawing on the others).
    return (tab == Tab::Sheet && std::any_of(rows_.begin(), rows_.end(), in)) ||
           std::any_of(spots_.begin(), spots_.end(), in) || std::any_of(buttons_.begin(), buttons_.end(), in);
}

void CharacterSheet::click_bubble(float x, float y) {
    if (!creation && !advancement) {
        return; // Only shown.
    }
    // A bubble: raise the stat to it, or lower it below it, with creation's
    // points or experience, as far as they go.
    for (const Row& r : rows_) {
        if (y < r.y0 || y > r.y1) {
            continue;
        }
        const float first = r.x1 - X(4 * kBubbleStep + kBubbleW * 0.5f);
        if (x < first - X(kBubbleW * 0.5f) || x > r.x1) {
            continue;
        }
        const int bubble = std::clamp(static_cast<int>(std::lround((x - first) / X(kBubbleStep))), 0, 4);
        const sim::Character& character = creation ? creation->character() : advancement->character();
        auto raise = [&] { return creation ? creation->raise(r.stat) : advancement->raise(r.stat); };
        auto lower = [&] { return creation ? creation->lower(r.stat) : advancement->lower(r.stat); };
        if (bubble + 1 > character.current(r.stat)) {
            while (character.current(r.stat) < bubble + 1 && raise()) {
            }
        } else {
            while (character.current(r.stat) > bubble && lower()) {
            }
        }
        described_ = Described{r.stat, r.group, bubble + 1};
    }
}

void CharacterSheet::type(std::string_view text, bool backspace, bool enter) {
    if (!typing_name) {
        return;
    }
    if (backspace && !name.empty()) {
        name.pop_back();
    }
    for (const char c : text) {
        // (32 characters: the field's SetMaximumCharCount, client.dll 0x10171d68.)
        if (static_cast<unsigned char>(c) >= 32 && static_cast<unsigned char>(c) < 128 && name.size() < 32) {
            name.push_back(c);
        }
    }
    if (enter) {
        typing_name = false;
    }
}

void CharacterSheet::point(float x, float y) {
    if (tab != Tab::Sheet) {
        hovered_.reset();
        return;
    }
    std::optional<Hovered> now;
    // As the row's buttons do when the pointer enters them (VHButton,
    // client.dll 0x1017c9e0): a dot describes its row at that dot; the name
    // describes its row, unless the row is the one described already, which
    // then keeps the dot it told of.
    for (const Row& r : rows_) {
        if (x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1) {
            now = Hovered{Described::Kind::Stat, r.stat, r.group};
            const int level = dot_at(r, x);
            if (level < 0 && described_ && described_->kind == Described::Kind::Stat && described_->stat == r.stat) {
                continue;
            }
            described_ = Described{r.stat, r.group, level};
        }
    }
    // A feat ("f N", 0x10180e9f), Humanity and the Masquerade ("H ", "M ",
    // 0x10181960, 0x10181a30) and the buttons (VRButton, 0x1017b2d0), as the
    // pointer comes onto them.
    for (const Spot& s : spots_) {
        if (now || x < s.x0 || x > s.x1 || y < s.y0 || y > s.y1) {
            continue;
        }
        now = Hovered{s.kind, s.name};
        if (!hovered_ || hovered_->kind != s.kind || hovered_->name != s.name) {
            Described d;
            d.kind = s.kind;
            d.stat = s.name;
            d.help = s.help;
            described_ = d;
        }
    }
    hovered_ = now;
}

bool CharacterSheet::feeds(const sim::Character& character, std::string_view feat, std::string_view stat) const {
    for (const formats::FeatDef& f : character.rules().feats) {
        if (formats::iequals(f.internal_name, feat)) {
            return std::any_of(f.bases.begin(), f.bases.end(),
                               [&](const std::string& b) { return formats::iequals(b, stat); });
        }
    }
    return false;
}

int CharacterSheet::dot_at(const Row& row, float x) const {
    const float first = row.x1 - X(4 * kBubbleStep + kBubbleW * 0.5f); // The first bubble's middle.
    if (x < first - X(kBubbleW * 0.5f)) {
        return -1;
    }
    return std::clamp(static_cast<int>(std::lround((x - first) / X(kBubbleStep))), 0, 4) + 1;
}

void CharacterSheet::draw_description(const sim::Character& character) {
    if (!described_) {
        return;
    }
    const auto& rules = character.rules();
    const std::string& stat = described_->stat;
    const int group = described_->group, level = described_->level;
    const auto name_of = [&](std::string_view table, int i) -> std::string {
        const auto it = rules.name_tables.find(table);
        return it != rules.name_tables.end() && i >= 0 && static_cast<std::size_t>(i) < it->second.size()
                   ? it->second[static_cast<std::size_t>(i)]
                   : std::string();
    };
    // A mod's clan: its own table by its name, <Clan>StatCategoryLine2, if it
    // brings one.
    const auto clan_line = [&](int i) {
        std::string table = name_of("StatCategoryLine2", character.current("Clan"));
        if (table.empty()) {
            table = character.clan() + "StatCategoryLine2";
        }
        const std::string line = name_of(table, i);
        return line.empty() ? name_of("StatCategoryLine1", i) : line;
    };
    const render::UiFont* head = font("Vamp_MainFont", 26);
    const render::UiFont* body = font("Vamp_Dialog_Base", 15);
    if (!head || !body) {
        return;
    }
    // The box's two parts (DescribeStat, client.dll 0x10181400). For a
    // discipline's dot: the discipline and what it is, then that level's
    // heading and text (HelpTextH<N>, HelpTextL<N>: "Level 2: Purge"), for
    // the dot pointed at, whatever the character's own. Else the group's
    // title and line (strings.txt StatCategoryTitles; StatCategoryLine1, or
    // in creation the clan's own for attributes and abilities,
    // <Clan>StatCategoryLine2), then the stat's name and help.
    const formats::StatDef* def = rules.stat(stat);
    std::string top_title, top_text, low_title, low_text;
    using Kind = Described::Kind;
    const Kind kind = described_->kind;
    // A feat: its name and help, nothing more (0x10180e9f). Humanity and the
    // Masquerade: their names and help above; the cost of Humanity's next
    // point in the game (0x10181960, 0x10181a30). A button: its help alone
    // (0x10181ad0).
    std::optional<std::string> cost;
    if (kind == Kind::Feat) {
        for (const formats::FeatDef& f : rules.feats) {
            if (formats::iequals(f.internal_name, stat)) {
                top_title = f.name;
                top_text = f.help_text;
            }
        }
    } else if (kind == Kind::Humanity || kind == Kind::Masquerade) {
        if (const formats::StatDef* s = rules.stat(kind == Kind::Humanity ? "Humanity" : "Masquerade")) {
            top_title = s->name;
            top_text = s->help_text;
        }
        if (kind == Kind::Humanity && !creation) {
            const auto value = character.stat("Humanity");
            const auto c = sim::experience_cost(character, "Humanity");
            cost = !c ? "Cost: --" : std::string(value && value->base > 0 ? "Cost" : "Initial Cost") + ": " + std::to_string(*c);
        }
    } else if (kind == Kind::Help) {
        top_text = name_of("UIMiscStrs", described_->help);
    } else if (kind == Kind::Points) {
        // In the box's lower part, as the original shows it (seen in the game).
        low_title = misc(character, 17, "Points Remaining");
        low_text = misc(character, 18, "You must spend all points to continue.");
    } else if (group >= 6 && level >= 1 && def) {
        const auto at = [&](const std::vector<std::string>& texts) {
            return static_cast<std::size_t>(level) <= texts.size() ? texts[static_cast<std::size_t>(level - 1)] : std::string();
        };
        top_title = def->name;
        top_text = def->help_text;
        low_title = at(def->level_help);
        low_text = at(def->level_text);
    } else {
        top_title = name_of("StatCategoryTitles", group);
        top_text = creation && group < 6
                       ? clan_line(group)
                       : name_of("StatCategoryLine1", group);
        if (def) {
            low_title = def->name;
            low_text = def->help_text;
        }
    }
    if (kind == Kind::Stat) {
        if (creation) {
            // In creation, the points the stat's group has left.
            const std::optional<sim::Pool> pool = sim::pool_of(character, stat);
            cost = "Remaining Points: " + std::to_string(pool ? creation->points(*pool) : 0);
        } else {
            // What the next dot costs (client.dll's "%s: %d" with strings.txt's
            // CostStrings): "Initial Cost" from nothing, "Cost: --" at the top.
            const auto value = character.stat(stat);
            const int rating = value ? value->base : 0;
            const auto c = sim::experience_cost(character, stat);
            cost = !c ? "Cost: --" : std::string(rating > 0 ? "Cost" : "Initial Cost") + ": " + std::to_string(*c);
        }
    }
    if (cost) {
        ui_.text(*head, std::round(X(946) - ui_.text_width(*head, *cost)), Y(521), *cost, kTitle);
    }
    // The texts wrap inside their boxes (734 of the 1024 across, less the
    // text box's own margins): fitted between a screenshot of the original,
    // which keeps a line ending 892 pixels in (at 1280 across), and the
    // box's frame, which a line ending 909 in would cross.
    const float wrap = X(900);
    ui_.text(*head, X(47), Y(521), top_title, kTitle);
    float y = 541;
    for (const std::string& line : ui_.wrap(*body, top_text, wrap)) {
        ui_.text(*body, X(48), Y(y), line, kText);
        y += 17;
    }
    ui_.text(*head, X(47), Y(602), low_title, kTitle);
    y = 621;
    for (const std::string& line : ui_.wrap(*body, low_text, wrap)) {
        ui_.text(*body, X(48), Y(y), line, kText);
        y += 17;
    }
}

std::string CharacterSheet::misc(const sim::Character& character, int index, std::string_view otherwise) const {
    const auto& tables = character.rules().name_tables;
    const auto it = tables.find("UIMiscStrs");
    if (it != tables.end() && index >= 0 && static_cast<std::size_t>(index) < it->second.size() &&
        !it->second[static_cast<std::size_t>(index)].empty()) {
        return it->second[static_cast<std::size_t>(index)];
    }
    return std::string(otherwise);
}

bool CharacterSheet::points_left(const sim::Creation& made) {
    bool any = false;
    for (std::size_t p = 0; p < sim::kPoolCount; ++p) {
        marked_[p] = made.points(static_cast<sim::Pool>(p)) > 0;
        any = any || marked_[p];
    }
    if (any) {
        Described d;
        d.kind = Described::Kind::Points;
        described_ = d;
        tab = Tab::Sheet;
    }
    return any;
}

void CharacterSheet::title(float cx, float x0, float x1, float y, std::string_view text, bool marked) {
    // The divider (its art's line between rows 11 and 25 of 32), the title
    // on a black patch over its middle.
    // (Its curls sit 26 pixels in from the art's ends at this stretch.)
    ui_.image(std::string(kArt) + "cm_divider", {X(x0 - 23), Y(y) - Y(15), X(x1 + 19) - X(x0 - 23), Y(30)});
    const render::UiFont* f = font("Vamp_MainFont", 26);
    if (!f) {
        return;
    }
    const float w = ui_.text_width(*f, text);
    ui_.fill({X(cx) - w * 0.5f - X(6), Y(y) - Y(12), w + X(12), Y(22)}, UiColor{0, 0, 0, 1});
    ui_.text(*f, std::round(X(cx) - w * 0.5f), std::round(Y(y + 6)), text, marked ? kReferenced : kTitle);
}

void CharacterSheet::art(std::string_view file, float x, float y) {
    const std::string material = std::string(kArt) + std::string(file);
    const auto size = ui_.image_size(material);
    if (!size) {
        return;
    }
    ui_.image(material, {X(x), Y(y), X(static_cast<float>(size->first) * 1.25f), Y(static_cast<float>(size->second) * 0.9375f)});
}

void CharacterSheet::art(std::string_view file, float x, float y, float w, float h) {
    const std::string material = std::string(kArt) + std::string(file);
    const auto size = ui_.image_size(material);
    if (!size || size->first <= 0 || size->second <= 0) {
        return;
    }
    ui_.image(material, {X(x), Y(y), X(w * 1.25f), Y(h * 0.9375f)}, {},
              {0, 0, w / static_cast<float>(size->first), h / static_cast<float>(size->second)});
}

void CharacterSheet::bubbles(float x, float y, int count, int filled, int base) {
    for (int i = 0; i < count; ++i) {
        // Filled to the base value, then the bonus (current over base) in blue.
        const char* art = i < std::min(filled, base) ? "cm_bubble_filled" : i < filled ? "cm_bubble_bonus" : "cm_bubble_empty";
        const float cx = x + kBubbleStep * static_cast<float>(i);
        ui_.image(std::string(kArt) + art, {X(cx - kBubbleW * 0.5f), Y(y - kBubbleH * 0.5f), X(kBubbleW), Y(kBubbleH)});
    }
}

void CharacterSheet::draw(const sim::Character& character) {
    // The street behind it all, stretched to the screen; the sheet and the
    // quest log show it only faintly, the Info tab through a fog darker on
    // the left.
    ui_.image(std::string(kArt) + "background", {0, 0, ui_.width(), ui_.height()});
    if (tab == Tab::Base || tab == Tab::Info) {
        // The street through a fog darker on the left (the Base tab's
        // character stands in it).
        ui_.image(std::string(kArt) + "cm_fogging", {0, 0, ui_.width(), ui_.height()});
    } else {
        ui_.fill({0, 0, ui_.width(), ui_.height()}, UiColor{0, 0, 0, 0.93f});
    }
    if (model_picture) {
        ui_.texture(*model_picture, model_rect());
    }
    spots_.clear();
    buttons_.clear();
    draw_header(character);
    switch (tab) {
    case Tab::Sheet: draw_sheet(character); break;
    case Tab::Info: draw_info(character); break;
    case Tab::QuestLog: draw_quests(character); break;
    case Tab::Base: draw_base(character); break;
    }
}

void CharacterSheet::draw_header(const sim::Character& character) {
    ui_.image(std::string(kArt) + "cm_topbar", {0, 0, X(1280), Y(120)});
    // Its template's ClanIcon ("cm_clan_symbol_ventrue").
    const std::string icon = lower(sim::template_field(character.rules(), character.clan_template(), "ClanIcon"));
    if (!icon.empty()) {
        ui_.image(std::string(kArt) + icon, {X(15), Y(7), X(80), Y(60)});
    }
    if (const render::UiFont* f = font("Vamp_MainFont", 20)) {
        if (creation) {
            // "Name:" and the name being typed.
            ui_.text(*f, X(94), Y(45), "Name:", kNameLabel);
            const float w = ui_.text(*f, X(222), Y(45), name, kTitle);
            if (typing_name) {
                ui_.text(*f, X(222) + w, Y(45), "_", kTitle);
            }
        } else {
            ui_.text(*f, X(96), Y(45), name, kTitle);
        }
    }
    if (const render::UiFont* f = font("Vamp_MainFont", 16)) {
        for (const auto& [label, cx] : {std::pair{"Humanity", 738.0f}, {"Masquerade", 1120.0f}}) {
            if (creation && label[0] == 'M') {
                continue; // Not in creation (footage).
            }
            ui_.text(*f, std::round(X(cx) - ui_.text_width(*f, label) * 0.5f), Y(29), label, kTitle);
        }
    }
    // Pointed at on the Sheet tab, they tell of themselves; pressed on any
    // tab, they click (OpenBL's areas: the title and the bubbles or masks
    // under it).
    spots_.push_back({X(627), Y(14), X(849), Y(56), Described::Kind::Humanity, {}});
    if (!creation) {
        spots_.push_back({X(990), Y(14), X(1245), Y(74), Described::Kind::Masquerade, {}});
    }
    // Humanity: ten bubbles; the Masquerade: the bar's five masks, struck
    // through one by one as it is broken.
    const int humanity = character.current("Humanity");
    for (int i = 0; i < 10; ++i) {
        const float cx = 637 + 22.4f * static_cast<float>(i);
        ui_.image(std::string(kArt) + (i < humanity ? "cm_bubble_filled" : "cm_bubble_empty"),
                  {X(cx - kBubbleW * 0.5f), Y(44 - kBubbleH * 0.5f), X(kBubbleW), Y(kBubbleH)});
    }
    const int broken = std::clamp(character.current("Masquerade"), 0, 5);
    for (int i = 0; i < broken; ++i) {
        const float cx = 1012 + 52.5f * static_cast<float>(i);
        ui_.image(std::string(kArt) + "cm_masquerade_strike", {X(cx - 20), Y(56 - 15), X(40), Y(30)});
    }
    if (const render::UiFont* f = font("Vamp_Small", 14)) {
        for (const TabPlace& t : creation ? std::span<const TabPlace>(kCreationTabs) : std::span<const TabPlace>(kTabs)) {
            ui_.text(*f, X(t.x), Y(kTabBaseline), t.text, t.tab == tab ? kTabOn : kTab);
        }
    }
}

void CharacterSheet::draw_sheet(const sim::Character& character) {
    const render::UiFont* label = font("Vamp_Small", 14);
    const render::UiFont* column = font("Vamp_MainFont", 16);
    if (!label || !column) {
        return;
    }
    const auto& rules = character.rules();
    rows_.clear();
    int current_group = 0;
    const auto row = [&](float col, float y, std::string_view stat) {
        const formats::StatDef* def = rules.stat(stat);
        const std::string text = def ? def->name : std::string(stat);
        const float x = X(col);
        const float w = ui_.text_width(*label, text);
        const bool lit = hovered_ && hovered_->kind == Described::Kind::Feat && feeds(character, hovered_->name, stat);
        ui_.text(*label, x, Y(y + 8), text, lit ? kReferenced : kLabel);
        // The leader: a grey line from the name to the bubbles.
        ui_.fill({x + w + X(2), Y(y + 7), X(col + kLeaderEnd) - (x + w + X(2)), std::max(1.0f, Y(1))}, kLeader);
        const auto value = character.stat(stat);
        bubbles(col + kFirstBubble, y, 5, value ? value->current : 0, value ? value->base : 0);
        rows_.push_back({x, Y(y - 12), X(col + kFirstBubble + 4 * kBubbleStep + kBubbleW * 0.5f), Y(y + 12),
                         std::string(stat), current_group});
    };
    // In creation the headings tell the points left to spend (client.dll
    // 0x1017f470): a group's own, "Physical(1)", and a section's the sum of
    // its groups', "Attributes(3)"; none left, the plain name.
    const auto with_points = [&](std::string_view text, int first, int count) {
        int left = 0;
        for (int i = 0; creation && i < count; ++i) {
            left += creation->points(static_cast<sim::Pool>(first + i));
        }
        return left > 0 ? std::string(text) + "(" + std::to_string(left) + ")" : std::string(text);
    };
    const auto group = [&](const Group (&groups)[3], float title_y, float columns_y, float first_row) {
        for (int c = 0; c < 3; ++c) {
            current_group = (&groups[0] == &kAttributes[0] ? 0 : 3) + c;
            const std::string heading = with_points(groups[c].title, current_group, 1);
            const float w = ui_.text_width(*column, heading);
            // Lit while one of its stats is pointed at (SetHoverCategory, 0x10182100).
            // Or marked by an Accept that found points in it (0x10182230).
            const bool lit = (hovered_ && hovered_->kind == Described::Kind::Stat && hovered_->group == current_group) ||
                             (creation && marked_[static_cast<std::size_t>(current_group)]);
            ui_.text(*column, std::round(X(kColumns[c] + 152) - w * 0.5f), Y(columns_y), heading,
                     lit ? kReferenced : kTitle);
            for (int r = 0; r < 4 && groups[c].stats[r]; ++r) {
                row(kColumns[c], first_row + 27.0f * static_cast<float>(r), groups[c].stats[r]);
            }
        }
        (void)title_y;
    };
    title(502, 52, 968, 110, with_points("Attributes", 0, 3));
    group(kAttributes, 110, 140, 156.5f);
    title(502, 52, 968, 251, with_points("Abilities", 3, 3));
    group(kAbilities, 251, 281, 296);
    title(502, 52, 968, 417, with_points("Disciplines", 6, 1), creation && marked_[6]);
    // The disciplines it has, three to a row.
    std::vector<std::string> disciplines;
    for (const auto& category : rules.stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        for (const auto& d : category.stats) {
            const auto value = character.stat(d.internal_name);
            // From a rating of 0 up (client.dll 0x1017f9d3).
            if (!d.disabled && !sim::hidden_on_sheet(d) && value && value->current >= 0) {
                disciplines.push_back(d.internal_name);
            }
        }
    }
    current_group = 6;
    // Two rows as the original's; a mod's disciplines can make more, closer
    // together, above the description.
    const std::size_t discipline_rows = (disciplines.size() + 2) / 3;
    const float first_row = discipline_rows > 2 ? 436.0f : 441.0f;
    const float row_step = discipline_rows > 2 ? 36.0f / static_cast<float>(discipline_rows - 1) : 27.0f;
    for (std::size_t i = 0; i < disciplines.size(); ++i) {
        row(kColumns[i % 3], first_row + row_step * static_cast<float>(i / 3), disciplines[i]);
    }

    // The description box (empty until a stat is pointed at).
    art("infowindow", -150, 477);
    draw_description(character);

    // Feats.
    art("featwindow", 960, 94);
    const render::UiFont* big = font("Vamp_MainFont", 20);
    if (big) {
        ui_.text(*big, std::round(X(1117) - ui_.text_width(*big, "Feats") * 0.5f), Y(118), "Feats", kTitle);
    }
    // The original's places; with feats of a mod's (their "SheetGroup") the
    // groups follow one another, closer if they must be to fit.
    std::vector<FeatGroup> groups(std::begin(kFeats), std::end(kFeats));
    std::size_t feat_count = 0, added_feats = 0;
    for (FeatGroup& g : groups) {
        for (const formats::FeatDef& f : rules.feats) {
            if (formats::iequals(f.sheet_group, g.title) &&
                std::none_of(g.feats.begin(), g.feats.end(),
                             [&](const auto& has) { return formats::iequals(has.second, f.internal_name); })) {
                g.feats.emplace_back(f.name.empty() ? f.internal_name : f.name, f.internal_name);
                ++added_feats;
            }
        }
        feat_count += g.feats.size();
    }
    // A group's title to its first feat is 20, and 24 from its last one to
    // the next title.
    const float feat_step =
        added_feats == 0 ? kFeatStep
                         : std::min(kFeatStep, (kFeatsBottom - kFeatTitles[0] - 20.0f * 4 - 24.0f * 3) /
                                                   static_cast<float>(feat_count - groups.size()));
    float next_title = kFeatTitles[0];
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const float ty = added_feats == 0 ? kFeatTitles[g] : next_title;
        next_title = ty + 20 + feat_step * static_cast<float>(groups[g].feats.size() - 1) + 24;
        ui_.text(*column, std::round(X(1117) - ui_.text_width(*column, groups[g].title) * 0.5f), Y(ty), groups[g].title,
                 kTitle);
        for (std::size_t i = 0; i < groups[g].feats.size(); ++i) {
            const auto& [shown, internal] = groups[g].feats[i];
            // "%s ~ %d", or "%s ~ %d (+%d)" with the sum of the feat's
            // Display2nd stats, Potence's and Fortitude's automatic successes
            // (client.dll 0x10181de0); a feat that is not what its stats'
            // base values make it, or has such a sum, in blue (the label's
            // flag at +0xc3, 0x10181e64: pure blue in the original's frames).
            const int value = character.shown_trait(internal).value_or(0), second = character.feat_second(internal);
            const std::string text = shown + " ~ " + std::to_string(value) +
                                     (second != 0 ? " (+" + std::to_string(second) + ")" : std::string());
            const bool changed = second != 0 || character.feat_base(internal).value_or(value) != value;
            const float w = ui_.text_width(*label, text), baseline = ty + 20 + feat_step * static_cast<float>(i);
            // Lit while a stat it is made of is pointed at (0x1017cc04).
            const bool lit = hovered_ && hovered_->kind == Described::Kind::Stat && feeds(character, internal, hovered_->name);
            ui_.text(*label, std::round(X(1117) - w * 0.5f), Y(baseline), text,
                     lit ? kReferenced : changed ? kChanged : kLabel);
            spots_.push_back({std::round(X(1117) - w * 0.5f) - X(4), Y(baseline - 13), std::round(X(1117) + w * 0.5f) + X(4),
                              Y(baseline + 4), Described::Kind::Feat, internal});
        }
    }

    if (creation) {
        // Creation's buttons (CharEditStatsPanel, 0x1017ef00, 0x1017f290,
        // 0x1017f1d0; no experience yet): Auto-Spend Points until a point is
        // spent, Reset Stats in its place after; Turn AutoLevel On above them
        // once every point is spent. The numbers are UIMiscStrs' help texts.
        if (skip_intro) {
            // A box to tick and UIMiscStrs' 31, "Skip Intro" (32 its help).
            const std::string label = misc(character, 31, "Skip Intro");
            const render::UiFont* f = font("Vamp_Small", 14);
            const float size = 13, x = kButtonsX0 + 4, y = kSkipIntroY + 5;
            ui_.fill({X(x), Y(y), X(size), Y(size)}, kListEdge);
            ui_.fill({X(x) + 1, Y(y) + 1, X(size) - 2, Y(size) - 2}, kListBack);
            if (*skip_intro) {
                ui_.fill({X(x + 3), Y(y + 3), X(size - 6), Y(size - 6)}, kListText);
            }
            if (f) {
                ui_.text(*f, X(x + size + 8), Y(kSkipIntroY + 16), label, kText);
            }
            buttons_.push_back({X(kButtonsX0), Y(kSkipIntroY), X(kButtonsX1), Y(kSkipIntroY + kButtonH)});
            spots_.push_back({X(kButtonsX0), Y(kSkipIntroY), X(kButtonsX1), Y(kSkipIntroY + kButtonH),
                              Described::Kind::Help, label, 32});
        }
        if (creation->points_left() <= 0) {
            button(kButtonsX0, kAutoLevelY, kButtonsX1, kAutoLevelY + kButtonH,
                   creation->autolevel() ? misc(character, 21, "Turn AutoLevel Off")
                                         : misc(character, 20, "Turn AutoLevel On"),
                   creation->autolevel() ? 23 : 24);
        }
        if (creation->offers_reset()) {
            button(kButtonsX0, kResetY, kButtonsX1, kResetY + kButtonH, misc(character, 16, "Reset Stats"), 26);
        } else {
            button(kButtonsX0, kResetY, kButtonsX1, kResetY + kButtonH, misc(character, 22, "Auto-Spend Points"), 25);
        }
        button(kButtonsX0, kAcceptY, kAcceptX1, kAcceptY + kButtonH, misc(character, 6, "Accept"), 29);
        button(kCancelX0, kAcceptY, kButtonsX1, kAcceptY + kButtonH, misc(character, 5, "Cancel"), 28);
        return;
    }
    // Experience and the buttons.
    if (column) {
        ui_.text(*column, std::round(X(1125) - ui_.text_width(*column, "Experience") * 0.5f), Y(590), "Experience",
                 kTitle);
    }
    art("experience", 970.5f, 588.8f);
    if (const render::UiFont* f = font("Vamp_MainFont", 26)) {
        const std::string xp = std::to_string(std::max(0, character.current("Experience")));
        ui_.text(*f, std::round(X(1129) - ui_.text_width(*f, xp) * 0.5f), Y(628), xp, kTitle);
    }
    // strings.txt UIMiscStrs 20 and 21, by the switch.
    const bool autolevel = advancement && advancement->autolevel;
    button(1000, 650, 1259, 673,
           autolevel ? misc(character, 21, "Turn AutoLevel Off") : misc(character, 20, "Turn AutoLevel On"),
           autolevel ? 23 : 24);
    button(1000, 680, 1122, 703, misc(character, 6, "Accept"), 29);
    button(1136, 680, 1259, 703, misc(character, 5, "Cancel"), 27);
}

void CharacterSheet::button(float x0, float y0, float x1, float y1, std::string_view text, int help) {
    buttons_.push_back({X(x0), Y(y0), X(x1), Y(y1)});
    if (help >= 0) {
        spots_.push_back({X(x0), Y(y0), X(x1), Y(y1), Described::Kind::Help, std::string(text), help});
    }
    const render::UiFont* label = font("Vamp_Small", 14);
    const UiColor edge = UiColor::rgba8(96, 96, 96);
    ui_.fill({X(x0), Y(y0), X(x1) - X(x0), 1}, edge);
    ui_.fill({X(x0), Y(y1), X(x1) - X(x0), 1}, edge);
    ui_.fill({X(x0), Y(y0), 1, Y(y1) - Y(y0)}, edge);
    ui_.fill({X(x1), Y(y0), 1, Y(y1) - Y(y0) + 1}, edge);
    if (label) {
        ui_.text(*label, std::round(X((x0 + x1) * 0.5f) - ui_.text_width(*label, text) * 0.5f), Y(y1 - 7), text, kButton);
    }
}

float CharacterSheet::list_top(int list) const {
    return kLists[list].y - (edit_histories ? kListsRaised : 0.0f);
}

std::vector<CharacterSheet::Choice> CharacterSheet::list_choices(int list, const sim::Character& character) const {
    const sim::Rules& rules = character.rules();
    std::vector<Choice> out;
    if (list == 0) {
        for (const int number : rules.playable_clans()) {
            // Shown by its template's Name.
            const std::string name = rules.clan_template(number);
            std::string shown(rules.clan_name(number));
            for (const auto& t : rules.templates) {
                if (formats::iequals(t.template_name, name) && !t.name.empty()) {
                    shown = t.name;
                }
            }
            out.push_back({name, std::move(shown), number});
        }
    } else if (list == 1) {
        out = {{"Male", "Male", 1}, {"Female", "Female", 0}};
    } else {
        out.push_back({"None", "None", -1});
        for (int i = 0; i < static_cast<int>(rules.histories.size()); ++i) {
            if (character.history_allowed(i)) {
                const std::string& name = rules.histories[static_cast<std::size_t>(i)].name;
                out.push_back({name, name, i});
            }
        }
    }
    return out;
}

void CharacterSheet::scroll(int lines) {
    if (creation && tab == Tab::Base && !open_list_) {
        base_first_ = std::clamp(base_first_ + lines, 0, base_last_);
    }
}

void CharacterSheet::drag(float y, bool held) {
    if (!held || tab != Tab::Base || base_last_ <= 0) {
        base_drag_.reset();
    }
    if (!base_drag_) {
        return;
    }
    const float room = Y(kBarBottom - kBarTop - 2 * kBarArrow - base_thumb().length);
    const float moved = (y - base_drag_->y) / room * static_cast<float>(base_last_);
    base_first_ = std::clamp(base_drag_->first + static_cast<int>(std::lround(moved)), 0, base_last_);
}

CharacterSheet::Thumb CharacterSheet::base_thumb() const {
    const float track = kBarBottom - kBarTop - 2 * kBarArrow;
    // About fifteen lines show at a time.
    const float length = std::max(track * 15.0f / static_cast<float>(15 + base_last_), 2 * kBarArrow);
    const float share = base_last_ > 0 ? static_cast<float>(base_first_) / static_cast<float>(base_last_) : 0.0f;
    return {kBarTop + kBarArrow + (track - length) * share, length};
}

std::vector<CharacterSheet::TextLine> CharacterSheet::base_text(const sim::Character& character, int& history_line) const {
    const render::UiFont* head = font("Vamp_MainFont", 26);
    const render::UiFont* body = font("Vamp_Dialog_Base", 15);
    std::vector<TextLine> lines;
    history_line = 0;
    if (!head || !body) {
        return lines;
    }
    const auto add = [&](const std::string& name, std::string_view text) {
        if (!lines.empty()) {
            lines.back().advance = 34; // Room above the next heading.
        }
        lines.push_back({head, name, 20, true});
        // Its own line breaks kept, less the file's indentation.
        while (!text.empty()) {
            const std::size_t end = std::min(text.find('\n'), text.size());
            std::string_view part = text.substr(0, end);
            text.remove_prefix(std::min(end + 1, text.size()));
            const std::size_t from = part.find_first_not_of(" \t\r");
            if (from == std::string_view::npos) {
                continue;
            }
            part = part.substr(from, part.find_last_not_of(" \t\r") + 1 - from);
            for (std::string& line : ui_.wrap(*body, part, X(580))) {
                lines.push_back({body, std::move(line), 15, false});
            }
        }
    };
    // The clan's (clandoc000.txt).
    for (const auto& c : character.rules().templates) {
        if (formats::iequals(c.template_name, character.clan_template()) && !c.description.empty()) {
            add(c.name.empty() ? character.clan() : c.name, c.description);
            break;
        }
    }
    // The history's (histories000.txt), where there are histories to choose.
    const auto& all = character.rules().histories;
    if (const int h = character.history(); edit_histories && h >= 0 && h < static_cast<int>(all.size())) {
        const formats::HistoryDef& def = all[static_cast<std::size_t>(h)];
        if (!def.description.empty()) {
            history_line = static_cast<int>(lines.size());
            add(def.name, def.description);
        }
    }
    return lines;
}

void CharacterSheet::draw_base(const sim::Character& character) {
    // The clan and gender, each a title over a white list; the clan's
    // description in its box; Next. (The character standing on the street
    // is not drawn yet.)
    const render::UiFont* item = ui_.face("Tahoma", static_cast<int>(std::lround(16 * ui_.height() / 720.0f)), 0);
    // A box: a thin beige edge round a dark fill.
    auto box = [&](float y0, float h, UiColor fill) {
        ui_.fill({X(kListX0) - 1, Y(y0) - 1, X(kListX1) - X(kListX0) + 2, Y(h) + 2}, kListEdge);
        ui_.fill({X(kListX0), Y(y0), X(kListX1) - X(kListX0), Y(h)}, fill);
    };
    auto list = [&](float top, std::string_view value) {
        box(top, kListH, kListBack);
        if (item) {
            ui_.text(*item, X(kListX0 + 6), Y(top + 17), value, kListText);
        }
        // The arrow: a small beige triangle pointing down.
        const float cx = kListX1 - 12, cy = top + 9;
        for (int row = 0; row < 5; ++row) {
            const float half = 5.0f - static_cast<float>(row);
            ui_.fill({X(cx - half), Y(cy + static_cast<float>(row)), X(2 * half), Y(1) + 1}, kListText);
        }
    };
    const int values[] = {character.current("Clan"), character.current("Gender"), character.history()};
    for (int l = 0; l < (edit_histories ? 3 : 2); ++l) {
        title(343, 45, 655, list_top(l) - 17, kLists[l].title);
        std::string shown;
        for (const Choice& c : list_choices(l, character)) {
            if (c.value == values[l]) {
                shown = c.shown;
            }
        }
        if (l == 0 && shown.empty()) {
            // A clan the list does not offer (Prelude I's questions make a
            // Caitiff): the box names it all the same, its text set from the
            // character's clan and not from the list (client.dll 0x10177269).
            shown = character.clan();
            for (const auto& t : character.rules().templates) {
                if (formats::iequals(t.template_name, character.clan_template()) && !t.name.empty()) {
                    shown = t.name;
                }
            }
        }
        list(list_top(l), shown);
    }
    // The clan's description, then the history's.
    art("infowindow3", 24, 428);
    int history_line = 0;
    const std::vector<TextLine> lines = base_text(character, history_line);
    base_last_ = 0;
    float below = kBaseTextTop; // The last line's baseline, from `base_last_` on.
    for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
        below += lines[i].advance;
    }
    while (below > kBaseTextBottom && base_last_ + 1 < static_cast<int>(lines.size())) {
        below -= lines[static_cast<std::size_t>(base_last_++)].advance;
    }
    if (base_clan_ != character.clan_template()) {
        base_first_ = 0;
    } else if (base_history_ != character.history()) {
        base_first_ = history_line;
    }
    base_clan_ = character.clan_template();
    base_history_ = character.history();
    base_first_ = std::clamp(base_first_, 0, base_last_);
    float y = kBaseTextTop;
    for (std::size_t i = static_cast<std::size_t>(base_first_); i < lines.size() && y <= kBaseTextBottom; ++i) {
        ui_.text(*lines[i].font, X(lines[i].heading ? 48.0f : 49.0f), Y(y), lines[i].text, lines[i].heading ? kTitle : kText);
        y += lines[i].advance;
    }
    if (base_last_ > 0) {
        ui_.fill({X(kBarX), Y(kBarTop), X(kBarW), Y(kBarBottom - kBarTop)}, kListBack);
        const Thumb t = base_thumb();
        ui_.fill({X(kBarX + 2), Y(t.top), X(kBarW - 4), Y(t.length)}, kListEdge);
        // The arrows: small triangles, as the lists' are.
        for (int row = 0; row < 5; ++row) {
            const float half = 5.0f - static_cast<float>(row), cx = kBarX + kBarW / 2, r = static_cast<float>(row);
            ui_.fill({X(cx - half), Y(kBarTop + 8 - r), X(2 * half), Y(1) + 1}, kListText);
            ui_.fill({X(cx - half), Y(kBarBottom - 9 + r), X(2 * half), Y(1) + 1}, kListText);
        }
    }
    button(1126, 675, 1262, 699, misc(character, 15, "Next"));
    // An open list, over the rest.
    if (open_list_ && item) {
        const std::vector<Choice> choices = list_choices(*open_list_, character);
        const float top = choices_top(list_top(*open_list_), choices.size());
        box(top, kListH * static_cast<float>(choices.size()), kListBack);
        for (std::size_t i = 0; i < choices.size(); ++i) {
            const float y0 = top + kListH * static_cast<float>(i);
            const bool chosen = choices[i].value == values[*open_list_];
            if (chosen) {
                ui_.fill({X(kListX0), Y(y0), X(kListX1) - X(kListX0), Y(kListH)}, kListChosen);
            }
            ui_.text(*item, X(kListX0 + 6), Y(y0 + 17), choices[i].shown, chosen ? kTitle : kListText);
        }
    }
}

void CharacterSheet::draw_info(const sim::Character& character) {
    title(342, 45, 657, 119, "Info");
    art("infowindow2", 30, 141);
    // The clan's advantage and penalty (clandoc000.txt).
    const std::string clan = character.clan();
    const formats::CharTemplate* t = nullptr;
    // (clandoc000.txt names each player template twice: its stats, then a
    // text-only entry with these.)
    for (const auto& c : character.rules().templates) {
        if (formats::iequals(c.template_name, character.clan_template()) && !c.short_description.empty()) {
            t = &c;
        }
    }
    if (const render::UiFont* f = font("Vamp_Small", 18)) {
        ui_.text(*f, X(50), Y(193), "Clan: " + (t ? t->name : clan), kText);
    }
    if (const render::UiFont* f = font("Vamp_Dialog_Base", 15); f && t) {
        ui_.text(*f, X(53), Y(218), t->short_description, kText);
        ui_.text(*f, X(53), Y(280), t->short_penalty, kText);
    }
    // The history's, while histories are chosen (client.dll 0x1017be34: 100
    // and 135 of 768 under the clan's penalty's place).
    if (edit_histories) {
        const auto& all = character.rules().histories;
        const formats::HistoryDef* h = character.history() >= 0 && character.history() < static_cast<int>(all.size())
                                           ? &all[static_cast<std::size_t>(character.history())]
                                           : nullptr;
        if (const render::UiFont* f = font("Vamp_Small", 18)) {
            ui_.text(*f, X(50), Y(349), std::string("History: ") + (h ? h->name : "None"), kText);
        }
        if (const render::UiFont* f = font("Vamp_Dialog_Base", 15); f && h) {
            float y = 374;
            for (const std::string* text : {&h->short_description, &h->short_penalty_description}) {
                for (const std::string& line : ui_.wrap(*f, *text, X(600))) {
                    ui_.text(*f, X(53), Y(y), line, kText);
                    y += 15;
                }
                y = std::max(y, 407.0f);
            }
        }
    }
    const render::UiFont* label = font("Vamp_Small", 14);
    if (label) {
        const UiColor edge = UiColor::rgba8(96, 96, 96);
        ui_.fill({X(1136), Y(680), X(123), 1}, edge);
        ui_.fill({X(1136), Y(703), X(123), 1}, edge);
        ui_.fill({X(1136), Y(680), 1, Y(23)}, edge);
        ui_.fill({X(1259), Y(680), 1, Y(24)}, edge);
        ui_.text(*label, std::round(X(1197) - ui_.text_width(*label, "Accept") * 0.5f), Y(696), "Accept", kButton);
    }
}

void CharacterSheet::draw_quests(const sim::Character& character) {
    const render::UiFont* label = font("Vamp_Small", 14);
    if (!label) {
        return;
    }
    // The regions, the one being played lit.
    for (std::size_t i = 0; i < std::size(kQuestRegions); ++i) {
        ui_.text(*label, X(kQuestRegionX + kQuestRegionStep * static_cast<float>(i)), Y(kQuestRegionBaseline),
                 kQuestRegions[i].second, region == kQuestRegions[i].first ? kTabOn : kTab);
    }
    title(403, 47, 780, 142, "Active Quests");
    title(1034, 815, 1270, 142, "Completed");
    title(1034, 815, 1270, 431, "Failed");
    // As the original sizes them (QuestLogPanel, client.dll 0x10188b05,
    // 0x10188da7, 0x10189058): the failed box's last two rows of art, a
    // magenta line, left out.
    art("activequestwindow", 33, 165, 600, 562);
    art("completedquest", 808, 165, 363, 256);
    art("failedquest", 808, 454, 363, 254);
    // The boxes' scroll buttons: the art points down; the top ones are it
    // turned over ("_up" is the button not pressed).
    for (const QuestBox& b : kQuestBoxes) {
        for (const auto& [y, top] : {std::pair{b.up_y, true}, std::pair{b.down_y, false}}) {
            ui_.image(std::string(kArt) + "cm_dropdownbutton_up", {X(b.button_x - 8), Y(y - 7), X(16), Y(14)}, {},
                      top ? UiRect{0, 1, 1, -1} : UiRect{0, 0, 1, 1});
        }
    }
    // This region's quests, title then the state's text: the active ones in
    // the big box, finished ones (success or failure) in the others (every
    // box the same, 0x101898c0). Each
    // box shows the lines that fit from its scroll position.
    const render::UiFont* head = font("Vamp_Small", 16);
    const render::UiFont* body = font("Vamp_Dialog_Base", 15);
    if (!head || !body) {
        return;
    }
    struct Line {
        const render::UiFont* font;
        std::string text;
        float advance; // To the next line.
        UiColor colour;
    };
    std::array<std::vector<Line>, 3> lines;
    // Newest first: by the journal's order, highest first (0x10189890).
    std::vector<std::pair<std::string, int>> listed(character.quests.begin(), character.quests.end());
    const auto order_of = [&](const std::string& t) {
        const auto it = character.quest_order.find(t);
        return it == character.quest_order.end() ? 0 : it->second;
    };
    std::stable_sort(listed.begin(), listed.end(),
                     [&](const auto& a, const auto& b) { return order_of(a.first) > order_of(b.first); });
    for (const auto& [title_text, state] : listed) {
        const formats::Quest* q = character.rules().quest(title_text);
        if (!q || q->region != region) {
            continue;
        }
        const formats::QuestState* s = nullptr;
        for (const auto& st : q->states) {
            if (st.id == state) {
                s = &st;
            }
        }
        const std::string heading = q->display_name.empty() ? q->title : q->display_name;
        const bool done = s && formats::iequals(s->type, "success");
        const bool failed = s && formats::iequals(s->type, "failure");
        const std::size_t box = failed ? 2 : done ? 1 : 0;
        auto& out = lines[box];
        const bool fresh = character.quests_new.contains(title_text);
        out.push_back({head, heading, 18, fresh ? kQuestNewTitle : kQuestSeen});
        if (s) {
            // Its own line breaks kept (Prelude II's riddle, "In the beginning").
            for (std::string_view rest = s->description;;) {
                const std::size_t end = rest.find('\n');
                std::string_view part = rest.substr(0, end);
                part = part.substr(0, part.find_last_not_of(" \t\r") + 1);
                for (const std::string& line : ui_.wrap(*body, part, X(kQuestBoxes[box].width))) {
                    out.push_back({body, line, 17, fresh ? kQuestNewText : kQuestSeen});
                }
                if (end == std::string_view::npos) {
                    break;
                }
                rest.remove_prefix(end + 1);
            }
        }
        out.back().advance += 8;
    }
    for (std::size_t box = 0; box < lines.size(); ++box) {
        const QuestBox& b = kQuestBoxes[box];
        auto& first = quest_scroll_[box];
        first = std::clamp(first, 0, std::max(0, static_cast<int>(lines[box].size()) - 1));
        float y = b.top;
        for (std::size_t i = static_cast<std::size_t>(first); i < lines[box].size() && y <= b.bottom; ++i) {
            ui_.text(*lines[box][i].font, X(b.x), Y(y), lines[box][i].text, lines[box][i].colour);
            y += lines[box][i].advance;
        }
        quest_more_[box] = y > b.bottom;
    }
}

} // namespace openbl::ui
