#pragma once

// Signs (docs/UI.md#signs): client.dll's SignUI pop-ups from vdata/signs,
// such as the death screen (death.txt). A background image, text blocks over
// it in their fonts and colours, and rules: close on a left click once shown
// for MinShowTime seconds, then run ClientCommand ("disconnect" on death).
// Laid out in 1024x768 units scaled by the screen's height, centred, as a
// capture of the original's death sign measures.

#include "openbl/formats/keyvalues.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <string>
#include <vector>

namespace openbl::ui {

struct SignData {
    std::string background;   // Material.
    float wide = 0, tall = 0; // The background's size.
    struct Text {
        std::string text, font;
        float x = 0, y = 0, wide = 0, tall = 0;
        render::UiColor color;
    };
    std::vector<Text> texts;
    std::string client_command;
    bool close_on_left_click = false;
    double min_show_time = 0;

    static SignData parse(const formats::KvDocument& doc);
};

class Sign {
public:
    explicit Sign(render::UiRenderer& ui) : ui_(ui) {}

    void open(SignData data, double now);
    void close() { open_ = false; }
    bool is_open() const { return open_; }
    const SignData& data() const { return data_; }
    // A left click at `now`: true if it closed the sign (its command is then
    // the caller's to run).
    bool click(double now);
    void draw();

private:
    render::UiRenderer& ui_;
    SignData data_;
    double opened_ = 0;
    bool open_ = false;
};

} // namespace openbl::ui
