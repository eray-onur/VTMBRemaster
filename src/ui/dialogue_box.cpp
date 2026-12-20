#include "openbl/ui/dialogue_box.hpp"

#include <algorithm>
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
// The history's earlier lines (CHudDialog's constructor, client.dll
// 0x10052e1b): an earlier NPC line (155, 110, 0), a reply given (170, 170,
// 170), drawn as the current line is at the text's alpha, 192 of 255
// (0x10224068). The current line's (230, 180, 0) at it is (173, 135, 0),
// which the measured colour above matches.
const UiColor kEarlierNpcColor = UiColor::rgba8(117, 83, 0);
const UiColor kGivenReplyColor = UiColor::rgba8(128, 128, 128);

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

void DialogueBox::add_history(int kind, const std::string& text, const render::UiFont& font, float width) {
    // A new line of a kind makes the last of that kind an earlier one
    // (0x10055011: kind k becomes (k != 0) + 2, so only NPC lines change).
    for (std::vector<Said>* list : {&history_, &history_lines_}) {
        for (Said& said : *list) {
            if (said.kind == kind) {
                said.kind = (kind != 0) + 2;
            }
        }
    }
    history_.push_back({kind, text});
    for (const std::string& line : ui_.wrap(font, text, width)) {
        if (!line.empty()) { // Empty pieces are dropped (0x1005518e).
            history_lines_.push_back({kind, line});
        }
    }
}

void DialogueBox::scroll(int lines) {
    int shown = 0;
    for (const Said& said : history_lines_) {
        shown += said.kind == 0 ? 1 : 0;
    }
    const int most = std::max(static_cast<int>(history_lines_.size()) - shown, 0);
    scroll_ = std::clamp(scroll_ + lines, 0, most);
}

void DialogueBox::update(const game::Dialogue& dialogue, bool malkavian, bool speaking, float pick_age) {
    const float s = ui_.height() / 720.0f;
    const render::UiFont* base = ui_.font("Dlg_Base");
    if (!base) {
        return;
    }
    const float panel_w = std::round(kPanelWidth * s);
    const float text_w = panel_w - 2 * kTextInset * s;

    // The history: cleared as a conversation starts (SetActive, 0x100553c6),
    // the reply given added as it is picked (DialogCtrl case 5, 0x1005558c),
    // the NPC line as it is set (case 3, DialogCommandCommit, 0x100549bc).
    // Wrapped at the box's width as they come (0x10055052; OpenBL wraps by
    // the pixels, the original by a count of characters).
    if (dialogue.serial() != history_serial_) {
        history_serial_ = dialogue.serial();
        history_.clear();
        history_lines_.clear();
        history_said_ = history_picks_ = 0;
        reply_alpha_ = 0.0f; // Cleared with the rest at the start (0x10054651).
    }
    if (text_w != history_width_) {
        history_width_ = text_w;
        history_lines_.clear();
        for (const Said& said : history_) {
            for (const std::string& line : ui_.wrap(*base, said.text, text_w)) {
                if (!line.empty()) {
                    history_lines_.push_back({said.kind, line});
                }
            }
        }
    }
    if (dialogue.picks() != history_picks_) {
        history_picks_ = dialogue.picks();
        if (!dialogue.history_pick().empty()) {
            add_history(3, dialogue.history_pick(), *base, text_w);
        }
    }
    if (dialogue.said() != history_said_) {
        history_said_ = dialogue.said();
        if (!dialogue.npc_text().empty()) {
            add_history(0, dialogue.npc_text(), *base, text_w);
        }
    }
    scroll(0); // Held within the history as it changes.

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
        // The window: as many lines as the current NPC line has, ending
        // `scroll_` lines back from the newest (PaintHistory, 0x1005383b).
        std::size_t shown = 0;
        for (const Said& said : history_lines_) {
            shown += said.kind == 0 ? 1 : 0;
        }
        Entry npc{{}, base, kNpcColor, true, {}};
        const std::size_t count = history_lines_.size();
        const std::size_t back = static_cast<std::size_t>(scroll_) + shown;
        const std::size_t first = count > back ? count - back : 0;
        for (std::size_t i = first; i < std::min(first + shown, count); ++i) {
            npc.lines.push_back(history_lines_[i].text);
            npc.colors.push_back(history_lines_[i].kind == 0   ? kNpcColor
                                 : history_lines_[i].kind == 2 ? kEarlierNpcColor
                                                               : kGivenReplyColor);
        }
        if (npc.lines.empty()) {
            npc.lines = ui_.wrap(*base, dialogue.npc_text(), text_w);
            npc.colors.clear();
        }
        entries.push_back(std::move(npc));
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
                               base, colour, false, {}});
            picked_only = !show_npc_line;
        }
    } else if (dialogue.waits()) {
        entries.push_back({{"(press 1 to continue)"}, base, kReplyColor, false, {}, true});
    }
    for (std::size_t i = 0; i < (speaking ? 0 : dialogue.replies().size()); ++i) {
        const auto& r = dialogue.replies()[i];
        const auto [font, color] = font_for(r.kind);
        entries.push_back(
            {ui_.wrap(*font, std::to_string(i + 1) + ". " + r.text, text_w), font, color, false, {}, true});
    }
    replies_up_ = !speaking && (dialogue.waits() || !dialogue.replies().empty());
    // The reply alone holds the box up for its half second; then the box
    // fades with it still in it.
    has_content_ = !entries.empty() && !(picked_only && pick_age >= kReplyHold);
    if (!entries.empty()) {
        entries_ = std::move(entries);
    }
}

void DialogueBox::fade(float dt) {
    // ComputeAlpha (client.dll 0x10053200): the step held to [0.01, 0.15] s
    // (0x10053267; OpenBL's takes the frame's own time below 0.01 s, where
    // the original, faster than 100 frames a second, would fade faster).
    // The rate: twice Dlg_FillBkg's alpha (175) a second, or 0.8 of it
    // while the last pick shows or the replies are up with the history's
    // alpha at 0 (the NPC's line hidden). Footage of the original (the Red
    // Spot clerk, the NPC's line shown) has the replies brighten from dim to
    // full in about 0.4 s each time they come up.
    constexpr float kFill = 175.0f, kFull = 192.0f;
    const float step = std::min(dt, 0.15f);
    const float rate = (replies_up_ && show_npc_line ? 2.0f : 0.8f) * kFill / kFull;
    reply_alpha_ = replies_up_ ? std::min(reply_alpha_ + rate * step, 1.0f) : std::max(reply_alpha_ - rate * step, 0.0f);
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
        for (std::size_t l = 0; l < e.lines.size(); ++l) {
            UiColor colour = l < e.colors.size() ? e.colors[l] : e.color;
            colour.a *= e.reply ? reply_alpha_ : 1.0f;
            ui_.text(*e.font, panel.x + kTextInset * s, panel.y + baselines[b++], e.lines[l], colour);
        }
    }
    ui_.set_opacity(1.0f);
}

} // namespace openbl::ui
