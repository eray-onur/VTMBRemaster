#pragma once

// Dynamic lights, as Source's (the engine's dlights: te->DynamicLight's,
// a Potence hit's flash; a gun's muzzle flash): a point of light with a
// colour, a radius that shrinks by its decay each second, gone at its end.
// The world adds it to its luxels and props and characters to their light,
// falling off as the original's engine has each (dynamic_world_light,
// dynamic_model_light in shaders/color.hlsli). See
// docs/RENDERING.md#dynamic-lights.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace openbl::render {

struct DynamicLight {
    std::array<float, 3> origin{};
    std::array<float, 3> color{}; // Linear: the colour's bytes / 255, times 2 ^ its exponent.
    float radius = 0;
};

// The most a frame lights with (the nearest to the eye first).
constexpr std::size_t kMaxDynamicLights = 4;
// Shader data per light: 2 float4 (position and radius; colour).
constexpr std::size_t kDynamicLightFloats = 8;
// The keys the original's client makes its lights with: te->DynamicLight's
// one key (client.dll 0x10036163), so each takes the last one's place; a
// muzzle flash's, its shooter's entity number plus this (0x10093421).
constexpr int kTempEntityLightKey = 0x10000000;
constexpr int kMuzzleFlashLightKey = 0x40000000;
// OpenBL's own: a burning projectile's (the flaming crossbow's bolt), its
// number's low bits plus this.
constexpr int kProjectileLightKey = 0x20000000;

// Packs the lights for a shader (unused slots: radius 0), positions made
// relative to `origin` and turned by the rows of `rotation` (world to model
// space; identity and 0 for the world), colours scaled by `scale`.
inline std::array<float, kMaxDynamicLights * kDynamicLightFloats>
pack_dynamic_lights(const std::vector<DynamicLight>* lights, float scale,
                    const std::array<float, 3>& origin = {},
                    const std::array<std::array<float, 3>, 3>& rotation = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}) {
    std::array<float, kMaxDynamicLights * kDynamicLightFloats> out{};
    if (!lights) {
        return out;
    }
    for (std::size_t i = 0; i < std::min(lights->size(), kMaxDynamicLights); ++i) {
        const DynamicLight& l = (*lights)[i];
        const float d[3] = {l.origin[0] - origin[0], l.origin[1] - origin[1], l.origin[2] - origin[2]};
        float* r = out.data() + i * kDynamicLightFloats;
        for (int k = 0; k < 3; ++k) {
            r[k] = rotation[k][0] * d[0] + rotation[k][1] * d[1] + rotation[k][2] * d[2];
            r[4 + k] = l.color[k] * scale;
        }
        r[3] = l.radius;
    }
    return out;
}

// The lights the game has made, each until it dies.
class DynamicLights {
public:
    // te->DynamicLight's arguments: colour bytes and exponent, radius,
    // seconds it lasts, radius lost a second; and the key, as the engine's
    // CL_AllocDlight takes it: a light made with the key of one still there
    // takes its place (0: a light of its own).
    void add(const std::array<float, 3>& origin, int r, int g, int b, int exponent, float radius, float seconds,
             float decay, float now, int key = 0) {
        if (key != 0) {
            std::erase_if(lights_, [&](const Made& m) { return m.key == key; });
        }
        const float scale = std::ldexp(1.0f / 255.0f, exponent);
        lights_.push_back({{origin, {r * scale, g * scale, b * scale}, radius}, now, now + seconds, decay, key});
    }
    // Those alive at `now`, nearest `eye` first, their radii decayed.
    std::vector<DynamicLight> at(float now, const std::array<float, 3>& eye) {
        std::erase_if(lights_, [&](const Made& m) { return now >= m.dies || m.light.radius - m.decay * (now - m.made) <= 0; });
        std::vector<DynamicLight> out;
        for (const Made& m : lights_) {
            DynamicLight l = m.light;
            l.radius -= m.decay * (now - m.made);
            out.push_back(l);
        }
        const auto d2 = [&](const DynamicLight& l) {
            const float x = l.origin[0] - eye[0], y = l.origin[1] - eye[1], z = l.origin[2] - eye[2];
            return x * x + y * y + z * z;
        };
        std::sort(out.begin(), out.end(), [&](const DynamicLight& a, const DynamicLight& b) { return d2(a) < d2(b); });
        if (out.size() > kMaxDynamicLights) {
            out.resize(kMaxDynamicLights);
        }
        return out;
    }
    void clear() { lights_.clear(); }

private:
    struct Made {
        DynamicLight light;
        float made = 0, dies = 0, decay = 0;
        int key = 0;
    };
    std::vector<Made> lights_;
};

} // namespace openbl::render
