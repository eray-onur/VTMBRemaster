#pragma once

// The load and save menus (docs/UI.md#load-game, #save-game): gameui.dll's
// CLoadGameDialog and CSaveGameDialog, laid out by resource/LoadGameDialog.res
// and SaveGameDialog.res over the main menu. The saves, the newest first, in
// a list with their name, map, play time and date; one selected (a click),
// loaded with Load game or a double click. A column's header sorts by it.
// Saving lists "New saved game" with the saves it can overwrite, its name
// typed in place.

#include "openbl/formats/localization.hpp"
#include "openbl/game/saves.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::ui {

class LoadDialog {
public:
    LoadDialog(render::UiRenderer& ui, const formats::Localization& strings);

    enum class Mode { Load, Save };
    // Shows these saves, the first row selected. Saving: "New saved game"
    // is the first row, its name empty.
    void open(std::vector<game::SaveSummary> saves, Mode mode = Mode::Load);
    Mode mode() const { return mode_; }
    // The saves in the order they were given, not as the list shows them.
    const std::vector<game::SaveSummary>& saves() const { return saves_; }
    // The save selected; null for none, or for "New saved game".
    const game::SaveSummary* selected() const;
    // Saving with "New saved game" selected.
    bool new_save_selected() const;
    // The name typed for a new save.
    const std::string& new_name() const { return new_name_; }
    // Typing goes to the new save's name while it is selected.
    void type(std::string_view text, bool backspace);

    enum class Action { None, Load, Save, Delete, Cancel };
    // A click at (x, y); `double_click`: the second of two quick ones.
    Action click(float x, float y, bool double_click = false);
    // The mouse at (x, y) each frame, `held` while its button is down: it
    // drags the scroll bar's thumb a click took hold of.
    void point(float x, float y, bool held);
    // The mouse wheel over the list: rows to scroll (down positive).
    void scroll(int rows);
    // Sorts by a column (0 Saved Game ... 3 Time Stamp) as a click on its
    // header does: the column sorted by already turns its order round.
    void sort_by(int column);
    // The row the list shows at `row`: an index into saves(), or -1 for
    // "New saved game".
    int row_entry(std::size_t row) const { return row < order_.size() ? order_[row] : -1; }

    void draw();

private:
    // 1024x768 units of the dialog (its .res) to screen pixels.
    render::UiRect rect(float x, float y, float w, float h) const;
    std::size_t rows() const; // Saves, and "New saved game" when saving.
    std::size_t visible_rows() const;
    const game::SaveSummary& entry(int index) const; // A save, or the new save's row (-1).
    void sort();
    // The scroll bar's thumb, in .res units down the list; nullopt while
    // every row is shown.
    struct Thumb {
        float top, length, track_top, track_length;
    };
    std::optional<Thumb> thumb() const;
    std::string text(const char* token, const char* fallback) const;
    // Only OpenBL's saves can be deleted (the original's are in the game's folder).
    bool can_delete() const;

    render::UiRenderer& ui_;
    const formats::Localization& strings_;
    Mode mode_ = Mode::Load;
    std::vector<game::SaveSummary> saves_;
    std::vector<int> order_;      // The rows: indices into saves_, -1 for "New saved game".
    game::SaveSummary new_row_;   // The new save's row as the sort sees it.
    std::size_t selected_ = 0, first_ = 0;
    std::string new_name_;
    // ListPanel's sort: the column and the one before it (for ties), each
    // with its direction. The dialogs sort by the time stamp (column 3).
    int sort_column_ = 3, tie_column_ = 2;
    bool ascending_ = true, tie_ascending_ = true;
    // A drag of the thumb: where the mouse took it and the first row then.
    std::optional<float> drag_y_;
    std::size_t drag_first_ = 0;
};

} // namespace openbl::ui
