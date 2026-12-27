#pragma once

// Bloodlines particle definitions (particles/*.txt). A file holds one root
// block (normally "Particle") of properties, child emitters ("spawn") and
// collision responses ("collide" { self, decal, spawn }). See
// docs/formats/particles.md.
//
// Numeric values are keyframe curves: comma-separated keys, each a number or
// a "min~max" random range, optionally followed by "(t)" (the key's time in
// frames) and "!" (the value steps to this key at its time, where it would
// blend toward it from the key before).

#include "openbl/formats/keyvalues.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::formats {

struct ParticleKey {
    float min = 0.0f, max = 0.0f;  // Equal unless the key is a "min~max" range.
    std::optional<float> time;     // "(t)": frame of this key, if given.
    bool hold = false;             // "!".
};

// What a curve is read with. The original draws a value of its own inside
// the range of each key as a particle comes to it (engine.dll's stepper
// 0x200ce380, RandomFloat at 0x200ce5f2), so a curve of several ranged keys
// wanders: the stars over Hollywood are "255~100" fifteen times. OpenBL keeps
// no value from frame to frame; a key's draw is worked out from `seed`.
struct ParticleDraws {
    // The particle's, the property's and, for a looping particle's curve of
    // several keys, the pass's.
    std::uint32_t seed = 0;
    // A looping particle's curve: one that does not end at the span's end has
    // its first key again there, drawn anew (the parser, 0x200c97ed).
    bool loops = false;
    // `rotation`, and a spawn block's `theta` and `phi`: a blend goes the
    // shorter way round (0x200ce66c), so "0,360" turns nothing.
    bool angle = false;
    // Set: every key takes this share of its range, where it would draw.
    std::optional<float> pick;

    // The share of its range key `key` takes, in [0, 1).
    float draw(std::size_t key) const;
};

struct ParticleCurve {
    std::vector<ParticleKey> keys;

    // The value at `frame` of a span of `lifetime` frames, by the original's
    // rules (engine.dll's parser 0x200c9460): the first key is at the start
    // and the last, without a time, at the end; a time is in frames, one
    // under 0 counted back from the end; the keys between two times are
    // spread evenly between them; the value blends from a key's to the
    // next's, and steps to a "!" key at that key's time.
    float at(float frame, float lifetime, const ParticleDraws& draws) const;
    // The same with one share of every key's range.
    float at(float frame, float lifetime, float pick = 0.5f) const;
    // A spawn block's value for one child: the two ends of the range blend
    // each on its own, and the child takes `share` of what lies between
    // (0x200cdfe0).
    float between(float frame, float lifetime, float share, bool loops, bool angle) const;
};

// Parses a curve; nullopt if `text` is not numeric (e.g. a sprite name).
std::optional<ParticleCurve> parse_particle_curve(std::string_view text);

struct ParticleBlock {
    std::string name; // "Particle", "spawn", "collide", "self", "decal", ...
    std::vector<std::pair<std::string, std::string>> values; // Leaf key/values as written.
    std::vector<ParticleBlock> children;

    // Case-insensitive lookups (the files mix "Radius_speed" and "radius_speed").
    std::string_view text(std::string_view key) const;
    std::optional<ParticleCurve> curve(std::string_view key) const;
    const ParticleBlock* child(std::string_view name) const;
};

struct ParticleFile {
    ParticleBlock root;              // The first root block.
    std::vector<ParticleBlock> extra; // Further root blocks (one file has six).
    std::vector<TextDiagnostic> diagnostics; // From KeyValues parsing and curve syntax.
};

ParticleFile parse_particle(std::string_view text);

} // namespace openbl::formats
