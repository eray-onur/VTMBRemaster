#include "openbl/game/potence_feel.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace openbl::game {
namespace {

float level(int potence) {
    return kPotenceFeel ? static_cast<float>(std::clamp(potence, 0, 5)) : 0.0f;
}

} // namespace

KillingLaunch killing_launch(float raw_attack, bool flying, int potence) {
    const float l = level(potence), t = raw_attack * 0.1f;
    KillingLaunch pushed{120.0f + 60.0f * l, 40.0f + 30.0f * l};
    if (flying) {
        pushed = {std::max(pushed.out, 220.0f + 180.0f * t + 20.0f * l), std::max(pushed.up, 200.0f + 110.0f * t + 10.0f * l)};
    }
    return pushed;
}

float potence_heaviness(float heavy, int potence) {
    return heavy + 0.2f * level(potence);
}

float potence_pitch(int potence) {
    return 1.0f - 0.05f * level(potence);
}

WallMark wall_mark(char material, std::string_view surface) {
    // Kinds of "default", whose letter is concrete's, that are no such thing.
    static constexpr std::array<std::string_view, 15> kSoft{"carpet", "cardboard", "paper",  "papercup", "plastic",
                                                            "rubber", "sand",      "mud",    "gravel",   "grass",
                                                            "snow",   "ice",       "quiet",  "popcan",   "default_silent"};
    if (std::any_of(kSoft.begin(), kSoft.end(), [&](std::string_view soft) { return formats::iequals(soft, surface); })) {
        return WallMark::None;
    }
    switch (material) {
    case 'C': // Concrete, brick, plaster, rock.
    case 'O': // Stone.
    case 'T': // Tile.
        return WallMark::Stone;
    case 'W':
        return WallMark::Wood;
    case 'M':
    case 'V': // A vent's sheet metal.
        return WallMark::Metal;
    default:
        return WallMark::None;
    }
}

float wall_mark_size(int potence, bool blade) {
    const float l = level(potence);
    return l <= 0.0f ? 0.0f : (9.0f + 3.0f * l) * (blade ? 0.6f : 1.0f);
}

float wall_crack_scale(int potence) {
    const float l = level(potence);
    return l <= 0.0f ? 0.0f : 0.175f + 0.075f * l;
}

std::string wall_mark_decal(WallMark mark, int variant) {
    const std::string n = std::to_string(std::clamp(variant, 1, kWallMarkVariants));
    switch (mark) {
    case WallMark::Stone:
        return "decals/hits/concrete/impact" + n;
    case WallMark::Wood:
        return "decals/hits/wood/shot" + n;
    case WallMark::Metal:
        return "decals/hits/metal/shot" + n;
    case WallMark::None:
        break;
    }
    return {};
}

int wall_dust(int potence) {
    const int l = static_cast<int>(level(potence));
    return l < 3 ? 0 : 1;
}

void HandMark::start(const formats::Vec3& at, const formats::Vec3& normal) {
    waiting_ = true;
    at_ = at;
    normal_ = normal;
    nearest_ = 1e9f;
    left_ = 0.4f;
}

std::optional<formats::Vec3> HandMark::update(float seconds, std::span<const formats::Vec3> hands) {
    // (The hand's bone is at the wrist: the knuckles are some 4 units on.)
    constexpr float kTouches = 5.0f, kNearly = 9.0f, kAway = 1.0f;
    if (!waiting_) {
        return std::nullopt;
    }
    left_ -= seconds;
    float now = 1e9f;
    for (const formats::Vec3& h : hands) {
        const float d = (h[0] - at_[0]) * normal_[0] + (h[1] - at_[1]) * normal_[1] + (h[2] - at_[2]) * normal_[2];
        now = std::min(now, d);
        if (d < nearest_) {
            nearest_ = d;
            hand_ = h;
        }
    }
    if (nearest_ > kTouches && now < nearest_ + kAway && left_ > 0.0f) {
        return std::nullopt; // Still on its way.
    }
    if (nearest_ > kNearly && left_ > 0.0f) {
        return std::nullopt; // Drawn back first, to strike.
    }
    waiting_ = false;
    if (nearest_ > kNearly) {
        return std::nullopt; // It never came to the wall.
    }
    return formats::Vec3{hand_[0] - normal_[0] * nearest_, hand_[1] - normal_[1] * nearest_, hand_[2] - normal_[2] * nearest_};
}

bool WallMarks::add(const formats::Vec3& at, float size) {
    for (const Mark& m : marks_) {
        const float d = std::hypot(at[0] - m.at[0], at[1] - m.at[1], at[2] - m.at[2]);
        if (d < m.size * 0.3f && size <= m.size * 1.05f) {
            return false;
        }
    }
    if (marks_.size() >= kKept) {
        marks_.erase(marks_.begin());
    }
    marks_.push_back({at, size});
    return true;
}

} // namespace openbl::game
