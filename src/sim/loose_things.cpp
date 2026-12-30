#include "openbl/sim/loose_things.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace openbl::sim {

namespace {

bool names(std::string_view surface, std::string_view what) {
    std::string s(surface);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s.find(what) != std::string::npos;
}

} // namespace

float hurled_damage(float mass, float speed, bool shoved) {
    if (mass <= 0.0f || speed < (shoved ? kShovedLeast : kThrownLeast)) {
        return 0.0f;
    }
    return std::min(std::sqrt(mass * speed) / 5.0f, 40.0f) * (shoved ? 0.5f : 1.0f);
}

HurledReaction hurled_reaction(float damage, bool shoved) {
    if (damage < 8.0f) {
        return HurledReaction::Flinch;
    }
    return damage < 20.0f || shoved ? HurledReaction::Stagger : HurledReaction::Fall;
}

int hurled_dodge(float speed) { return 1 + static_cast<int>(std::max(speed, 0.0f) / 360.0f); }

float blow_shove_speed(float mass, int strength) {
    return (200.0f + 40.0f * static_cast<float>(std::clamp(strength, 1, 10) - 1)) *
           std::min(1.0f, 45.0f / std::max(mass, 1.0f));
}

int landing_loudness(float speed) { return speed >= 300.0f ? 2 : speed >= 200.0f ? 1 : 0; }

bool shield_sized(const formats::Vec3& lo, const formats::Vec3& hi) {
    return std::max(hi[0] - lo[0], hi[1] - lo[1]) >= kShieldWide && hi[2] - lo[2] >= kShieldTall;
}

float shield_toughness(float mass, std::string_view surface) {
    const float each = names(surface, "cardboard") ? 1.0f
                       : names(surface, "metal") || names(surface, "steel") || names(surface, "iron") ? 6.0f
                                                                                                       : 3.0f;
    return std::clamp(mass * each, 10.0f, 150.0f);
}

bool shield_half(std::string_view surface) { return names(surface, "cardboard"); }

} // namespace openbl::sim
