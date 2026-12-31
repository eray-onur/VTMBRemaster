#include "editor.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/platform/desktop.hpp"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <utility>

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

Editor::Editor(Settings settings, rhi::Device& device, ImGuiRenderer& ui)
    : settings_(std::move(settings)), device_(device), stage_(device, ui, voices_), change_line_(settings_.user_dir / "changes.txt") {
    refresh();
}

Editor::~Editor() { drop_documents(); }

void Editor::drop_documents() {
    device_.wait_idle();
    documents_.clear();
    leaving_.clear();
    current_ = nullptr;
    stage_.set_project(nullptr);
}

// The mod's files as they are on the disk now: those it was given by other programs.
void Editor::read_again() {
    std::vector<std::string> shown;
    const std::string front = current_ ? current_->file.path : std::string();
    for (const auto& d : documents_) {
        if (d->preview) {
            shown.push_back(d->file.path);
        }
    }
    device_.wait_idle();
    current_ = nullptr;
    std::erase_if(documents_, [](const auto& d) { return d->preview != nullptr; });
    for (const auto& d : documents_) {
        if (d->map) {
            d->map->drop_scene(); // Drawn from the files as they were.
        }
    }
    leaving_.clear();
    stage_.set_project(nullptr);
    project_->read_again();
    stage_.set_project(&*project_);
    refresh();
    for (const std::string& path : shown) {
        if (project_->exists(path)) {
            open_file(path);
        }
    }
    for (const auto& d : documents_) {
        d->bring_up = d->file.path == front;
    }
    status_ = "Read the mod's files again";
    stale_ = true;
}

void Editor::render(rhi::CommandList& commands) {
    if (current_ && current_->preview) {
        current_->preview->render(commands);
    } else if (current_ && current_->map) {
        current_->map->render(commands);
    }
}

void Editor::refresh() {
    rows_.clear();
    rows_kind_ = -1; // They point into the files.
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
    std::fprintf(stderr, "%s\n", what.c_str());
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
        drop_documents();
        project_.emplace(settings_.game_dir, mods_dir(), mod);
        stage_.set_project(&*project_);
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
    sharing_ = {}; // Waits for it.
    share_open_ = false;
    drop_documents();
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
    try {
        load(*d);
    } catch (const std::exception& e) {
        const std::string why = e.what();
        fail(why.find(path) != std::string::npos ? why : path + " cannot be shown: " + why);
        return;
    }
    documents_.push_back(std::move(d));
}

void Editor::load(Document& d) {
    d.file.state = project_->state(d.file.path);
    d.note.clear();
    if (!ModProject::edited(d.file.kind)) {
        d.preview = make_preview(stage_, d.file.kind, d.file.path);
        return;
    }
    if (d.file.kind == Kind::Map) {
        d.map = std::make_unique<MapView>(stage_, d.file.path, project_->editable());
        return;
    }
    if (d.file.state == State::Game && !project_->base_text(d.file.path)) {
        d.file.state = State::New; // Not saved yet.
    }
    const std::string base = project_->base_text(d.file.path).value_or("");
    const std::string now = project_->text(d.file.path).value_or("");
    switch (d.file.kind) {
    case Kind::Table:
        d.table = std::make_unique<TableView>(base, now, project_->editable());
        d.table->set_files([this](const std::string& value) { return project_->named_file(value); });
        if (project_->patch(d.file.path).find("//") != std::string::npos) {
            d.note = "The patch of this table has comments, written by hand. Saving writes it anew, without them.";
        }
        break;
    case Kind::Dialogue:
        d.dialogue = std::make_unique<DialogueView>(d.file.path, base, now, *project_, voices_);
        break;
    case Kind::Script:
        d.base = formats::cp1252_to_utf8(d.file.state == State::New ? std::string() : base);
        std::erase(d.base, '\r');
        d.text = formats::cp1252_to_utf8(d.file.state == State::Whole || d.file.state == State::New ? now
                                                                                                    : project_->patch(d.file.path));
        std::erase(d.text, '\r');
        d.saved = d.text;
        break;
    default:
        break;
    }
}

void Editor::save(Document& d) {
    if (d.table) {
        d.table->commit();
    } else if (d.dialogue) {
        d.dialogue->commit();
    }
    if (!d.changed() || !project_->editable()) {
        return;
    }
    try {
        ModProject::Saved s;
        if (d.table) {
            s = project_->save_table(d.file.path, d.table->entries());
            d.table->saved();
        } else if (d.dialogue) {
            s = project_->save_dialogue(d.file.path, d.dialogue->lines());
            d.dialogue->saved();
        } else if (d.map) {
            s = project_->save_map(d.file.path, d.map->edit().patch(), d.map->edit().text(), d.map->props().patch(),
                                   d.map->props().places_text());
            d.map->saved();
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
                                  utf8(settings_.user_dir), "--take-changes", utf8(settings_.user_dir / "changes.txt")};
    if (!play_map_.empty()) {
        args.insert(args.end(), {"--map", play_map_, "--walk", "--clan", play_clan_});
    }
    if (settings_.game_program.empty() || !platform::start_program(settings_.game_program, args)) {
        fail("The game's program, VTMBRemastered, could not be started. It has to be in the editor's folder.");
    } else {
        status_ = "Started the game" + (play_map_.empty() ? std::string() : " in " + play_map_);
    }
}

void Editor::update_game() {
    save_all();
    if (!message_.empty()) {
        return;
    }
    change_line_.ask();
    asked_game_ = std::chrono::steady_clock::now();
    game_answered_ = false;
    status_ = "Telling the game...";
}

void Editor::open_share() {
    save_all();
    if (!message_.empty()) {
        return;
    }
    details_ = project_->details();
    shared_.reset();
    share_open_ = true;
}

void Editor::share() {
    try {
        const auto now = project_->details();
        if (details_.name != now.name || details_.version != now.version || details_.author != now.author ||
            details_.description != now.description) {
            project_->set_details(details_);
        }
        shared_.reset();
        sharing_ = std::async(std::launch::async, [game = settings_.game_dir, mods = mods_dir(), dir = utf8(project_->info().dir),
                                                   out = settings_.user_dir / "packed"] { return modding::pack_to_share(game, mods, dir, out); });
    } catch (const std::exception& e) {
        fail(e.what());
    }
}

void Editor::draw_share() {
    if (!project_) {
        share_open_ = false;
    }
    if (sharing_.valid() && sharing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            shared_ = sharing_.get();
            status_ = "Packed " + utf8(shared_->packed.file);
        } catch (const std::exception& e) {
            fail(e.what());
            return;
        }
    }
    if (!begin_dialog("Pack it to share", share_open_)) {
        return;
    }
    const float width = em(30);
    const auto size_of = [](std::uintmax_t bytes) {
        char text[32];
        std::snprintf(text, sizeof(text), bytes < 1000000 ? "%.0f KB" : "%.1f MB",
                      bytes < 1000000 ? std::ceil(static_cast<double>(bytes) / 1e3) : static_cast<double>(bytes) / 1e6);
        return std::string(text);
    };
    ImGui::PushTextWrapPos(width);
    if (shared_) {
        const auto& p = shared_->packed;
        ImGui::TextColored(kNew, "Packed.");
        ImGui::TextUnformatted(utf8(p.file).c_str());
        ImGui::TextColored(kPale, "%zu files, %s, packed into %s.", p.files, size_of(p.bytes).c_str(), size_of(p.packed).c_str());
        const auto list = [&](const char* what, const std::vector<std::string>& files) {
            if (files.empty()) {
                return;
            }
            ImGui::TextUnformatted(what);
            for (std::size_t i = 0; i < files.size() && i < 6; ++i) {
                ImGui::TextColored(kPale, "  %s", files[i].c_str());
            }
            if (files.size() > 6) {
                ImGui::TextColored(kPale, "  and %zu more", files.size() - 6);
            }
        };
        list("Left out, as they are the same as the game's or those of a mod it needs:", shared_->copies);
        list("Left out, as they are no part of a mod:", p.left_out);
        ImGui::Spacing();
        ImGui::TextUnformatted("Others install it in OpenBL with Mods, Install a mod... in the main menu.");
        for (const auto& need : project_->info().needs) {
            ImGui::TextColored(kChanged, "They need %s too, which is not in it.", need.id.c_str());
        }
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Show it", {em(7), 0})) {
            platform::show_folder(p.file.parent_path());
        }
        ImGui::SameLine();
        if (ImGui::Button("Close", {em(7), 0})) {
            share_open_ = false;
        }
        end_dialog(share_open_);
        return;
    }
    const bool packing = sharing_.valid();
    ImGui::BeginDisabled(packing);
    ImGui::TextUnformatted("Name");
    ImGui::SetNextItemWidth(width);
    ImGui::InputText("##name", &details_.name);
    ImGui::TextUnformatted("Version");
    ImGui::SetNextItemWidth(em(8));
    ImGui::InputText("##version", &details_.version);
    ImGui::SameLine();
    ImGui::TextColored(kPale, "Make it higher each time you share it.");
    ImGui::TextUnformatted("Author");
    ImGui::SetNextItemWidth(width);
    ImGui::InputText("##author", &details_.author);
    ImGui::TextUnformatted("Description");
    ImGui::InputTextMultiline("##description", &details_.description, {width, em(5)}, ImGuiInputTextFlags_WordWrap);
    vfs::ModInfo named = project_->info();
    named.version = details_.version;
    const auto out = settings_.user_dir / "packed" / modding::package_name(named);
    std::error_code ec;
    if (details_.version.find_first_not_of("0123456789.") == std::string::npos && std::filesystem::exists(out, ec)) {
        ImGui::TextColored(kChanged, "There is a package of this version already: it is packed anew.");
    }
    const auto errors = std::count_if(problems_.begin(), problems_.end(), [](const Finding& f) { return f.kind == Finding::Kind::Error; });
    if (errors > 0) {
        ImGui::TextColored(kError, "The check has found %d error%s in it: look at them first.", static_cast<int>(errors), errors == 1 ? "" : "s");
    } else if (checking_.valid()) {
        ImGui::TextColored(kPale, "The mod is still being checked.");
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button(packing ? "Packing..." : "Pack it", {em(7), 0})) {
        share();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {em(7), 0})) {
        share_open_ = false;
    }
    ImGui::EndDisabled();
    end_dialog(share_open_);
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
        } else if (d->dialogue) {
            d->dialogue->commit();
        }
    }
    if (project_ && unsaved()) {
        close_open_ = closing_program_ = true;
    } else {
        closed_ = true;
    }
}

void Editor::draw() {
    if (std::exchange(leave_mod_, false)) {
        close_mod();
    }
    if (asked_game_) {
        if (const auto a = change_line_.answer()) {
            game_answered_ = true;
            status_ = a->text;
            if (a->done) {
                asked_game_.reset();
            }
        } else if (const auto waited = std::chrono::steady_clock::now() - *asked_game_; !game_answered_ && waited > std::chrono::seconds(4)) {
            // One that is still loading answers when it is done.
            status_ = "Saved. No game has answered: one started here with Play takes changes while it runs.";
            if (waited > std::chrono::seconds(60)) {
                asked_game_.reset();
            }
        }
    }
    if (!leaving_.empty()) {
        device_.wait_idle();
        leaving_.clear();
    }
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
            const bool kept = m.legacy() || m.dir.parent_path() != mods_dir(); // As it is: never written to.
            if (kept != game) {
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
            ImGui::TextColored(kPale, "%s", m.shown_version().c_str());
            if (m.legacy()) {
                ImGui::SameLine();
                ImGui::TextColored(kPale, "Legacy: made for the original game");
            }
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
    ImGui::SeparatorText("Mods made for the original game, or in its folder");
    ImGui::TextColored(kPale, "These are never changed. A new mod can be built on top of one.");
    if (const std::string w = list(true); !w.empty()) {
        wanted = w;
    }
    if (!wanted.empty()) {
        open_mod(wanted);
    }
}

void Editor::draw_menu() {
    bool want_close = false, want_reading = false, want_update = false;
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
            want_reading = ImGui::MenuItem("Read its files again", "F6");
            if (ImGui::MenuItem("Pack it to share...", nullptr, false, project_->editable())) {
                open_share();
            }
            ImGui::Separator();
            want_close = ImGui::MenuItem("Close the mod");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("New", project_->editable())) {
            using Thing = NewThings::Kind;
            for (const auto& [name, kind] : {std::pair("Discipline...", Thing::Discipline), std::pair("Clan...", Thing::Clan),
                                             std::pair("History...", Thing::History), std::pair("Feat...", Thing::Feat),
                                             std::pair("Item...", Thing::Item), std::pair("Quest...", Thing::Quest)}) {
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
            if (ImGui::MenuItem("Table, dialogue or script...")) {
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
        if (ImGui::MenuItem("Update the game", "F7")) {
            want_update = true;
        }
        const std::string& name = project_->info().name.empty() ? project_->info().id : project_->info().name;
        ImGui::TextColored(kPale, "  %s", name.c_str());
        if (!project_->editable()) {
            ImGui::TextColored(kChanged, project_->info().legacy() ? "  read only: it was made for the original game"
                                                                   : "  read only: it is in the game's folder");
        }
        ImGui::EndMenuBar();
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, ImGuiInputFlags_RouteGlobal) && current_) {
        save(*current_);
    }
    if (ImGui::Shortcut(ImGuiKey_F5, ImGuiInputFlags_RouteGlobal)) {
        play_open_ = true;
    }
    if (current_ && (current_->table || current_->dialogue || current_->map) && project_->editable() && !ImGui::GetIO().WantTextInput) {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_RouteGlobal)) {
            current_->table ? current_->table->undo() : current_->dialogue ? current_->dialogue->undo() : current_->map->undo();
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiInputFlags_RouteGlobal)) {
            current_->table ? current_->table->redo() : current_->dialogue ? current_->dialogue->redo() : current_->map->redo();
        }
    }
    if (want_update || ImGui::Shortcut(ImGuiKey_F7, ImGuiInputFlags_RouteGlobal)) {
        update_game();
    }
    if (want_reading || ImGui::Shortcut(ImGuiKey_F6, ImGuiInputFlags_RouteGlobal)) {
        read_again();
    }
    if (want_close) {
        if (unsaved()) {
            close_open_ = true;
            closing_program_ = false;
        } else {
            leave_mod_ = true; // Once what is on the frame is drawn.
        }
    }
}

// Those that fit what is searched for: by their whole paths, or by folder.
void Editor::list_shown() {
    if (rows_kind_ == kind_ && rows_mine_ == only_mine_ && rows_search_ == file_search_) {
        return;
    }
    rows_kind_ = kind_;
    rows_mine_ = only_mine_;
    rows_search_ = file_search_;
    rows_.clear();
    constexpr int kAll = static_cast<int>(Kind::Sound) + 2;
    const std::string wanted = lower(file_search_);
    std::vector<const ModProject::File*> shown;
    for (const auto& f : files_) {
        if ((wanted.empty() || f.path.find(wanted) != std::string::npos) && (!only_mine_ || f.state != State::Game) &&
            (kind_ == kAll || (kind_ == 0 ? ModProject::edited(f.kind) : static_cast<int>(f.kind) == kind_ - 1))) {
            shown.push_back(&f);
        }
    }
    if (!wanted.empty() || only_mine_) {
        for (const auto* f : shown) {
            rows_.push_back({{}, f, false});
        }
        return;
    }
    const auto folder = [](const ModProject::File* f) { return std::string_view(f->path).substr(0, f->path.rfind('/')); };
    std::stable_sort(shown.begin(), shown.end(), [&](const auto* a, const auto* b) { return folder(a) < folder(b); });
    for (std::size_t i = 0; i < shown.size();) {
        const std::string dir(folder(shown[i]));
        const bool expanded = open_folders_.contains(dir);
        const std::size_t head = rows_.size();
        rows_.push_back({dir, nullptr, false});
        for (; i < shown.size() && folder(shown[i]) == dir; ++i) {
            rows_[head].mine = rows_[head].mine || shown[i]->state != State::Game;
            if (expanded) {
                rows_.push_back({dir, shown[i], false});
            }
        }
    }
}

void Editor::draw_files() {
    if (!project_) {
        return;
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##files", "Find a file", &file_search_);
    ImGui::SetNextItemWidth(em(11));
    ImGui::Combo("##kind", &kind_,
                 "Files to edit\0Tables\0Dialogues\0Scripts\0Maps\0Models\0Materials\0Textures\0Particles\0Sounds\0All files\0", 11);
    ImGui::SameLine();
    ImGui::Checkbox("This mod's", &only_mine_);
    ImGui::Separator();
    ImGui::BeginChild("list");
    list_shown();
    std::string open, turned;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows_.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const Row& r = rows_[static_cast<std::size_t>(i)];
            if (!r.file) {
                const bool expanded = open_folders_.contains(r.folder);
                ImGui::PushStyleColor(ImGuiCol_Text, r.mine ? kChanged : colour_of(State::Game));
                ImGui::SetNextItemOpen(expanded);
                if (ImGui::TreeNodeEx(r.folder.c_str(), ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth) != expanded) {
                    turned = r.folder;
                }
                ImGui::PopStyleColor();
                continue;
            }
            const ModProject::File& f = *r.file;
            const float in = r.folder.empty() ? 0 : ImGui::GetTreeNodeToLabelSpacing();
            if (in > 0) {
                ImGui::Indent(in);
            }
            ImGui::PushStyleColor(ImGuiCol_Text, colour_of(f.state));
            const std::string label = r.folder.empty() ? f.path : f.path.substr(r.folder.size() + 1);
            if (ImGui::Selectable((label + "##" + f.path).c_str(), current_ && current_->file.path == f.path)) {
                open = f.path;
            }
            ImGui::PopStyleColor();
            ImGui::SetItemTooltip("%s\n%s", f.path.c_str(), name_of(f.state));
            if (in > 0) {
                ImGui::Unindent(in);
            }
        }
    }
    ImGui::EndChild();
    if (!turned.empty()) {
        if (!open_folders_.erase(turned)) {
            open_folders_.insert(turned);
        }
        rows_kind_ = -1;
    }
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
    for (auto& d : documents_) {
        if (!d->open) {
            current_ = current_ == d.get() ? nullptr : current_;
            leaving_.push_back(std::move(d));
        }
    }
    std::erase(documents_, nullptr);
    if (!wanted_.empty()) {
        open_file(std::exchange(wanted_, {}));
    }
}

void Editor::draw_document(Document& d) {
    ImGui::TextColored(kPale, "%s", (d.file.path + "   " + name_of(d.file.state)).c_str());
    if (d.preview) {
        if (const auto from = project_->with().source_of(d.file.path)) {
            ImGui::SameLine();
            ImGui::TextColored(kPale, "  in %s", utf8(from->file.filename()).c_str());
            ImGui::SetItemTooltip("%s", utf8(from->file).c_str());
        }
        d.preview->draw();
        wanted_ = d.preview->take_wanted();
        return;
    }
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
        wanted_ = d.table->take_wanted();
        return;
    }
    if (d.map) {
        d.map->draw();
        return;
    }
    if (d.dialogue) {
        d.dialogue->draw(problems_);
        if (const std::string why = d.dialogue->take_problem(); !why.empty()) {
            fail(why);
        }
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
    int entry = 0;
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
                if (open.starts_with("maps/") && open.ends_with(".ent")) {
                    open.replace(open.size() - 3, 3, "bsp"); // A map's patch.
                } else if (open.starts_with("maps/") && open.ends_with(".props")) {
                    open.replace(open.size() - 5, 5, "bsp"); // Its static props'.
                }
                entry = f.entry;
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
            for (const auto& d : documents_) {
                if (entry && d->file.path == open && d->dialogue) {
                    d->dialogue->show(entry);
                }
            }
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
    if (begin_dialog("New table, dialogue or script", new_file_open_)) {
        ImGui::TextUnformatted("Where it is in the mod");
        ImGui::SetNextItemWidth(em(30));
        ImGui::InputText("##path", &new_file_);
        ImGui::TextColored(kPale, "A table in vdata/ ends in .txt, a dialogue in dlg/ in .dlg,\na script in python/ in .py.");
        const std::string path = formats::normalize_game_path(new_file_);
        const auto kind = ModProject::kind_of(path);
        const bool fits = kind && ModProject::edited(*kind) && path.find("..") == std::string::npos;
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
    if (share_open_) {
        draw_share();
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
                leave_mod_ = true; // Once what is on the frame is drawn.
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
