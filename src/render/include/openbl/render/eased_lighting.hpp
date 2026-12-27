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

    // The reading as it is, at once.
    void set(const ModelLighting& lighting) {
        cube = lighting.cube;
        folded = lighting.folded;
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
};

} // namespace openbl::render
