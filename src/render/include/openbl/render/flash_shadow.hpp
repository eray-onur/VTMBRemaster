#pragma once

// OpenBL's: what a flash's light is stopped by besides the walls (a gun's
// muzzle flash, a Potence hit's; docs/RENDERING.md#shadows-from-a-flash):
// people, furniture, doors. For the few frames it lasts, what stands round
// it is drawn as it sees it, to all sides: six views a quarter turn wide
// (render/six_views.hpp), in the row a lamp's depth map has below the lamp's
// own (render/lamp_shadows.hpp).

#include "openbl/render/six_views.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace openbl::render {

constexpr std::size_t kFlashMaps = 2;          // Lights that cast so at once, each in a lamp's map of its own.
constexpr std::uint32_t kFlashFace = 256;      // A view's side, in texels.
constexpr std::uint32_t kFlashTop = 1536;      // The row of texels they begin at, side by side (LampShadows::kOwnHeight).
// Nothing nearer the light than `near` casts: its gun, the hand on it.
constexpr SixViews kFlashViews{kFlashFace, 4.0f, 3.0f, 1024.0f};

inline std::array<float, 16> flash_view(std::size_t face, const formats::Vec3& origin) {
    return six_view(kFlashViews, face, origin);
}
inline bool flash_sees(std::size_t face, const formats::Vec3& origin, const formats::Vec3& mins,
                       const formats::Vec3& maxs) {
    return six_sees(kFlashViews, face, origin, mins, maxs);
}
// Where `face`'s picture lies in the target: its first texel.
inline std::array<std::uint32_t, 2> flash_corner(std::size_t face) {
    return {static_cast<std::uint32_t>(face) * kFlashFace, kFlashTop};
}

} // namespace openbl::render
