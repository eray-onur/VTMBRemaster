#include "new_things.hpp"

#include "openbl/formats/vdata.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <iterator>
#include <utility>

namespace openbl::editor {

using modding::Choice;
using modding::TraitChange;

namespace {

constexpr ImVec4 kPale{0.62f, 0.62f, 0.66f, 1.0f};
constexpr const char* kTitles[] = {"New discipline", "New clan", "New history", "New feat", "New item", "New quest"};

float em(float n) { return ImGui::GetFontSize() * n; }

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string name_in(const std::vector<Choice>& all, const std::string& id, const char* none) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const Choice& c) { return c.id == id; });
    return it == all.end() ? none : it->name;
}

// A list to choose one of; a long one can be searched. `none`: what choosing
// nothing is called; null if something must be.
bool choose(const char* label, const std::vector<Choice>& all, std::string& id, std::string& search, const char* none = nullptr) {
    bool changed = false;
    if (ImGui::BeginCombo(label, name_in(all, id, none ? none : "Choose...").c_str(), ImGuiComboFlags_HeightLarge)) {
        if (all.size() > 12) {
            if (ImGui::IsWindowAppearing()) {
                search.clear();
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::InputTextWithHint("##find", "Find", &search);
        }
        if (none && ImGui::Selectable(none, id.empty())) {
            id.clear();
            changed = true;
        }
        for (const Choice& c : all) {
            if (all.size() > 12 && lower(c.name + " " + c.id).find(lower(search)) == std::string::npos) {
                continue;
            }
            if (ImGui::Selectable((c.name + "##" + c.id).c_str(), c.id == id)) {
                id = c.id;
                changed = true;
            }
            ImGui::SetItemTooltip("%s", c.id.c_str());
        }
        ImGui::EndCombo();
    }
    return changed;
}

// Boxes to tick, some in a row.
void tick(const std::vector<Choice>& all, std::vector<std::string>& ids, int columns) {
    if (!ImGui::BeginTable("ticks", columns, ImGuiTableFlags_SizingStretchSame, {em(34), 0})) {
        return;
    }
    for (const Choice& c : all) {
        ImGui::TableNextColumn();
        const auto it = std::find(ids.begin(), ids.end(), c.id);
        bool on = it != ids.end();
        if (ImGui::Checkbox((c.name + "##" + c.id).c_str(), &on)) {
            if (on) {
                ids.push_back(c.id);
            } else {
                ids.erase(it);
            }
        }
    }
    ImGui::EndTable();
}

// Rows of a trait and by how much it changes.
void changes(const char* title, const std::vector<Choice>& traits, std::vector<TraitChange>& all, std::string& search) {
    ImGui::TextUnformatted(title);
    std::optional<std::size_t> gone;
    for (std::size_t i = 0; i < all.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(em(18));
        choose("##trait", traits, all[i].trait, search);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(em(8));
        if (ImGui::InputInt("##by", &all[i].by)) {
            all[i].by = std::clamp(all[i].by, -20, 20);
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove")) {
            gone = i;
        }
        ImGui::PopID();
    }
    if (gone) {
        all.erase(all.begin() + static_cast<std::ptrdiff_t>(*gone));
    }
    ImGui::PushID(title);
    if (all.size() < 6 && ImGui::Button("Add one")) {
        all.push_back({"", 1});
    }
    ImGui::PopID();
}

void order(const char* label, const std::vector<Choice>& all, std::string& id, std::string& search) {
    ImGui::SetNextItemWidth(em(20));
    choose(label, all, id, search, "As the clan it starts from");
}

const std::vector<Choice> kAttributeOrders{{"Physical_Mental_Social", "Physical, Mental, Social"}, {"Physical_Social_Mental", "Physical, Social, Mental"},
                                           {"Mental_Physical_Social", "Mental, Physical, Social"}, {"Mental_Social_Physical", "Mental, Social, Physical"},
                                           {"Social_Physical_Mental", "Social, Physical, Mental"}, {"Social_Mental_Physical", "Social, Mental, Physical"}};
const std::vector<Choice> kAbilityOrders{
    {"Talents_Skills_Knowledges", "Talents, Skills, Knowledges"}, {"Talents_Knowledges_Skills", "Talents, Knowledges, Skills"},
    {"Skills_Talents_Knowledges", "Skills, Talents, Knowledges"}, {"Skills_Knowledges_Talents", "Skills, Knowledges, Talents"},
    {"Knowledges_Talents_Skills", "Knowledges, Talents, Skills"}, {"Knowledges_Skills_Talents", "Knowledges, Skills, Talents"}};
const std::vector<Choice> kGroups{{"Combat", "Combat"}, {"Covert", "Covert"}, {"Mental", "Mental"}, {"Soak", "Soak"}};
const std::vector<Choice> kRegions{{"main", "Main story"}, {"santamonica", "Santa Monica"}, {"downtown", "Downtown"}, {"hollywood", "Hollywood"}, {"chinatown", "Chinatown"}};
const std::vector<Choice> kTypes{{"incomplete", "Goes on"}, {"success", "Success"}, {"failure", "Failure"}};

} // namespace

void NewThings::open(Kind kind, const modding::ModProject& project) {
    kind_ = kind;
    open_ = true;
    own_id_ = false;
    mod_id_ = modding::suggested_id(project, "");
    choices_ = modding::template_choices(project);
    discipline_ = {};
    discipline_.changes = {{"", 1}};
    discipline_.powers = {""};
    clan_ = {};
    clan_.like = choices_.clans.empty() ? "" : choices_.clans.front().id;
    clan_.disciplines = {"", "", ""};
    clan_.changes = {{"", 1}, {"", -1}};
    clan_.questions = {"", "", ""};
    history_ = {};
    history_.changes = {{"", 1}, {"", -1}};
    feat_ = {};
    feat_.stats = {"", ""};
    item_ = {};
    quest_ = {};
    quest_.states = {{"", "incomplete", 0, 0}, {"", "success", 1, 0}};
}

void NewThings::head(std::string& id, std::string& name, std::string& text, const char* text_label) {
    ImGui::TextUnformatted("Name");
    ImGui::SetNextItemWidth(em(34));
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    if (ImGui::InputText("##name", &name) && !own_id_) {
        id = mod_id_;
        bool start = true;
        for (const char c : name) {
            const bool fits = std::isalnum(static_cast<unsigned char>(c)) != 0;
            if (fits && start) {
                id += '_';
            }
            if (fits) {
                id += start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            }
            start = !fits;
        }
    }
    ImGui::TextUnformatted("Id");
    ImGui::SetNextItemWidth(em(34));
    own_id_ = ImGui::InputText("##id", &id) || own_id_;
    ImGui::TextColored(kPale, "What scripts and saves call it. No other mod should have it.");
    if (text_label) {
        ImGui::TextUnformatted(text_label);
        ImGui::InputTextMultiline("##text", &text, {em(34), em(4.5f)}, ImGuiInputTextFlags_WordWrap);
    }
    ImGui::Separator();
}

void NewThings::discipline() {
    auto& d = discipline_;
    head(d.id, d.name, d.help, "What it is");
    int aimed = d.aimed ? 1 : 0;
    ImGui::RadioButton("Used on oneself", &aimed, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Aimed at others", &aimed, 1);
    d.aimed = aimed == 1;
    ImGui::PushItemWidth(em(12));
    if (d.aimed) {
        ImGui::TextUnformatted("The power each level starts from");
        for (std::size_t i = 0; i < d.powers.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(em(24));
            choose(("Level " + std::to_string(i + 1)).c_str(), choices_.powers, d.powers[i], search_);
            ImGui::PopID();
        }
        if (d.powers.size() < 5 && ImGui::Button("Another level")) {
            d.powers.emplace_back();
        }
        if (d.powers.size() > 1) {
            ImGui::SameLine();
            if (ImGui::Button("One less")) {
                d.powers.pop_back();
            }
        }
    } else {
        changes("What the first level adds; the second adds it twice, and so on", choices_.traits, d.changes, search_);
        ImGui::SliderInt("Levels", &d.levels, 1, 5);
        ImGui::InputInt("Seconds it lasts", &d.seconds);
        ImGui::SliderInt("Blood it costs", &d.blood, 0, 5);
        choose("Looks and sounds like", choices_.looks, d.like, search_);
        d.seconds = std::clamp(d.seconds, 1, 3600);
    }
    ImGui::PopItemWidth();
    ImGui::TextUnformatted("Clans that start with it");
    tick(choices_.clans, d.clans, 4);
}

void NewThings::clan() {
    auto& c = clan_;
    head(c.id, c.name, c.description, "What character creation says of it");
    ImGui::SetNextItemWidth(em(20));
    choose("Starts from", choices_.clans, c.like, search_);
    ImGui::SetItemTooltip("It takes this clan's bodies, starting equipment, feelings for others and automatic levels.");
    ImGui::TextUnformatted("Disciplines");
    for (std::size_t i = 0; i < c.disciplines.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (i > 0) {
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(em(11));
        choose("##discipline", choices_.disciplines, c.disciplines[i], search_, "None");
        ImGui::PopID();
    }
    changes("Bonus and penalty", choices_.traits, c.changes, search_);
    order("Attributes, best first", kAttributeOrders, c.attributes, search_);
    order("Abilities, best first", kAbilityOrders, c.abilities, search_);
    ImGui::TextUnformatted("Answers in character creation that lead to it, the first the most");
    for (std::size_t i = 0; i < c.questions.size(); ++i) {
        ImGui::PushID(static_cast<int>(100 + i));
        if (i > 0) {
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(em(11));
        choose("##question", choices_.questions, c.questions[i], search_, "None");
        ImGui::PopID();
    }
    ImGui::TextColored(kPale, "With the same three as another clan, the other is offered first.");
}

void NewThings::history() {
    auto& h = history_;
    head(h.id, h.name, h.description, "What character creation says of it; what it changes is added");
    changes("What it changes", choices_.traits, h.changes, search_);
    ImGui::TextUnformatted("Clans that can have it; none ticked: all");
    tick(choices_.clans, h.clans, 4);
    ImGui::Checkbox("Men", &h.male);
    ImGui::SameLine();
    ImGui::Checkbox("Women", &h.female);
    ImGui::Checkbox("Have character creation offer histories", &h.offer);
    ImGui::TextColored(kPale, "The game has histories but does not offer them. This turns them on for the mod\n(vchar_edit_histories in its cfg/autoexec.cfg), the game's own included.");
}

void NewThings::feat() {
    auto& f = feat_;
    head(f.id, f.name, f.help, "What it measures");
    ImGui::TextUnformatted("The stats it adds up");
    for (std::size_t i = 0; i < f.stats.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(em(20));
        choose("##stat", choices_.stats, f.stats[i], search_, "None");
        ImGui::PopID();
    }
    if (f.stats.size() < 4 && ImGui::Button("Another")) {
        f.stats.emplace_back();
    }
    ImGui::SetNextItemWidth(em(12));
    choose("Where the character sheet lists it", kGroups, f.group, search_, "Not on it");
}

void NewThings::item() {
    auto& i = item_;
    head(i.id, i.name, i.description, "Its text in the inventory");
    ImGui::SetNextItemWidth(em(20));
    if (choose("Starts from", choices_.items, i.like, search_)) {
        for (const Choice& c : choices_.items) {
            i.worth = c.id == i.like ? c.worth : i.worth;
        }
    }
    ImGui::SetItemTooltip("It is of this item's kind, with its model, picture, sounds and figures, until they are changed in its table.");
    ImGui::SetNextItemWidth(em(12));
    ImGui::InputInt("Worth", &i.worth, 5, 50);
    i.worth = std::max(i.worth, 0);
    ImGui::SetNextItemWidth(em(20));
    choose("Sold by", choices_.vendors, i.vendor, search_, "Nobody");
}

void NewThings::quest() {
    auto& q = quest_;
    std::string none;
    head(q.id, q.name, none, nullptr);
    ImGui::SetNextItemWidth(em(14));
    choose("Where the quest log has it", kRegions, q.region, search_);
    ImGui::TextUnformatted("Its steps, as the quest log tells them. Scripts and dialogue go to one by its number.");
    std::optional<std::size_t> gone;
    ImGui::BeginChild("steps", {em(36), em(18)}, ImGuiChildFlags_Borders);
    for (std::size_t i = 0; i < q.states.size(); ++i) {
        auto& s = q.states[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%zu", i + 1);
        ImGui::SameLine(em(2));
        ImGui::SetNextItemWidth(em(7));
        choose("##type", kTypes, s.type, search_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(em(5.5f));
        ImGui::InputInt("Experience", &s.experience);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(em(4.5f));
        ImGui::InputInt("$", &s.money, 0);
        s.experience = std::max(s.experience, 0);
        s.money = std::max(s.money, 0);
        if (q.states.size() > 1) {
            ImGui::SameLine();
            if (ImGui::Button("Remove")) {
                gone = i;
            }
        }
        ImGui::InputTextMultiline("##text", &s.description, {-FLT_MIN, em(3.2f)}, ImGuiInputTextFlags_WordWrap);
        ImGui::PopID();
    }
    if (ImGui::Button("Another step")) {
        q.states.emplace_back();
    }
    ImGui::EndChild();
    if (gone) {
        q.states.erase(q.states.begin() + static_cast<std::ptrdiff_t>(*gone));
    }
}

bool NewThings::draw() {
    if (!open_) {
        return false;
    }
    const char* title = kTitles[static_cast<int>(kind_)];
    if (!ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
    }
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {view->WorkSize.x, view->WorkSize.y});
    bool made = false;
    if (ImGui::BeginPopupModal(title, &open_, ImGuiWindowFlags_AlwaysAutoResize)) {
        switch (kind_) {
        case Kind::Discipline: discipline(); break;
        case Kind::Clan: clan(); break;
        case Kind::History: history(); break;
        case Kind::Feat: feat(); break;
        case Kind::Item: item(); break;
        case Kind::Quest: quest(); break;
        }
        ImGui::Separator();
        made = ImGui::Button("Make it", {em(7), 0});
        ImGui::SameLine();
        // (Escape while typing leaves the field, no more.)
        if (ImGui::Button("Cancel", {em(7), 0}) || (ImGui::IsKeyPressed(ImGuiKey_Escape) && ImGui::IsWindowFocused() && !ImGui::IsAnyItemActive())) {
            open_ = false;
        }
        if (!open_) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return made;
}

modding::Made NewThings::make(modding::ModProject& project) {
    const auto chosen = [](std::vector<std::string> all) {
        std::erase(all, "");
        return all;
    };
    modding::Made made;
    switch (kind_) {
    case Kind::Discipline: made = modding::add_discipline(project, discipline_); break;
    case Kind::Clan: {
        modding::NewClan c = clan_;
        c.disciplines = chosen(c.disciplines);
        c.questions = chosen(c.questions);
        made = modding::add_clan(project, c);
        break;
    }
    case Kind::History: made = modding::add_history(project, history_); break;
    case Kind::Feat: {
        modding::NewFeat f = feat_;
        f.stats = chosen(f.stats);
        made = modding::add_feat(project, f);
        break;
    }
    case Kind::Item: made = modding::add_item(project, item_); break;
    case Kind::Quest: made = modding::add_quest(project, quest_); break;
    }
    open_ = false;
    return made;
}

std::string NewThings::use_of(const modding::Made& made) const {
    switch (kind_) {
    case Kind::Feat: return "A dialogue's condition tests it as " + made.name + " 5";
    case Kind::Item: return "A script gives it with FindPlayer().GiveItem(\"" + made.name + "\")";
    case Kind::Quest: return "A script starts it with FindPlayer().SetQuest(\"" + made.name + "\", 1)";
    case Kind::Clan: return "Character creation offers it";
    case Kind::History: return "Character creation offers it, if histories are on";
    case Kind::Discipline: break;
    }
    return {};
}

} // namespace openbl::editor
