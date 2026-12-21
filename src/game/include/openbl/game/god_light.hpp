#pragma once

// Bach's holy light on the player's screen (docs/scripting/bach.md#on-the-players-screen):
// client.dll's CGodLight (a CLightRays, vtable 0x10227c00), the cone of 60
// rays drawn round the eye over the `holylight` sky box while the player is
// blinded, in place of the map (render::GodLightRenderer draws it).

#include <array>
#include <cstdint>
#include <random>
#include <vector>

namespace openbl::game {

struct GodLightRay {
    float angle = 0;       // Degrees round the cone, 0..360.
    float speed = 0;       // Degrees a second.
    float inner = 0;       // Where the ray starts along the cone, of its length from the apex.
    float outer = 0;       // Where it ends.
    std::uint32_t slot = 0; // Its place's number (lit when a multiple of 3): kept by the place when rays pass.
};

class GodLightRays {
public:
    static constexpr std::size_t kRays = 60;
    // CLightRays(60, -20, 20, 0.1, 0.2, 0.9, 1.0) (ctor 0x10049fc0): each
    // ray's angle 0..360, speed -20..20, inner 0.1..0.2, outer 0.9..1.0,
    // drawn in that order (the original from vstdlib's unseeded stream).
    explicit GodLightRays(std::uint32_t seed = 0x60d119u);

    // A drawn frame (CLightRays::Update 0x100492b0): each angle moves by
    // its speed, the rays are sorted by angle (the slots staying with the
    // places), and those past 0 or 360 are wrapped round to the other end
    // (taking their slots), then sorted again.
    void update(float seconds);
    const std::vector<GodLightRay>& rays() const { return rays_; }

    // The cone round `eye` (DrawGodLight 0x1004a0a0, CLightRays::Draw
    // 0x10049500): its apex at eye - (17, 97, -10), its axis (25.5, 145.5,
    // -15), its half-angle 20 degrees. Per ray, in order, three vertices,
    // each 8 floats (position, then colour 0..1 as the frame holds it):
    // clear at `inner`, (100, 100, 80) if lit (else clear) halfway, clear at
    // `outer`.
    static std::vector<float> mesh(const std::vector<GodLightRay>& rays, const std::array<float, 3>& eye);
    // Each ray's four triangles with the one before it (the first with the
    // last), over mesh()'s vertices.
    static std::vector<std::uint32_t> indices();

private:
    void sort();
    std::vector<GodLightRay> rays_;
};

} // namespace openbl::game
