#pragma once

namespace openbl::ui {

// How much of the menu shows, sky, title, buttons and music alike
// (docs/UI.md#the-menus-fades): client.dll's level (+0x2d8), which goes to
// 255 as the menu opens and to 0 once a button is picked, 127.5 a second
// (0x10065af0); what was picked is done as it gets to 0.
class MenuFade {
public:
    static constexpr float kSeconds = 2.0f;
    // *OpenBL's:* opened over a game, and back to it, quicker.
    static constexpr float kOverGame = 0.5f;

    void open(float seconds) {
        level_ = 0.0f;
        rate_ = 1.0f / seconds;
        leaving_ = false;
    }
    void leave(float seconds) {
        rate_ = -1.0f / seconds;
        leaving_ = true;
    }
    // True once it is dark after leave(), once.
    bool update(float dt) {
        level_ += rate_ * dt;
        level_ = level_ < 0.0f ? 0.0f : level_ > 1.0f ? 1.0f : level_;
        const bool dark = leaving_ && level_ <= 0.0f;
        leaving_ = leaving_ && !dark;
        return dark;
    }
    float level() const { return level_; }

private:
    float level_ = 1.0f, rate_ = 0.0f;
    bool leaving_ = false;
};

} // namespace openbl::ui
