#pragma once

// The dialogue box (docs/UI.md#dialogue): the original's panel at the bottom
// of the screen, with the NPC's line in gold (shown when the player asks for
// it, or always with the option) and the numbered replies under it. Measured
// from footage of the original at 1280x720; scales with the screen height.

#include "openbl/game/dialogue.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <string>
#include <vector>

namespace openbl::ui {

class DialogueBox {
public:
    explicit DialogueBox(render::UiRenderer& ui) : ui_(ui) {}

    // The NPC's line above the replies: the left mouse button toggles it in
    // the original, and a game option keeps it shown.
    bool show_npc_line = false;

    // Lays out what the box shows now. malkavian: the player is a Malkavian,
    // whose replies use their own font. speaking: the NPC's voice line is
    // playing, and the replies wait for it. pick_age: seconds since the
    // player picked a reply: the reply picked shows alone for kReplyHold,
    // as it was offered, and then the box has nothing to show until the
    // next replies (footage of the original; with the NPC's line shown, the
    // line stays and the reply fades from under it). The last content stays
    // for draw() to fade out.
    void update(const game::Dialogue& dialogue, bool malkavian, bool speaking = false, float pick_age = 1e9f);
    // The reply picked is shown this long, then fades over kReplyFade
    // (measured on footage: 0.47 to 0.53 s, then about a third of a second).
    static constexpr float kReplyHold = 0.5f, kReplyFade = 0.35f;
    // Whether the last update() had anything to show.
    bool has_content() const { return has_content_; }
    // Draws the last content that had any, at this opacity.
    void draw(float opacity = 1.0f);

private:
    struct Entry {
        std::vector<std::string> lines;
        const render::UiFont* font;
        render::UiColor color;
        bool npc;
    };
    void draw_frame(const render::UiRect& panel, float s);

    render::UiRenderer& ui_;
    std::vector<Entry> entries_;
    bool has_content_ = false;
};

} // namespace openbl::ui
