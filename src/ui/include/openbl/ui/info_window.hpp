#pragma once

// The info window (client.dll's CHudInfo, its "HudInfo" panel): a black box
// with a line of text, which the server's "InfoCtrl" message opens and
// closes (a game_text's DisplayWindow and CloseWindow:
// docs/scripting/triggers.md#info-window-game_text).
//
// As the message's case 1 lays it out (0x10055d5a, 0x10055c10) and its
// paint (0x10055a50) draws it: 0.793 of the screen wide, the text's height
// (wrapped at the width less 70) plus 70 tall, centred on the screen, in
// screen pixels. The box is black, its alpha going to 210 at 280 a second
// when opened and back to 0 when closed (the text then cleared); the text
// is the scheme's Trebuchet (by the screen's width), (200, 200, 200) at the
// box's alpha plus 32, 35 down, and (w - its width - 70) / 2 in, at least
// 35. OpenBL's: text wider than the box is drawn wrapped, line under line,
// as its height already counts it (the original draws one line).

#include "openbl/render/ui_renderer.hpp"

#include <string>

namespace openbl::ui {

class InfoWindow {
public:
    explicit InfoWindow(render::UiRenderer& ui) : ui_(ui) {}

    // An InfoCtrl message: opened with this text, or closed. `note`: a
    // computer's, on hacking (the cases 3 to 6: 0x10055da7 on), white with a
    // black shadow two pixels off, no box, at the foot of the screen.
    void message(bool open, std::string text, bool note = false);
    bool shown() const { return !text_.empty(); }
    // Fades by the time passed since the last draw (seconds).
    void draw(double now);

private:
    render::UiRenderer& ui_;
    std::string text_;
    bool note_ = false;   // The panel's +0x178.
    int state_ = 0;       // 0 still, 1 fading in, 2 fading out.
    float alpha_ = 0;     // 0..210.
    double last_ = -1;
};

} // namespace openbl::ui
