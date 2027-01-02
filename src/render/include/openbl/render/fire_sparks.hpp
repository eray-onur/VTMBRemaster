#pragma once

// What drifts in a burning forest's air (OpenBL's;
// docs/RENDERING.md#fire-air): flakes of ash that fall and sparks that fly
// up, moved without a device. Drawn by render::FireAir.

#include "openbl/particles/particle_system.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace openbl::render {

constexpr std::size_t kMaxFireSparks = 4096;

// A fire that burns: it lights the air, the smoke and the ash, and what is
// near it is carried up.
struct Blaze {
    particles::Vec3 origin{};
    float size = 0.0f;
    float strength = 1.0f;
};

struct Spark {
    particles::Vec3 origin{};
    float size = 0.0f;     // Half its width, units.
    float seed = 0.0f;     // Its own number, 0 to 1.
    float strength = 0.0f; // 0 to 1.
    bool ash = false;
    float heat = 0.0f;          // A spark's, 1 as it flies up to 0 burnt out.
    float tilt = 0.0f, yaw = 0.0f; // A flake's: how far off level it lies, and to which side.
    particles::Vec3 velocity{};
};

// What a picture of an effect that falls round the player stands for, by
// its least side and by how much of it is filled (0 to 1).
enum class FirePicture {
    Smoke,  // A bank of smoke: 64 units and more, and filled.
    Flakes, // As wide, but a few dots on nothing: a handful of ash.
    Ember,  // Small.
};
FirePicture fire_picture(float width, float height, float filled);

// The flakes and the sparks about the player. Each flake lives in a box
// about the eye and comes in at the other side as it leaves it, so that
// there are as many wherever the player goes; a spark lives a few seconds.
class FireDrift {
public:
    static constexpr std::size_t kNearFlakes = 1500, kFarFlakes = 2100, kSparks = 420;
    static constexpr std::size_t kCount = kNearFlakes + kFarFlakes + kSparks;
    // `inside` tells places where none may be (under a roof); it is asked
    // from several threads at once (core::JobPool).
    void update(const particles::Vec3& eye, float dt, std::span<const Blaze> blazes,
                const std::function<bool(const particles::Vec3&)>& inside);
    void clear();
    // Those to draw now.
    const std::vector<Spark>& sparks() const { return out_; }

private:
    struct Mote {
        particles::Vec3 at{}, velocity{};
        float seed = 0, size = 0;
        float shown = 0;     // Comes and goes, 0 to 1.
        float phase = 0;     // A flake's rocking, radians.
        float age = 0, life = 0; // A spark's.
        bool hidden = false; // Under a roof when last looked.
        std::uint32_t row = 0; // Its own row of numbers, and where it is in it.
    };
    static float number(Mote& m); // 0 to 1, the next of its row.
    static void light_up(Mote& m, const particles::Vec3& eye);

    std::vector<Mote> motes_; // The near flakes, the far ones, the sparks.
    std::vector<Spark> moved_, out_;
    float time_ = 0;
    std::uint32_t step_ = 0;
};

} // namespace openbl::render
