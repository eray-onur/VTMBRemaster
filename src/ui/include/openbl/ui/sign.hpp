#pragma once

// Signs (docs/UI.md#signs): client.dll's SignUI pop-ups from vdata/signs:
// the death screen (death.txt), the tutorial's pop-ups, notes, newspapers
// and bus-stop maps (game_sign, prop_sign: docs/scripting/signs.md). A
// background image, text blocks and labels over it in their fonts and
// colours, and rules: close on a left click once shown for MinShowTime
// seconds, then run ClientCommand ("disconnect" on death). It fades in and
// out over the times the server gives.
//
// Laid out in 1024x768 units scaled by the screen's height, on a 4:3 canvas
// centred on the screen, as a capture of the original's death sign measures
// at 1280x720 (OpenBL's: the original's SignUI stretches the units to the
// screen's width; a background as wide as the canvas has its edge columns
// drawn out to the screen's edges, so the dimming of interface/Pop_Ups/
// general covers a wide screen too).

#include "openbl/formats/keyvalues.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>
#include <string>
#include <vector>

namespace openbl::ui {

struct SignData {
    // BackgroundImage: the sign's own panel. Wide/Tall 0 are the whole
    // canvas (1024x768); XPos and YPos both 0 centre it.
    std::string background; // Material.
    float x = 0, y = 0;
    float wide = 0, tall = 0;
    // TextBlock: word-wrapped text (a vgui RichText); Label: one line, or
    // its Image in place of the text.
    struct Text {
        std::string text, font;
        std::vector<std::pair<int, std::string>> fonts; // Font_<screen width>.
        float x = 50, y = 50, wide = 200, tall = 200;
        render::UiColor color{0, 0, 0, 0};        // TextRGBA, "[0,0,0,0]" unless given.
        render::UiColor background{1, 1, 1, 0};   // BackgroundRGBA, "[255,255,255,0]".
        int columns = 1;
        // Labels: where the text sits (Alignment: "north-west" ... "south-east";
        // "center" unless given) and the image that replaces it.
        int align_x = 1, align_y = 1; // 0 left/top, 1 centre, 2 right/bottom.
        std::string image;
    };
    std::vector<Text> texts;
    std::vector<Text> labels;
    // Rules. CloseOnLeftClick unset: a sign that pauses the game closes on
    // a click, one that does not, does not (the client's message handler).
    std::string client_command;
    std::optional<bool> close_on_left_click;
    double min_show_time = 0;
    bool hide_hud = false; // SignData's HideHUD (no shipped sign sets it).

    static SignData parse(const formats::KvDocument& doc);
};

class Sign {
public:
    explicit Sign(render::UiRenderer& ui) : ui_(ui) {}

    // Shown from `now`, fading in over `fade_in` seconds (0: its text at
    // once, without its background); a sign that
    // pauses the game closes on a left click unless its Rules say otherwise.
    void open(SignData data, double now, float fade_in, float fade_out = 0, bool pause = false);
    // Closed at once.
    void close() { open_ = closing_ = false; }
    // Closing from `now`: it fades out over the fade_out it was opened with,
    // or over `fade_out` (the server's, which may come once it is closing).
    void close(double now);
    void close(double now, float fade_out);
    // Open and not closing: what the player reads, taking clicks.
    bool is_open() const { return open_ && !closing_; }
    // Drawn: open, or still fading out.
    bool visible(double now) const;
    bool pauses() const { return pause_; }
    bool closes_on_click() const { return data_.close_on_left_click.value_or(pause_); }
    double opened_at() const { return opened_; }
    const SignData& data() const { return data_; }
    // A left click at `now`: true if it closes the sign (fading out; its
    // command is then the caller's to run).
    bool click(double now);
    void draw(double now);

private:
    float alpha(double now) const;

    render::UiRenderer& ui_;
    SignData data_;
    double opened_ = 0, closed_ = 0;
    float fade_in_ = 0, fade_out_ = 0, alpha_at_close_ = 1;
    bool open_ = false, closing_ = false, pause_ = false;
};

} // namespace openbl::ui
