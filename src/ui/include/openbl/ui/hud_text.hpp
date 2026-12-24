#pragma once

// Text on the screen from a game_text's Display (client.dll's CHudMessage,
// the "HudText" message, 0x1010e4c0 on; docs/scripting/triggers.md#text-on-the-screen).
//
// One message a channel, in "Trebuchet MS" 24 (0x100f07a0) whatever the
// screen's size, each line centred or placed by the fractions the entity
// gives (0x1010e6a0, 0x1010e740: -1 the middle, below 0 from the far side)
// and kept on the screen. Effect 0 and 1 fade in, hold and fade out
// (0x1010e9b0; 1 flickers in its second colour); effect 2 writes a letter
// every fade-in time, each going from the second colour to the first over
// its fx time (0x1010e7f0). OpenBL's: the fades are the text's opacity,
// where the original's darken its colour; no flicker.

#include "openbl/render/ui_renderer.hpp"

#include <map>
#include <string>

namespace openbl::ui {

struct HudTextMessage {
    std::string text; // Lines parted by '\n'.
    int channel = 0, effect = 0;
    float x = -1, y = -1;
    int color[3] = {255, 255, 255}, color2[3] = {255, 255, 255};
    float fade_in = 0, fade_out = 0, hold = 0, fx_time = 0;
};

// How a letter is drawn `t` seconds into its message: its opacity (0 not
// yet, or gone) and how far it is towards the second colour.
struct HudTextLetter {
    float opacity = 0, second = 0;
};
HudTextLetter hud_text_letter(const HudTextMessage& m, float t, std::size_t letter, std::size_t letters);
// Whether the message is over.
bool hud_text_over(const HudTextMessage& m, float t, std::size_t letters);
// Where something `size` long goes on a side of the screen `screen` long.
float hud_text_place(float at, float size, float screen);

class HudText {
public:
    explicit HudText(render::UiRenderer& ui) : ui_(ui) {}
    void message(HudTextMessage m, double now) { shown_[m.channel] = {std::move(m), now}; }
    bool empty() const { return shown_.empty(); }
    void draw(double now);

private:
    struct Shown {
        HudTextMessage m;
        double from = 0;
    };
    render::UiRenderer& ui_;
    std::map<int, Shown> shown_; // By channel.
};

} // namespace openbl::ui
