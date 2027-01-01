#pragma once

// What the pictures of a burning forest's air stand for (OpenBL's;
// docs/RENDERING.md#fire-air): told, and the embers and flakes of ash made,
// without a device. Drawn by render::FireAir.

#include "openbl/particles/particle_system.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace openbl::render {

constexpr std::size_t kMaxFireSparks = 4096;

struct Spark {
    particles::Vec3 origin{};
    float size = 0.0f;     // Half its width, units.
    float seed = 0.0f;     // Its own number, 0 to 1.
    float strength = 0.0f; // 0 to 1, as the particle it came from.
    bool ash = false;
};

// What a picture of an effect that falls round the player stands for,
// by its least side and by how much of it is filled (0 to 1).
enum class FirePicture {
    Smoke,  // A bank of smoke: 64 units and more, and filled.
    Flakes, // As wide, but a few dots on nothing: a handful of ash.
    Ember,  // Small.
};
FirePicture fire_picture(float width, float height, float filled);
// The embers or flakes one particle stands for, about its place; `inside`
// tells places where none may be.
void scatter_sparks(const particles::ParticleQuad& q, FirePicture picture,
                    const std::function<bool(const particles::Vec3&)>& inside, std::vector<Spark>& out);

} // namespace openbl::render
