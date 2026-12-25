#include "editor.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/platform/desktop.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <chrono>
#include <exception>

namespace openbl::editor {

using modding::Finding;
using modding::ModProject;
using State = ModProject::State;
using Kind = ModProject::Kind;

namespace {

constexpr ImVec4 kChanged{1.0f, 0.78f, 0.35f, 1.0f}, kNew{0.55f, 0.90f, 0.55f, 1.0f}, kError{0.95f, 0.50f, 0.50f, 1.0f},
    kPale{0.62f, 0.62f, 0.66f, 1.0f};

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

std::string lower(std::string s) {
    for (char& c : s) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return s;
}

const ImVec4& colour_of(State s) {
    static const ImVec4 kPlain{0.86f, 0.86f, 0.88f, 1.0f};
    return s == State::Game ? kPlain : s == State::New ? kNew : kChanged;
}

const char* name_of(State s) {
    switch (s) {
    case State::Game: return "The game's, not changed by this mod";
    case State::Patched: return "Changed by this mod, saved as a patch";
    case State::Whole: return "This mod has its own whole copy";
    case State::New: return "This mod's own file";
    }
    return "";
}

float em(float n) { return ImGui::GetFontSize() * n; }

bool begin_dialog(const char* title, bool& open) {
    if (open && !ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        return false;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        open = false;
    }
    return true;
}

void end_dialog(bool open) {
    if (!open) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace

Editor::Editor(Settings settings) : settings_(std::move(settings)) { refresh(); }

void Editor::refresh() {
    if (project_) {
        files_ = project_->files();
    } else {
        mods_ = vfs::find_mods(settings_.game_dir, mods_dir());
    }
}

std::string Editor::title() const {
    return (project_ ? project_->info().name + (unsaved() ? " *" : "") + " - " : std::string()) + "OpenBL Mod Editor";
}

void Editor::fail(const std::string& what) {
    message_ = what;
    if (!message_.empty() && message_[0] >= 'a' && message_[0] <= 'z') {
        message_[0] = static_cast<char>(message_[0] - 32);
    }
}

bool Editor::unsaved() const {
    return std::any_of(documents_.begin(), documents_.end(), [](const auto& d) { return d->changed(); });
}

void Editor::open_mod(const std::string& mod) {
    try {
        project_.emplace(settings_.game_dir, mods_dir(), mod);
        documents_.clear();
        current_ = nullptr;
        problems_.clear();
        checked_ = stale_ = false;
        maps_.clear();
        for (const std::string& path : project_->base().list_files()) {
            if (path.starts_with("maps/") && path.ends_with(".bsp") && path.find('/', 5) == std::string::npos) {
                maps_.push_back(path.substr(5, path.size() - 9));
            }
        }
        refresh();
        status_ = "Opened " + utf8(project_->info().dir);
        check();
    } catch (const std::exception& e) {
        project_.reset();
        fail(e.what());
        refresh();
    }
}

void Editor::close_mod() {
    if (checking_.valid()) {
        checking_.wait(); // It holds the script host, of which there is one.
        checking_ = {};
    }
    documents_.clear();
    current_ = nullptr;
    project_.reset();
    refresh();
}

void Editor::open_file(const std::string& path) {
    for (const auto& d : documents_) {
        if (d->file.path == path) {
            d->bring_up = true;
            return;
        }
    }
    const auto kind = ModProject::kind_of(path);
    if (!project_ || !kind) {
        return;
    }
    auto d = std::make_unique<Document>();
    d->file = {path, *kind, project_->state(path)};
    load(*d);
    documents_.push_back(std::move(d));
}

void Editor::load(Document& d) {
    d.file.state = project_->state(d.file.path);
    d.note.clear();
    if (d.file.state == State::Game && !project_->base_text(d.file.path)) {
        d.file.state = State::New; // Not saved yet.
    }
    const std::string base = project_->base_text(d.file.path).value_or("");
    const std::string now = project_->text(d.file.path).value_or("");
    switch (d.file.kind) {
    case Kind::Table:
        d.table = std::make_unique<TableView>(base, now, project_->editable());
        if (project_->patch(d.file.path).find("//") != std::string::npos) {
            d.note = "The patch of this table has comments, written by hand. Saving writes it anew, without them.";
        }
        break;
    case Kind::Dialogue:
        d.text = d.saved = now;
        break;
    case Kind::Script:
        d.base = formats::cp1252_to_utf8(d.file.state == State::New ? std::string() : base);
        std::erase(d.base, '\r');
        d.text = formats::cp1252_to_utf8(d.file.state == State::Whole || d.file.state == State::New ? now
                                                                                                    : project_->patch(d.file.path));
        std::erase(d.text, '\r');
        d.saved = d.text;
        break;
    }
}

void Editor::save(Document& d) {
    if (d.table) {
        d.table->commit();
    }
    if (!d.changed() || !project_->editable()) {
        return;
    }
    try {
        ModProject::Saved s;
        if (d.table) {
            s = project_->save_table(d.file.path, d.table->entries());
            d.table->saved();
        } else {
            s = project_->save_script(d.file.path, formats::utf8_to_cp1252(d.text));
            d.saved = d.text;
        }
        d.file.state = s.state;
        d.note = s.note.empty() ? "" : "Saved as a whole file, as no patch can say this: " + s.note;
        status_ = "Saved " + d.file.path;
        stale_ = true;
        refresh();
    } catch (const std::exception& e) {
        fail(e.what());
    }
}

void Editor::save_all() {
    for (const auto& d : documents_) {
        save(*d);
    }
}

void Editor::check() {
    if (checking_.valid() || !project_) {
        return;
    }
    stale_ = false;
    checking_ = std::async(std::launch::async, [game = settings_.game_dir, mods = mods_dir(), dir = utf8(project_->info().dir)] {
        return modding::check_mod(game, mods, dir);
    });
}

void Editor::play() {
    save_all();
    if (!message_.empty()) {
        return;
    }
    std::vector<std::string> args{"--game", utf8(settings_.game_dir), "--mod", utf8(project_->info().dir), "--user-dir",
                                  utf8(settings_.user_dir)};
    if (!play_map_.empty()) {
        args.insert(args.end(), {"--map", play_map_, "--walk", "--clan", play_clan_});
    }
    if (settings_.game_program.empty() || !platform::start_program(settings_.game_program, args)) {
        fail("The game's program, VTMBRemastered, could not be started. It has to be in the editor's folder.");
    } else {
        status_ = "Started the game" + (play_map_.empty() ? std::string() : " in " + play_map_);
    }
}

// The clans a game can be started as: the game's and the mod's own, by the
// name `--clan` takes, their template's without Player_.
void Editor::list_clans() {
    constexpr std::string_view kPlayer = "player_";
    clans_.clear();
    for (modding::Choice c : modding::template_choices(*project_).clans) {
        if (lower(c.id).starts_with(kPlayer)) {
            c.id.erase(0, kPlayer.size());
            clans_.push_back(std::move(c));
        }
    }
    if (!clans_.empty() && std::none_of(clans_.begin(), clans_.end(), [&](const modding::Choice& c) { return c.id == play_clan_; })) {
        play_clan_ = clans_.front().id;
    }
}

void Editor::ask_to_close() {
    for (const auto& d : documents_) {
        if (d->table) {
            d->table->commit();
        }
    }
    if (project_ && unsaved()) {
        close_open_ = closing_program_ = true;
    } else {
        closed_ = true;
    }
}

void Editor::draw() {
    if (checking_.valid() && checking_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        problems_ = checking_.get();
        checked_ = true;
        if (stale_) {
            check(); // Something was saved while it ran.
        }
    } else if (stale_ && !checking_.valid()) {
        check();
    }

    const ImGuiViewport* v = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(v->WorkPos);
    ImGui::SetNextWindowSize(v->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("editor", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | (project_ ? ImGuiWindowFlags_MenuBar : 0));
    ImGui::PopStyleVar(2);
    if (!project_) {
        draw_start();
    } else {
        draw_menu();
        const float status = ImGui::GetFrameHeightWithSpacing();
        const float height = ImGui::GetContentRegionAvail().y - status;
        ImGui::BeginChild("files", {em(22), height}, ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders);
        draw_files();
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("right", {0, height});
        ImGui::BeginChild("documents", {0, ImGui::GetContentRegionAvail().y - em(11)}, ImGuiChildFlags_Borders);
        draw_documents();
        ImGui::EndChild();
        ImGui::BeginChild("problems", {0, 0}, ImGuiChildFlags_Borders);
        draw_problems();
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::TextColored(kPale, "%s", status_.c_str());
    }
    ImGui::End();
    draw_popups();
}

void Editor::draw_start() {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.7f);
    ImGui::TextUnformatted("OpenBL Mod Editor");
    ImGui::PopFont();
    ImGui::TextColored(kPale, "Game: %s", utf8(settings_.game_dir).c_str());
    ImGui::Spacing();
    if (ImGui::Button("New mod...", {em(9), em(2.2f)})) {
        new_mod_ = {};
        new_mod_open_ = true;
    }
    ImGui::Spacing();
    ImGui::SeparatorText("Your mods");
    const auto list = [&](bool game) {
        std::string wanted;
        bool any = false;
        for (const vfs::ModInfo& m : mods_) {
            const bool in_game = m.dir.parent_path() != mods_dir();
            if (in_game != game) {
                continue;
            }
            any = true;
            ImGui::PushID(utf8(m.dir).c_str());
            ImGui::BeginDisabled(!m.problem.empty());
            if (ImGui::Button(game ? "Build on it..." : "Open", {em(7), 0})) {
                if (game) {
                    new_mod_ = {};
                    new_mod_.needs = {m.id};
                    new_mod_open_ = true;
                } else {
                    wanted = utf8(m.dir);
                }
            }
            if (game) {
                ImGui::SameLine();
                if (ImGui::Button("Look inside", {em(6.5f), 0})) {
                    wanted = utf8(m.dir);
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextUnformatted((m.name.empty() ? m.id : m.name).c_str());
            ImGui::SameLine();
            ImGui::TextColored(kPale, "%s", m.version.c_str());
            if (!m.problem.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(kError, "%s", m.problem.c_str());
            }
            ImGui::PopID();
        }
        if (!any) {
            ImGui::TextColored(kPale, game ? "None." : "None yet. They are kept in %s", utf8(mods_dir()).c_str());
        }
        return wanted;
    };
    std::string wanted = list(false);
    ImGui::Spacing();
    ImGui::SeparatorText("Mods in the game's folder");
    ImGui::TextColored(kPale, "These are never changed. A new mod can be built on top of one.");
    if (const std::string w = list(true); !w.empty()) {
        wanted = w;
    }
    if (!wanted.empty()) {
        open_mod(wanted);
    }
}

void Editor::draw_menu() {
    bool want_close = false;
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("Mod")) {
            if (ImGui::MenuItem("Save", "Ctrl+S", false, current_ && current_->changed())) {
                save(*current_);
            }
            if (ImGui::MenuItem("Save all", nullptr, false, unsaved())) {
                save_all();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Show its folder")) {
                platform::show_folder(project_->info().dir);
            }
            ImGui::Separator();
            want_close = ImGui::MenuItem("Close the mod");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("New", project_->editable())) {
            using Kind = NewThings::Kind;
            for (const auto& [name, kind] : {std::pair("Discipline...", Kind::Discipline), std::pair("Clan...", Kind::Clan),
                                             std::pair("History...", Kind::History), std::pair("Feat...", Kind::Feat),
                                             std::pair("Item...", Kind::Item), std::pair("Quest...", Kind::Quest)}) {
                if (ImGui::MenuItem(name)) {
                    try {
                        save_all(); // It goes into the tables as they are saved.
                        new_things_.open(kind, *project_);
                    } catch (const std::exception& e) {
                        fail(e.what());
                    }
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Table or script...")) {
                new_file_open_ = true;
                new_file_ = "vdata/system/";
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Check", nullptr, false, !checking_.valid())) {
            save_all();
            check();
        }
        if (ImGui::MenuItem("Play...", "F5")) {
            play_open_ = true;
        }
        const std::string& name = project_->info().name.empty() ? project_->info().id : project_->info().name;
        ImGui::TextColored(kPale, "  %s", name.c_str());
        if (!project_->editable()) {
            ImGui::TextColored(kChanged, "  read only: it is in the game's folder");
        }
        ImGui::EndMenuBar();
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal) && current_) {
        save(*current_);
    }
    if (ImGui::Shortcut(ImGuiKey_F5, ImGuiInputFlags_RouteGlobal)) {
        play_open_ = true;
    }
    if (current_ && current_->table && project_->editable() && !ImGui::GetIO().WantTextInput) {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_RouteGlobal)) {
            current_->table->undo();
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiInputFlags_RouteGlobal)) {
            current_->table->redo();
        }
    }
    if (want_close) {
        if (unsaved()) {
            close_open_ = true;
            closing_program_ = false;
        } else {
            close_mod();
        }
    }
}

void Editor::draw_files() {
    if (!project_) {
        return;
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##files", "Find a file", &file_search_);
    ImGui::SetNextItemWidth(em(8));
    ImGui::Combo("##kind", &kind_, "All files\0Tables\0Dialogues\0Scripts\0");
    ImGui::SameLine();
    ImGui::Checkbox("This mod's", &only_mine_);
    ImGui::Separator();
    ImGui::BeginChild("list");
    const std::string wanted = lower(file_search_);
    std::vector<const ModProject::File*> shown;
    for (const auto& f : files_) {
        if ((wanted.empty() || f.path.find(wanted) != std::string::npos) && (!only_mine_ || f.state != State::Game) &&
            (kind_ == 0 || static_cast<int>(f.kind) == kind_ - 1)) {
            shown.push_back(&f);
        }
    }
    std::string open;
    const auto row = [&](const ModProject::File& f, const std::string& label) {
        ImGui::PushStyleColor(ImGuiCol_Text, colour_of(f.state));
        if (ImGui::Selectable((label + "##" + f.path).c_str(), current_ && current_->file.path == f.path)) {
            open = f.path;
        }
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("%s\n%s", f.path.c_str(), name_of(f.state));
    };
    if (!wanted.empty() || only_mine_) {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(shown.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                row(*shown[static_cast<std::size_t>(i)], shown[static_cast<std::size_t>(i)]->path);
            }
        }
    } else {
        // By folder.
        const auto folder = [](const ModProject::File* f) { return std::string_view(f->path).substr(0, f->path.rfind('/')); };
        std::stable_sort(shown.begin(), shown.end(), [&](const auto* a, const auto* b) { return folder(a) < folder(b); });
        for (std::size_t i = 0; i < shown.size();) {
            const std::string dir(folder(shown[i]));
            std::size_t end = i;
            bool mine = false;
            while (end < shown.size() && folder(shown[end]) == dir) {
                mine = mine || shown[end]->state != State::Game;
                ++end;
            }
            ImGui::PushStyleColor(ImGuiCol_Text, mine ? kChanged : colour_of(State::Game));
            const bool expanded = ImGui::TreeNode(dir.c_str());
            ImGui::PopStyleColor();
            if (expanded) {
                for (std::size_t k = i; k < end; ++k) {
                    row(*shown[k], shown[k]->path.substr(dir.size() + 1));
                }
                ImGui::TreePop();
            }
            i = end;
        }
    }
    ImGui::EndChild();
    if (!open.empty()) {
        open_file(open);
    }
}

void Editor::draw_documents() {
    if (documents_.empty()) {
        ImGui::TextColored(kPale, "Choose a file on the left. Amber ones are changed by this mod, green ones are its own.");
        current_ = nullptr;
        return;
    }
    if (!ImGui::BeginTabBar("tabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_FittingPolicyScroll |
                                        ImGuiTabBarFlags_TabListPopupButton)) {
        return;
    }
    current_ = nullptr;
    for (const auto& d : documents_) {
        const std::string name = d->file.path.substr(d->file.path.rfind('/') + 1) + "###" + d->file.path;
        const ImGuiTabItemFlags flags = (d->changed() ? ImGuiTabItemFlags_UnsavedDocument : 0) | (d->bring_up ? ImGuiTabItemFlags_SetSelected : 0);
        d->bring_up = false;
        bool open = true;
        ImGui::PushStyleColor(ImGuiCol_Text, colour_of(d->file.state));
        const bool shown = ImGui::BeginTabItem(name.c_str(), &open, flags);
        ImGui::PopStyleColor();
        if (shown) {
            current_ = d.get();
            draw_document(*d);
            ImGui::EndTabItem();
        }
        if (!open) {
            if (d->changed()) {
                d->bring_up = true;
                fail("Save " + d->file.path + " or undo what you changed in it before closing it.");
            } else {
                d->open = false;
            }
        }
    }
    ImGui::EndTabBar();
    std::erase_if(documents_, [&](const auto& d) {
        current_ = !d->open && current_ == d.get() ? nullptr : current_;
        return !d->open;
    });
}

void Editor::draw_document(Document& d) {
    ImGui::TextColored(kPale, "%s", (d.file.path + "   " + name_of(d.file.state)).c_str());
    if (project_->editable() && d.file.state != State::Game) {
        ImGui::SameLine();
        if (ImGui::SmallButton(d.file.state == State::New ? "Delete it..." : "Undo all this mod does to it...")) {
            revert_open_ = true;
        }
    }
    if (!d.note.empty()) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(kChanged, "%s", d.note.c_str());
        ImGui::PopTextWrapPos();
    }
    if (d.table) {
        d.table->draw();
        return;
    }
    if (d.file.kind == Kind::Dialogue) {
        draw_dialogue(d);
        return;
    }
    const bool patch = d.file.state == State::Game || d.file.state == State::Patched;
    const ImGuiInputTextFlags mine = ImGuiInputTextFlags_AllowTabInput | (project_->editable() ? 0 : ImGuiInputTextFlags_ReadOnly);
    const bool beside = !d.base.empty();
    ImGui::TextWrapped(patch ? "On the right, what this mod adds to the script. It runs right after the game's: a function of the same name takes the place of the game's."
                             : "This mod's own script.");
    ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.back(), 0.0f); // The fixed-width one.
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (beside) {
        const float half = (size.x - ImGui::GetStyle().ItemSpacing.x) / 2;
        ImGui::InputTextMultiline("##base", &d.base, {half, size.y}, ImGuiInputTextFlags_ReadOnly);
        ImGui::SameLine();
    }
    ImGui::InputTextMultiline("##mine", &d.text, {-FLT_MIN, size.y}, mine);
    ImGui::PopFont();
}

void Editor::draw_dialogue(const Document& d) {
    ImGui::TextColored(kChanged, "Dialogues can only be looked at for now.");
    const formats::DlgFile file = formats::parse_dlg(d.text);
    if (!ImGui::BeginTable("lines", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                                           ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Line", ImGuiTableColumnFlags_WidthFixed, em(4));
    ImGui::TableSetupColumn("Text", 0, 5);
    ImGui::TableSetupColumn("Leads to", 0, 1);
    ImGui::TableSetupColumn("Condition", 0, 3);
    ImGui::TableSetupColumn("Action", 0, 3);
    ImGui::TableHeadersRow();
    std::vector<const formats::DlgLine*> lines;
    for (const auto& l : file.lines) {
        if (!l.male_text.empty()) {
            lines.push_back(&l);
        }
    }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(lines.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const formats::DlgLine& l = *lines[static_cast<std::size_t>(i)];
            ImGui::TableNextRow();
            for (const std::string* cell : {&l.index, &l.male_text, &l.next, &l.condition, &l.action}) {
                ImGui::TableNextColumn();
                std::string s = formats::cp1252_to_utf8(*cell);
                std::replace(s.begin(), s.end(), '\n', ' ');
                if (cell == &l.next && l.is_npc()) {
                    s.clear();
                }
                if (l.is_npc()) {
                    ImGui::TextColored(kNew, "%s", s.c_str());
                } else {
                    ImGui::TextUnformatted(s.c_str());
                }
                if (s.size() > 40) {
                    ImGui::SetItemTooltip("%s", s.c_str());
                }
            }
        }
    }
    ImGui::EndTable();
}

void Editor::draw_problems() {
    std::size_t errors = 0, warnings = 0;
    for (const Finding& f : problems_) {
        errors += f.kind == Finding::Kind::Error ? 1 : 0;
        warnings += f.kind == Finding::Kind::Warning ? 1 : 0;
    }
    if (checking_.valid()) {
        ImGui::TextColored(kPale, "Checking the mod...");
    } else if (checked_ && errors + warnings == 0) {
        ImGui::TextColored(kNew, "No problems found");
    } else if (checked_) {
        ImGui::Text("Problems: %zu error%s, %zu warning%s", errors, errors == 1 ? "" : "s", warnings, warnings == 1 ? "" : "s");
    }
    ImGui::Separator();
    ImGui::BeginChild("found");
    std::string open;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(problems_.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const Finding& f = problems_[static_cast<std::size_t>(i)];
            const std::string text = formats::cp1252_to_utf8(
                f.path + (f.line ? ":" + std::to_string(f.line) : std::string()) + (f.path.empty() ? "" : "   ") + f.message);
            ImGui::PushStyleColor(ImGuiCol_Text, f.kind == Finding::Kind::Error ? kError : f.kind == Finding::Kind::Warning ? kChanged : kPale);
            if (ImGui::Selectable((text + "##" + std::to_string(i)).c_str())) {
                open = f.path.starts_with("patches/") ? f.path.substr(8) : f.path;
            }
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
    if (!open.empty()) {
        if (const auto star = open.find('*'); star != std::string::npos) {
            file_search_ = open.substr(0, star); // One of several: they are listed.
        } else {
            open_file(open);
        }
    }
}

void Editor::draw_popups() {
    // Alone: a dialog that is open waits for it, and is back once it is read.
    if (!message_.empty()) {
        bool message = true;
        if (begin_dialog("A problem", message)) {
            ImGui::PushTextWrapPos(em(34));
            ImGui::TextUnformatted(message_.c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::Button("OK", {em(7), 0}) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
                message = false;
            }
            end_dialog(message);
        }
        if (!message) {
            message_.clear();
        }
        return;
    }
    if (begin_dialog("New mod", new_mod_open_)) {
        const float width = em(26);
        ImGui::TextUnformatted("Name");
        ImGui::SetNextItemWidth(width);
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::InputText("##name", &new_mod_.name);
        ImGui::TextUnformatted("Id");
        ImGui::SetNextItemWidth(width);
        ImGui::InputTextWithHint("##id", "yourname.mod-name", &new_mod_.id);
        ImGui::TextColored(kPale, "Small letters, digits, '.', '_' and '-'. Saves know the mod by it,\nso do not change it later.");
        ImGui::TextUnformatted("Author");
        ImGui::SetNextItemWidth(width);
        ImGui::InputText("##author", &new_mod_.author);
        ImGui::TextUnformatted("Description");
        ImGui::InputTextMultiline("##description", &new_mod_.description, {width, em(5)}, ImGuiInputTextFlags_WordWrap);
        for (const std::string& need : new_mod_.needs) {
            ImGui::TextColored(kChanged, "Built on %s, which its players need too.", need.c_str());
        }
        if (ImGui::Button("Make it", {em(7), 0})) {
            try {
                const auto dir = modding::create_mod(mods_dir(), new_mod_);
                new_mod_open_ = false;
                open_mod(utf8(dir));
            } catch (const std::exception& e) {
                fail(e.what());
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em(7), 0})) {
            new_mod_open_ = false;
        }
        end_dialog(new_mod_open_);
    }
    if (project_ && new_things_.draw()) {
        try {
            const modding::Made made = new_things_.make(*project_);
            for (const auto& d : documents_) {
                if (std::find(made.files.begin(), made.files.end(), d->file.path) != made.files.end()) {
                    load(*d);
                }
            }
            refresh();
            open_file(made.files.front());
            for (const auto& d : documents_) {
                // (An item is the whole of its file.)
                if (d->file.path == made.files.front() && d->table && d->file.path.find(made.name) == std::string::npos) {
                    d->table->show(made.name);
                }
            }
            const std::string use = new_things_.use_of(made);
            status_ = "Made " + made.name + (use.empty() ? "" : ". " + use);
            stale_ = true;
        } catch (const std::exception& e) {
            fail(e.what());
        }
    }
    if (begin_dialog("New table or script", new_file_open_)) {
        ImGui::TextUnformatted("Where it is in the mod");
        ImGui::SetNextItemWidth(em(30));
        ImGui::InputText("##path", &new_file_);
        ImGui::TextColored(kPale, "A table in vdata/ ends in .txt, a script in python/ in .py.");
        const std::string path = formats::normalize_game_path(new_file_);
        const auto kind = ModProject::kind_of(path);
        const bool fits = kind && *kind != Kind::Dialogue && path.find("..") == std::string::npos;
        ImGui::BeginDisabled(!fits);
        if (ImGui::Button("Make it", {em(7), 0})) {
            new_file_open_ = false;
            open_file(path);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em(7), 0})) {
            new_file_open_ = false;
        }
        end_dialog(new_file_open_);
    }
    if (begin_dialog("Play", play_open_)) {
        ImGui::TextUnformatted("Saves everything and starts the game with this mod.");
        ImGui::SetNextItemWidth(em(20));
        if (ImGui::BeginCombo("Start in", play_map_.empty() ? "The main menu" : play_map_.c_str())) {
            if (ImGui::IsWindowAppearing()) {
                play_search_.clear();
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::InputTextWithHint("##find", "Find a map", &play_search_);
            if (ImGui::Selectable("The main menu", play_map_.empty())) {
                play_map_.clear();
            }
            for (const std::string& map : maps_) {
                if (map.find(lower(play_search_)) != std::string::npos && ImGui::Selectable(map.c_str(), map == play_map_)) {
                    play_map_ = map;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::BeginDisabled(play_map_.empty());
        ImGui::SetNextItemWidth(em(20));
        if (ImGui::IsWindowAppearing()) {
            list_clans();
        }
        const auto chosen = std::find_if(clans_.begin(), clans_.end(), [&](const modding::Choice& c) { return c.id == play_clan_; });
        if (ImGui::BeginCombo("As a", chosen == clans_.end() ? play_clan_.c_str() : chosen->name.c_str(), ImGuiComboFlags_HeightLarge)) {
            for (const modding::Choice& c : clans_) {
                if (ImGui::Selectable((c.name + "##" + c.id).c_str(), c.id == play_clan_)) {
                    play_clan_ = c.id;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (ImGui::Button("Play", {em(7), 0})) {
            play_open_ = false;
            play();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em(7), 0})) {
            play_open_ = false;
        }
        end_dialog(play_open_);
    }
    if (begin_dialog("Take back", revert_open_)) {
        if (current_) {
            const bool own = current_->file.state == State::New;
            ImGui::Text(own ? "Delete %s from this mod?" : "Undo all this mod does to %s?", current_->file.path.c_str());
            ImGui::TextColored(kPale, "The file is removed from the mod's folder. This cannot be undone.");
            if (ImGui::Button(own ? "Delete it" : "Undo it all", {em(8), 0})) {
                try {
                    project_->revert(current_->file.path);
                    status_ = "Took back " + current_->file.path;
                    if (own) {
                        // Its tab closes; what was in it is gone.
                        std::erase_if(documents_, [&](const auto& d) { return d.get() == current_; });
                        current_ = nullptr;
                    } else {
                        load(*current_);
                    }
                    stale_ = true;
                    refresh();
                } catch (const std::exception& e) {
                    fail(e.what());
                }
                revert_open_ = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", {em(8), 0})) {
                revert_open_ = false;
            }
        } else {
            revert_open_ = false;
        }
        end_dialog(revert_open_);
    }
    if (begin_dialog("Not saved", close_open_)) {
        ImGui::TextUnformatted("There are changes that are not saved.");
        const auto leave = [&] {
            close_open_ = false;
            if (closing_program_) {
                closed_ = true;
            } else {
                close_mod();
            }
        };
        if (ImGui::Button("Save them", {em(8), 0})) {
            save_all();
            if (message_.empty()) {
                leave();
            } else {
                close_open_ = false;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Do not save", {em(8), 0})) {
            leave();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {em(8), 0})) {
            close_open_ = false;
        }
        end_dialog(close_open_);
    }
}

} // namespace openbl::editor
