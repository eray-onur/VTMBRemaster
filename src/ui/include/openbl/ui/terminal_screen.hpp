#pragma once

// A computer's terminal on screen (docs/scripting/computers.md): its rows
// of text in green on a dark panel, each character in its column
// as on the original's screen; "Press CTRL-C to use the Hacking feat" under
// it while a password is asked. The original draws the terminal on the
// computer's monitor in the world, the camera moving to it; OpenBL shows it
// over the view instead.

#include "openbl/game/terminal.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <string>
#include <vector>

namespace openbl::ui {

class TerminalScreen {
public:
    explicit TerminalScreen(render::UiRenderer& ui) : ui_(ui) {}

    // `hint`: the HUD's line for hacking (Hacking_Strings 0), when asked.
    void draw(const game::Terminal& terminal, const std::string& hint, double now);

private:
    render::UiRenderer& ui_;
};

} // namespace openbl::ui
