#pragma once

// A table being edited: its entries as a tree, the game's values beside them.

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/kv_patch.hpp"

#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace openbl::editor {

class TableView {
public:
    // `was`: the table without the mod (nothing for one of its own); `now`: with it.
    TableView(const std::string& was, const std::string& now, bool editable);
    TableView(const TableView&) = delete;
    TableView& operator=(const TableView&) = delete;

    void draw();
    // Finds the file a value names, for the menu that opens it.
    void set_files(std::function<std::string(const std::string&)> named) { named_ = std::move(named); }
    std::string take_wanted() { return std::exchange(wanted_, {}); } // The file asked for.
    void show(const std::string& name); // Searches for it.

    const std::vector<formats::KvNode>& entries() const { return now_; }
    bool changed() const { return at_ != saved_; }
    void saved() { saved_ = at_; }
    void undo();
    void redo();
    // Takes a value still being typed, before saving.
    void commit();

private:
    // Where an entry is: its place in each block from the outermost.
    using Path = std::vector<std::size_t>;

    void draw_entries(const formats::KvCompared& in, Path& path);
    void draw_entry(const formats::KvCompared& e, Path& path);
    void draw_gone(const formats::KvNode& n, const Path& parent, const formats::KvCompared& in);
    void menu(const formats::KvCompared& e, const Path& path);
    void ask_popup();
    bool shown(const formats::KvNode& n) const { return search_.empty() || found_.contains(&n); }
    // Marks what the search finds, and the blocks round it; true if anything in `n` is.
    bool search(const formats::KvNode& n, const std::string& wanted);

    std::vector<formats::KvNode>& block(const Path& path); // The entries of a block; the table's for an empty path.
    // After this frame's drawing, which holds the entries as they are.
    void later(std::function<void()> edit) { edit_ = std::move(edit); }
    // The entries were edited: another step to take back. `same_places`: only a value or a name, so what the search
    // shows stays, even if it would no longer find it.
    void changed_now(bool same_places = false);
    void compare(bool same_places = false);

    std::vector<formats::KvNode> was_, now_;
    formats::KvCompared compared_;
    bool editable_ = false;

    std::vector<std::vector<formats::KvNode>> steps_; // Each as it was after an edit; the first as opened.
    std::size_t at_ = 0, saved_ = 0;
    std::function<void()> edit_;

    std::function<std::string(const std::string&)> named_;
    std::string wanted_;

    std::string search_;
    bool only_changed_ = false, open_found_ = false;
    std::set<const formats::KvNode*> found_;

    // A value being typed: committed as the field is left.
    const formats::KvNode* typing_ = nullptr;
    std::string typed_;
    Path typing_path_;

    // The question open: a new entry, another name, a long value.
    enum class Ask { None, Value, Block, Rename, Long } ask_ = Ask::None;
    bool ask_open_ = false;
    Path ask_path_;
    std::string ask_key_, ask_value_;
};

// What tells a block from others of its key ("Celerity"); empty if nothing does.
std::string title_of(const formats::KvNode& block);

} // namespace openbl::editor
