#pragma once

// The mod menu (OpenBL's; docs/MODS.md#menu), in the look of the original's
// load menu: the installed mods in a list, those made for the original under
// one heading and those made for OpenBL under another, a tick at each one
// played, in the order they load; what the selected one says of itself; a name for the set,
// if it is to have one; Play, which starts the game with them; Install a
// mod, from a .zip; and Game folder, for another install of the game.

#include "openbl/formats/localization.hpp"
#include "openbl/render/ui_renderer.hpp"
#include "openbl/vfs/mod_list.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::ui {

class ModsDialog {
public:
    ModsDialog(render::UiRenderer& ui, const formats::Localization& strings) : ui_(ui), strings_(strings) {}

    // `set`: the name of the set played now; empty if it has none.
    void open(vfs::ModList list, std::string set);
    const vfs::ModList& list() const { return list_; }
    const std::string& set_name() const { return set_; }
    // The mods can be played, and the set's name can be a folder's.
    bool can_play() const;

    enum class Action { None, Play, Cancel, GameFolder, Install };
    Action click(float x, float y, bool double_click = false);
    // Mods just installed go into the list, the first of them selected.
    void put(const std::vector<vfs::ModInfo>& mods);
    // Shown over what the selected mod says, until the next click; while
    // `busy` it stays, and Play and Install wait.
    void say(std::string message, bool busy = false);
    bool busy() const { return busy_; }
    void scroll(int rows);
    // Typing goes to the set's name.
    void type(std::string_view text, bool backspace);

    void draw();

private:
    render::UiRect rect(float x, float y, float w, float h) const;
    std::string text(const char* token, const char* fallback) const;
    void show_selected();
    // The list's rows: a heading (kNoEntry; which one by `legacy`) or a mod.
    struct Row {
        std::size_t entry;
        bool legacy;
    };
    static constexpr std::size_t kNoEntry = static_cast<std::size_t>(-1);
    std::vector<Row> list_rows() const;

    render::UiRenderer& ui_;
    const formats::Localization& strings_;
    vfs::ModList list_;
    std::string set_, message_;
    bool busy_ = false;
    std::size_t selected_ = 0; // Of the list's entries.
    std::size_t first_ = 0;    // Of the rows, the first shown.
};

} // namespace openbl::ui
