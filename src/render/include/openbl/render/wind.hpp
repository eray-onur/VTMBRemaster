#pragma once

// OpenBL's wind (docs/RENDERING.md#wind): what of a map moves in it, and how
// strongly it blows. The movement is the shaders' (shaders/wind.hlsli); the
// props' collision, light and shadows stay as they were.

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>

namespace openbl::render {

// A model's bend, in its own space: at height z it goes (z - pivot) *
// per_height of the way (squared for what grows, so that a trunk's foot
// stays put; as it is for what hangs, per_height negative), times `bend`
// units there in a light wind; its cut-out leaves shake by `flutter` units.
struct WindBend {
    float pivot = 0, per_height = 0, bend = 0, flutter = 0;
    bool moves() const { return bend > 0.0f; }
};

// By the model's path (props and detail props) and its box's bottom and top. The palms are left out:
// their own idle animation sways them already.
inline WindBend wind_bend(std::string_view path, float bottom, float top) {
    std::string p(path);
    std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) {
        return c == '\\' ? '/' : static_cast<char>(std::tolower(c));
    });
    const float height = top - bottom;
    if (height <= 0.5f) {
        return {};
    }
    const auto has = [&](std::string_view s) { return p.find(s) != std::string::npos; };
    const auto grows = [&](float bend, float flutter) {
        return WindBend{bottom, 1.0f / height, bend * height, flutter * height};
    };
    if (has("plants/tree/") || has("plants/oak_tree") || has("plants/pine/")) {
        return grows(0.014f, 0.004f);
    }
    if (has("plants/populus/") || has("plants/plum")) {
        return grows(0.025f, 0.004f);
    }
    if (has("plants/weed") || has("plants/grass/")) {
        return grows(0.08f, 0.0f);
    }
    if (has("hang_lantern") || has("lantern_hang") || has("chinese/lantern") || has("glaze/lantern") ||
        has("chinashop/banner") || has("musbanner")) {
        return {top, -1.0f / height, 0.05f * height, 0.0f};
    }
    return {};
}

// The wind at `time` seconds, 1 long for a light one: a slow drift of
// strength and direction, up to 2.5 times as strong in full rain (0..1).
inline std::array<float, 2> wind_at(float time, float rain) {
    const float x = 45.0f + 30.0f * std::sin(time * 0.13f), y = 25.0f + 20.0f * std::sin(time * 0.07f + 1.0f);
    const float k = (1.0f + 1.5f * std::clamp(rain, 0.0f, 1.0f)) / 55.0f;
    return {x * k, y * k};
}

// How far a rope's middle swings, in units: a fiftieth of its span, 10 at most.
inline float rope_swing(float span) { return std::min(span * 0.02f, 10.0f); }

} // namespace openbl::render
