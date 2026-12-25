#pragma once

// The mod editor's windows (docs/MOD_EDITOR.md).

#include "dialogue_view.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/project.hpp"
#include "new_things.hpp"
#include "table_view.hpp"

#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace openbl::editor {

struct Settings {
    std::filesystem::path game_dir, user_dir;
    std::filesystem::path game_program; // VTMBRemastered; empty if it is not beside the editor.
};

class Editor {
public:
    explicit Editor(Settings settings);

    void open_mod(const std::string& mod); // Its id, folder's name or path.
    void open_file(const std::string& path);
    void draw();

    // The window was asked to close: true at once if nothing is unsaved, else
    // after the user has answered.
    void list_clans();
    void ask_to_close();
    bool closed() const { return closed_; }
    std::string title() const;

private:
    struct Document {
        modding::ModProject::File file;
        std::unique_ptr<TableView> table; // A table.
        std::unique_ptr<DialogueView> dialogue;
        std::string base, text, saved;    // A script: what is below it, the mod's part.
        std::string note;
        bool open = true, bring_up = true;
        bool changed() const { return table ? table->changed() : dialogue ? dialogue->changed() : text != saved; }
    };

    void draw_start();
    void draw_menu();
    void draw_files();
    void draw_documents();
    void draw_document(Document& d);
    void draw_problems();
    void draw_popups();

    void load(Document& d);
    void save(Document& d);
    void save_all();
    void close_mod();
    bool unsaved() const;
    void check();
    void play();
    void refresh();
    void fail(const std::string& what);
    std::filesystem::path mods_dir() const { return settings_.user_dir / "mods"; }

    Settings settings_;
    std::vector<vfs::ModInfo> mods_; // The start screen's.
    std::optional<modding::ModProject> project_;
    std::vector<modding::ModProject::File> files_;
    std::vector<std::unique_ptr<Document>> documents_;
    Document* current_ = nullptr;

    std::string file_search_;
    bool only_mine_ = false;
    int kind_ = 0; // Of the files shown: 0 all, 1 tables, 2 dialogues, 3 scripts.

    std::future<std::vector<modding::Finding>> checking_;
    std::vector<modding::Finding> problems_;
    bool checked_ = false, stale_ = false;

    VoicePlayer voices_;
    NewThings new_things_;
    modding::NewMod new_mod_;
    bool new_mod_open_ = false, new_file_open_ = false, play_open_ = false, close_open_ = false, revert_open_ = false;
    bool closing_program_ = false, closed_ = false;
    std::string new_file_, play_map_, play_search_;
    std::string play_clan_ = "Brujah"; // As `--clan` takes it.
    std::vector<modding::Choice> clans_; // For the Play dialog.
    std::vector<std::string> maps_;
    std::string message_; // An error to show.
    std::string status_;
};

} // namespace openbl::editor
