#pragma once

// The load menu (docs/UI.md#load-game): gameui.dll's CLoadGameDialog, laid
// out by resource/LoadGameDialog.res over the main menu. The saves, the
// newest first, in a list with their name, map, play time and date; one
// selected (a click), loaded with Load game or a double click.

#include "openbl/formats/localization.hpp"
#include "openbl/game/saves.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>
#include <vector>

namespace openbl::ui {

class LoadDialog {
public:
    LoadDialog(render::UiRenderer& ui, const formats::Localization& strings);

    // Shows these saves, the first selected.
    void open(std::vector<game::SaveSummary> saves);
    const std::vector<game::SaveSummary>& saves() const { return saves_; }
    const game::SaveSummary* selected() const;

    enum class Action { None, Load, Cancel };
    // A click at (x, y); `double_click`: the second of two quick ones.
    Action click(float x, float y, bool double_click = false);
    // The mouse wheel over the list: rows to scroll (down positive).
    void scroll(int rows);

    void draw();

private:
    // 1024x768 units of the dialog (its .res) to screen pixels.
    render::UiRect rect(float x, float y, float w, float h) const;
    std::size_t visible_rows() const;
    std::string text(const char* token, const char* fallback) const;

    render::UiRenderer& ui_;
    const formats::Localization& strings_;
    std::vector<game::SaveSummary> saves_;
    std::size_t selected_ = 0, first_ = 0;
};

} // namespace openbl::ui
