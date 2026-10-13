#pragma once

// The dialogue box (docs/UI.md#dialogue): the original's panel at the bottom
// of the screen, with the NPC's line in gold (shown when the player asks for
// it, or always with the option) and the numbered replies under it. Measured
// from footage of the original at 1280x720; scales with the screen height.

#include "openbl/game/dialogue.hpp"
#include "openbl/render/ui_renderer.hpp"

namespace openbl::ui {

class DialogueBox {
public:
    explicit DialogueBox(render::UiRenderer& ui) : ui_(ui) {}

    // The NPC's line above the replies: the left mouse button toggles it in
    // the original, and a game option keeps it shown.
    bool show_npc_line = false;

    // malkavian: the player is a Malkavian, whose replies use their own font.
    // speaking: the NPC's voice line is playing; the replies wait for it, and
    // the player's last pick shows dimmed meanwhile.
    void draw(const game::Dialogue& dialogue, bool malkavian, bool speaking = false);

private:
    void draw_frame(const render::UiRect& panel, float s);

    render::UiRenderer& ui_;
};

} // namespace openbl::ui
