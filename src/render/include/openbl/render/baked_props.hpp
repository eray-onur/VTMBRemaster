#pragma once

// OpenBL's lamp shadows (render/lamp_shadows.hpp; docs/RENDERING.md#lamp-shadows):
// whether a map's lightmaps already hold the shadow a static prop casts from
// a lamp. Some do and some do not, from map to map and from prop to prop; a
// second shadow over the first would show only where the two differ, as a
// dark fringe round it. Read from the light itself: rays from the lamp
// through the prop on to the surface behind it, and whether the lamp's
// light is there.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace openbl::render {

// What of a spot's light the lightmaps have `along` (a cosine) from its axis:
// whole inside the inner cone and falling to the outer, times that cosine
// (docs/RENDERING.md#lamp-shadows; the world's shader has the same).
float spot_share(float along, float inner, float outer);

// How much of a lamp's light `full` can be in the light `baked`: the least
// share over the colours the lamp has a fair part of (a quarter of its
// strongest). Light only adds up, so a place an orange lamp reaches has at
// least its red, and by brightness alone a white lamp beside it would pass
// for it. As the world's shader has it (lamp_blocked).
float reached_share(const std::array<float, 3>& baked, const std::array<float, 3>& full);

// The lightmap's light where the lamp's ray towards `through` ends, over
// what the lamp brings there with nothing in its way (reached_share): under
// a half, the lamp's light is not in it (as
// the world's shader has it, lamp_blocked's `reached`). Nothing if a wall
// stands before `through`, nothing takes the light behind it within
// `reach`, or the lamp is too faint there to tell.
std::optional<float> baked_share(const formats::BspFile& bsp, const formats::BspWorldLight& lamp,
                                 const formats::Vec3& through, float reach);

struct PropShade {
    std::uint32_t dark = 0; // Rays through the prop that end without the lamp's light.
    std::uint32_t seen = 0; // Those that could be judged.
    // Whether the lightmap has the prop's shadow. `no_shadow`: the prop's
    // flag (formats::kStaticPropNoShadow) told the map's compiler to bake
    // none, so nearly all of the light behind it must be missing, by
    // something else in the lamp's way; of the rest half is enough, as a
    // baked shadow's soft edge and other lamps light a part of it.
    bool baked(bool no_shadow) const {
        return seen >= 4 && (no_shadow ? dark * 4 >= seen * 3 : dark * 2 >= seen);
    }
};

// `positions` and `indices`: the prop's triangles in its own space;
// `transform`: column-major, to the world.
PropShade prop_shade(const formats::BspFile& bsp, const formats::BspWorldLight& lamp, float reach,
                     std::span<const formats::Vec3> positions, std::span<const std::uint32_t> indices,
                     const std::array<float, 16>& transform);

} // namespace openbl::render
