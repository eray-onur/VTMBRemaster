#pragma once

// The menus' questions (docs/UI.md#confirmations): gameui.dll's confirmation
// laid out by resource/ConfirmDialog.res, "Please Confirm" over a message
// (GameUI_ConfirmOverwrite, GameUI_ConfirmProgress, ...) with OK and Cancel.

#include "openbl/formats/localization.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <string>

namespace openbl::ui {

class ConfirmDialog {
public:
    ConfirmDialog(render::UiRenderer& ui, const formats::Localization& strings) : ui_(ui), strings_(strings) {}

    // Asks the question a gameui_english.txt token holds (`fallback` without one).
    void open(const std::string& token, const std::string& fallback);
    void close() { open_ = false; }
    bool is_open() const { return open_; }

    enum class Action { None, Ok, Cancel };
    Action click(float x, float y) const;
    void draw();

private:
    render::UiRect rect(float x, float y, float w, float h) const;
    std::string text(const char* token, const char* fallback) const;

    render::UiRenderer& ui_;
    const formats::Localization& strings_;
    std::string message_;
    bool open_ = false;
};

} // namespace openbl::ui
