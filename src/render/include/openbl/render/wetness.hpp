#pragma once

// OpenBL's wet characters (docs/RENDERING.md#wet-characters): how wet a
// character's skin and clothes are, 0 (dry) to 1 (soaked). Rain falling on
// them wets skin in kSkinWetting seconds and soaks cloth (hair with it) in
// kClothWetting, at full rain (lighter rain takes longer); out of it, skin
// dries in kSkinDrying and cloth, holding its water, in kClothDrying.

#include <algorithm>

namespace openbl::render {

struct Wetness {
    static constexpr float kSkinWetting = 8.0f;
    static constexpr float kClothWetting = 40.0f;
    static constexpr float kSkinDrying = 60.0f;
    static constexpr float kClothDrying = 300.0f;

    float skin = 0.0f;
    float cloth = 0.0f;

    // `dt` seconds on, with `rain` (0..1) falling on them; 0: dry, or under cover.
    void step(float dt, float rain) {
        if (dt <= 0.0f) {
            return;
        }
        rain = std::clamp(rain, 0.0f, 1.0f);
        const auto move = [&](float w, float wetting, float drying) {
            return rain > 0.0f ? std::min(1.0f, w + dt * rain / wetting) : std::max(0.0f, w - dt / drying);
        };
        skin = move(skin, kSkinWetting, kSkinDrying);
        cloth = move(cloth, kClothWetting, kClothDrying);
    }
};

} // namespace openbl::render
