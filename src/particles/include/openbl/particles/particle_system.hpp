#pragma once

// Simulation of Bloodlines particle effects (particles/*.txt; see
// docs/formats/particles.md and docs/PARTICLES.md). The semantics follow the
// game's own template (particles/000_template.txt) where it speaks, and are
// otherwise inferred and checked against captures of the original.

#include "openbl/formats/particle.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace openbl::particles {

using Vec3 = std::array<float, 3>;
using Curve = std::optional<formats::ParticleCurve>;

// Curves a particle definition can animate over its life.
enum class Key : std::uint8_t {
    Size, Width, Height, Rotation, Color, Red, Green, Blue, Mask, MoveAlign,
    XSpeed, YSpeed, ZSpeed, ElevationSpeed, RadiusSpeed, ThetaSpeed, PhiSpeed, ParentSpeed, Refract, Count
};
// Values of a spawn block (placement, modulation of its children, emission).
enum class SpawnKey : std::uint8_t {
    X, Y, Z, Elevation, Radius, Theta, Phi, Red, Green, Blue, Color, Mask, Size, Width, Height, Rotation, Timescale,
    Rate, Burst, Count
};

struct Definition;

struct SpawnDefinition {
    const Definition* particle = nullptr; // The child effect; null if missing.
    std::array<Curve, static_cast<std::size_t>(SpawnKey::Count)> curves;
};

// A particle definition with its curves parsed once, shared by all its particles.
struct Definition {
    const formats::ParticleBlock* block = nullptr;
    std::array<Curve, static_cast<std::size_t>(Key::Count)> curves;
    Curve fps, frames, min_frames, max_frames, loop;
    const std::string* sprite = nullptr; // Null or empty: invisible (an emitter).
    // "normal": a second texture that makes it a refracting particle (the
    // engine's RefractParticle shader): what is behind shows bent through
    // it where its alpha is high, by `refract`. Null or empty: none.
    const std::string* normal = nullptr;
    // A particle refracts only while its `refract` is over this; under it,
    // it is an ordinary sprite (engine.dll 0x200cef5c).
    static constexpr float kRefractLeast = 0.01f;
    std::vector<SpawnDefinition> spawns;
    // "precipitation": spawned in a box around the viewer by an effect that follows it.
    bool precipitation = false;
    // "Depth_offset": for effects drawn in the view, how far nearer the
    // eye (negative: farther) its particles sit (OpenBL's reading).
    float depth_offset = 0;
    // "flat": lying in the effect's own horizontal plane (facing its up
    // axis) instead of facing the eye: Dominate's crown under a victim, Blood
    // Boil's ground ring.
    bool flat = false;
    // "collide": the particle ends where it meets the world, starting its
    // `spawn` particle there and its `decal` particle lying flat on the surface.
    bool collides = false;
    const Definition* collide_spawn = nullptr;
    const Definition* collide_decal = nullptr;
    // A `decal` block's real decals (vdecal_first, vdecal_last: engine.dll
    // 0x200c8859): one of these put on the surface where it lands, to stay
    // as the map's decals do (blood stains: docs/formats/particles.md#decals).
    std::vector<std::string> collide_vdecals;

    const Curve& curve(Key k) const { return curves[static_cast<std::size_t>(k)]; }
};

// Loads, parses and compiles particle definitions by name ("Smoke1",
// "particles/Smoke1.txt", ...), caching them.
class ParticleLibrary {
public:
    // Returns the file's text, or nullopt if it does not exist.
    using Reader = std::function<std::optional<std::string>(const std::string& path)>;
    explicit ParticleLibrary(Reader reader) : reader_(std::move(reader)) {}

    // Null if the definition is missing.
    const Definition* find(std::string_view name);
    // A definition made while running (an env_steam's jet), found by
    // `name` before the game's files; the first of a name stays.
    void define(std::string_view name, std::string text);
    // Game path of a definition's name, e.g. "particles/smoke1.txt".
    static std::string path_of(std::string_view name);

private:
    struct Entry {
        std::unique_ptr<formats::ParticleFile> file; // Null: missing.
        std::unique_ptr<Definition> definition;
    };
    Reader reader_;
    std::unordered_map<std::string, Entry> entries_;
    std::unordered_map<std::string, std::string> defined_; // By path.
};

// One particle ready to draw.
struct ParticleQuad {
    Vec3 position{};
    float width = 0, height = 0;       // World units.
    float rotation = 0;                // Degrees, roll on screen.
    std::array<float, 3> color{};      // Light added, 0-1 per channel (rgb x color strength).
    float mask = 0;                    // Darkening opacity, 0-1.
    bool align = false;                // movealign: stretch along `velocity` instead of facing the screen.
    Vec3 velocity{};
    Vec3 normal{};                     // Non-zero: lies flat on a surface facing this way (collision decals).
    const std::string* sprite = nullptr; // Stable per definition, usable as a cache key.
    const std::string* normal_map = nullptr; // A refracting particle's normal map (as `sprite`), or null.
    float refract = 0;                 // Its `refract` now: how far it bends what is behind.
    float depth_offset = 0;            // Its definition's Depth_offset (toward_eye).
    std::uint32_t id = 0;              // The particle's own, as long as it lives.
};

// Where a particle at `at` is drawn: its Depth_offset nearer the eye along the
// line between the two, so farther for a negative one, and at the same place
// on the screen (engine.dll 0x200cff21, for any offset but 0).
Vec3 toward_eye(const Vec3& at, const Vec3& eye, float depth_offset);

// Where a particle meets the world.
struct ParticleHit {
    Vec3 point{};
    Vec3 normal{}; // Unit, facing the side the particle came from.
};

// The world particles collide with; either function may be empty.
struct ParticleWorld {
    // The first surface the segment from `from` to `to` crosses.
    std::function<std::optional<ParticleHit>(const Vec3& from, const Vec3& to)> trace;
    // True if open sky lies straight above `point`.
    std::function<bool(const Vec3& point)> open_sky;
    // True if `point` is in a leaf where precipitation may be: the map
    // compiler's contents bit 0x800. An effect whose root is marked
    // `precipitation` loses the root's children in any other leaf
    // (engine.dll 0x200d3f10; 0x200ced9a tests the root's flag, not
    // theirs). Unset: everywhere.
    std::function<bool(const Vec3& point)> outdoors;
    // Puts the decal `material` on the surface at `point` facing `normal`
    // (a colliding particle's vdecal); unset: none.
    std::function<void(const std::string& material, const Vec3& point, const Vec3& normal)> decal;
};

// The decals a particle's vdecal_first and vdecal_last name: the engine
// registers decal names in a list (0x2004ac10) and picks one between the
// two places; the stains being registered in order, the names from one's
// last letter to the other's ("decals/stains/blooda" to "...bloodg": seven).
// Two that are not of that kind are themselves.
std::vector<std::string> decal_range(const std::string& first, const std::string& last);

// How a func_particle's brush scales its effect's rates: its volume over that
// of a 128-unit cube, within 0.01 and 100 (CFuncParticle's Activate,
// vampire.dll 0x100fcb50, m_flSizeScalar, which client.dll's
// FuncParticleCallback, 0x100b33d0, multiplies the ramped rate by).
float volume_rate(const std::array<Vec3, 2>& box);

// How an entity places and scales its effect.
struct SystemPlacement {
    // env_particle "ramp_scale": scales the root's emission rates (0: nothing
    // is emitted until a script raises it, as for Santa Monica's rain). What
    // the root's children emit themselves is not scaled (engine.dll gives
    // each particle it spawns a scale of 1, 0x200cdf56).
    float rate_scale = 1.0f;
    // func_particle: the root's children start at random points in this world box.
    std::optional<std::array<Vec3, 2>> volume;
    // Scales the root's emission rates too: a func_particle's volume_rate.
    float volume_rate = 1.0f;
    // The main menu's effects: the root's children start at random points of
    // this parallelogram (a corner and its two edges), set each frame.
    std::optional<std::array<Vec3, 3>> area;
    // A character's bones (attach types Tree and HitBox): the root's
    // children start at random points along these segments, picked by their
    // length, set each frame. Each child keeps its distance along them and
    // follows that point as the body moves, by its parent_speed, instead of
    // following the root (client.dll's spawn callback, 0x100b15c0, which the
    // engine calls every frame for the emitter's children, 0x200ccc41).
    std::vector<std::array<Vec3, 2>> segments;
    // Scales the colour of the root's children as they start (the main
    // menu's glow fades in and dims with its label's size; a discipline's
    // effect by its level).
    float color_scale = 1.0f;
    // Scale the alpha and size of the root's children as they start (a
    // discipline's effect by its level: C_EnvParticle's mask and size
    // scales, applied by the spawn callbacks, client.dll 0x100b1a4f).
    float mask_scale = 1.0f;
    float size_scale = 1.0f;
    // OpenBL's: the size of the root itself, for a particle with a picture
    // placed on its own (Potence's cracks on a wall).
    float root_size = 1.0f;
    // OpenBL's: drawn where they are, their Depth_offset left out, which
    // shows what is close behind a fighter through them.
    bool at_depth = false;
    // env_particle attached to the player ("attach_type" 11) with "bounds":
    // the root follows the viewer, and its precipitation children start at
    // random points under open sky up to this far from it horizontally and
    // above it. 0: off.
    float precipitation_bounds = 0.0f;
    // env_particle round the player ("attach_type" 10, PlayerBox; client.dll
    // 0x100b02c0 makes the box, its spawn callback 0x100b2210 places in it):
    // the box is precipitation_bounds to every side of the viewer, below
    // too, and all the root's children start in it, not its precipitation
    // alone. Those stay where they started as the viewer moves, and one the
    // box leaves behind comes in again at its other side.
    bool player_box = false;
    // The system's axes (x forward, y left, z up, unit, in the world), set
    // each frame: a model attachment's (attach types Attachment and
    // ModelAttachmentNoFollow, whose callbacks give the attachment's first
    // two columns as forward and left, client.dll 0x100b13d0, 0x100b14c0).
    // Particles born after take them; those alive keep their own.
    std::optional<std::array<Vec3, 3>> axes;
    // False (attach type ModelAttachmentNoFollow, 17): the root's children
    // stay where they started rather than following the root as it moves.
    // Its callback (0x100b14c0) puts each particle at the attachment only
    // when the engine calls it as the particle is born (the flag it passes
    // then, engine.dll 0x200ccd9c), so nothing follows the attachment after:
    // a torch swung leaves its flames behind.
    bool children_follow = true;
    // OpenBL's: the height of the feet of the character the effect is on,
    // set each frame. A flat child of the root that starts well below it and
    // about there (Presence's rings, 40 units under the spine) is meant to
    // lie on the ground: it is drawn just over the feet's height rather than
    // with the bone, which rises and falls at every step and took it under
    // the floor and out again (docs/PARTICLES.md#rings-on-the-ground).
    std::optional<float> feet_z;
};

// One running effect (e.g. an env_particle).
class ParticleSystem {
public:
    // `angles`: the system's pitch, yaw and roll (Source order, degrees); its
    // x/y/z axes and its particles' theta and phi rotate with it, while
    // "elevation" is always world up.
    ParticleSystem(ParticleLibrary& library, std::string_view definition, const Vec3& origin, std::uint32_t seed = 1,
                   const Vec3& angles = {});

    bool valid() const { return root_ != nullptr; }
    // Optional; set before the first advance(). `world` must outlive the system.
    void set_placement(const SystemPlacement& placement, const ParticleWorld* world);
    // The viewer (the eye), for effects that follow it.
    void set_viewer(const Vec3& eye) { viewer_ = eye; }
    // Moves the system (its root; children follow by their parent_speed).
    void move_to(const Vec3& origin);
    // Stops it (the engine's StopEmitting, engine.dll 0x200cee60): every
    // looping particle stops looping and spawning, so the effect ends as its
    // live particles finish their lives.
    void stop_emitting();
    bool stopped() const { return stopped_; }
    // Advances by `dt` seconds (internally in steps of at most 1/30 s).
    void advance(float dt);
    float time() const { return time_; }
    std::size_t particle_count() const { return particles_.size(); }

    // Visible particles (those with a sprite), in no particular order.
    void collect(std::vector<ParticleQuad>& out) const;

private:
    struct Emitter {
        float accumulator = 0; // Fractional particles owed by `rate`.
        bool burst_done = false;
    };
    struct Particle {
        const Definition* def = nullptr;
        std::uint64_t parent_id = 0; // 0: none (the root).
        std::uint64_t id = 0;
        float age = 0;        // Frames.
        float lifetime = 0;   // Frames; infinite for looping particles.
        float key_frames = 30; // `frames`: the span keyframes are spread over (and repeat over when looping).
        bool loop = false;
        float fps = 30;
        // Set by the spawn block that emitted this particle.
        std::array<float, 3> rgb_scale{1, 1, 1};
        float color_scale = 1, mask_scale = 1, size_scale = 1, width_scale = 1, height_scale = 1, rotation_add = 0;
        float pick = 0.5f;    // The particle's draw for its `fps`.
        Vec3 anchor{};        // Spawn position (plus inherited parent motion).
        Vec3 offset{};        // Accumulated Cartesian motion.
        float radius = 0, theta = 0, phi = 0; // Spherical position around the anchor (degrees).
        // The axes `theta` and `phi` are measured in: the system's at its
        // spawn (engine.dll 0x200ceb40 gives each particle the forward,
        // left and up of its angles; 0x200cc960 places it by them).
        std::array<Vec3, 3> frame{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        Vec3 position{}, velocity{};
        Vec3 parent_last{};   // Parent position at the previous step.
        // A child of the root placed on the segments: its distance along
        // them, and that point at the previous step.
        std::optional<float> along;
        Vec3 along_last{};
        bool stopped = false; // Spawns nothing more (stop_emitting).
        bool over = false;    // The root, its time past, kept for its children to follow.
        bool outdoors_only = false; // A child of a `precipitation` root: ends out of ParticleWorld::outdoors.
        std::vector<Emitter> emitters; // One per Definition::spawns entry.
        float floor_z = -std::numeric_limits<float>::infinity(); // Precipitation ends here.
        Vec3 flat_normal{}; // Collision decals lie flat on the surface.
        std::optional<float> ground_z; // It lies on the ground at the feet (SystemPlacement::feet_z), here.
        bool alive = true;
    };

    // Null if not spawned (the cap, or precipitation with no open sky).
    Particle* spawn(const Definition& def, const Particle* parent, const SpawnDefinition* spawn);
    float uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }
    // A particle's own value now: each key of the curve has a draw of its
    // own, as in the original (formats::ParticleDraws).
    float value(const Particle& p, Key key, float fallback) const;
    // A spawn block's value for a child born at its parent's current age: the
    // range's two ends as they are then, and `share` of what lies between.
    float spawn_value(const Particle& parent, const SpawnDefinition& spawn, SpawnKey key, float fallback,
                      float share) const;
    // A spawn block's `rate` now, drawn key by key as a particle's own values are.
    float spawn_rate(const Particle& parent, const SpawnDefinition& spawn, std::size_t index) const;
    Vec3 to_world(const Vec3& system) const; // System axes to world.
    static Vec3 spherical(const Particle& p); // Its theta and phi's direction, in world space.
    Vec3 along_segments(float distance) const; // The point that far along the placement's segments.
    void step(float dt);

    ParticleLibrary& library_;
    const Definition* root_ = nullptr;
    Vec3 origin_{};
    std::array<Vec3, 3> axes_{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}; // System x, y, z in world space.
    std::vector<Particle> particles_;
    std::unordered_map<std::uint64_t, std::size_t> index_; // id -> index, rebuilt each step.
    std::uint64_t next_id_ = 1;
    float time_ = 0;
    std::mt19937 rng_;
    SystemPlacement placement_;
    std::optional<float> feet_last_; // SystemPlacement::feet_z at the last step.
    const ParticleWorld* world_ = nullptr;
    Vec3 viewer_{};
    bool stopped_ = false;
};

// Upper bound on live particles per system, against runaway definitions.
constexpr std::size_t kMaxParticlesPerSystem = 4096;
// And of one round the player (SystemPlacement::player_box): the chantry's
// halls fill their box with 4,000 stars a second that live for two.
constexpr std::size_t kMaxParticlesInPlayerBox = 8192;

} // namespace openbl::particles
