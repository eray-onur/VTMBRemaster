#pragma once

// The dialogue box (docs/UI.md#dialogue): the original's panel at the bottom
// of the screen, with the NPC's line in gold (shown when the player asks for
// it, or always with the option) and the numbered replies under it. Measured
// from footage of the original at 1280x720; scales with the screen height.

#include "openbl/game/dialogue.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace openbl::ui {

class DialogueBox {
public:
    explicit DialogueBox(render::UiRenderer& ui) : ui_(ui) {}

    // The NPC's line above the replies: the left mouse button toggles it in
    // the original, and a game option keeps it shown. It is the history's
    // window (client.dll's CHudDialog: ToggleHistory, 0x10054b60, on
    // dlghist and the left button).
    bool show_npc_line = false;
    // The history (docs/UI.md#dialogue-history): the conversation's NPC
    // lines and the replies given, a wrapped line each, kept from its start
    // (AddHistory, 0x10054f70; ClearHistory, 0x10054e20). The NPC line's
    // area shows as many of them as the current NPC line has, scrolled back
    // `lines` lines a step (dlgscrlup, the wheel up: older; dlgscrldn, the
    // wheel down: newer; 0x10054d80, 0x10054d10).
    void scroll(int lines);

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
    // Moves the replies' own alpha, as client.dll's CHudDialog::ComputeAlpha
    // (0x10053200) does (docs/UI.md#replies-fading-in): toward full while
    // the replies are up, toward none while they are not, at 350 of 192 a
    // second (twice Dlg_FillBkg's alpha), or at 0.8 of the fill's alpha
    // while the NPC's line is hidden. The step is held to 0.15 s.
    void fade(float dt);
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
        std::vector<render::UiColor> colors; // Per line, when not all `color`.
        bool reply = false; // Drawn at the replies' alpha.
    };
    void draw_frame(const render::UiRect& panel, float s);
    // What the history holds: 0 the current NPC line, 2 an earlier one, 3 a
    // reply given (AddHistory's kinds; 1 is never sent).
    struct Said {
        int kind;
        std::string text;
    };
    void add_history(int kind, const std::string& text, const render::UiFont& font, float width);

    render::UiRenderer& ui_;
    std::vector<Entry> entries_;
    bool has_content_ = false;
    std::vector<Said> history_;       // As given.
    std::vector<Said> history_lines_; // Wrapped, at history_width_.
    float history_width_ = -1.0f;
    std::uint64_t history_serial_ = 0, history_said_ = 0, history_picks_ = 0;
    int scroll_ = 0;
    bool replies_up_ = false;
    float reply_alpha_ = 0.0f; // 0..1: the original's 0..192 (CHudDialog +0x1a8).
};

} // namespace openbl::ui
