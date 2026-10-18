#include "openbl/ui/confirm_dialog.hpp"

#include "openbl/ui/vgui.hpp"

#include <cmath>
#include <sstream>

namespace openbl::ui {

namespace {

using render::UiRect;
using namespace vgui;

// ConfirmDialog.res: the frame, 536x192 (centred), the message at (40, 60),
// OK at (330, 162) and Cancel at (430, 162), 90x24; in 1024x768 units. The
// title and text are placed as the load menu's are (measured there).
constexpr float kFrameW = 536, kFrameH = 192;
constexpr UiRect kOk{330, 162, 90, 24}, kCancel{430, 162, 90, 24};
constexpr float kTitleBaseline = 28;
constexpr float kMessageX = 40, kMessageBaseline = 80, kMessagePitch = 23.5f;
constexpr float kButtonTextX = 6, kButtonBaseline = 18.7f;

} // namespace

void ConfirmDialog::open(const std::string& token, const std::string& fallback) {
    const auto it = strings_.tokens.find(token);
    message_ = it != strings_.tokens.end() ? it->second : fallback;
    open_ = true;
}

std::string ConfirmDialog::text(const char* token, const char* fallback) const {
    const auto it = strings_.tokens.find(token);
    return it != strings_.tokens.end() ? it->second : fallback;
}

UiRect ConfirmDialog::rect(float x, float y, float w, float h) const {
    const float sx = ui_.width() / 1024.0f, sy = ui_.height() / 768.0f;
    const float fx = std::floor((ui_.width() - kFrameW * sx) / 2), fy = std::floor((ui_.height() - kFrameH * sy) / 2);
    return {std::floor(fx + x * sx), std::floor(fy + y * sy), std::round(w * sx), std::round(h * sy)};
}

ConfirmDialog::Action ConfirmDialog::click(float x, float y) const {
    if (!open_) {
        return Action::None;
    }
    if (inside(rect(kOk.x, kOk.y, kOk.w, kOk.h), x, y)) {
        return Action::Ok;
    }
    if (inside(rect(kCancel.x, kCancel.y, kCancel.w, kCancel.h), x, y)) {
        return Action::Cancel;
    }
    return Action::None;
}

void ConfirmDialog::draw() {
    if (!open_) {
        return;
    }
    const render::UiFont* caps =
        ui_.face("Vamp_MainFont", static_cast<int>(std::lround(26 * ui_.height() / 720.0f)));
    const UiRect frame = rect(0, 0, kFrameW, kFrameH);
    box(ui_, frame, kFrame);
    if (!caps) {
        return;
    }
    const std::string title = text("GameUI_ConfirmTitle", "Please Confirm");
    ui_.text(*caps, std::floor(frame.x + (frame.w - ui_.text_width(*caps, title)) / 2), rect(0, kTitleBaseline, 0, 0).y,
             title, kTitle);
    std::istringstream lines(message_);
    std::string line;
    for (float y = kMessageBaseline; std::getline(lines, line); y += kMessagePitch) {
        std::erase(line, '\r');
        const UiRect at = rect(kMessageX, y, 0, 0);
        ui_.text(*caps, at.x, at.y, line, kBright);
    }
    for (const auto& [r, label] : {std::pair{kOk, text("GameUI_OK", "OK")}, std::pair{kCancel, text("GameUI_Cancel", "Cancel")}}) {
        box(ui_, rect(r.x, r.y, r.w, r.h));
        const UiRect at = rect(r.x + kButtonTextX, r.y + kButtonBaseline, 0, 0);
        ui_.text(*caps, at.x, at.y, label, kBright);
    }
}

} // namespace openbl::ui
