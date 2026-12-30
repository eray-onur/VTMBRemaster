#pragma once

// OpenBL's Model Lighting (docs/RENDERING.md#model-lighting): a model's
// lighting (render/prop_lighting.hpp) brought from one reading to the next
// over a short time instead of at once. The cubes go a share of the way
// each step. A local light that is no longer one of the reading's two fades
// out while the one in its place fades in, so up to kEasedLights are lit at
// a time; the same light at another brightness (a light style's) is taken as
// it is. Header-only: the tests use it without the renderer.

#include "openbl/render/prop_lighting.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace openbl::render {

constexpr std::size_t kEasedLights = 4;
// The time in which a reading is 95% taken.
constexpr float kLightEaseTime = 0.15f;

// The share of the way a step of `seconds` goes.
inline float light_ease_share(float seconds) {
    // e^-3, 5%, is left after kLightEaseTime.
    return seconds <= 0.0f ? 0.0f : 1.0f - std::exp(-3.0f * seconds / kLightEaseTime);
}

struct EasedLighting {
    struct Light {
        LocalLight light;
        float weight = 0.0f; // Of its colour, 0 to 1.
        bool kept = false;   // One of the reading's two: fading in; else out.
    };
    AmbientCube cube, folded; // ModelLighting's.
    std::array<Light, kEasedLights> lights;
    CubeLampList in_cube; // ModelLighting's, each at what of its light is in `cube` by now.

    // The reading as it is, at once.
    void set(const ModelLighting& lighting) {
        cube = lighting.cube;
        folded = lighting.folded;
        in_cube = lighting.in_cube;
        lights = {};
        for (std::size_t i = 0; i < lighting.lights.size(); ++i) {
            if (lighting.lights[i].type != LocalLight::Type::None) {
                lights[i] = {lighting.lights[i], 1.0f, true};
            }
        }
    }

    // A share (0 to 1) of the way to it.
    void ease(const ModelLighting& lighting, float share) {
        share = std::clamp(share, 0.0f, 1.0f);
        const auto towards = [&](AmbientCube& shown, const AmbientCube& to) {
            for (std::size_t f = 0; f < 6; ++f) {
                for (std::size_t c = 0; c < 3; ++c) {
                    shown.color[f][c] += (to.color[f][c] - shown.color[f][c]) * share;
                }
            }
        };
        towards(cube, lighting.cube);
        towards(folded, lighting.folded);
        ease_lamps(lighting.in_cube, share);
        for (Light& l : lights) {
            l.kept = false;
        }
        for (const LocalLight& want : lighting.lights) {
            if (want.type == LocalLight::Type::None) {
                continue;
            }
            Light* slot = nullptr;
            for (Light& l : lights) {
                if (!l.kept && l.light.type == want.type && l.light.position == want.position &&
                    l.light.direction == want.direction) {
                    slot = &l;
                    break;
                }
            }
            if (!slot) {
                // A new one: in a free place, else in the faintest's of those fading.
                for (Light& l : lights) {
                    if (l.kept) {
                        continue;
                    }
                    if (l.light.type == LocalLight::Type::None) {
                        slot = &l;
                        break;
                    }
                    if (!slot || l.weight < slot->weight) {
                        slot = &l;
                    }
                }
                slot->weight = 0.0f;
            }
            slot->light = want;
            slot->kept = true;
        }
        for (Light& l : lights) {
            l.weight += ((l.kept ? 1.0f : 0.0f) - l.weight) * share;
            if (!l.kept && l.weight < 1.0f / 512.0f) {
                l = {};
            }
        }
    }

private:
    // The cube's lamps go the same share of the way: those of the reading
    // towards its light, the others towards none. A new one takes a free
    // place, else that of the faintest the reading has not.
    void ease_lamps(const CubeLampList& to, float share) {
        std::array<bool, kCubeLamps> kept{};
        const auto light = [](const CubeLamp& l) { return l.arriving[0] + l.arriving[1] + l.arriving[2]; };
        const auto ease_to = [&](CubeLamp& shown, const std::array<float, 3>& arriving) {
            for (std::size_t c = 0; c < 3; ++c) {
                shown.arriving[c] += (arriving[c] - shown.arriving[c]) * share;
            }
        };
        std::array<bool, kCubeLamps> found{};
        for (std::size_t w = 0; w < to.size(); ++w) {
            for (std::size_t i = 0; i < in_cube.size() && to[w].used() && !found[w]; ++i) {
                if (!kept[i] && in_cube[i].used() && in_cube[i].position == to[w].position) {
                    ease_to(in_cube[i], to[w].arriving);
                    kept[i] = found[w] = true;
                }
            }
        }
        for (std::size_t w = 0; w < to.size(); ++w) {
            if (!to[w].used() || found[w]) {
                continue;
            }
            std::size_t at = in_cube.size();
            for (std::size_t i = 0; i < in_cube.size(); ++i) {
                if (!kept[i] && (at == in_cube.size() || light(in_cube[i]) < light(in_cube[at]))) {
                    at = i;
                }
            }
            if (at < in_cube.size()) {
                in_cube[at] = {to[w].position, {}};
                ease_to(in_cube[at], to[w].arriving);
                kept[at] = true;
            }
        }
        for (std::size_t i = 0; i < in_cube.size(); ++i) {
            if (!kept[i] && in_cube[i].used()) {
                ease_to(in_cube[i], {});
                if (light(in_cube[i]) < 1.0f / 1024.0f) {
                    in_cube[i] = {};
                }
            }
        }
    }
};

} // namespace openbl::render
