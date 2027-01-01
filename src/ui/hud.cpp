#include "openbl/ui/hud.hpp"

#include "openbl/formats/vdata.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/ui/inventory.hpp"

#include <cstdio>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

// The top left's message lines, client.dll's CHudChat and its six
// CHudChatLines ("ChatLine%02i"): a line stays hud_saytext_time (12 s; no
// cfg changes it) and fades over its last second; its first 5 s it flashes
// and carries a red tick (draw_messages).
constexpr double kMessageSeconds = 12.0;
constexpr double kMessageFade = 1.0;
constexpr double kMessageFlash = 5.0;
constexpr std::size_t kMaxLines = 6;
// The centred infobar notice (client.dll's CHudInfoBar, 0x10056910): held
// 4 s, its alpha to 210 of 255 at 420 a second; a FilterMultiple type's
// line not again within 12 s.
constexpr double kNoticeSeconds = 4.0;
constexpr float kNoticeAlpha = 210.0f / 255.0f, kNoticeRate = 420.0f / 255.0f;
constexpr double kRecentSeconds = 12.0;

// While there is one, what is drawn is a part of the HUD by this name, as a
// mod has it.
class InPart {
public:
    // `place_only`: its place and size, but neither its colour nor whether it shows.
    InPart(render::UiRenderer& ui, const game::HudLooks& looks, std::string_view name, bool place_only = false) {
        if (const auto it = looks.find(name); it != looks.end()) {
            const game::HudLook& l = it->second;
            render::UiRenderer::Part part{l.scale, l.dx, l.dy, {}, false, l.alone};
            if (!place_only) {
                part.tint = {l.colour.r, l.colour.g, l.colour.b, l.colour.a};
                part.hidden = l.hidden;
            }
            ui.push_part(part);
            ui_ = &ui;
        }
    }
    ~InPart() {
        if (ui_) {
            ui_->pop_part();
        }
    }
    InPart(const InPart&) = delete;
    InPart& operator=(const InPart&) = delete;

private:
    render::UiRenderer* ui_ = nullptr;
};

// The bar art, in its textures' pixels, and placed as overlaying footage of
// the original shows. The frames are 128x1024. The fills are 64x512; the part
// of one that is drawn is its columns from 21 and its rows from `fill_row`,
// 25 by 421, which client.dll puts at (`fill_x`, `fill_y`) of the frame's
// pixels (it draws both a pixel to a unit of its 1024x768 screen: health
// 0x10051240, blood 0x1004cbf0): docs/UI.md, "Bars".
struct BarArt {
    const char* frame;
    const char* fill;
    const char* emblem;
    float up;                   // The frame's top, this far above the screen's (in its pixels).
    float fill_x, fill_y;       // In the frame's pixels.
    float fill_row;             // The fill art's first row.
    float emblem_y;             // The emblem's corner (128 across, at the frame's left).
    int tint_r, tint_g, tint_b; // The fill's colour (the health art is grey).
};
constexpr BarArt kHealth{"hud/new_ui/healthbarframe", "hud/new_ui/healthbar/healthbar", "hud/new_ui/healthbariconbg",
                         64, 18, 323, 46, 702, 135, 250, 255};
constexpr BarArt kBlood{"hud/new_ui/bloodbarframe", "hud/new_ui/bloodbar/bloodbar", "hud/new_ui/bloodbariconbg",
                        37, 89, 277, 43, 682, 255, 255, 255};
// The health tint is measured from the footage: the original's bar is the
// grey art times (135, 250, 255) at every height.

// Behind the health bar, whole (a texture as the fills, its corner at (0, 277)
// of the frame's pixels): the black of its empty part. The blood bar has
// none: its empty tube is seen through.
constexpr const char* kHealthBlack = "hud/new_ui/healthbarfillbg";
// The rings lit as toggleuiside takes a side (128x256 each).
constexpr const char* kLeftLit = "hud/new_ui/leftselecthighlight";
constexpr const char* kRightLit = "hud/new_ui/rightselecthighlight";
constexpr float kHealthBlackY = 277;
constexpr float kArtWidth = 64, kArtHeight = 512;
constexpr float kFillColumn = 21, kFillWidth = 25, kFillHeight = 421;
// The blood bar full: still, its top round, up into the frame's ornament.
constexpr const char* kBloodFull = "hud/new_ui/bloodbar";
// Its foot, rows 22 to 42 of a 64x64 texture, over the last 20 of its height.
constexpr const char* kBloodFoot = "hud/new_ui/bloodbarbottom";
constexpr float kFootRow = 22, kFootHeight = 20, kFootArt = 64;
// The glows as blood is spent, over the bar and over the emblem: their
// corners in the frame's pixels.
constexpr const char* kBloodGlow = "hud/new_ui/blooduseglow";
constexpr const char* kBloodRingGlow = "hud/new_ui/blooduseiconglow";
constexpr float kBloodGlowX = 68, kBloodGlowY = 225, kBloodRingGlowY = 682;
constexpr float kFrameWidth = 128, kFrameHeight = 1024, kEmblem = 128;

// client.dll places the HUD in units of a 1024x768 screen, both axes by the
// height (0x100cd100), a pixel of the art to a unit: the health frame's rows
// from 76 at 12 down the left edge, the blood frame's at 39 down the right.
constexpr float kFrameScale = 1.0f / 768.0f;

// In frame pixels: the health frame's top ring (its hole's middle at
// (27, 246)), where the area icon sits, 49 across. In units from the
// screen's bottom right (client.dll's discipline element, 0x1004bc40 and
// 0x1004c2f0): the discipline orb, 86 across, its corner at (108, 106); its
// power's name, centred 65 in, its first line's top 42 up, a line at most
// 129 wide and its end 5 pixels or more from the edge.
constexpr float kTopRingX = 27, kTopRingY = 246, kAreaIcon = 49;
constexpr float kOrb = 86, kOrbX = 108, kOrbY = 106;
constexpr float kNameMiddle = 65, kNameTop = 42, kNameWidth = 129, kNameEdge = 5;

// worldspawn's "safearea": 0 (or none) combat, 1 the Masquerade's (the
// masks), 2 Elysium; the client picks the icon from this table.
constexpr const char* kAreaIcons[] = {"hud/area_icons/area_icon_combat", "hud/area_icons/area_icon_safearea",
                                      "hud/area_icons/area_icon_elysium"};

// The art's own tint (the blood bar's).
UiColor tint_of(const BarArt& art) {
    return UiColor::rgba8(art.tint_r, art.tint_g, art.tint_b);
}

// The health bar's colour at `percent` health (client.dll's health bar):
// from its full colour (124, 238, 255) to (111, 151, 156) at half and
// (255, 41, 22) at none, in straight lines. Scaled so that full is the
// tint measured on footage (kHealth's), which the art's grey needs.
UiColor health_tint(float percent) {
    static constexpr float kColours[3][3] = {{124, 238, 255}, {111, 151, 156}, {255, 41, 22}};
    percent = std::clamp(percent, 0.0f, 100.0f);
    const int hi = percent > 50 ? 0 : 1; // The colour it goes towards.
    const float t = percent > 50 ? (2 * percent - 100) / 100 : 2 * percent / 100;
    const float measured[3] = {static_cast<float>(kHealth.tint_r), static_cast<float>(kHealth.tint_g),
                               static_cast<float>(kHealth.tint_b)};
    float c[3];
    for (int i = 0; i < 3; ++i) {
        const float v = kColours[hi + 1][i] + (kColours[hi][i] - kColours[hi + 1][i]) * t;
        c[i] = std::min(255.0f, v * measured[i] / kColours[0][i]);
    }
    return UiColor::rgba8(static_cast<int>(c[0]), static_cast<int>(c[1]), static_cast<int>(c[2]));
}

// A part of the bar above the fill (the health bar's band between its two
// levels, and its aggravated damage above that).
struct BarPart {
    float fraction = 0;
    UiColor tint;
};

void draw_bar(render::UiRenderer& ui, const game::HudLooks& looks, const BarArt& art, bool right, float fraction, UiColor tint,
              const sim::DisciplinePower* power = nullptr, BarPart above = {}, bool power_dimmed = false,
              BarPart band = {}, std::string_view power_art = {}, float glow = 0, float lit = 0) {
    const float h = ui.height();
    const float k = h * kFrameScale;
    const float x0 = right ? ui.width() - kFrameWidth * k : 0;
    const float y0 = -art.up * k;

    const auto at = [&](float x, float y, float w, float high) { return UiRect{x0 + x * k, y0 + y * k, w * k, high * k}; };
    if (!right) {
        ui.image(kHealthBlack, at(0, kHealthBlackY, kArtWidth, kArtHeight));
    }
    // The emblem, under the frame's ring.
    ui.image(art.emblem, at(0, art.emblem_y, kEmblem, kEmblem));
    if (glow > 0) {
        ui.image(kBloodRingGlow, at(0, kBloodRingGlowY, 128, 128), UiColor{1, 1, 1, glow});
    }
    fraction = std::clamp(fraction, 0.0f, 1.0f);
    // The fill's art from `from` to `to` of its height (0 its top), its top
    // at `y` of the tube's.
    const auto piece = [&](const char* material, float from, float to, float y, UiColor colour) {
        ui.image(material, at(art.fill_x, art.fill_y + y, kFillWidth, to - from), colour,
                 {kFillColumn / kArtWidth, (art.fill_row + from) / kArtHeight, kFillWidth / kArtWidth,
                  (to - from) / kArtHeight});
    };
    if (right) {
        // Blood: the art slides down with its level, so its top, the moving
        // surface and its bubbles, is always seen (0x1004cf31).
        const float high = kFillHeight * fraction;
        if (high > 0) {
            piece(fraction >= 1 ? kBloodFull : art.fill, 0, high, kFillHeight - high, tint);
            const float foot = std::min(high, kFootHeight);
            ui.image(kBloodFoot, at(art.fill_x, art.fill_y + kFillHeight - foot, kFillWidth, foot), tint,
                     {kFillColumn / kFootArt, (kFootRow + kFootHeight - foot) / kFootArt, kFillWidth / kFootArt,
                      foot / kFootArt});
        }
    } else {
        // Health: the art stays and is cut at its level; stacked on it the
        // band, then what is above it from the band's top.
        float level = 0;
        for (const BarPart& part : {BarPart{fraction, tint}, band, above}) {
            const float next = std::min(1.0f, level + std::max(0.0f, part.fraction));
            if (next > level) {
                piece(art.fill, kFillHeight * (1 - next), kFillHeight * (1 - level), kFillHeight * (1 - next), part.tint);
            }
            level = next;
        }
    }
    if (!power_art.empty()) {
        const InPart part(ui, looks, "disciplines");
        // The shown discipline's orb over the emblem (additive: the
        // emblem's dark disc is its backing).
        // Not to be used now (its power recovering, or the discipline on
        // and renewable): tinted (0, 170, 200) at 125 of 255
        // (CHUDSprite::drawColorTint, client.dll 0x1004c0b7).
        ui.image(power_art, {ui.width() - kOrbX * k, h - kOrbY * k, kOrb * k, kOrb * k},
                 power_dimmed ? UiColor::rgba8(0, 170, 200, 125) : UiColor{});
    }

    ui.image(art.frame, {x0, y0, kFrameWidth * k, kFrameHeight * k});
    if (lit > 0) {
        // toggleuiside's side: the ring lit, the frame's ring in gold. The
        // right one whole at (W - 127, 568) of the 1024x768 screen
        // (client.dll 0x1004c16b); the left one's columns 4 to 120 and rows
        // 59 to 190 at (0, 627) (0x10064344): each ring's hole over its
        // frame's.
        if (right) {
            ui.image(kRightLit, at(1, 568 + art.up, 128, 256), UiColor{1, 1, 1, lit});
        } else {
            ui.image(kLeftLit, at(0, 627 + art.up, 116, 131), UiColor{1, 1, 1, lit},
                     {4.0f / 128, 59.0f / 256, 116.0f / 128, 131.0f / 256});
        }
    }
    if (glow > 0) {
        ui.image(kBloodGlow, at(kBloodGlowX, kBloodGlowY, kArtWidth, kArtHeight), UiColor{1, 1, 1, glow});
    }

    if (power) {
        const InPart part(ui, looks, "disciplines");
        // Its power's name under it, a word or two a line.
        if (const render::UiFont* font = ui.font("Copperplate")) {
            float y = std::round(h - kNameTop * k) + font->ascent();
            for (const std::string& line : ui.wrap(*font, power->name, kNameWidth * k)) {
                const float w = ui.text_width(*font, line);
                const float x = std::min(ui.width() - kNameMiddle * k - w * 0.5f, ui.width() - kNameEdge - w);
                ui.text(*font, std::round(x), y, line, UiColor::rgba8(250, 248, 245));
                y += font->line_height() + 1;
            }
        }
    }
}

// The active disciplines' time bars (client.dll's table): arcs around the
// blood ring, out from it in the order the powers were turned on, at most
// four. In the original's 1024x768 units, from the HUD's bottom right: the
// frame's place and size, its fill's part of the texture (the arc), the
// lace's place (from the frame's) and size, and the label's offsets.
struct TimeBar {
    const char* art; // hud/new_ui/<art>bar...
    float x, y, w, h;
    float fill_y, fill_h;
    float lace_x, lace_y, lace_w, lace_h;
    float label_x, label_y;
};
constexpr TimeBar kTimeBars[] = {{"first", 0, 0, 64, 128, 21, 86, 22, 0, 64, 128, 43, -3},
                                 {"second", 17, 12, 64, 128, 21, 86, 60, 6, 128, 128, 30, -4},
                                 {"third", 72, 15, 128, 128, 13, 87, 20, 15, 128, 128, 64, -7},
                                 {"fourth", 96, 44, 128, 128, 27, 80, 4, 1, 128, 128, 65, 2}};
// The fills by a discipline's place among the character's: aqua, orange,
// yellow, then gray; the labels in the fill's colour, brighter (footage:
// Fortitude's and Protean's labels; aqua's and gray's scaled alike).
constexpr const char* kTimeFills[] = {"colorfillaqua", "colorfillorange", "colorfillyellow", "colorfillgray"};
const UiColor kTimeLabels[] = {UiColor::rgba8(52, 139, 121), UiColor::rgba8(181, 120, 77), UiColor::rgba8(182, 187, 115),
                               UiColor::rgba8(220, 228, 211)};
constexpr int kTimeLabelSize = 11; // At 720 lines; matches the labels' widths on the footage.

void draw_time_bars(render::UiRenderer& ui, const sim::Character& c) {
    const auto active = sim::active_disciplines(c);
    const std::size_t n = std::min(active.size(), std::size(kTimeBars));
    const float h = ui.height();
    const float k = h * kFrameScale;
    const float right = ui.width(), bottom = h;
    // The scheme's Copperplate face, smaller than the orb's name.
    const render::UiFont* font = ui.face("Vamp_Small", static_cast<int>(std::lround(kTimeLabelSize * h / 720.0f)));
    for (std::size_t i = 0; i < n; ++i) {
        const TimeBar& b = kTimeBars[i];
        const sim::ActiveDiscipline& a = active[i];
        const std::string base = std::string("hud/new_ui/") + b.art + "bar";
        const float left = right - (b.x + 152) * k, top = bottom - (b.y + 127) * k;
        const UiRect rect{left, top, b.w * k, b.h * k};
        ui.image(base + "blackfill", rect);
        // The fill, emptying from the top as its time runs out.
        const double fraction = a.remaining < 0 || a.duration <= 0 ? 1.0 : std::clamp(a.remaining / a.duration, 0.0, 1.0);
        const float shown = static_cast<float>(std::round(fraction * b.fill_h));
        if (shown > 0) {
            const float from = b.fill_y + b.fill_h - shown;
            const float to_end = b.h - from;
            ui.image(base + kTimeFills[std::min(a.colour, 3)], {left, top + from * k, b.w * k, to_end * k}, {},
                     {0, from / b.h, 1, to_end / b.h});
        }
        ui.image(base + "frame", rect);
        // The outermost one's lace.
        if (i + 1 == n) {
            ui.image(base + "lace",
                     {left - b.lace_x * k, top - b.lace_y * k, b.lace_w * k, b.lace_h * k});
        }
        // Its name, right-aligned at the frame's left plus the label's offset
        // (in pixels), its top from the fill's bottom.
        if (font) {
            std::string name = a.discipline;
            if (const formats::StatDef* d = c.rules().stat(a.discipline); d && !d->name.empty()) {
                name = d->name;
            }
            const float label_top = bottom - (b.y - b.label_y - b.fill_h - b.fill_y + 127) * k;
            const float x = left + b.label_x * h / 720.0f - ui.text_width(*font, name);
            ui.text(*font, std::round(x), std::round(label_top + font->ascent()), name,
                    kTimeLabels[std::min(a.colour, 3)]);
        }
    }
}

void draw_area_icon(render::UiRenderer& ui, int area, float alpha) {
    const float h = ui.height();
    const float k = h * kFrameScale;
    const float size = kAreaIcon * k;
    const float cx = kTopRingX * k, cy = (kTopRingY - kHealth.up) * k;
    ui.image(kAreaIcons[std::clamp(area, 0, 2)], {cx - size * 0.5f, cy - size * 0.5f, size, size}, UiColor{1, 1, 1, alpha});
}

} // namespace

void Hud::message(std::string_view text, double now) {
    partial_ += text;
    for (std::size_t nl; (nl = partial_.find('\n')) != std::string::npos;) {
        std::string line = partial_.substr(0, nl);
        partial_.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.find_first_not_of(" \t") != std::string::npos) {
            lines_.push_back({std::move(line), now});
        }
    }
    while (lines_.size() > kMaxLines) {
        lines_.pop_front();
    }
}

void Hud::infobar(const sim::World::InfobarMessage& m, double now) {
    if (m.hud) {
        // The handler (0x10056bc0): FilterMultiple drops it while its type
        // shows (a line's for 12 s); ResetTimer starts the same line over.
        if (m.filter_multiple) {
            if (const auto it = recent_.find(m.type); it != recent_.end() && now - it->second < kRecentSeconds) {
                return;
            }
        }
        recent_[m.type] = now;
        if (m.reset_timer) {
            for (Line& line : lines_) {
                if (line.type == m.type && line.text == m.text) {
                    line.shown = now;
                    return;
                }
            }
        }
        lines_.push_back({m.text, now, UiColor::rgba8(m.r, m.g, m.b), m.type});
        while (lines_.size() > kMaxLines) {
            lines_.pop_front();
        }
        return;
    }
    if (m.filter_multiple) {
        for (const Notice& n : notices_) {
            if (n.type == m.type) {
                return;
            }
        }
    }
    if (m.reset_timer && !notices_.empty() && notices_.front().type == m.type && notices_.front().text == m.text) {
        notices_.front().shown = now;
        return;
    }
    notices_.push_back({m.type, m.text});
}

// The centred notice (docs/UI.md#messages): the front of the queue, its
// text in PercolatorMedium at the top centre, 20 of 768 down, white, with
// its type's icon (hud/infobar_icons/<type>, default for those without one;
// 32 units square) 48 units left of the text and 16 right of it, all in
// 1024x768 units by the height; held 4 s between its fades, then the next.
void Hud::draw_notice(double now) {
    const InPart part(ui_, looks_, "notice");
    const double dt = std::clamp(now - notice_clock_, 0.0, 0.25);
    notice_clock_ = now;
    if (notices_.empty()) {
        notice_alpha_ = 0;
        return;
    }
    Notice& n = notices_.front();
    if (n.shown < 0) {
        n.shown = now;
    }
    const bool out = now - n.shown > kNoticeSeconds;
    const float step = static_cast<float>(dt) * kNoticeRate;
    notice_alpha_ += std::clamp((out ? 0.0f : kNoticeAlpha) - notice_alpha_, -step, step);
    if (out && notice_alpha_ <= 0) {
        notices_.pop_front();
        return;
    }
    const render::UiFont* font = ui_.font("PercolatorMedium");
    if (!font) {
        return;
    }
    const float s = ui_.height() / 768.0f;
    const float tw = ui_.text_width(*font, n.text);
    const float x = std::round((ui_.width() - tw) * 0.5f), y = std::round(20.0f * s);
    const UiColor tint{1, 1, 1, notice_alpha_};
    ui_.text(*font, x, y + font->ascent(), n.text, tint);
    std::string icon = "hud/infobar_icons/" + n.type;
    std::transform(icon.begin(), icon.end(), icon.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!ui_.image_size(icon)) {
        icon = "hud/infobar_icons/default";
    }
    const float size = std::round(32.0f * s), iy = std::round(y + (35.0f * s - size) * 0.5f);
    ui_.image(icon, {std::round(x - 48.0f * s), iy, size, size}, tint);
    ui_.image(icon, {std::round(x + tw + 16.0f * s), iy, size, size}, tint);
}

void Hud::draw_bars(const sim::World& world, double now) {
    const sim::Player* player = world.player();
    const sim::Character* c = player ? player->character() : nullptr;
    if (!c) {
        return;
    }
    // Health in percent of the most; the bar moves towards it 3 points a
    // frame (client.dll's, at 60 frames a second), its level and colour
    // from where it has got to.
    const int max_health = std::max(1, c->current("Max_Health"));
    const float health = 100.0f * static_cast<float>(sim::hit_points(*c)) / static_cast<float>(max_health);
    const double seconds = std::max(0.0, now - bars_clock_);
    const float step = static_cast<float>(seconds) * 180.0f;
    bars_clock_ = now;
    if (shown_health_ < 0) {
        shown_health_ = health;
    } else if (shown_health_ < health) {
        shown_health_ = std::min(health, shown_health_ + step);
    } else {
        shown_health_ = std::max(health, shown_health_ - step);
    }
    // The paint (CHealthAnkh, client.dll 0x10051240) fills to the lower of
    // the health and the level moving towards it, and draws what lies between
    // them as a band in the level's colour with its green full (0x1005178c:
    // red, 255, blue): a hit drops the fill at once and leaves the band to
    // slide down after it; a heal slides the fill up into the band.
    // Aggravated damage shows amber right above the higher of the two
    // (0x10051867; footage of the original standing in the tutorial's fire,
    // its tint measured against the teal's, its red past what a tint
    // reaches); other damage is the empty tube's black above that.
    const float low = std::min(health, shown_health_), high = std::max(health, shown_health_);
    const UiColor tint = health_tint(shown_health_);
    const float aggravated =
        static_cast<float>(c->current("Health_Aggravated_Dmg")) / static_cast<float>(max_health);
    // toggleuiside's side: its ring lit for three seconds and fading over
    // the fourth (client.dll 0x1004c0ec, 0x100642c6).
    const float lit = std::clamp(4.0f - static_cast<float>(now - side_flash_), 0.0f, 1.0f);
    {
        const InPart part(ui_, looks_, "health");
        draw_bar(ui_, looks_, kHealth, false, low / 100.0f, tint, nullptr, {aggravated, UiColor::rgba8(255, 175, 26)}, false,
             {(high - low) / 100.0f, UiColor{tint.r, 1.0f, tint.b, tint.a}}, {}, 0, side_weapons_ ? lit : 0.0f);
        // The area the player is in, from the map's worldspawn.
        // Changed, the old one fades out in two seconds, then the new one in
        // (client.dll 0x10051e38: 210 of alpha at 105 a second).
        const int area_now = static_cast<int>(sim::area_type(world));
        if (area_shown_ < 0) {
            area_shown_ = area_now;
        }
        const float fade = static_cast<float>(seconds) * 0.5f;
        area_alpha_ = std::clamp(area_alpha_ + (area_shown_ == area_now ? fade : -fade), 0.0f, 1.0f);
        if (area_alpha_ <= 0.0f) {
            area_shown_ = area_now;
        }
        const InPart area(ui_, looks_, "area");
        draw_area_icon(ui_, area_shown_, area_alpha_);
    }
    // Full at 15, whatever the character's maximum. The bar moves towards the
    // blood a tenth of a point a frame (client.dll's CBloodBar, 0x1004cef8, at
    // 60 frames a second), and glows for a second as blood is spent
    // (0x1004d398).
    const int blood = c->current("BloodPool");
    if (shown_blood_ < 0) {
        shown_blood_ = static_cast<float>(blood);
    } else {
        if (blood < last_blood_) {
            blood_spent_ = now;
        }
        const float most = static_cast<float>(seconds) * 6.0f;
        shown_blood_ += std::clamp(static_cast<float>(blood) - shown_blood_, -most, most);
    }
    last_blood_ = blood;
    const float glow = std::clamp(1.0f - static_cast<float>(now - blood_spent_), 0.0f, 1.0f);
    const auto power = c->shown_discipline();
    const InPart part(ui_, looks_, "blood");
    draw_bar(ui_, looks_, kBlood, true, shown_blood_ / 15.0f, tint_of(kBlood), power ? &*power : nullptr, {},
             power && sim::discipline_unready(world, *c, *power, allow_renewables_), {},
             power ? discipline_art_.orb(c->rules(), power->discipline) : std::string(), glow, side_weapons_ ? 0.0f : lit);
    const InPart powers(ui_, looks_, "disciplines");
    draw_time_bars(ui_, *c);
}

void Hud::draw_use_icon(const sim::World& world, sim::EntityId use_target, double now) {
    const InPart part(ui_, looks_, "use");
    const double dt = std::clamp(now - use_clock_, 0.0, 0.25);
    use_clock_ = now;
    const bool alive = world.player() && !world.player()->dead();
    auto icon = alive ? world.use_icon(use_target) : std::nullopt;
    if (icon && icon->material.empty()) {
        icon.reset(); // It only glows (a radio).
    }
    if (alive && stealth_target_ != sim::kNoEntity) {
        // A stealth kill offered: its icon first (CBasePlayer's use update
        // asks CStealthKillRules::FindVictim before anything else).
        icon = sim::World::UseIcon{"hud/context_icons/stealth_succeed", "", "", false};
    }
    // A quarter of a second in or out (the footage).
    if (icon) {
        if (use_icon_ && use_icon_->material != icon->material) {
            use_alpha_ = 0; // Another thing: it comes anew.
        }
        use_icon_ = icon;
        use_alpha_ = std::min(1.0f, use_alpha_ + static_cast<float>(dt / 0.25));
    } else {
        use_alpha_ = std::max(0.0f, use_alpha_ - static_cast<float>(dt / 0.25));
    }
    if (!use_icon_ || use_alpha_ <= 0) {
        return;
    }
    // Placed from the footage at 1280x720: the frame 100 across, its middle
    // 89% down the screen; the backing and the icon inside it.
    const float s = ui_.height() / 720.0f;
    const float f = std::round(100.0f * s), cx = ui_.width() * 0.5f, cy = ui_.height() * 0.894f;
    const render::UiColor tint{1, 1, 1, use_alpha_};
    const render::UiRect frame{std::round(cx - f * 0.5f), std::round(cy - f * 0.5f), f, f};
    const float in = std::round(86.0f * s);
    const render::UiRect inner{std::round(cx - in * 0.5f), std::round(cy - in * 0.5f), in, in};
    ui_.image("hud/new_ui/useicon", frame, tint);
    ui_.image("hud/context_icons/context_icon_back", inner, tint);
    if (!use_icon_->label.empty()) {
        // An item: its picture (100x64 of its tile) across the middle.
        const auto size = ui_.image_size(use_icon_->material);
        const float tw = size ? static_cast<float>(size->first) : 128, th = size ? static_cast<float>(size->second) : 64;
        const float w = std::round(in * 0.8f), h = std::round(w * 64.0f / 100.0f);
        ui_.image(use_icon_->material, {std::round(cx - w * 0.5f), std::round(cy - h * 0.5f), w, h}, tint,
                  {0, 0, std::min(100.0f, tw) / tw, std::min(64.0f, th) / th});
        if (const render::UiFont* font = ui_.font("HudFont")) {
            const float lw = ui_.text_width(*font, use_icon_->label);
            ui_.text(*font, std::round(cx - lw * 0.5f), std::round(frame.y + f + font->ascent()), use_icon_->label,
                     {0.85f, 0.8f, 0.7f, use_alpha_});
        }
    } else {
        ui_.image(use_icon_->material, inner, tint);
    }
}

void Hud::draw_progress_bar(const sim::World& world, double now) {
    const InPart part(ui_, looks_, "progress");
    const float dt = bar_time_ < 0 ? 0.0f : static_cast<float>(std::max(now - bar_time_, 0.0));
    bar_time_ = now;
    // The messages (handler 0x1005fe40; SetVisible 0x1005fdd0 by byte 0's
    // bit 1): a zombie's grapple sends 0x81 and the percent left (truncated)
    // every frame, 0x82 and 0 as it ends (0x10175400); a lock being picked,
    // 4|1, the percent done, its difficulty and the player's Lockpicking,
    // then 4|2 as the attempt ends, with 8 if it opened (vampire.dll
    // 0x102252f0, 0x10225140). Shown from hidden it fades in; hidden from
    // shown it fades out.
    std::optional<sim::World::ProgressBarMessage> message;
    if (grab_) {
        message = sim::World::ProgressBarMessage{0x81, static_cast<int>(std::clamp(*grab_ * 100.0f, 0.0f, 100.0f)), 0, 0};
    } else if ((bar_flags_ & 0x80) && bar_shown_) {
        message = sim::World::ProgressBarMessage{0x82, 0, 0, 0};
    }
    if (const auto& lock = world.progress_bar(); !grab_ && lock) {
        const bool changed = !bar_lock_ || bar_lock_->flags != lock->flags || bar_lock_->percent != lock->percent ||
                             bar_lock_->difficulty != lock->difficulty || bar_lock_->skill != lock->skill;
        if (changed) {
            message = *lock;
        }
        bar_lock_ = *lock;
    }
    if (message) {
        bar_flags_ = message->flags;
        bar_percent_ = message->percent;
        bar_difficulty_ = message->difficulty;
        bar_skill_ = message->skill;
        const bool show = (message->flags & 1) != 0;
        if (show && !bar_shown_) {
            bar_in_ = true;
            bar_out_ = false;
        } else if (!show && bar_shown_) {
            bar_out_ = true;
            bar_in_ = false;
        }
        bar_shown_ = show;
    }
    // Its alpha (the paint, 0x1005ff70): in at 170 a second to 255, out at
    // 170, or 51 when the message's last byte (the player's Lockpicking) is
    // above 0: a lock's "Success" or "Failed" lingers five seconds.
    const auto approach = [](float from, float to, float step) {
        return from < to ? std::min(from + step, to) : std::max(from - step, to);
    };
    if (bar_in_ && bar_alpha_ < 255.0f) {
        bar_alpha_ = approach(bar_alpha_, 255.0f, dt * 170.0f);
    } else if (bar_out_ && bar_alpha_ > 0.0f) {
        bar_alpha_ = approach(bar_alpha_, 0.0f, dt * (bar_skill_ > 0 ? 51.0f : 170.0f));
    } else {
        bar_in_ = bar_out_ = false;
    }
    bar_alpha_ = std::clamp(bar_alpha_, 0.0f, 255.0f);
    if (!bar_shown_ && !bar_in_ && !bar_out_) {
        return;
    }
    // Its place (0x1005fb40): the lockpick bar's art, 256 by 32 on a
    // 1024-by-768 screen, centred, its top 135 of 768 up from the bottom.
    // (Vanilla's code scales across by the screen's width; the footage, on a
    // wide screen, shows it 256 of a 4:3 screen as tall: the HUD's units, as
    // the rest of OpenBL's HUD has them.)
    const float sx = ui_.height() / 768.0f, sy = ui_.height() / 768.0f;
    const float w = std::round(256.0f * sx), h = std::round(32.0f * sy);
    const float x = std::floor((ui_.width() - w) * 0.5f), y = std::round(ui_.height() - sy * 135.0f);
    const float a = std::round(bar_alpha_) / 255.0f;
    // The liquid: the art's left part, as much as the percent of its 256
    // columns, in its place (0x100600cd, through CHUDSprite::drawClippedAlpha,
    // 0x1005c430): its red, columns 44 to 213, starts inside the frame's
    // left cap and ends in a straight cut, as footage of the original's
    // tutorial shows. So nothing shows below 17%, and it meets the right cap
    // at 83%.
    const int fill = 256 * std::clamp(bar_percent_, 0, 100) / 100;
    const float liquid = std::round(sx * static_cast<float>(fill));
    if (liquid > 0) {
        ui_.image("hud/Lockpick_ProgressLiquid", {x, y, liquid, h}, {1, 1, 1, a},
                  {0.0f, 0.0f, static_cast<float>(fill) / 256.0f, 1.0f});
    }
    ui_.image("hud/Lockpick_ProgressBar", {x, y, w, h}, {1, 1, 1, a});
    // Its words, UI_Progress_Bar's: a lock's (flag 4) 9 "Lockpicking" while
    // shown; fading, 2 "Success" (flag 8), else 3 "Failed" if the lock had a
    // difficulty, else 4 "Not Attempted". The explosive's (flag 0x20: 5, 6,
    // 4) has no sender yet. The zombie's (0x80) 7 "BRAINS!!!" while shown, 8
    // "Escaped!" fading. Others none. In PercolatorSmall, centred across the
    // bar, 4 of 768 below its top, over a black shadow 2 across and down.
    int entry = -1;
    if (bar_flags_ & 4) {
        entry = bar_shown_ ? 9 : (bar_flags_ & 8) ? 2 : bar_difficulty_ > 0 ? 3 : 4;
    } else if (bar_flags_ & 0x20) {
        entry = bar_shown_ ? 5 : (bar_flags_ & 0x40) ? 6 : 4;
    } else if (bar_flags_ & 0x80) {
        entry = bar_shown_ ? 7 : 8;
    }
    if (entry < 0) {
        return;
    }
    static const char* const kWords[] = {"Attempt:", "Difficulty:",  "Success",   "Failed",   "Not Attempted",
                                         "Arming Explosive", "Explosive Armed", "BRAINS!!!", "Escaped!", "Lockpicking"};
    std::string words = kWords[entry];
    if (const sim::Rules* rules = world.rules()) {
        if (const auto it = rules->name_tables.find("UI_Progress_Bar");
            it != rules->name_tables.end() && it->second.size() > static_cast<std::size_t>(entry)) {
            words = it->second[static_cast<std::size_t>(entry)];
        }
    }
    const render::UiFont* font = ui_.font("PercolatorSmall");
    if (!font || words.empty()) {
        return;
    }
    const float tx = x + std::floor((w - ui_.text_width(*font, words)) * 0.5f);
    const float ty = y + std::round(sy * 4.0f) + font->ascent();
    ui_.text(*font, std::round(tx + 2.0f * sx), std::round(ty + 2.0f * sy), words, {0, 0, 0, a});
    ui_.text(*font, tx, ty, words, {1, 1, 1, a});
}

void Hud::draw_timers(const sim::World& world, double now) {
    const InPart part(ui_, looks_, "timer");
    const float dt = timer_clock_ < 0 ? 0.0f : static_cast<float>(std::max(now - timer_clock_, 0.0));
    timer_clock_ = now;
    // client.dll's C_HudTimer (draw 0x1005dc60, layout 0x1005db50): the time
    // as %02d:%02d:%02d (minutes, seconds, hundredths) in the scheme's LCD
    // font, centred across, its top 40 of 768 down, red (the draw's colour
    // arguments, *inferred*). Its alpha eases toward 210 shown and 0 hidden.
    // *OpenBL's:* how fast (210 a second).
    const render::UiFont* font = ui_.font("LCD");
    for (const sim::HudTimerReading& t : sim::hud_timers(world)) {
        float& alpha = timer_alpha_[t.id];
        const float goal = t.shown ? 210.0f : 0.0f;
        alpha = alpha < goal ? std::min(alpha + 210.0f * dt, goal) : std::max(alpha - 210.0f * dt, goal);
        if (alpha <= 0.0f || !font) {
            continue;
        }
        const int hundredths = static_cast<int>(t.seconds * 100.0f);
        char text[32];
        std::snprintf(text, sizeof text, "%02d:%02d:%02d", hundredths / 6000, hundredths / 100 % 60, hundredths % 100);
        const float x = std::floor((ui_.width() - ui_.text_width(*font, text)) * 0.5f);
        const float y = std::round(ui_.height() * 40.0f / 768.0f) + font->ascent();
        ui_.text(*font, x, y, text, {1.0f, 0.0f, 0.0f, alpha / 255.0f});
    }
}

void Hud::draw_crosshair(const sim::World& world, sim::EntityId use_target, double now) {
    const InPart part(ui_, looks_, "crosshair");
    (void)now;
    if (world.player() && world.player()->dead()) {
        return; // The original's death shows none.
    }
    // m_bDrawCrosshair (vampire.dll's target info, 0x10174580): cleared
    // while the player is busy (crosshair_.hidden) and for the talk icons
    // (14, 15: 0x10174988), so someone to talk to shows their icon alone
    // (the footage, cursor_interaction_with_npcs.mp4).
    const auto icon = world.use_icon(use_target);
    if (crosshair_.hidden || (icon && icon->talk)) {
        return;
    }
    // client.dll's ammo element draws it (0x100643e9). A sprite's size
    // scaled as a 1024x768 layout's, in the screen's very middle
    // (0x10064a00: x (W - w) / 2, y (H - h) / 2, cut to whole pixels). The
    // original scales across by the width and down by the height, which
    // stretches it on a wider screen (the ring's 16 by 16: 20 by 15 at
    // 1280x720); *OpenBL's:* both by the height, so it keeps its shape (the
    // same at 4:3).
    const float sw = ui_.width(), sh = ui_.height();
    const float unit = sh / 768.0f;
    const auto scaled = [&](std::string_view name) -> std::optional<std::pair<float, float>> {
        const auto size = ui_.image_size(name);
        if (!size) {
            return std::nullopt;
        }
        return std::pair{std::round(unit * size->first), std::round(unit * size->second)};
    };
    const auto middle = [&](std::string_view name, render::UiColor tint) {
        if (const auto size = scaled(name)) {
            ui_.image(name, {std::trunc((sw - size->first) * 0.5f), std::trunc((sh - size->second) * 0.5f),
                             size->first, size->second},
                      tint);
        }
    };
    if (!crosshair_.accuracy) {
        if (!crosshair_.sprite.empty() && (!crosshair_.sparing || crosshair_.choice)) {
            // Lit (0x1005e8f0 sets 0x103eeddc; DrawCrosshair, 0x1009bb81,
            // then draws "crosshair2" in place of "crosshair"): the use
            // target straight under the view, or an icon its use finder's
            // cone takes unlit everywhere else: Use_Bomb (17), dance_male
            // (62), dance_female (63). The footage shows the green ring over
            // a note (computer_and_other_items.mp4).
            const auto is_icon = [&](std::string_view name) {
                if (!icon || icon->material.size() < name.size()) {
                    return false;
                }
                const std::string_view tail = std::string_view(icon->material).substr(icon->material.size() - name.size());
                return std::equal(tail.begin(), tail.end(), name.begin(), name.end(), [](char a, char b) {
                    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                });
            };
            const bool lit = !crosshair_.lit.empty() &&
                             (crosshair_.aimed || is_icon("/Use_Bomb") || is_icon("/dance_male") || is_icon("/dance_female"));
            // DrawCrosshair passes (255, 208, 80) with it, yet the footage's
            // ring adds grey (its green and blue over its red near 1): drawn
            // as its art, white or green.
            middle(lit ? crosshair_.lit : crosshair_.sprite, {1, 1, 1, 1});
        }
        return;
    }
    // The guns' (0x10064df0), tinted by the target's IFF (0x10065050, 127
    // of 255; the art is additive): green at a friend, red at a foe, else
    // grey. Zoomed, or spread 5 or less: Crosshair_Zero alone; else
    // Crosshair_X with four Crosshair_UP about it, pushed out by the spread.
    // A shootable prop aimed at puts Interactive_Crosshair, the red target,
    // in the middle's place (0x10064456), tinted as the rest: its art is
    // red, so it shows red over the grey of a prop.
    const float half = 127.0f / 255.0f;
    const render::UiColor tint = crosshair_.iff == 1   ? render::UiColor{0.0f, half, 0.0f, 1.0f}
                                 : crosshair_.iff == 2 ? render::UiColor{half, 0.0f, 0.0f, 1.0f}
                                                       : render::UiColor{half, half, half, 1.0f};
    const bool alone = crosshair_.zoomed || crosshair_.size <= 5;
    const std::string& centre =
        !crosshair_.interactive.empty() ? crosshair_.interactive : alone ? crosshair_.zero : crosshair_.middle;
    middle(centre, tint);
    if (alone) {
        return;
    }
    const auto piece = scaled(crosshair_.piece);
    if (!piece) {
        return;
    }
    // 0x10064700, for pieces 0 to 3: each a quarter turn on from the top
    // (crosshair_rot, 0, turns them all), 200 layout pixels out at a
    // spread of 99, centred there and turned with it (*OpenBL's:* as far
    // across as down, by the height's scale).
    const float out = std::round(200.0f * (static_cast<float>(crosshair_.size) * (1.0f / 99.0f)));
    const float cx = std::trunc(sw * 0.5f), cy = std::trunc(sh * 0.5f);
    for (int k = 0; k < 4; ++k) {
        const float a = static_cast<float>(k) * 1.5707963f;
        const float s = std::sin(a), c = std::cos(a);
        const float x = std::round(cx - unit * std::round(-s * out));
        const float y = std::round(cy - unit * std::round(c * out));
        // Turned a quarter turn the art's width and height swap places.
        const float w = k % 2 == 0 ? piece->first : piece->second, h = k % 2 == 0 ? piece->second : piece->first;
        ui_.image_turned(crosshair_.piece, {x - w * 0.5f, y - h * 0.5f, w, h}, k, tint);
    }
}

void Hud::draw_messages(const sim::World* world, double now) {
    const InPart part(ui_, looks_, "messages");
    while (!lines_.empty() && now - lines_.front().shown > kMessageSeconds) {
        lines_.pop_front();
    }
    // CHudChatLine's scheme fonts (ApplySchemeSettings, 0x100f1440): the
    // text in "Copperplate" by the mode ("Copperplate_800" at 1280x720,
    // Vamp_Small 14), the tick in "Marlett" as named, whatever the mode (14,
    // a symbol font; the scheme's "Marlett_800" is 11).
    const render::UiFont* font = ui_.font("Copperplate");
    if (!font) {
        return;
    }
    const render::UiFont* marlett = ui_.scheme_font("Marlett");
    // Where the lines fall, measured on footage of the original at 1280x720
    // (its layout is not in code): the first line's text from x 13, its
    // baseline at 15, a line every 19 pixels; the tick's glyph (4 wide, 9
    // tall) at x 9..12 and y 12..20, its baseline 9 below the text's (the
    // line draws it at (0, 4) of its panel, the text after it). Other sizes
    // move the lines by the height; the fonts keep their files' sizes.
    const float s = ui_.height() / 720.0f;
    const float x = std::round(13.0f * s);
    const float pitch = std::round(19.0f * s);
    float y = std::round(15.0f * s);
    // While powers are on, a status line first: "CELERITY (1)  POTENCE (2)"
    // (OpenBL's place for it: the first line's).
    const sim::Player* player = world ? world->player() : nullptr;
    if (const sim::Character* c = player ? player->character() : nullptr) {
        std::string status;
        for (const auto& a : sim::active_disciplines(*c)) {
            std::string name = a.discipline;
            if (const formats::StatDef* d = c->rules().stat(a.discipline); d && !d->name.empty()) {
                name = d->name;
            }
            for (char& ch : name) {
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            status += (status.empty() ? "" : "  ") + name + " (" + std::to_string(a.level) + ")";
        }
        if (!status.empty()) {
            ui_.text(*font, x, y, status, {1, 1, 1, 1});
            y += pitch;
        }
    }
    // The line's paint (0x100f14d0), in 0..255 as there: its first 5 s
    // (t = age / 5) the text flashes toward white eight times, k = (1 - t)
    // * max(cos(16 pi t), 0) of the way (base + (255 - base) * k, cut to an
    // integer), and the tick is drawn red, (a, 0, 0) at alpha a for a = (1
    // - t) * 192 + 63; its last second its colour and alpha both go down
    // with the time left; in between it is drawn in its colour. No shadow.
    constexpr double kTwoPi = 6.283185307179586;
    for (const Line& line : lines_) {
        const double age = now - line.shown, left = kMessageSeconds - age;
        const float base[3] = {line.colour.r * 255.0f, line.colour.g * 255.0f, line.colour.b * 255.0f};
        render::UiColor colour = line.colour;
        colour.a = 1.0f;
        if (age < kMessageFlash) {
            const double t = age / kMessageFlash;
            const double k = (1.0 - t) * std::clamp(std::cos(t * 8.0 * kTwoPi), 0.0, 1.0);
            float* rgb[3] = {&colour.r, &colour.g, &colour.b};
            for (int i = 0; i < 3; ++i) {
                *rgb[i] = std::trunc(base[i] + (255.0f - base[i]) * static_cast<float>(k)) / 255.0f;
            }
            if (marlett) {
                const float a = std::clamp(std::trunc(static_cast<float>((1.0 - t) * 192.0 + 63.0)), 0.0f, 255.0f) / 255.0f;
                ui_.text(*marlett, x - 4.0f, y + 9.0f, "4", {a, 0, 0, a}); // Marlett's "4" is a right arrowhead.
            }
        } else if (left < kMessageFade) {
            const float f = static_cast<float>(std::max(left, 0.0) / kMessageFade);
            colour = {base[0] * f / 255.0f, base[1] * f / 255.0f, base[2] * f / 255.0f, f};
        }
        ui_.text(*font, x, y, line.text, colour);
        y += pitch;
    }
}

void Hud::set_item_menu(std::vector<std::string> items, std::size_t highlighted, std::string icon, std::string active) {
    menu_ = std::move(items);
    menu_icon_ = std::move(icon);
    menu_active_ = std::move(active);
    menu_highlight_ = highlighted;
}

// client.dll's CHudWeaponSelection (its paint at 0x101a7fa0), in the
// original's 1024x768 units, both axes by the screen's height over 768
// (docs/UI.md#weapon-menus): the bucket's emblem (Category_N) at (100, 0),
// 100 square; a tile per item at x 100 from y 100, 100 by 64 and 64 apart
// (armour: 100 by 128, 128 apart), each on hud/ItemFrame, the one in use
// (the weapon in hand, the armour worn) on hud/ItemFrame_Active (armour:
// hud/ArmorFrame_Active, 127 by 128), its plain art on that (weapon_s's 100
// by 64 of the texture; armour's a_<clan>_<sex>_<n> sprites, 100 by 128),
// the highlighted one's selected art (weapon) under hud/SelectionFrame drawn
// 135 square from 30 above the tile (armour: SelectionFrame_Armor, 138 by
// 184); guns' rounds "in/carried" at the tile's bottom right, 5 in from the
// right and 17 up (the original draws them under the art, so the opaque
// selected art hides the highlighted gun's; OpenBL draws them over it).
void Hud::draw_item_menu(const sim::World& world) {
    const InPart part(ui_, looks_, "menu");
    const sim::Rules* rules = world.rules();
    if (menu_.empty() || !rules) {
        return;
    }
    const float s = ui_.height() / 768.0f;
    const auto at = [&](float x, float y, float w, float h) {
        return UiRect{std::round(x * s), std::round(y * s), std::round(w * s), std::round(h * s)};
    };
    const sim::Player* player = world.player();
    const sim::Character* character = player ? player->character() : nullptr;
    const bool armour = menu_icon_ == "armors";
    const float step = armour ? 128.0f : 64.0f;
    float y = 100;
    if (menu_icon_.starts_with("d_")) {
        // The disciplines' bucket (the paint's 0x101a82b9): the clan's
        // emblem (Category_0_<clan>; Category_0 for a clan without one), a
        // tile for each, its frame the active one's while it is on, its art
        // hud/disciplines/<name> (discipline_unsel_N) or, highlighted,
        // <name>_sel (discipline_sel_N, the same texture drawn opaque) under
        // the selection's frame; F1 to F7 written on the first seven.
        const std::string emblem = "hud/catagory_icons/" + menu_icon_;
        ui_.image(ui_.image_size(emblem) ? emblem : std::string("hud/catagory_icons/character"), at(100, 0, 100, 100));
        const render::UiFont* font = ui_.font("HudFont");
        for (std::size_t i = 0; i < menu_.size(); ++i, y += step) {
            const bool on = i == menu_highlight_;
            const bool in_use = character && character->current("Active_" + menu_[i]) != 0;
            ui_.image(in_use ? "hud/itemframe_active" : "hud/itemframe", at(100, y, 100, step), {}, {0, 0, 100.0f / 128, 1});
            const std::string art = discipline_art_.tile(*rules, menu_[i], on);
            const auto size = ui_.image_size(art);
            if (size && size->second <= 64) {
                ui_.image(art, at(100, y, 100, step), {},
                          {0, 0, std::min(100.0f, size->first) / size->first, std::min(64.0f, size->second) / size->second});
            } else {
                // A mod's discipline without a tile, or whose tile is an
                // orb (Bloodlines Antitribu's Vicissitude), which the
                // original cuts to its first 100 by 64: the orb whole
                // (OpenBL's).
                ui_.image(size ? art : discipline_art_.orb(*rules, menu_[i]), at(118, y, 64, 64));
            }
            if (on) {
                ui_.image("hud/selectionframe", at(100, y - 30, 135, 135));
            }
            if (font && i < 7) {
                const std::string label = "F" + std::to_string(i + 1);
                ui_.text(*font, std::round(195 * s - ui_.text_width(*font, label)), std::round((y + 47) * s + font->ascent()),
                         label, {1, 1, 1, 1});
            }
        }
        return;
    }
    ui_.image("hud/catagory_icons/" + menu_icon_, at(100, 0, 100, 100));
    for (std::size_t i = 0; i < menu_.size(); ++i, y += step) {
        const auto found = rules->item_defs.find(menu_[i]);
        if (found == rules->item_defs.end()) {
            continue;
        }
        const formats::ItemDef& def = found->second;
        const bool on = i == menu_highlight_;
        const bool in_use = !menu_active_.empty() && formats::iequals(menu_[i], menu_active_);
        if (in_use && armour) {
            ui_.image("hud/armorframe_active", at(100, y, 127, 128));
        } else {
            ui_.image(in_use ? "hud/itemframe_active" : "hud/itemframe", at(100, y, 100, step), {},
                      {0, 0, 100.0f / 128, 1});
        }
        std::string art = character ? Inventory::sprite(*character, def, on)
                          : on || def.sprite_unselected.empty() ? def.sprite
                                                                : def.sprite_unselected;
        std::replace(art.begin(), art.end(), '\\', '/');
        const auto size = ui_.image_size(art);
        const float tw = size ? size->first : 128, th = size ? size->second : step;
        const float uw = std::min(def.sprite_width, tw), uh = armour ? th : std::min(def.sprite_height, th);
        ui_.image(art, at(100, y, 100, step), {}, {0, 0, uw / tw, uh / th});
        if (on) {
            if (armour) {
                ui_.image("hud/selectionframe_armor", at(100, y - 30, 138, 184));
            } else {
                ui_.image("hud/selectionframe", at(100, y - 30, 135, 135));
            }
        }
        // Guns: the rounds in the magazine and those carried ("6/0").
        if (def.magazine > 0 && character) {
            if (const render::UiFont* font = ui_.font("HudFont")) {
                const auto carried = character->ammo.find(menu_[i]);
                const auto loaded = magazines_.find(menu_[i]);
                const int in = loaded != magazines_.end() ? loaded->second : def.magazine;
                const std::string rounds = std::to_string(in) + "/" +
                                           std::to_string(carried == character->ammo.end() ? 0 : carried->second);
                ui_.text(*font, std::round(195 * s - ui_.text_width(*font, rounds)),
                         std::round((y + 47) * s + font->ascent()), rounds, {1, 1, 1, 1});
            }
        }
    }
}

void Hud::draw_readied_gun(const sim::World& world) {
    const InPart bar(ui_, looks_, "health");
    const InPart part(ui_, looks_, "weapon");
    const sim::Rules* rules = world.rules();
    // The item in hand's own art (client.dll 0x10064015: the active
    // weapon's "weapon" sprite, 0x10065230): the readied gun, else the melee
    // weapon, readied fists showing theirs. Holstered (item_w_unarmed, whose
    // file has no such sprite), nothing (0x100640c4).
    const std::string& item = gun_.empty() ? wielded_ : gun_;
    const auto found = rules && !item.empty() ? rules->item_defs.find(item) : decltype(rules->item_defs.end()){};
    if (!rules || item.empty() || found == rules->item_defs.end()) {
        return;
    }
    // Measured from the original at 1280x720: its plain art (100 wide) in the
    // circle of the health bar's emblem, "6/6" over it and "0" under it.
    const formats::ItemDef& def = found->second;
    const float s = ui_.height() / 720.0f;
    std::string art = def.sprite_unselected.empty() ? def.sprite : def.sprite_unselected;
    std::replace(art.begin(), art.end(), '\\', '/');
    const auto size = ui_.image_size(art);
    const float tw = size ? size->first : 128, th = size ? size->second : 64;
    const float uw = std::min(def.sprite_width, tw), uh = std::min(def.sprite_height, th);
    const float w = 100.0f, h = w * uh / uw;
    ui_.image(art, {std::round(6 * s), std::round((660 - h * 0.5f) * s), std::round(w * s), std::round(h * s)}, {},
              {0, 0, uw / tw, uh / th});
    if (gun_.empty()) {
        return; // No rounds to count.
    }
    // The counts: the ammo display element's (client.dll 0x10064144) in
    // the scheme's Copperplate (its width taken in BenguiatBig for the
    // upper one, a slip), (204, 204, 153), centred 51 units right of its
    // panel, 53 units apart.
    if (const render::UiFont* font = ui_.font("Copperplate")) {
        const render::UiColor pale = render::UiColor::rgba8(204, 204, 153);
        const std::string top = std::to_string(gun_rounds_) + "/" + std::to_string(gun_size_);
        const std::string bottom = std::to_string(gun_carried_);
        ui_.text(*font, std::round(57 * s - ui_.text_width(*font, top) * 0.5f), std::round(633 * s), top, pale);
        ui_.text(*font, std::round(60 * s - ui_.text_width(*font, bottom) * 0.5f), std::round(683 * s), bottom, pale);
    }
}

// The warning of a monstrous visage (client.dll's HudAreaIcon, its paint
// 0x100524a0): at the top right of the 1024x768 screen a dial of 128 by 128,
// its corner at (886, 20) (the cvars ic_bg_x and _y), with an arrow that
// points to the nearest person the player's face would frighten. OpenBL's:
// placed by the screen's height across too, from the right edge.
void Hud::draw_visage_radar(double now) {
    const InPart part(ui_, looks_, "visage");
    visage_radar.update(visage_threat_, now, now - visage_clock_);
    visage_clock_ = now;
    const float s = ui_.height() / 768.0f;
    const UiRect at{ui_.width() - 138 * s, 20 * s, 128 * s, 128 * s};
    if (const float a = visage_radar.arrow(); a > 0) {
        ui_.image_rotated("hud/nos_indicator/nosindicator_arrow", at, -visage_radar.bearing(), UiColor{1, 1, 1, a});
    }
    if (const float a = visage_radar.frame(); a > 0) {
        ui_.image("hud/nos_indicator/nosindicator_frame", at, UiColor{1, 1, 1, a});
        ui_.image("hud/nos_indicator/nosindicator_mask", at, UiColor{1, 1, 1, a});
    }
}

// The sneak HUD (client.dll's VStealth element; docs/UI.md#sneaking), in the
// original's 1024x768 units, both axes by the screen's height over 768 (its
// paint's "width" is that of a 4:3 screen of the height; footage of the
// original at 1280x720 has the gauge where that puts it, 18 pixels left of
// a width-scaled one). Up the left edge a light gauge:
// hud/new_ui/stealthframe, a ruler with a ring at its top, over the empty
// bar stealthfillbg and, from the bottom as far up as the light on the
// player reaches, the lit stealthfillfull. In the ring the orb for the
// nearest threat (stealth_green, _orange, _red, with the percent in
// Copperplate; stealth_seen, the red "!", once spotted), or, while
// Obfuscate hides the player, its mask (hud/sneak_icon_obfuscated), which
// shows standing too.
void Hud::draw_sneak(const sim::World& world, double now) {
    const InPart bar(ui_, looks_, "health", true); // Beside it.
    const InPart part(ui_, looks_, "sneak");
    const double dt = std::clamp(now - sneak_clock_, 0.0, 0.25);
    sneak_clock_ = now;
    const bool alive = world.player() && !world.player()->dead();
    const bool gauge = alive && sneak_.sneaking;
    const bool mask = alive && sneak_.hidden;
    // The original draws the gauge at 240 of 255 the moment the player
    // crouches (its one fade, 120 a second, is at the HUD's creation);
    // OpenBL fades it a quarter of a second in and out, as the use icon.
    // The mask fades a second in and out, as the original's.
    sneak_alpha_ = std::clamp(sneak_alpha_ + static_cast<float>(dt / 0.25) * (gauge ? 1.0f : -1.0f), 0.0f, 1.0f);
    mask_alpha_ = std::clamp(mask_alpha_ + static_cast<float>(dt) * (mask ? 1.0f : -1.0f), 0.0f, 1.0f);
    // The gauge eases to the light level: 3 of 100 a frame in the original,
    // 180 a second here.
    const float level = static_cast<float>(std::clamp(sneak_.light, 0, 10)) * 10.0f;
    if (gauge_level_ < 0 || !gauge) {
        gauge_level_ = level;
    } else {
        const float step = static_cast<float>(180.0 * dt);
        gauge_level_ += std::clamp(level - gauge_level_, -step, step);
    }
    if (sneak_alpha_ <= 0 && mask_alpha_ <= 0) {
        return;
    }
    const float sy = ui_.height() / 768.0f, sx = sy;
    const auto at = [&](float x, float y, float w, float h) {
        return render::UiRect{std::round(x * sx), std::round(y * sy), std::round(w * sx), std::round(h * sy)};
    };
    if (sneak_alpha_ > 0) {
        const render::UiColor tint{1, 1, 1, 240.0f / 255.0f * sneak_alpha_};
        // The bars' art fills rows 107 to 404 of their 512 (the sprite's
        // 404); the lit bar shows its lower 2.97 rows per percent of light.
        ui_.image("hud/new_ui/stealthfillbg", at(30, 128, 64, 404), tint, {0, 0, 1, 404.0f / 512.0f});
        const float from = 404.0f - 2.97f * (100.0f - gauge_level_);
        if (from < 404.0f) {
            ui_.image("hud/new_ui/stealthfillfull", at(30, 128 + from, 64, 404 - from), tint,
                      {0, from / 512.0f, 1, (404.0f - from) / 512.0f});
        }
        ui_.image("hud/new_ui/stealthframe", at(31, 110, 64, 512), tint);
        if (!mask) {
            using Colour = sim::ThreatReading::Colour;
            const char* orb = sneak_.spotted                            ? "hud/new_ui/stealth_seen"
                              : sneak_.reading.colour == Colour::Red    ? "hud/new_ui/stealth_red"
                              : sneak_.reading.colour == Colour::Orange ? "hud/new_ui/stealth_orange"
                                                                        : "hud/new_ui/stealth_green";
            ui_.image(orb, at(31, 187, 64, 64), tint);
            if (!sneak_.spotted) {
                // The percent in black (client.dll DrawColoredText with 1, 1, 1 of 255),
                // centred on (52, 204) of the panel. The panel sits at (10, 10)
                // (0x10062610, SetPos at 0x100623b9) and the surface draws text from
                // it, while the orb sprite is drawn to the screen: so the number's
                // centre is (62, 214), on the orb.
                if (const render::UiFont* font = ui_.font("Copperplate")) {
                    const std::string text = std::to_string(sneak_.reading.percent);
                    const float w = ui_.text_width(*font, text);
                    const float tall = font->ascent() + font->descent();
                    constexpr float black = 1.0f / 255.0f;
                    ui_.text(*font, std::round(62.0f * sx - w * 0.5f),
                             std::round(214.0f * sy - tall * 0.5f + font->ascent()), text,
                             {black, black, black, tint.a});
                }
            }
        }
    }
    if (mask_alpha_ > 0) {
        ui_.image("hud/sneak_icon_obfuscated", at(31, 183, 64, 64), {1, 1, 1, mask_alpha_});
    }
}

// The boss health bars (docs/UI.md#boss-health-bars): client.dll's
// CBossHealthBar, in 1024x768 units by the screen's height, centred. Each
// bar is hud/BloodBar_Empty, the frame with its trough, 512 by 64 at 47
// down, and over it the part of hud/BloodBar_Full that is its health: the
// texture's columns from 75 + 360 - 3.6 x the hundredths to 435, drawn from
// 77 units into the frame, so the fill's left edge stays and its right end
// draws in. The name under it in the scheme's Copperplate, white, centred.
// A second boss's bar is a bar's height below. The element fades in over
// half a second as it comes on.
void Hud::draw_boss_bars(double now) {
    const InPart part(ui_, looks_, "boss");
    if (bosses_.empty()) {
        return;
    }
    const float s = ui_.height() / 768.0f;
    const float w = std::floor(512.0f * s), h = std::floor(64.0f * s);
    const float x0 = std::floor((ui_.width() - w) * 0.5f), y0 = std::floor(47.0f * s);
    const float fill_off = std::floor(77.0f * s);
    const float alpha = std::clamp(static_cast<float>(now - bosses_since_) / 0.5f, 0.0f, 1.0f);
    const render::UiColor tint{1, 1, 1, alpha};
    const render::UiFont* font = ui_.font("Copperplate");
    for (std::size_t i = 0; i < bosses_.size() && i < 2; ++i) {
        const float y = y0 + static_cast<float>(i) * h;
        ui_.image("hud/BloodBar_Empty", {x0, y, w, h}, tint);
        const int hp = std::clamp(bosses_[i].percent, 0, 100);
        const float left = static_cast<float>(75 + 360 - hp * 360 / 100);
        ui_.image("hud/BloodBar_Full", {x0 + fill_off, y, (w - fill_off) - s * left, h}, tint,
                  {left / 512.0f, 0.0f, (435.0f - left) / 512.0f, 1.0f});
        if (font && !bosses_[i].name.empty()) {
            const float tw = ui_.text_width(*font, bosses_[i].name);
            ui_.text(*font, std::round(x0 + (w - tw) * 0.5f), std::round(y + h - 2.0f * s), bosses_[i].name,
                     render::UiColor{1, 1, 1, alpha});
        }
    }
}

// The frenzy bar (client.dll's CFrenzyBar): each FrenzyBar message
// (SetFrenzy, 0x10050ba0) with 1 to 10 fills it to the count x 100 / 11
// percent (whole numbers: 90 at 10, 9 at 1) and shows it until 3 s after;
// 0, 11 or more, or the player dead, empties and hides it.
void Hud::set_frenzy_count(int count, double now) {
    if (count == frenzy_count_) {
        return;
    }
    frenzy_count_ = count;
    if (count >= 1 && count <= 10) {
        frenzy_fill_ = count * 100 / 11;
        frenzy_bar_until_ = now + 3.0;
    } else {
        frenzy_fill_ = 0;
        frenzy_bar_until_ = -1;
    }
}

// Drawn (its Paint, 0x10050ce0) half the screen wide and 64 of 768 tall,
// centred, its top 564 of 768 down: hud/FrenzyBar_Empty whole, and over it
// the right-hand part of hud/FrenzyBar_Full that is its fill, so the fill
// keeps to the right end and shrinks toward it as the frenzy runs out.
// (OpenBL's: shown at once; the original steps its alpha 5 a paint.)
void Hud::draw_frenzy_bar(double now) {
    const InPart part(ui_, looks_, "frenzy");
    if (frenzy_fill_ <= 0 || now >= frenzy_bar_until_) {
        return;
    }
    const float sw = ui_.width(), sh = ui_.height();
    const float w = std::floor(sw * 0.5f), h = std::floor(sh * 64.0f / 768.0f);
    const float x = std::floor((sw - w) * 0.5f), y = std::floor(sh * 564.0f / 768.0f);
    ui_.image("hud/FrenzyBar_Empty", {x, y, w, h}, {1, 1, 1, 1});
    const float filled = 512.0f * static_cast<float>(frenzy_fill_) / 100.0f;
    const float from = (512.0f - filled) / 512.0f;
    ui_.image("hud/FrenzyBar_Full", {x + w * from, y, w * (1.0f - from), h}, {1, 1, 1, 1}, {from, 0.0f, 1.0f - from, 1.0f});
}

// The feeding bar (client.dll's CFeedBar): the server sends the user
// message FeedBar (one byte) with the feed's victim's BloodPool, never
// below 0, whenever it changes while the player holds someone
// (0x10175bd4); nothing once the feed is over. Each one (SetFeed,
// 0x100503d0) fills the bar to the blood x 100 / its full blood
// (m_iClientFeedMaxBloodPool; 15 without one) and shows it until 3 s
// after; 0 empties and hides it. The original also hides it at 15 and
// more, whatever the victim's full blood (cmp edi, 0xf at 0x10050463): a
// victim of more never showed a bar (docs/ORIGINAL_ISSUES.md). OpenBL shows
// it for any blood, at most full.
void Hud::set_feed(const std::optional<FeedReading>& feed, double now) {
    feed_interval_ = feed ? feed->interval : 0.0f;
    if (!feed) {
        feed_sent_ = -1; // (The next feed's first reading is sent whatever it is.)
        feed_bitten_ = false;
        return;
    }
    if (feed->bitten && !feed_bitten_) {
        feed_sent_ = -1; // Sent anew at the bite (FeedBegin).
    }
    feed_bitten_ = feed->bitten;
    const int blood = std::max(feed->blood, 0);
    if (blood == feed_sent_) {
        return;
    }
    feed_sent_ = blood;
    feed_full_ = feed->full > 0 ? feed->full : 15;
    feed_at_ = now;
    if (blood > 0) {
        feed_fill_ = std::min(blood * 100 / feed_full_, 100);
        feed_until_ = now + 3.0;
    } else {
        feed_fill_ = 0;
        feed_until_ = -1;
    }
}

// Drawn (its Paint, 0x10050610) as the boss bars are: hud/BloodBar_Empty,
// 512 by 64 of 768, centred, its top 47 of 768 down; over it the part of
// hud/BloodBar_Full that is its fill, the texture's columns from 75 + 360 -
// 3.6 x the percent to 435, drawn from 77 units into the frame. While the
// feed runs, the fill drains a point's worth over the time to the next pulse
// (m_flClientFeedTime), so it goes down smoothly. With the frenzy bar filled
// it is drawn its own height higher. It fades in as it comes on and out
// once its 3 s are up (the original's alpha, 5 a paint either way, +0x1a0).
// OpenBL's: in 1024x768 units by the screen's height across too, as the
// boss bars and the footage's bar are: the original's layout (0x10050270)
// scales across by the width over 1024, which stretches it a third wider
// at 16:9. The fades take half a second whatever the frame rate. The
// original also drops it a bar's height under a HUD flag (0x100000), not
// read.
void Hud::draw_feed_bar(double now) {
    const InPart part(ui_, looks_, "feeding");
    const double dt = feed_clock_ < 0 ? 0.0 : std::clamp(now - feed_clock_, 0.0, 0.25);
    feed_clock_ = now;
    const bool shown = feed_fill_ > 0 && now < feed_until_;
    if (feed_fill_ <= 0) {
        feed_alpha_ = 0; // Emptied: gone at once (SetFeed's 0).
        return;
    }
    feed_alpha_ = std::clamp(feed_alpha_ + static_cast<float>(dt / 0.5) * (shown ? 1.0f : -1.0f), 0.0f, 1.0f);
    if (feed_alpha_ <= 0) {
        return;
    }
    int fill = feed_fill_;
    if (feed_interval_ > 0) {
        const double t = std::min((now - feed_at_) / feed_interval_, 1.0);
        fill -= static_cast<int>(std::lround(t * (100.0 / feed_full_)));
    }
    fill = std::clamp(fill, 0, 100);
    const float s = ui_.height() / 768.0f;
    const float w = std::floor(512.0f * s), h = std::floor(64.0f * s);
    const float x0 = std::floor((ui_.width() - w) * 0.5f);
    float y = std::floor(47.0f * s);
    if (frenzy_fill_ > 0) {
        y -= h;
    }
    const float fill_off = std::floor(77.0f * s);
    const render::UiColor tint{1, 1, 1, feed_alpha_};
    ui_.image("hud/BloodBar_Empty", {x0, y, w, h}, tint);
    const float left = static_cast<float>(75 + 360 - fill * 360 / 100);
    ui_.image("hud/BloodBar_Full", {x0 + fill_off, y, (w - fill_off) - s * left, h}, tint,
              {left / 512.0f, 0.0f, (435.0f - left) / 512.0f, 1.0f});
}

void Hud::draw(const sim::World* world, sim::EntityId use_target, double now, bool crosshair) {
    // Another map or game (the console's map leaves one in the midst of
    // anything): the bars of what went on in the last are gone at once, and
    // what this one said before is not news.
    if (world && (world != world_ || (bar_lock_ && !world->progress_bar()))) {
        world_ = world;
        bar_lock_ = world->progress_bar();
        bar_shown_ = bar_in_ = bar_out_ = false;
        bar_alpha_ = 0;
        bar_flags_ = 0;
        if (feed_sent_ < 0) {
            feed_fill_ = 0;
        }
        if (frenzy_count_ == 0) {
            frenzy_fill_ = 0;
        }
    }
    draw_frenzy_bar(now);
    draw_feed_bar(now);
    if (world) {
        draw_bars(*world, now);
        draw_use_icon(*world, use_target, now);
        draw_progress_bar(*world, now);
        draw_timers(*world, now);
        draw_sneak(*world, now);
        draw_visage_radar(now);
        if (crosshair) {
            draw_crosshair(*world, use_target, now);
        }
        draw_readied_gun(*world);
        draw_item_menu(*world);
    }
    draw_boss_bars(now);
}

std::vector<render::UiRect> Hud::taken(double now) const {
    std::vector<render::UiRect> out;
    const float w = ui_.width(), s = ui_.height() / 768.0f;
    // As a mod has the part, if one has changed it.
    const auto add = [&](std::string_view part, render::UiRect r) {
        if (const auto it = looks_.find(part); it != looks_.end()) {
            const game::HudLook& l = it->second;
            if (l.hidden) {
                return;
            }
            r = {r.x * l.scale + l.dx, r.y * l.scale + l.dy, r.w * l.scale, r.h * l.scale};
        }
        out.push_back(r);
    };
    const auto middle = [&](std::string_view part, float across, float top, float tall) {
        add(part, {(w - across * s) / 2, top * s, across * s, tall * s});
    };
    // The message lines: room for two whether or not there are any, so that
    // what is under them does not move with each.
    add("messages", {0, 0, 420 * s, (8 + 20.3f * static_cast<float>(std::max<std::size_t>(lines_.size() + 1, 3))) * s});
    if (!notices_.empty() && notices_.front().shown >= 0) {
        const render::UiFont* font = ui_.font("PercolatorMedium");
        middle("notice", (font ? ui_.text_width(*font, notices_.front().text) / s : 300) + 100, 16, 44);
    }
    if (std::any_of(timer_alpha_.begin(), timer_alpha_.end(), [](const auto& t) { return t.second > 0; })) {
        middle("timer", 260, 36, 40);
    }
    if (!bosses_.empty()) {
        middle("boss", 512, 47, 64 * static_cast<float>(std::min<std::size_t>(bosses_.size(), 2)));
    } else if (feed_alpha_ > 0) {
        middle("feeding", 512, 47, 64);
    }
    if (visage_radar.frame() > 0) {
        add("visage", {w - 138 * s, 20 * s, 128 * s, 128 * s});
    }
    // The use icon comes and goes with every glance: its place is always its own.
    middle("use", 120, 630, 138);
    if (bar_alpha_ > 0) {
        middle("progress", 270, 630, 44);
    }
    if (frenzy_fill_ > 0 && now < frenzy_bar_until_) {
        add("frenzy", {w / 4, 564 * s, w / 2, 64 * s});
    }
    // The sneaking gauge is beside the health bar, whose side is left free
    // anyway; with that gone from there it counts by itself.
    const auto bar = looks_.find("health");
    if (sneak_alpha_ > 0 && bar != looks_.end() && (bar->second.hidden || bar->second.moved)) {
        const auto own = looks_.find("sneak");
        render::UiRect r{30 * s, 110 * s, 66 * s, 512 * s};
        for (const auto* l : {own == looks_.end() ? nullptr : &own->second, own != looks_.end() && own->second.alone ? nullptr : &bar->second}) {
            if (l) {
                r = {r.x * l->scale + l->dx, r.y * l->scale + l->dy, r.w * l->scale, r.h * l->scale};
            }
        }
        if (own == looks_.end() || !own->second.hidden) {
            out.push_back(r);
        }
    }
    return out;
}

void Hud::draw_notices(double now) {
    draw_notice(now);
}

void Hud::draw_lines(const sim::World* world, double now) {
    draw_messages(world, now);
}

} // namespace openbl::ui
