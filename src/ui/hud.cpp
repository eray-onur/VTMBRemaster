#include "openbl/ui/hud.hpp"

#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

// How long a message line stays, and how long it takes to fade at the end.
constexpr double kMessageSeconds = 6.0;
constexpr double kMessageFade = 1.0;
constexpr std::size_t kMaxLines = 6;

// The bar art (128x1024 frames, 64x512 fills), in its texture's pixels, as
// measured from its alpha. Health on the left, blood on the right.
struct BarArt {
    const char* frame;
    const char* fill;
    const char* emblem;
    float tube_left, tube_right;  // The inside of the tube, between its walls.
    float tube_top, tube_bottom;
    float ring_x, ring_y;         // The bottom ring the emblem sits in.
};
constexpr BarArt kHealth{"hud/new_ui/healthbarframe", "hud/new_ui/healthbarfill", "hud/new_ui/healthbariconbg",
                         19, 35, 330, 715, 57, 770};
constexpr BarArt kBlood{"hud/new_ui/bloodbarframe", "hud/new_ui/bloodbarfill", "hud/new_ui/bloodbariconbg",
                        90, 106, 305, 690, 64, 765};
// The fills' opaque strip in their 64x512 textures.
constexpr float kFillU0 = 21.0f / 64, kFillU1 = 42.0f / 64, kFillV0 = 50.0f / 512, kFillV1 = 470.0f / 512;
constexpr float kFrameWidth = 128, kFrameHeight = 1024, kFrameArtBottom = 830;
// The emblem circle's diameter in its 128x128 texture, and the ring's inside.
constexpr float kEmblemCircle = 95, kRingInside = 92;

// Placement in the original at 720 lines: the frames drawn at 0.92 of their
// texture size, the art's bottom 11 lines above the screen's, the tubes'
// middles 28 lines in from the screen's sides.
constexpr float kFrameScale = 0.92f / 720.0f;
constexpr float kBottomMargin = 11.0f / 720.0f;
constexpr float kTubeInset = 28.0f / 720.0f;

// gradient: the fill art is a colour scale (health: teal when full, red when
// nearly gone); the bar takes the colour at its level. Otherwise the art is
// shown as it is, its bottom part (blood).
void draw_bar(render::UiRenderer& ui, const BarArt& art, bool right, float fraction, bool gradient) {
    const float h = ui.height();
    const float k = h * kFrameScale;
    const float tube_middle = (art.tube_left + art.tube_right) * 0.5f;
    const float x0 = right ? ui.width() - h * kTubeInset - tube_middle * k : h * kTubeInset - tube_middle * k;
    const float y0 = h - h * kBottomMargin - kFrameArtBottom * k;
    auto at = [&](float tx, float ty) { return std::pair{x0 + tx * k, y0 + ty * k}; };

    // The emblem first, in the ring the frame then draws over.
    const float emblem = 128.0f * k * kRingInside / kEmblemCircle;
    const auto [rx, ry] = at(art.ring_x, art.ring_y);
    ui.image(art.emblem, {rx - emblem * 0.5f, ry - emblem * 0.5f, emblem, emblem});

    // The tube: black, then the fill from the bottom up to the fraction.
    const auto [tx0, ty0] = at(art.tube_left, art.tube_top);
    const auto [tx1, ty1] = at(art.tube_right, art.tube_bottom);
    ui.fill({tx0, ty0, tx1 - tx0, ty1 - ty0}, {0, 0, 0, 0.85f});
    fraction = std::clamp(fraction, 0.0f, 1.0f);
    if (fraction > 0) {
        const float top = ty1 - (ty1 - ty0) * fraction;
        const float v0 = kFillV1 - (kFillV1 - kFillV0) * fraction;
        const render::UiRect uv = gradient ? render::UiRect{kFillU0, v0, kFillU1 - kFillU0, 0.0f}
                                           : render::UiRect{kFillU0, v0, kFillU1 - kFillU0, kFillV1 - v0};
        ui.image(art.fill, {tx0, top, tx1 - tx0, ty1 - top}, {}, uv);
    }
    ui.image(art.frame, {x0, y0, kFrameWidth * k, kFrameHeight * k});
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

void Hud::draw_bars(const sim::World& world) {
    const sim::Player* player = world.player();
    const sim::Character* c = player ? player->character() : nullptr;
    if (!c) {
        return;
    }
    // Health is full until the player can be hurt (combat comes later).
    draw_bar(ui_, kHealth, false, 1.0f, true);
    const int blood_max = std::max(1, c->current("BloodPool_Max"));
    draw_bar(ui_, kBlood, true, static_cast<float>(c->current("BloodPool")) / static_cast<float>(blood_max), false);
}

void Hud::draw_crosshair(const sim::World& world, sim::EntityId use_target) {
    const sim::Entity* target = world.entity(use_target);
    const bool usable = target && !target->removed() && target->can_use();
    const char* cursor = usable ? "hud/crosshairs/crosshair_interactive" : "hud/crosshairs/unarmed";
    const auto size = ui_.image_size(cursor);
    if (!size) {
        return;
    }
    // At its own size on a 720-line screen, scaled with the height.
    const float s = ui_.height() / 720.0f;
    const float w = std::round(size->first * s), h = std::round(size->second * s);
    ui_.image(cursor, {std::round((ui_.width() - w) * 0.5f), std::round((ui_.height() - h) * 0.5f), w, h});
}

void Hud::draw_messages(double now) {
    while (!lines_.empty() && now - lines_.front().shown > kMessageSeconds) {
        lines_.pop_front();
    }
    const render::UiFont* font = ui_.font("HudFont");
    if (!font) {
        return;
    }
    const float s = ui_.height() / 720.0f;
    float y = std::round(14.0f * s) + font->ascent();
    for (const Line& line : lines_) {
        const double left = kMessageSeconds - (now - line.shown);
        const float alpha = static_cast<float>(std::clamp(left / kMessageFade, 0.0, 1.0));
        ui_.text(*font, std::round(16.0f * s) + 1, y + 1, line.text, {0, 0, 0, alpha * 0.8f}); // Shadow.
        ui_.text(*font, std::round(16.0f * s), y, line.text, {1, 1, 1, alpha});
        y += font->line_height();
    }
}

void Hud::draw(const sim::World* world, sim::EntityId use_target, double now) {
    if (world) {
        draw_bars(*world);
        draw_crosshair(*world, use_target);
    }
    draw_messages(now);
}

} // namespace openbl::ui
