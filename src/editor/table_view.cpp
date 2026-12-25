#include "table_view.hpp"

#include "openbl/formats/text_encoding.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <utility>

namespace openbl::editor {

using formats::KvCompared;
using formats::KvNode;

namespace {

constexpr ImVec4 kChanged{1.0f, 0.78f, 0.35f, 1.0f}, kNew{0.55f, 0.90f, 0.55f, 1.0f}, kGone{0.95f, 0.50f, 0.50f, 1.0f},
    kPale{0.62f, 0.62f, 0.66f, 1.0f};
constexpr std::size_t kMaxSteps = 200;

std::vector<KvNode> parse(std::string_view text) { return formats::parse_keyvalues(text, {.escaped_quotes = true}).roots; }

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// A value on one line, not too long to lay out.
std::string one_line(const std::string& value) {
    std::string s = formats::cp1252_to_utf8(value.substr(0, 300));
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    return s + (value.size() > 300 ? "..." : "");
}

} // namespace

std::string title_of(const KvNode& block) {
    static constexpr const char* kNames[] = {"Name", "InternalName", "TemplateName", "Title", "DisplayName", "ID"};
    for (const char* name : kNames) {
        if (const KvNode* n = block.find(name); n && !n->is_block && !n->value.empty()) {
            return n->value;
        }
    }
    for (const KvNode& c : block.children) {
        for (const char* name : kNames) {
            if (const KvNode* n = c.find(name); n && !n->is_block && !n->value.empty() && formats::iequals(c.key, "Text")) {
                return n->value;
            }
        }
    }
    return {};
}

TableView::TableView(const std::string& was, const std::string& now, bool editable)
    : was_(parse(was)), now_(parse(now)), editable_(editable) {
    steps_.push_back(now_);
    compare();
}

void TableView::compare(bool same_places) {
    compared_ = formats::compare_keyvalues(was_, now_);
    typing_ = nullptr;
    if (same_places) {
        return;
    }
    found_.clear();
    if (!search_.empty()) {
        const std::string wanted = lower(formats::utf8_to_cp1252(search_));
        for (const KvNode& n : now_) {
            search(n, wanted);
        }
    }
}

bool TableView::search(const KvNode& n, const std::string& wanted) {
    const bool here = lower(n.key).find(wanted) != std::string::npos || lower(n.value).find(wanted) != std::string::npos;
    // What a block found by its name holds is shown too.
    const bool titled = n.is_block && lower(title_of(n)).find(wanted) != std::string::npos;
    bool in = false;
    for (const KvNode& c : n.children) {
        in = search(c, (here && n.is_block) || titled ? std::string() : wanted) || in;
    }
    if (here || titled || in) {
        found_.insert(&n);
        return true;
    }
    return false;
}

void TableView::changed_now(bool same_places) {
    steps_.resize(at_ + 1);
    if (saved_ > at_) {
        saved_ = static_cast<std::size_t>(-1); // What was saved cannot be got back to.
    }
    steps_.push_back(now_);
    ++at_;
    if (steps_.size() > kMaxSteps) {
        steps_.erase(steps_.begin());
        --at_;
        saved_ = saved_ == 0 ? static_cast<std::size_t>(-1) : saved_ == static_cast<std::size_t>(-1) ? saved_ : saved_ - 1;
    }
    compare(same_places);
}

void TableView::commit() {
    if (!typing_) {
        return;
    }
    Path in = typing_path_;
    in.pop_back();
    KvNode& n = block(in)[typing_path_.back()];
    const std::string value = formats::utf8_to_cp1252(typed_);
    typing_ = nullptr;
    if (value != n.value) {
        n.value = value;
        changed_now(true);
    }
}

void TableView::show(const std::string& name) {
    search_ = name;
    open_found_ = true;
    compare();
}

void TableView::undo() {
    if (at_ > 0) {
        now_ = steps_[--at_];
        compare();
    }
}

void TableView::redo() {
    if (at_ + 1 < steps_.size()) {
        now_ = steps_[++at_];
        compare();
    }
}

std::vector<KvNode>& TableView::block(const Path& path) {
    std::vector<KvNode>* in = &now_;
    for (const std::size_t i : path) {
        in = &(*in)[i].children;
    }
    return *in;
}

void TableView::draw() {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18);
    if (ImGui::InputTextWithHint("##search", "Search in this table", &search_)) {
        open_found_ = !search_.empty();
        compare();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Only what the mod changes", &only_changed_);
    if (editable_) {
        ImGui::SameLine();
        ImGui::BeginDisabled(at_ == 0);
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
        ImGui::TextColored(kPale, "Right-click an entry to add, copy or remove");
    }

    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                                       ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("entries", 3, kFlags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Entry", 0, 4);
        ImGui::TableSetupColumn("Value", 0, 5);
        ImGui::TableSetupColumn("Without the mod", 0, 3);
        ImGui::TableHeadersRow();
        Path path;
        draw_entries(compared_, path);
        if (editable_) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Spacing();
            if (ImGui::SmallButton("Add a block...")) {
                ask_ = Ask::Block;
                ask_path_.clear(); // In the table itself.
                ask_key_.clear();
                ask_value_.clear();
                ask_open_ = true;
            }
            ImGui::Dummy({1, ImGui::GetFontSize() * 3});
        }
        ImGui::EndTable();
    }
    ask_popup();
    open_found_ = false;
    if (edit_) {
        std::exchange(edit_, {})();
    }
}

void TableView::draw_entries(const KvCompared& in, Path& path) {
    for (std::size_t i = 0; i < in.children.size(); ++i) {
        const KvCompared& e = in.children[i];
        if (!shown(*e.now) || (only_changed_ && !e.changed)) {
            continue;
        }
        path.push_back(i);
        // By the entry it was, so that what is open stays so as others come and go.
        if (e.was) {
            ImGui::PushID(e.was);
        } else {
            ImGui::PushID(static_cast<int>(i));
        }
        draw_entry(e, path);
        ImGui::PopID();
        path.pop_back();
    }
    for (std::size_t i = 0; i < in.gone.size(); ++i) {
        if (search_.empty()) {
            ImGui::PushID(static_cast<int>(1000000 + i));
            draw_gone(*in.gone[i], path, in);
            ImGui::PopID();
        }
    }
}

void TableView::draw_entry(const KvCompared& e, Path& path) {
    const KvNode& n = *e.now;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, !e.was ? kNew : e.changed ? kChanged : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    const std::string key = formats::cp1252_to_utf8(n.key);
    if (n.is_block) {
        if (open_found_ || (only_changed_ && e.was)) {
            ImGui::SetNextItemOpen(true, open_found_ ? ImGuiCond_Always : ImGuiCond_Appearing);
        }
        std::string title = title_of(n);
        if (formats::iequals(title, n.key)) {
            title.clear();
        }
        const bool open = ImGui::TreeNodeEx("##entry", ImGuiTreeNodeFlags_SpanAllColumns | (path.size() == 1 && now_.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0),
                                            "%s", (key + (title.empty() ? "" : "   " + formats::cp1252_to_utf8(title))).c_str());
        ImGui::PopStyleColor();
        menu(e, path);
        ImGui::TableNextColumn();
        ImGui::TextColored(kPale, n.children.size() == 1 ? "%zu entry" : "%zu entries", n.children.size());
        ImGui::TableNextColumn();
        if (!e.was) {
            ImGui::TextColored(kNew, "new");
        }
        if (open) {
            draw_entries(e, path);
            ImGui::TreePop();
        }
        return;
    }
    ImGui::TreeNodeEx("##entry", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_FramePadding |
                                     ImGuiTreeNodeFlags_SpanAvailWidth,
                      "%s", key.c_str());
    ImGui::PopStyleColor();
    menu(e, path);
    ImGui::TableNextColumn();
    if (!ImGui::IsRectVisible({1, ImGui::GetFrameHeight()})) {
        ImGui::Dummy({1, ImGui::GetFrameHeight()});
        ImGui::TableNextColumn();
        return;
    }
    const bool lines = n.value.find('\n') != std::string::npos;
    if (editable_ && !lines) {
        std::string shown_value = typing_ == &n ? typed_ : formats::cp1252_to_utf8(n.value);
        const float button = n.value.size() > 60 ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0;
        ImGui::SetNextItemWidth(-FLT_MIN - button);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(1, 1, 1, 0.04f));
        if (ImGui::InputText("##value", &shown_value)) {
            typing_ = &n;
            typed_ = shown_value;
            typing_path_ = path;
        }
        ImGui::PopStyleColor();
        if (typing_ == &n && ImGui::IsItemDeactivated()) {
            later([this] { commit(); });
        }
        if (button > 0) {
            ImGui::SameLine();
            if (ImGui::Button("...", {ImGui::GetFrameHeight(), 0})) {
                ask_ = Ask::Long;
            }
            ImGui::SetItemTooltip("Edit in a larger field");
        }
    } else {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(one_line(n.value).c_str());
        if (editable_) {
            ImGui::SameLine();
            if (ImGui::SmallButton("...")) {
                ask_ = Ask::Long;
            }
        }
    }
    if (ask_ == Ask::Long && !ask_open_) {
        ask_path_ = path;
        ask_value_ = formats::cp1252_to_utf8(n.value);
        ask_key_ = key;
        ask_open_ = true;
    }
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    if (!e.was) {
        ImGui::TextColored(kNew, "new");
    } else {
        ImGui::TextColored(kPale, "%s", one_line(e.was->value).c_str());
    }
}

void TableView::draw_gone(const KvNode& n, const Path& parent, const KvCompared& in) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const std::string title = n.is_block ? title_of(n) : std::string();
    ImGui::PushStyleColor(ImGuiCol_Text, kGone);
    ImGui::TreeNodeEx("##gone", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s",
                      (formats::cp1252_to_utf8(n.key) + (title.empty() ? "" : "   " + formats::cp1252_to_utf8(title))).c_str());
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    ImGui::TextColored(kGone, "removed");
    if (editable_) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Put back")) {
            // Behind the one it stood behind, if that is there.
            const std::vector<KvNode>& before = in.was ? in.was->children : was_;
            std::size_t at = 0;
            for (const KvNode& o : before) {
                if (&o == &n) {
                    break;
                }
                for (std::size_t i = 0; i < in.children.size(); ++i) {
                    at = in.children[i].was == &o ? i + 1 : at;
                }
            }
            later([this, parent, at, copy = n] {
                std::vector<KvNode>& to = block(parent);
                to.insert(to.begin() + static_cast<std::ptrdiff_t>(at), copy);
                changed_now();
            });
        }
    }
    ImGui::TableNextColumn();
    ImGui::TextColored(kPale, "%s", n.is_block ? "" : one_line(n.value).c_str());
}

void TableView::menu(const KvCompared& e, const Path& path) {
    if (!ImGui::BeginPopupContextItem("menu")) {
        return;
    }
    const KvNode& n = *e.now;
    if (named_ && !n.is_block) {
        if (const std::string file = named_(n.value); !file.empty()) {
            if (ImGui::MenuItem(("Open " + file).c_str())) {
                wanted_ = file;
            }
            ImGui::Separator();
        }
    }
    if (ImGui::MenuItem("Copy")) {
        ImGui::SetClipboardText(formats::cp1252_to_utf8(formats::write_keyvalues({n}, "\n")).c_str());
    }
    if (editable_) {
        const auto in = [path] {
            Path p = path;
            p.pop_back();
            return p;
        };
        const std::size_t at = path.back();
        if (ImGui::MenuItem("Paste behind it")) {
            const char* text = ImGui::GetClipboardText();
            std::vector<KvNode> pasted = parse(formats::utf8_to_cp1252(text ? text : ""));
            if (!pasted.empty()) {
                later([this, p = in(), at, pasted] {
                    std::vector<KvNode>& to = block(p);
                    to.insert(to.begin() + static_cast<std::ptrdiff_t>(at) + 1, pasted.begin(), pasted.end());
                    changed_now();
                });
            }
        }
        if (ImGui::MenuItem("Duplicate")) {
            later([this, p = in(), at] {
                std::vector<KvNode>& to = block(p);
                KvNode copy = to[at];
                to.insert(to.begin() + static_cast<std::ptrdiff_t>(at) + 1, std::move(copy));
                changed_now();
            });
        }
        ImGui::Separator();
        if (n.is_block && (ImGui::MenuItem("Add a value in it..."))) {
            ask_ = Ask::Value;
        }
        if (n.is_block && ImGui::MenuItem("Add a block in it...")) {
            ask_ = Ask::Block;
        }
        if (ImGui::MenuItem("Rename...")) {
            ask_ = Ask::Rename;
        }
        if (ask_ != Ask::None && !ask_open_) {
            ask_path_ = path;
            ask_key_ = ask_ == Ask::Rename ? formats::cp1252_to_utf8(n.key) : std::string();
            ask_value_.clear();
            ask_open_ = true;
        }
        const auto move = [&](const char* label, std::size_t to, bool can) {
            if (ImGui::MenuItem(label, nullptr, false, can)) {
                later([this, p = in(), at, to] {
                    std::swap(block(p)[at], block(p)[to]);
                    changed_now();
                });
            }
        };
        // Order counts among entries of one key only.
        const std::vector<KvNode>& beside = block(in());
        std::size_t up = at, down = at + 1;
        while (up > 0 && !formats::iequals(beside[up - 1].key, n.key)) {
            --up;
        }
        while (down < beside.size() && !formats::iequals(beside[down].key, n.key)) {
            ++down;
        }
        move("Move up", up - 1, up > 0);
        move("Move down", down, down < beside.size());
        ImGui::Separator();
        if (ImGui::MenuItem("As without the mod", nullptr, false, e.was && e.changed)) {
            later([this, p = in(), at, was = e.was] {
                block(p)[at] = *was;
                changed_now();
            });
        }
        if (ImGui::MenuItem("Remove")) {
            later([this, p = in(), at] {
                std::vector<KvNode>& from = block(p);
                from.erase(from.begin() + static_cast<std::ptrdiff_t>(at));
                changed_now();
            });
        }
    }
    ImGui::EndPopup();
}

void TableView::ask_popup() {
    if (ask_ == Ask::None) {
        return;
    }
    const char* title = ask_ == Ask::Value ? "A new value" : ask_ == Ask::Block ? "A new block" : ask_ == Ask::Rename ? "Another name" : "Value";
    if (!ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    bool keep = true;
    if (ImGui::BeginPopupModal(title, &keep, ImGuiWindowFlags_AlwaysAutoResize)) {
        const float width = ImGui::GetFontSize() * 34;
        bool ok = false;
        if (ask_ == Ask::Long) {
            ImGui::TextUnformatted(ask_key_.c_str());
            ImGui::InputTextMultiline("##long", &ask_value_, {width, ImGui::GetFontSize() * 16}, ImGuiInputTextFlags_WordWrap);
        } else {
            if (ImGui::IsWindowAppearing()) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth(width);
            ok = ImGui::InputTextWithHint("##key", "Name", &ask_key_, ImGuiInputTextFlags_EnterReturnsTrue);
            if (ask_ == Ask::Value) {
                ImGui::SetNextItemWidth(width);
                ok = ImGui::InputTextWithHint("##value", "Value", &ask_value_, ImGuiInputTextFlags_EnterReturnsTrue) || ok;
            }
        }
        const bool fits = ask_ == Ask::Long || !ask_key_.empty();
        ImGui::BeginDisabled(!fits);
        ok = ImGui::Button("OK", {ImGui::GetFontSize() * 6, 0}) || ok;
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {ImGui::GetFontSize() * 6, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            keep = false;
        }
        if (ok && fits) {
            keep = false;
            later([this, ask = ask_, path = ask_path_, key = formats::utf8_to_cp1252(ask_key_), value = formats::utf8_to_cp1252(ask_value_)] {
                if (ask == Ask::Value || ask == Ask::Block) {
                    KvNode fresh;
                    fresh.key = key;
                    fresh.value = value;
                    fresh.is_block = ask == Ask::Block;
                    block(path).push_back(std::move(fresh));
                    changed_now();
                    return;
                }
                Path in = path;
                in.pop_back();
                KvNode& n = block(in)[path.back()];
                (ask == Ask::Long ? n.value : n.key) = ask == Ask::Long ? value : key;
                changed_now(true);
            });
        }
        if (!keep) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!keep) {
        ask_ = Ask::None;
        ask_open_ = false;
    }
}

} // namespace openbl::editor
