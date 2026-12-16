#pragma once

// Broken glass as the original's client shows it
// (docs/scripting/props.md#func_breakable_surf): a func_breakable_surf's
// panes drawn as quads (C_BreakableSurface, client.dll), and the shards a
// break throws (C_TEShatterSurface, CSimple3DEmitter and
// CParticleCollision).

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/breakable_surf.hpp"
#include "openbl/sim/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <random>
#include <vector>

namespace openbl::game {

// One quad of a broken surface: its corners in order (two triangles, 0 1 2
// and 0 2 3), their texture coordinates, and its texture.
struct GlassPiece {
    // Edge textures: models/brokenglass/glassbroken_0<1 + texture / 4><'a' + texture % 4>
    // (the edge's style, then its type: a, both ends cut; b, neither; c and
    // d, one); kSolidTexture: glassbroken_solid.
    static constexpr int kSolidTexture = 12;
    std::array<formats::Vec3, 4> corners{};
    std::array<std::array<float, 2>, 4> uv{};
    int texture = kSolidTexture;
};

// The material of a piece's texture.
const char* glass_piece_material(int texture);

// The quads a broken surface is drawn with, as C_BreakableSurface draws them
// in place of its brush (RenderBrushModelSurface, client.dll 0x100b7bb0):
// each column's runs of panes still there, one quad each
// (DrawSolidBlocks, 0x100b7bf0), and in each pane gone, a jagged edge along
// each side where a pane is still there (DrawRenderListHighlights,
// 0x100b85f0), its texture's ends cut or not as the panes at its corners
// are there. Out of the surface counts as there. Each edge's style, which
// the original draws at random, is OpenBL's hash of `seed` and its place,
// so it keeps its look as the panes around it change. Nothing unbroken.
std::vector<GlassPiece> broken_glass_pieces(const sim::GlassPanes& panes, std::uint32_t seed);

// A shard drawn this frame: a square from `corner` along `right` and `up`
// (their lengths its size), texture coordinates (0, 1), (0, 0), (1, 0),
// (1, 1) at its four corners in that order.
struct ShardQuad {
    formats::Vec3 corner{}, right{}, up{};
    std::array<float, 4> color{1, 1, 1, 1}; // The side seen's colour (0-1), and its fade.
    int material = 0;                       // glass_shard_material.
};

// effects/fleck_glass1 and 2 (0, 1), effects/fleck_tile1 and 2 (2, 3).
const char* glass_shard_material(int index);

// The shards of the breaks (C_TEShatterSurface::PostDataUpdate, client.dll
// 0x10037d60): each break's rectangle cut into squares of its shard size,
// each square a shard starting at its corner, three in four of them flung
// by the force over the square of their distance from where it came from,
// times 40, and all given up to 25 units a second each way at random; each
// lives 1 to 10 seconds, fading out, and spins at up to 400 degrees a
// second. They fall at 500 units a second each second and bounce off the
// planes a few traces found as the break was made (CParticleCollision), as
// CSimple3DEmitter::SimulateAndRender (0x10115670) moves them.
class GlassShards {
public:
    struct Hit {
        float fraction = 1.0f;
        formats::Vec3 normal{};
    };
    // What a shard traces against (the original's MASK_SOLID_BRUSHONLY: the
    // world's solid brushes, windows, grates and moveables, and the props).
    using Trace = std::function<Hit(const formats::Vec3& start, const formats::Vec3& end)>;

    explicit GlassShards(std::uint32_t seed = 1) : rng_(seed) {}

    void add(const sim::World::Shatter& shatter, const Trace& trace);
    // Moves them on `dt` seconds as seen from `eye` and gives this frame's
    // quads (the original draws each before it moves it); those whose time
    // is up are gone.
    void step(float dt, const formats::Vec3& eye, const Trace& trace, std::vector<ShardQuad>& out);
    std::size_t size() const;
    void clear() { sprays_.clear(); }

    // CParticleCollision's constants and CSimple3DEmitter's (gravity 500,
    // dampening 0.3: the TE's Setup call).
    static constexpr float kGravity = 500.0f;
    static constexpr float kDampen = 0.3f;

private:
    struct Shard {
        formats::Vec3 at{}, velocity{}, angles{};
        float spin = 0;          // Degrees a second, about all three angles.
        float age = 0, life = 0; // Seconds.
        int size = 0;            // Units (a byte in the original).
        int material = 0;
        std::array<std::uint8_t, 3> front{}, back{};
    };
    struct Plane {
        formats::Vec3 normal{};
        float dist = 0;
    };
    struct Spray {
        std::vector<Shard> shards;
        std::vector<Plane> planes; // At most 6.
    };
    void probe(Spray& spray, const formats::Vec3& from, const formats::Vec3& direction, float speed,
               const Trace& trace);
    // MoveParticle (0x10114fa0): true if the shard struck something.
    bool move(Spray& spray, Shard& shard, float dt, const Trace& trace);
    float random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }
    int random_int(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng_); }

    std::vector<Spray> sprays_;
    std::mt19937 rng_;
};

} // namespace openbl::game
