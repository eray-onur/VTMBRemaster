#include "dialogue_view.hpp"

#include "openbl/formats/text_encoding.hpp"
#include "openbl/game/dialogue.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <exception>
#include <utility>

namespace openbl::editor {

using formats::DlgLine;
using modding::DialogueTree;
using modding::Finding;
using Row = game::Dialogue::Row;

namespace {

constexpr ImVec4 kChanged{1.0f, 0.78f, 0.35f, 1.0f}, kNew{0.55f, 0.90f, 0.55f, 1.0f}, kError{0.95f, 0.50f, 0.50f, 1.0f},
    kPale{0.62f, 0.62f, 0.66f, 1.0f}, kNpc{0.62f, 0.80f, 1.0f, 1.0f};
constexpr std::size_t kMaxSteps = 100;
constexpr std::size_t kNone = static_cast<std::size_t>(-1);

float em(float n) { return ImGui::GetFontSize() * n; }

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// On one line, not too long to lay out.
std::string one_line(const std::string& value) {
    std::string s = formats::cp1252_to_utf8(value.substr(0, 160));
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    return s + (value.size() > 160 ? "..." : "");
}

// As a field can hold it: braces end one, and a tab or a new line slips the game's reader.
std::string as_field(const std::string& typed) {
    std::string s = formats::utf8_to_cp1252(typed);
    for (char& c : s) {
        c = c == '{' ? '(' : c == '}' ? ')' : c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    }
    return s;
}

bool same(const DlgLine& a, const DlgLine& b) {
    return a.male_text == b.male_text && a.female_text == b.female_text && a.next == b.next && a.condition == b.condition &&
           a.action == b.action && a.malkavian_text == b.malkavian_text;
}

Row row(const DlgLine& l) { return game::Dialogue::row_of(l); }

void wrapped(const ImVec4& colour, const std::string& s) {
    ImGui::PushTextWrapPos();
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    ImGui::TextUnformatted(s.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

} // namespace

DialogueView::DialogueView(std::string path, const std::string& was, const std::string& now, const modding::ModProject& project,
                           VoicePlayer& voices)
    : path_(std::move(path)), project_(project), voices_(voices), was_(formats::parse_dlg(was).lines),
      now_(formats::parse_dlg(now).lines), editable_(project.editable()) {
    for (std::size_t i = 0; i < was_.size(); ++i) {
        if (row(was_[i]) != Row::None) {
            before_.emplace(was_[i].index, i);
        }
    }
    rebuild();
    if (!tree_.npc.empty()) {
        chosen_ = tree_.npc.front().line;
    }
    steps_.push_back({now_, chosen_});
}

void DialogueView::rebuild() {
    tree_ = modding::tree_of(now_);
    if (chosen_ >= now_.size()) {
        chosen_ = tree_.npc.empty() ? kNone : tree_.npc.front().line;
    }
}

void DialogueView::changed_now() {
    typed_ = false;
    steps_.resize(at_ + 1);
    if (saved_ != kNone && saved_ > at_) {
        saved_ = kNone; // What was saved cannot be got back to.
    }
    rebuild();
    steps_.push_back({now_, chosen_});
    ++at_;
    if (steps_.size() > kMaxSteps) {
        steps_.erase(steps_.begin());
        --at_;
        saved_ = saved_ == 0 || saved_ == kNone ? kNone : saved_ - 1;
    }
}

void DialogueView::commit() {
    if (typed_) {
        changed_now();
    }
}

void DialogueView::undo() {
    commit();
    if (at_ > 0) {
        // Where the edit taken back was made.
        const std::size_t there = steps_[at_].chosen;
        now_ = steps_[--at_].lines;
        chosen_ = there < now_.size() ? there : steps_[at_].chosen;
        rebuild();
    }
}

void DialogueView::redo() {
    commit();
    if (at_ + 1 < steps_.size()) {
        now_ = steps_[++at_].lines;
        chosen_ = steps_[at_].chosen;
        rebuild();
    }
}

void DialogueView::show(int number) {
    for (std::size_t i = 0; i < now_.size(); ++i) {
        if (modding::number_of(now_[i]) == number && row(now_[i]) != Row::None) {
            choose(i);
            search_.clear();
            return;
        }
    }
}

void DialogueView::choose(std::size_t line) {
    chosen_ = line;
    link_search_.clear();
}

DialogueView::Change DialogueView::change_of(const DlgLine& l) const {
    const auto was = before_.find(l.index);
    return was == before_.end() ? Change::New : same(was_[was->second], l) ? Change::Same : Change::Changed;
}

std::string DialogueView::label_of(std::size_t line) const {
    const DlgLine& l = now_[line];
    switch (row(l)) {
    case Row::Start: return l.condition.empty() ? "Always" : "If " + one_line(l.condition);
    case Row::AutoLink: return "(leads on by itself)";
    case Row::AutoEnd: return "(ends by itself)";
    case Row::Npc: return l.index + "  " + one_line(l.male_text);
    default: return "\xE2\x80\xBA " + one_line(l.male_text) + (l.condition.empty() ? "" : "   [" + one_line(l.condition) + "]");
    }
}

void DialogueView::draw(const std::vector<Finding>& problems) {
    ImGui::SetNextItemWidth(em(14));
    ImGui::InputTextWithHint("##search", "Search in this dialogue", &search_);
    ImGui::SameLine();
    ImGui::Checkbox("Only what the mod changes", &only_changed_);
    if (editable_) {
        ImGui::SameLine();
        ImGui::BeginDisabled(at_ == 0 && !typed_);
        if (ImGui::Button("Undo")) {
            later([this] { undo(); });
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(at_ + 1 >= steps_.size());
        if (ImGui::Button("Redo")) {
            later([this] { redo(); });
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Add a line")) {
            later([this] {
                choose(modding::add_npc_line(now_));
                changed_now();
            });
        }
        ImGui::SetItemTooltip("Another line for the NPC to say");
        ImGui::SameLine();
        if (ImGui::Button("Add a start")) {
            later([this] {
                choose(modding::add_start(now_));
                changed_now();
            });
        }
        ImGui::SetItemTooltip("Another place for the conversation to begin at");
    }
    ImGui::BeginChild("tree", {ImGui::GetContentRegionAvail().x * 0.48f, 0}, ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    if (search_.empty() && !only_changed_) {
        draw_tree();
    } else {
        draw_found();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("line", {0, 0}, ImGuiChildFlags_Borders);
    draw_line(problems);
    ImGui::EndChild();
    if (edit_) {
        const auto edit = std::exchange(edit_, {});
        const modding::DialogueLines before = now_;
        try {
            edit();
        } catch (const std::exception& e) {
            now_ = before;
            problem_ = e.what();
        }
    }
}

void DialogueView::entry(std::size_t line, const std::string& label, bool open_ended) {
    const DlgLine& l = now_[line];
    const Change c = change_of(l);
    const bool npc = row(l) == Row::Npc;
    ImGui::PushStyleColor(ImGuiCol_Text, c == Change::New       ? kNew
                                         : c == Change::Changed ? kChanged
                                         : npc                  ? kNpc
                                         : open_ended           ? kPale
                                                                : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    if (ImGui::Selectable((label + "##" + std::to_string(line)).c_str(), chosen_ == line)) {
        choose(line);
    }
    ImGui::PopStyleColor();
}

void DialogueView::draw_found() {
    const std::string wanted = lower(formats::utf8_to_cp1252(search_));
    std::vector<std::size_t> found;
    const auto look = [&](std::size_t i) {
        const DlgLine& l = now_[i];
        if (only_changed_ && change_of(l) == Change::Same) {
            return;
        }
        for (const std::string* f : {&l.index, &l.male_text, &l.female_text, &l.condition, &l.action, &l.malkavian_text}) {
            if (lower(*f).find(wanted) != std::string::npos) {
                found.push_back(i);
                return;
            }
        }
    };
    for (const auto& n : tree_.npc) {
        look(n.line);
        std::for_each(n.replies.begin(), n.replies.end(), look);
    }
    std::for_each(tree_.starts.begin(), tree_.starts.end(), look);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(found.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const std::size_t line = found[static_cast<std::size_t>(i)];
            entry(line, (row(now_[line]) == Row::Npc ? "" : now_[line].index + "  ") + label_of(line));
        }
    }
    clipper.End();
    if (found.empty()) {
        ImGui::TextColored(kPale, "Nothing.");
    }
    if (only_changed_) {
        draw_gone();
    }
}

void DialogueView::draw_tree() {
    if (ImGui::TreeNodeEx("Where it starts", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const std::size_t s : tree_.starts) {
            draw_start(s);
        }
        const DialogueTree::Npc* first = tree_.find(1);
        if (first && ImGui::TreeNode("else", tree_.starts.empty() ? "At line 1" : "Else, at line 1")) {
            draw_npc(*first);
            ImGui::TreePop();
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNodeEx("All that the NPC says", tree_.starts.empty() ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
        for (const auto& n : tree_.npc) {
            draw_npc(n);
        }
        ImGui::TreePop();
    }
    draw_gone();
}

namespace {

// A node of the tree. The arrow opens it, a click on its text chooses it.
struct NodeState {
    bool open = false, clicked = false;
};
NodeState node(std::size_t id, const std::string& label, const ImVec4& colour, bool chosen, bool leaf) {
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    NodeState s;
    s.open = ImGui::TreeNodeEx(reinterpret_cast<const void*>(id + 1),
                               ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | (chosen ? ImGuiTreeNodeFlags_Selected : 0) |
                                   (leaf ? ImGuiTreeNodeFlags_Leaf : 0),
                               "%s", label.c_str());
    ImGui::PopStyleColor();
    s.clicked = ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen();
    return s;
}

} // namespace

void DialogueView::draw_npc(const DialogueTree::Npc& n) {
    const Change c = change_of(now_[n.line]);
    const NodeState s = node(n.line, label_of(n.line), c == Change::New ? kNew : c == Change::Changed ? kChanged : kNpc, chosen_ == n.line,
                             n.replies.empty());
    if (s.clicked) {
        choose(n.line);
    }
    if (s.open) {
        for (const std::size_t r : n.replies) {
            draw_reply(r);
        }
        ImGui::TreePop();
    }
}

void DialogueView::draw_reply(std::size_t line) {
    const DlgLine& l = now_[line];
    const Change c = change_of(l);
    const Row kind = row(l);
    const DialogueTree::Npc* to = kind == Row::AutoEnd ? nullptr : tree_.find(modding::link_of(l));
    const NodeState s = node(line, label_of(line) + (to || kind == Row::AutoEnd ? "" : modding::link_of(l) == 0 ? "   (ends)" : "   (leads nowhere)"),
                             c == Change::New       ? kNew
                             : c == Change::Changed ? kChanged
                             : kind == Row::Reply   ? ImGui::GetStyleColorVec4(ImGuiCol_Text)
                                                    : kPale,
                             chosen_ == line, !to);
    if (s.clicked) {
        choose(line);
    }
    if (s.open) {
        if (to) {
            draw_npc(*to); // Round and round, as far as it is opened.
        }
        ImGui::TreePop();
    }
}

void DialogueView::draw_start(std::size_t line) {
    const Change c = change_of(now_[line]);
    const DialogueTree::Npc* to = tree_.find(modding::link_of(now_[line]));
    const NodeState s = node(line, label_of(line) + (to ? "" : "   (leads nowhere: passed over)"),
                             c == Change::New ? kNew : c == Change::Changed ? kChanged : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                             chosen_ == line, !to);
    if (s.clicked) {
        choose(line);
    }
    if (s.open) {
        if (to) {
            draw_npc(*to);
        }
        ImGui::TreePop();
    }
}

void DialogueView::draw_gone() {
    std::vector<std::size_t> gone;
    for (const auto& [index, i] : before_) {
        if (std::none_of(now_.begin(), now_.end(), [&](const DlgLine& l) { return l.index == was_[i].index && row(l) != Row::None; })) {
            gone.push_back(i);
        }
    }
    if (gone.empty()) {
        return;
    }
    std::sort(gone.begin(), gone.end());
    if (ImGui::TreeNodeEx("gone", ImGuiTreeNodeFlags_DefaultOpen, "Removed by this mod")) {
        for (const std::size_t i : gone) {
            ImGui::PushID(static_cast<int>(i));
            if (editable_) {
                if (ImGui::SmallButton("Put back")) {
                    later([this, i] {
                        choose(modding::put_line(now_, was_[i]));
                        changed_now();
                    });
                }
                ImGui::SameLine();
            }
            ImGui::TextColored(kError, "%s  %s", was_[i].index.c_str(), one_line(was_[i].male_text).c_str());
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
}

bool DialogueView::text(const char* label, std::string& value, const char* hint, float lines, bool script) {
    ImGui::TextColored(kPale, "%s", label);
    std::string shown = formats::cp1252_to_utf8(value);
    ImGui::PushID(label);
    if (script) {
        ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.back(), 0.0f); // The fixed-width one.
    }
    const ImGuiInputTextFlags flags = editable_ ? 0 : ImGuiInputTextFlags_ReadOnly;
    bool edited = false;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (lines > 1) {
        edited = ImGui::InputTextMultiline("##text", &shown, {-FLT_MIN, ImGui::GetTextLineHeight() * lines + ImGui::GetStyle().FramePadding.y * 2},
                                           flags | ImGuiInputTextFlags_WordWrap);
    } else {
        edited = ImGui::InputTextWithHint("##text", hint, &shown, flags);
    }
    if (script) {
        ImGui::PopFont();
    }
    if (ImGui::IsItemDeactivatedAfterEdit() && !edit_) {
        later([this] { commit(); });
    }
    ImGui::PopID();
    if (edited) {
        value = as_field(shown);
        typed_ = true;
    }
    return edited;
}

void DialogueView::draw_line(const std::vector<Finding>& problems) {
    if (chosen_ >= now_.size()) {
        ImGui::TextColored(kPale, now_.empty() ? "Nothing is said yet. \"Add a line\" makes the first." : "Choose a line on the left.");
        return;
    }
    ImGui::PushID(static_cast<int>(chosen_));
    const std::size_t line = chosen_;
    const DlgLine& l = now_[line];
    const Row kind = row(l);
    const DialogueTree::Npc* of = tree_.around(line);
    const bool npc = of && of->line == line, start = !of && kind == Row::Start;
    ImGui::Text("%s %s", npc ? "The NPC's line" : start ? "Starting condition" : "Reply", l.index.c_str());
    if (of && !npc) {
        ImGui::SameLine();
        if (ImGui::SmallButton(("to line " + std::to_string(of->number)).c_str())) {
            choose(of->line);
        }
    }
    const Change c = change_of(l);
    if (editable_) {
        if (!npc) {
            const auto move = [&](const char* label, bool up) {
                ImGui::SameLine();
                if (ImGui::SmallButton(label)) {
                    later([this, line, up] {
                        if (const std::size_t to = modding::move_line(now_, line, up); to != line) {
                            choose(to);
                            changed_now();
                        }
                    });
                }
            };
            move("Up", true);
            move("Down", false);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) {
            later([this, line, back = of && !npc ? of->number : 0] {
                modding::remove_line(now_, line);
                chosen_ = kNone;
                rebuild();
                if (const auto* n = tree_.find(back)) {
                    chosen_ = n->line;
                }
                changed_now();
            });
        }
        if (npc) {
            ImGui::SetItemTooltip("With its replies");
        }
        if (c == Change::Changed) {
            ImGui::SameLine();
            if (ImGui::SmallButton("As without the mod")) {
                later([this, line] {
                    now_[line] = was_[before_.at(now_[line].index)];
                    changed_now();
                });
            }
        }
    }
    if (c == Change::New) {
        ImGui::SameLine();
        ImGui::TextColored(kNew, "new");
    }
    for (const Finding& f : problems) {
        if (f.entry != 0 && f.entry == modding::number_of(l) && f.path == path_) {
            wrapped(f.kind == Finding::Kind::Error ? kError : kChanged, formats::cp1252_to_utf8(f.message));
        }
    }
    ImGui::Separator();
    if (npc) {
        draw_npc_line(*of);
    } else if (start) {
        draw_start_line(line);
    } else {
        draw_reply_line(line);
    }
    ImGui::PopID();
}

void DialogueView::draw_texts(std::size_t line) {
    DlgLine& l = now_[line];
    const std::string before = l.male_text;
    if (text("Says", l.male_text, "", 3) && l.female_text == before) {
        l.female_text = l.male_text; // Most have one text, written twice.
    }
    if (row(l) == Row::None) {
        wrapped(kChanged, "With less than two letters outside [brackets] it is no line, and is removed.");
    }
    const bool own = l.female_text != l.male_text && !l.female_text.empty();
    if (ImGui::TreeNodeEx("others", own || !l.malkavian_text.empty() ? ImGuiTreeNodeFlags_DefaultOpen : 0, "For a woman, for a Malkavian")) {
        text("If the player is a woman (the same or empty: as above)", l.female_text, "", 3);
        text("If the player is a Malkavian (empty: as above)", l.malkavian_text, "", 3);
        ImGui::TreePop();
    }
}

void DialogueView::draw_voice(int number, char column, const char* whose) {
    const std::string path = modding::voice_path(path_, number, column);
    if (ImGui::GetTime() - looked_ > 2) {
        there_.clear();
        looked_ = ImGui::GetTime();
    }
    const auto it = there_.try_emplace(path, false);
    if (it.second) {
        it.first->second = project_.exists(path);
    }
    ImGui::PushID(column);
    if (it.first->second) {
        const bool on = voices_.playing(path);
        if (ImGui::Button(on ? "Stop" : "Listen", {em(5), 0})) {
            if (on) {
                voices_.stop();
            } else {
                try {
                    if (const auto data = project_.read(path)) {
                        voices_.play(path, *data);
                    }
                } catch (const std::exception& e) {
                    problem_ = e.what();
                }
            }
        }
        ImGui::SameLine();
        ImGui::TextColored(kPale, "%s", whose);
        ImGui::SetItemTooltip("%s", path.c_str());
    } else {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(kPale, "%s: no recording. It would be", whose);
        ImGui::PopTextWrapPos();
        ImGui::SetNextItemWidth(-FLT_MIN);
        std::string copy = path;
        ImGui::InputText("##where", &copy, ImGuiInputTextFlags_ReadOnly);
        ImGui::SetItemTooltip("In the mod's folder");
    }
    ImGui::PopID();
}

void DialogueView::draw_npc_line(const DialogueTree::Npc& n) {
    DlgLine& l = now_[n.line];
    draw_texts(n.line);
    draw_voice(n.number, 'e', "The voice");
    const std::string woman = game::Dialogue::field(l.female_text);
    if (!woman.empty() && woman != game::Dialogue::field(l.male_text)) {
        draw_voice(n.number, 'f', "To a woman");
    }
    if (!game::Dialogue::field(l.malkavian_text).empty()) {
        draw_voice(n.number, 'n', "To a Malkavian");
    }
    ImGui::Spacing();
    text("As it begins, run", l.condition, "npc.SetDisposition(\"Joy\", 1)", 1, true);
    text("Once it is said, run", l.action, "pc.SetQuest(\"Name\", 1); G.Met = 1", 1, true);

    ImGui::SeparatorText("Replies");
    if (n.replies.empty()) {
        ImGui::TextColored(kPale, "None: the conversation ends here.");
    }
    for (const std::size_t r : n.replies) {
        const int to = modding::link_of(now_[r]);
        entry(r, (row(now_[r]) == Row::AutoEnd || to == 0 ? "ends" : "to " + std::to_string(to)) + "   " + label_of(r), row(now_[r]) != Row::Reply);
    }
    if (n.replies.size() > 4) {
        wrapped(kPale, "The game offers the first four whose conditions hold.");
    }
    if (editable_ && ImGui::Button("Add a reply")) {
        later([this, number = n.number] {
            choose(modding::add_reply(now_, number));
            changed_now();
        });
    }
    ImGui::SeparatorText("What leads here");
    for (const std::size_t f : n.from) {
        const auto* of = tree_.around(f);
        entry(f, (of ? "From " + std::to_string(of->number) + ":  " : std::string("Start:  ")) + label_of(f));
    }
    if (n.from.empty()) {
        wrapped(kPale, n.number == 1 ? "It is where the conversation starts if no starting condition holds."
                                     : "Nothing in this dialogue. A script may start the conversation here.");
    }
}

void DialogueView::draw_link(std::size_t line) {
    DlgLine& l = now_[line];
    const int to = modding::link_of(l);
    const DialogueTree::Npc* n = tree_.find(to);
    const std::string shown = n ? label_of(n->line) : to == 0 ? "Ends the conversation" : std::to_string(to) + ", which there is not";
    ImGui::TextColored(kPale, "Leads to");
    const auto link = [&](int number) {
        later([this, line, number] {
            now_[line].next = std::to_string(number);
            changed_now();
        });
    };
    ImGui::BeginDisabled(!editable_);
    ImGui::SetNextItemWidth(n ? -em(4) : -FLT_MIN);
    if (ImGui::BeginCombo("##to", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::IsWindowAppearing()) {
            link_search_.clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::InputTextWithHint("##find", "Find a line", &link_search_);
        if (row(l) != Row::Start && ImGui::Selectable("Ends the conversation", to == 0)) {
            link(0);
        }
        if (ImGui::Selectable("A new line")) {
            later([this, line] {
                const std::size_t fresh = modding::add_npc_line(now_);
                now_[line].next = now_[fresh].index; // (Adding moves none.)
                choose(fresh);
                changed_now();
            });
        }
        const std::string wanted = lower(link_search_);
        for (const auto& other : tree_.npc) {
            const std::string label = label_of(other.line);
            if (lower(label).find(wanted) != std::string::npos && ImGui::Selectable((label + "##" + std::to_string(other.line)).c_str(), &other == n)) {
                link(other.number);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (n) {
        ImGui::SameLine();
        if (ImGui::Button("Go", {-FLT_MIN, 0})) {
            choose(n->line);
        }
    }
}

void DialogueView::draw_reply_line(std::size_t line) {
    DlgLine& l = now_[line];
    const Row kind = row(l);
    int which = kind == Row::AutoLink ? 1 : kind == Row::AutoEnd ? 2 : 0;
    ImGui::BeginDisabled(!editable_);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::Combo("##kind", &which, "Offered to the player\0Leads on by itself, if no reply is offered\0Ends by itself, if no reply is offered\0")) {
        later([this, line, which] {
            DlgLine& it = now_[line];
            it.male_text = it.female_text = which == 1 ? "(Auto-Link)" : which == 2 ? "(Auto-End)" : "New reply.";
            it.malkavian_text.clear();
            changed_now();
        });
    }
    ImGui::EndDisabled();
    if (kind == Row::Reply || kind == Row::None) {
        draw_texts(line);
    }
    text("Only if", l.condition, "Persuasion 5", 1, true);
    wrapped(kPale, "Empty: always. \"Persuasion 5\" for at least 5, \"Humanity -5\" for below 5, a test in Python, or one of each joined by & or |.");
    text("When chosen, run", l.action, "G.Met = 1", 1, true);
    if (kind != Row::AutoEnd) {
        draw_link(line);
    }
}

void DialogueView::draw_start_line(std::size_t line) {
    DlgLine& l = now_[line];
    wrapped(kPale, "The conversation begins at the first of these whose condition holds; else where a script of the NPC's says, or at line 1.");
    text("If", l.condition, "npc.times_talked == 1", 1, true);
    draw_link(line);
}

} // namespace openbl::editor
