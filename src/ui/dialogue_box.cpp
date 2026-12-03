#include "openbl/ui/dialogue_box.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

// At 720 lines (footage of the original at 1280x720): the panel's width and
// its bottom's distance from the screen's; the text's inset from the panel's
// sides; the first baseline below the panel's top; the NPC line to the first
// reply, and reply to reply (and wrapped lines); the last baseline to the
// panel's bottom.
constexpr float kPanelWidth = 780, kPanelBottom = 20, kTextInset = 35;
constexpr float kFirstBaseline = 45, kAfterNpc = 27, kLineStep = 23, kLastBaseline = 52;
// The frame art: a 128x128 box, its four 64x64 quarters the corners.
constexpr const char* kFrame = "hud/dialogfrmcrnrs";
constexpr float kCorner = 64;

// Measured on the original's text (video, so within a few levels).
const UiColor kNpcColor = UiColor::rgba8(172, 144, 12);
const UiColor kReplyColor = UiColor::rgba8(192, 192, 192);

} // namespace

void DialogueBox::draw_frame(const UiRect& p, float s) {
    const float c = kCorner * s;
    const float x0 = p.x, y0 = p.y, x1 = p.x + p.w, y1 = p.y + p.h;
    const float mw = std::max(0.0f, p.w - 2 * c), mh = std::max(0.0f, p.h - 2 * c);
    // Corners, then the edges stretched from the art's middle column and row.
    ui_.image(kFrame, {x0, y0, c, c}, {}, {0, 0, 0.5f, 0.5f});
    ui_.image(kFrame, {x1 - c, y0, c, c}, {}, {0.5f, 0, 0.5f, 0.5f});
    ui_.image(kFrame, {x0, y1 - c, c, c}, {}, {0, 0.5f, 0.5f, 0.5f});
    ui_.image(kFrame, {x1 - c, y1 - c, c, c}, {}, {0.5f, 0.5f, 0.5f, 0.5f});
    ui_.image(kFrame, {x0 + c, y0, mw, c}, {}, {0.5f, 0, 0, 0.5f});
    ui_.image(kFrame, {x0 + c, y1 - c, mw, c}, {}, {0.5f, 0.5f, 0, 0.5f});
    ui_.image(kFrame, {x0, y0 + c, c, mh}, {}, {0, 0.5f, 0.5f, 0});
    ui_.image(kFrame, {x1 - c, y0 + c, c, mh}, {}, {0.5f, 0.5f, 0.5f, 0});
}

void DialogueBox::update(const game::Dialogue& dialogue, bool malkavian, bool speaking, float pick_age) {
    const float s = ui_.height() / 720.0f;
    const render::UiFont* base = ui_.font("Dlg_Base");
    if (!base) {
        return;
    }
    const float panel_w = std::round(kPanelWidth * s);
    const float text_w = panel_w - 2 * kTextInset * s;

    auto font_for = [&](game::ReplyKind kind) -> std::pair<const render::UiFont*, UiColor> {
        const char* name = nullptr;
        switch (kind) {
        case game::ReplyKind::Persuasion: name = "Dlg_Persuasion"; break;
        case game::ReplyKind::Seduction: name = "Dlg_Seduction"; break;
        case game::ReplyKind::Intimidate: name = "Dlg_Intimidate"; break;
        case game::ReplyKind::Dominate: name = "Dlg_Dominate"; break;
        case game::ReplyKind::Dementation: name = "Dlg_Dementation"; break;
        case game::ReplyKind::Normal: break;
        }
        if (name) {
            const render::UiFont* f = ui_.font(name);
            const auto c = ui_.scheme_color(name);
            return {f ? f : base, c ? UiColor{c->r, c->g, c->b, 1} : kReplyColor};
        }
        const render::UiFont* f = malkavian ? ui_.font("Dlg_Malk") : nullptr;
        return {f ? f : base, kReplyColor};
    };

    std::vector<Entry> entries;
    if (show_npc_line || (dialogue.waits() && !speaking)) {
        entries.push_back({ui_.wrap(*base, dialogue.npc_text(), text_w), base, kNpcColor, true});
    }
    bool picked_only = false;
    if (speaking) {
        // As the NPC begins to answer: the reply that led here, as it was
        // offered, for half a second. Alone in the box it then goes with
        // the box; under the NPC's line it fades by itself.
        if (!dialogue.last_pick().empty() && pick_age < kReplyHold + kReplyFade) {
            UiColor colour = kReplyColor;
            if (show_npc_line) {
                colour.a = std::clamp(1.0f - (pick_age - kReplyHold) / kReplyFade, 0.0f, 1.0f);
            }
            entries.push_back({ui_.wrap(*base, std::to_string(dialogue.last_pick_number()) + ". " + dialogue.last_pick(),
                                        text_w),
                               base, colour, false});
            picked_only = !show_npc_line;
        }
    } else if (dialogue.waits()) {
        entries.push_back({{"(press 1 to continue)"}, base, kReplyColor, false});
    }
    for (std::size_t i = 0; i < (speaking ? 0 : dialogue.replies().size()); ++i) {
        const auto& r = dialogue.replies()[i];
        const auto [font, color] = font_for(r.kind);
        entries.push_back(
            {ui_.wrap(*font, std::to_string(i + 1) + ". " + r.text, text_w), font, color, false});
    }
    // The reply alone holds the box up for its half second; then the box
    // fades with it still in it.
    has_content_ = !entries.empty() && !(picked_only && pick_age >= kReplyHold);
    if (!entries.empty()) {
        entries_ = std::move(entries);
    }
}

void DialogueBox::draw(float opacity) {
    const float s = ui_.height() / 720.0f;
    const std::vector<Entry>& entries = entries_;
    if (entries.empty() || opacity <= 0.0f) {
        return;
    }
    const float panel_w = std::round(kPanelWidth * s);
    ui_.set_opacity(opacity);

    // Baselines from the panel's top, then the panel around them.
    std::vector<float> baselines;
    float y = kFirstBaseline * s;
    for (std::size_t e = 0; e < entries.size(); ++e) {
        for (std::size_t l = 0; l < entries[e].lines.size(); ++l) {
            if (!baselines.empty()) {
                y += (l == 0 && entries[e - 1].npc ? kAfterNpc : kLineStep) * s;
            }
            baselines.push_back(y);
        }
    }
    const float panel_h = std::round(y + kLastBaseline * s);
    const UiRect panel{std::round((ui_.width() - panel_w) * 0.5f),
                       std::round(ui_.height() - kPanelBottom * s - panel_h), panel_w, panel_h};
    const auto fill = ui_.scheme_color("Dlg_FillBkg");
    ui_.fill(panel, fill ? *fill : UiColor{0, 0, 0, 175.0f / 255.0f});
    draw_frame(panel, s);

    std::size_t b = 0;
    for (const Entry& e : entries) {
        for (const std::string& line : e.lines) {
            ui_.text(*e.font, panel.x + kTextInset * s, panel.y + baselines[b++], line, e.color);
        }
    }
    ui_.set_opacity(1.0f);
}

} // namespace openbl::ui
