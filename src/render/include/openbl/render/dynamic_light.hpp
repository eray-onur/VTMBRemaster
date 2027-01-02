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
#include <cstdint>
#include <span>
#include <vector>

namespace openbl::render {

struct DynamicLight {
    std::array<float, 3> origin{};
    std::array<float, 3> color{}; // Linear: the colour's bytes / 255, times 2 ^ its exponent.
    float radius = 0;
    // What it lights (the engine's DLIGHT_NO_WORLD_ILLUMINATION, 1, and
    // DLIGHT_NO_MODEL_ILLUMINATION, 2): the world's faces, the models.
    bool world = true;
    bool model = true;
    // A spot, on the models (a light_dynamic's: the engine makes a dlight
    // with an outer cone a spot light of the models, engine.dll 0x200ab8ff):
    // the way it points (unit) and the cosines of its inner and outer
    // cones, angles from that way; at cos_outer -2, none (all round).
    std::array<float, 3> direction{1, 0, 0};
    float cos_inner = -2.0f;
    float cos_outer = -2.0f;
    // OpenBL's (render/flash_shadow.hpp): a flash, which people, furniture
    // and doors stop too; whose gun made it (its character's entity number;
    // -1: nobody's); a number of its own among those alive (DynamicLights
    // gives it); and, once chosen for a frame, 1 + the depth map that holds
    // what stops it (cast_flashes; 0: none).
    bool casts = false;
    std::int32_t shooter = -1;
    std::uint32_t serial = 0;
    int shadow = 0;
    // OpenBL's: a fire that is carried (a torch), and stays: every face and
    // model takes it by the one fall-off (steady_given), where the original
    // has three (docs/RENDERING.md#a-torchs-light).
    bool steady = false;
};

// What a steady light gives at `d2` (the distance squared) of its place,
// before how much a face is turned to it (shaders/color.hlsli's steady_given,
// line for line): by the square of the distance, half of it left at a quarter
// of its radius, nothing at the radius. And however near, less than
// kSteadyMost in its largest channel, the three eased down together, so a
// fire's own colour stays where the original's goes white.
constexpr float kSteadyNear = 20.0f / 256.0f;
constexpr float kSteadyMost = 1.6f;
inline std::array<float, 3> steady_given(const std::array<float, 3>& color, float d2, float radius) {
    const float r2 = radius * radius;
    if (r2 <= 0.0f || d2 >= r2) {
        return {};
    }
    const float x = d2 / r2;
    const float end = 1.0f - x * x;
    const float share = kSteadyNear * r2 / (d2 + kSteadyNear * r2) * end * end;
    const float most = std::max({color[0], color[1], color[2]}) * share;
    const float k = share / (1.0f + most / kSteadyMost);
    return {color[0] * k, color[1] * k, color[2] * k};
}

// The most a frame lights with (the nearest to the eye first).
constexpr std::size_t kMaxDynamicLights = 4;
// Shader data per light: 4 float4 (position and radius; colour and what it
// does not light, 1 the world and 2 the models, and 4 for a steady one; the
// spot's direction; the
// cosines of its inner and outer cones).
constexpr std::size_t kDynamicLightFloats = 16;
// OpenBL's two more of those floats, for the world's and the props' shaders
// (the renderers set them; render/light_walls.hpp, shaders/world.hlsl's
// smooth_world_light): the row a light's table of walls starts at (0: none),
// and where its rim starts as a share of its radius (0: the light is worked
// out at the luxels, as the original's).
constexpr std::size_t kDynamicLightWallsFloat = 11;
constexpr std::size_t kDynamicLightRimFloat = 14;
// And DynamicLight::shadow (shaders/flash_shadow.hlsli), for all three.
constexpr std::size_t kDynamicLightShadowFloat = 15;
constexpr float kDynamicLightRim = 0.75f;
// The keys the original's client makes its lights with: te->DynamicLight's
// one key (client.dll 0x10036163), so each takes the last one's place; a
// muzzle flash's, its shooter's entity number plus this (0x10093421).
constexpr int kTempEntityLightKey = 0x10000000;
constexpr int kMuzzleFlashLightKey = 0x40000000;
// OpenBL's own: a burning projectile's (the flaming crossbow's bolt), its
// number's low bits plus this.
constexpr int kProjectileLightKey = 0x20000000;
// A light_dynamic's two (client.dll 0x100ae0ba: its entity index; its
// spot's, minus that, 0x100ae232): OpenBL's, its entity id times two plus
// this, and one more for the spot.
constexpr int kLightDynamicKey = 0x08000000;
// OpenBL's: the light in a held torch (the cvar torchlight_enable), its
// holder's number plus this; the player's (vamplight_enabled).
constexpr int kTorchLightKey = 0x04000000;
constexpr int kVampireLightKey = 0x03000000;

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
            r[8 + k] = rotation[k][0] * l.direction[0] + rotation[k][1] * l.direction[1] +
                       rotation[k][2] * l.direction[2];
        }
        r[3] = l.radius;
        r[7] = static_cast<float>((l.world ? 0 : 1) + (l.model ? 0 : 2) + (l.steady ? 4 : 0));
        r[12] = l.cos_inner;
        r[13] = l.cos_outer;
        r[kDynamicLightShadowFloat] = static_cast<float>(l.shadow);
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
    // The light is given back, to be told whose it is and whether it casts
    // (until the next is added).
    DynamicLight& add(const std::array<float, 3>& origin, int r, int g, int b, int exponent, float radius,
                      float seconds, float decay, float now, int key = 0) {
        if (key != 0) {
            std::erase_if(lights_, [&](const Made& m) { return m.key == key; });
        }
        const float scale = std::ldexp(1.0f / 255.0f, exponent);
        DynamicLight light;
        light.origin = origin;
        light.color = {r * scale, g * scale, b * scale};
        light.radius = radius;
        light.serial = ++made_;
        lights_.push_back({light, now, now + seconds, decay, key});
        return lights_.back().light;
    }
    // A light made whole (a light_dynamic's, remade each frame while it is
    // on): it lasts `seconds`, taking the place of the one with its key.
    void add(const DynamicLight& light, float seconds, float now, int key) {
        std::erase_if(lights_, [&](const Made& m) { return m.key == key; });
        lights_.push_back({light, now, now + seconds, 0.0f, key});
        lights_.back().light.serial = ++made_;
    }
    // Which lights a list is for: all, those that light the world's faces,
    // those that light the models. *OpenBL's:* the shaders take four, so the
    // world and the models each take the four nearest of their own (an
    // elevator's lamps, lighting the models where they hang, would
    // otherwise leave out their pools on the floor).
    enum class Lit { Any, World, Models };
    // Those alive at `now`, nearest `eye` first, their radii decayed.
    std::vector<DynamicLight> at(float now, const std::array<float, 3>& eye, Lit lit = Lit::Any) {
        std::erase_if(lights_, [&](const Made& m) { return now >= m.dies || m.light.radius - m.decay * (now - m.made) <= 0; });
        std::vector<DynamicLight> out;
        for (const Made& m : lights_) {
            if ((lit == Lit::World && !m.light.world) || (lit == Lit::Models && !m.light.model)) {
                continue;
            }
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
    std::uint32_t made_ = 0;
};

// OpenBL's: the flashes that have a depth map this frame, of the lights the
// world and the models are lit with (DynamicLights::at): the `most` nearest
// `eye` that cast, each once, told in both lists which map is its own.
inline std::vector<DynamicLight> cast_flashes(std::span<DynamicLight> world, std::span<DynamicLight> models,
                                              std::size_t most, const std::array<float, 3>& eye) {
    std::vector<DynamicLight> out;
    for (const std::span<DynamicLight>& list : {world, models}) {
        for (const DynamicLight& l : list) {
            if (l.casts && l.radius > 0.0f &&
                std::none_of(out.begin(), out.end(), [&](const DynamicLight& o) { return o.serial == l.serial; })) {
                out.push_back(l);
            }
        }
    }
    const auto d2 = [&](const DynamicLight& l) {
        const float x = l.origin[0] - eye[0], y = l.origin[1] - eye[1], z = l.origin[2] - eye[2];
        return x * x + y * y + z * z;
    };
    std::stable_sort(out.begin(), out.end(), [&](const DynamicLight& a, const DynamicLight& b) { return d2(a) < d2(b); });
    if (out.size() > most) {
        out.resize(most);
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i].shadow = static_cast<int>(i) + 1;
        for (const std::span<DynamicLight>& list : {world, models}) {
            for (DynamicLight& l : list) {
                if (l.serial == out[i].serial) {
                    l.shadow = out[i].shadow;
                }
            }
        }
    }
    return out;
}

} // namespace openbl::render
