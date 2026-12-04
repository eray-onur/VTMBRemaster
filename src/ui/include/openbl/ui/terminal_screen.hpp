#pragma once

// A terminal drawn over the view (docs/scripting/computers.md): its rows of
// text in green on a dark panel, each character in its column; "Press
// CTRL-C to use the Hacking feat" under it while a password is asked. A
// computer's terminal is on its monitor in the world, as in the original
// (game::paint_terminal), and only the hint is drawn here; a keypad's is
// still drawn so.

#include "openbl/game/terminal.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <string>
#include <vector>

namespace openbl::ui {

class TerminalScreen {
public:
    explicit TerminalScreen(render::UiRenderer& ui) : ui_(ui) {}

    // `hint`: the HUD's line for hacking (Hacking_Strings 0), when asked.
    // `hint_only`: the terminal itself is on its monitor in the world.
    void draw(const game::Terminal& terminal, const std::string& hint, double now, bool hint_only = false);

private:
    render::UiRenderer& ui_;
};

} // namespace openbl::ui
