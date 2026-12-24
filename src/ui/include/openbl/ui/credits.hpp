#pragma once

// The end credits (client.dll's CCredits, ReadFile 0x1004e220 and Paint
// 0x1004df00; docs/UI.md#the-credits): events_world's PlayEndCredits names
// the file, vdata/system/credits.txt.
//
// The lines run up the screen centred, `credits_scrollrate` (30) units of
// 768 a second, the first coming in at the bottom, each as tall as its font;
// '@' changes the font, '$' the colour and '%' the shadow's (two pixels down
// and right, none at an alpha of 0). '^' is not read there, nor here.

#include "openbl/formats/script_text.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <vector>

namespace openbl::ui {

// How far the credits have run after `seconds` on a screen `height` tall:
// their first line's top is this far above the screen's (below it while
// negative).
float credits_scroll(double seconds, float rate, float height);

class Credits {
public:
    explicit Credits(render::UiRenderer& ui) : ui_(ui) {}
    void play(std::vector<formats::CreditsLine> lines, double now) {
        lines_ = std::move(lines);
        from_ = now;
    }
    void stop() { lines_.clear(); }
    bool playing() const { return !lines_.empty(); }
    // Draws them; true as the last line has left the screen, and they are over.
    bool draw(double now, float rate);

private:
    render::UiRenderer& ui_;
    std::vector<formats::CreditsLine> lines_;
    double from_ = 0;
};

} // namespace openbl::ui
