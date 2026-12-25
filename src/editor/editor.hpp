#pragma once

// The mod editor's windows (docs/MOD_EDITOR.md).

#include "dialogue_view.hpp"
#include "map_view.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/project.hpp"
#include "openbl/vfs/mod_changes.hpp"
#include "new_things.hpp"
#include "preview.hpp"
#include "table_view.hpp"

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace openbl::editor {

struct Settings {
    std::filesystem::path game_dir, user_dir;
    std::filesystem::path game_program; // VTMBRemastered; empty if it is not beside the editor.
};

class Editor {
public:
    Editor(Settings settings, rhi::Device& device, ImGuiRenderer& ui);
    ~Editor();

    void open_mod(const std::string& mod); // Its id, folder's name or path.
    void open_file(const std::string& path);
    void draw();
    // What the last draw() shows of the game, off screen: in the frame, before the window.
    void render(rhi::CommandList& commands);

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
        std::unique_ptr<MapView> map;
        std::unique_ptr<Preview> preview; // Only looked at.
        std::string base, text, saved;    // A script: what is below it, the mod's part.
        std::string note;
        bool open = true, bring_up = true;
        bool changed() const { return table ? table->changed() : dialogue ? dialogue->changed() : map ? map->changed() : text != saved; }
    };

    void draw_start();
    void draw_menu();
    void draw_files();
    void list_shown();
    void draw_documents();
    void draw_document(Document& d);
    void draw_problems();
    void draw_popups();

    void load(Document& d);
    void save(Document& d);
    void save_all();
    void close_mod();
    void drop_documents();
    void read_again();
    bool unsaved() const;
    void check();
    void play();
    void open_share();
    void share();
    void draw_share();
    void update_game(); // The running game takes what is saved.
    void refresh();
    void fail(const std::string& what);
    std::filesystem::path mods_dir() const { return settings_.user_dir / "mods"; }

    Settings settings_;
    std::vector<vfs::ModInfo> mods_; // The start screen's.
    std::optional<modding::ModProject> project_;
    std::vector<modding::ModProject::File> files_;
    std::vector<std::unique_ptr<Document>> documents_;
    Document* current_ = nullptr;

    std::string wanted_; // A file one shown asks to open.

    std::string file_search_;
    bool only_mine_ = false;
    int kind_ = 0; // Of the files shown: 0 those changed here, then one of ModProject::Kind, last all.
    // The list as it is drawn: a folder (no file) or a file; made again when what it is made of changes.
    struct Row {
        std::string folder;
        const modding::ModProject::File* file = nullptr;
        bool mine = false; // A folder with something of the mod's in it.
    };
    std::vector<Row> rows_;
    std::set<std::string> open_folders_;
    std::string rows_search_;
    int rows_kind_ = -1;
    bool rows_mine_ = false;

    std::future<std::vector<modding::Finding>> checking_;
    std::vector<modding::Finding> problems_;
    bool checked_ = false, stale_ = false;

    rhi::Device& device_;
    VoicePlayer voices_;
    PreviewStage stage_;
    std::vector<std::unique_ptr<Document>> leaving_; // Closed, but on the frame being drawn.
    NewThings new_things_;
    modding::NewMod new_mod_;
    bool new_mod_open_ = false, new_file_open_ = false, play_open_ = false, close_open_ = false, revert_open_ = false;
    bool closing_program_ = false, closed_ = false, leave_mod_ = false;
    std::string new_file_, play_map_, play_search_;
    std::string play_clan_ = "Brujah"; // As `--clan` takes it.
    std::vector<modding::Choice> clans_; // For the Play dialog.
    std::vector<std::string> maps_;
    // Pack to share: what is asked, the packing, and what came of it.
    bool share_open_ = false;
    modding::ModProject::Details details_;
    std::future<modding::Shared> sharing_;
    std::optional<modding::Shared> shared_;
    vfs::ChangeLine change_line_;
    std::optional<std::chrono::steady_clock::time_point> asked_game_; // Until it is done, or none answered.
    bool game_answered_ = false;
    std::string message_; // An error to show.
    std::string status_;
};

} // namespace openbl::editor
