#pragma once

// *OpenBL's look:* Fortitude's steady sheen (docs/scripting/disciplines.md#fortitudes-sheen).

#include <cmath>

namespace openbl::game {

// How strongly materials/highlights/Fortitude_character lies over a body at
// `time`: between 0.1 and 0.3 and back in two seconds, the Sine its file has
// commented out ("sinemin" 0.1, "sinemax" 0.3, and "sineperiod" first 2, then
// 1: of two alike KeyValues takes the first).
inline float fortitude_sheen_alpha(float time) {
    return 0.2f + 0.1f * std::sin(std::fmod(time, 2.0f) * 3.14159265f);
}

} // namespace openbl::game
