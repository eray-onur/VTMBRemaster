#pragma once

// A terminal drawn over the view (docs/scripting/computers.md): its rows of
// text in green on a dark panel, each character in its column. Only without
// the game's own font: with it, a terminal is on its monitor in the world, as
// in the original (game::paint_terminal).

#include "openbl/game/terminal.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <string>
#include <vector>

namespace openbl::ui {

class TerminalScreen {
public:
    explicit TerminalScreen(render::UiRenderer& ui) : ui_(ui) {}

    void draw(const game::Terminal& terminal, double now);

private:
    render::UiRenderer& ui_;
};

} // namespace openbl::ui
