#pragma once

// What the client draws of one map entity, as the simulation reports it
// (docs/ARCHITECTURE.md, decision 1). Indexed like BspFile::entities.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::render {

struct EntityState {
    bool hidden = false;    // StartHidden, ScriptHide, Kill, sprites switched off...
    std::int32_t skin = -1; // Models: the skin to draw; -1 keeps the map's.
    // Characters: the body value (Source's m_nBody) picking each body
    // part's model (body_part_model); 0 the first of each.
    std::int32_t body = 0;
    // How far it has moved from its pose in the map, in world space: three
    // rows of a 3x4 matrix (rotation | translation). Empty: not moved.
    std::optional<std::array<float, 12>> transform;
    // How opaque it is drawn: 1 solid, below it fading (a gib going), 0 not at all.
    float alpha = 1.0f;
    // Models: what lights it is multiplied by this (its rendercolor;
    // docs/RENDERING.md#render-keys).
    std::array<float, 3> color{1.0f, 1.0f, 1.0f};
    // Sprites: the colour (0 to 1) and amount the Color and Alpha inputs
    // gave it; none keeps the map's.
    std::optional<std::array<float, 4>> tint;
    // NPCs: a sequence played instead of the idle (a knockback), by label;
    // a new number starts it over. `sequence_hold`: it stops at this cycle
    // and stays (a death).
    std::string sequence;
    std::uint32_t sequence_number = 0;
    std::optional<float> sequence_hold;
    float sequence_cycle = 0; // Where in its cycle (0 to 1) a newly started sequence begins.
    // How fast it plays, the idle the sequence asks for too (1: as
    // authored; the original's m_flPlaybackRate, as the simulation sets it).
    float sequence_rate = 1.0f;
    // Standing still where it is in it for a moment, to go on from there
    // (`frozen` stops it for good).
    bool sequence_paused = false;
    // NPCs in a choreographed scene: the models the sequence may come from
    // after its own (the gendered, then BaseAnim; game paths), and the bone
    // prefix the actor's skeleton takes there (bonerename: from, to).
    std::vector<std::string> extra_models;
    std::string rename_from, rename_to;
    // NPCs: which way it travels against its facing, degrees, to its right
    // positive (the move_yaw pose parameter of a combat move).
    float move_yaw = 0;
    // NPCs: other pose parameters the simulation sets (Ming Xiao's
    // hit_yaw); one not given keeps the value last given.
    std::vector<std::pair<std::string, float>> poses;
    // NPCs: flex controllers the simulation sets by name (a grub of Ming
    // Xiao's morphing into a proxy), under the face's (set_face).
    std::vector<std::pair<std::string, float>> flexes;
    // NPCs: gestures its own code added over what it plays (Source's
    // AddGesture: Ming Xiao's regrowths), by activity or label, each begun
    // `age` seconds ago; a new `key` (the simulation's start time) plays it
    // anew. Each plays once, at its own length or, over 0, in `seconds`
    // (AnimationPlayer::add_gesture).
    struct Layer {
        std::string sequence;
        double key = 0;
        float age = 0;
        float seconds = 0;
        bool operator==(const Layer&) const = default;
    };
    std::vector<Layer> layers;
    // NPCs: the jerks of the hits it takes (sim::World::flinches), over all
    // it plays, each begun `age` seconds ago; a new `serial` is a new one
    // (AnimationPlayer::flinch).
    struct Flinch {
        bool head = false; // ACT_HIT_HEAD, else ACT_HIT_TORSO.
        float yaw = 0;     // hit_yaw, degrees.
        float age = 0;
        std::uint32_t serial = 0;
    };
    std::vector<Flinch> flinches;
    // NPCs: its animation stopped where it is (a body left to fade,
    // StopAnimation), whatever it is asked to play.
    bool frozen = false;
    // OpenBL's: its skin is drawn a shade colder (game/kindred_skin.hpp;
    // CharacterDrawSettings::kindred_skin).
    bool kindred = false;
    // NPCs: its eyes do not blink (a stake through its heart).
    bool unblinking = false;
};

// Which of a body part's `count` models a body value shows, the part's
// `base` the product of the model counts of the parts before it (Source's
// studiohdr bodypart decode: body / base % count).
inline std::int32_t body_part_model(std::int32_t body, std::int32_t base, std::int32_t count) {
    return base > 0 && count > 0 ? (body / base) % count : 0;
}

// A moved entity's transform as a column-major 4x4 matrix.
inline std::array<float, 16> transform_matrix(const std::array<float, 12>& rows) {
    return {rows[0], rows[4], rows[8], 0.0f, rows[1], rows[5], rows[9], 0.0f,
            rows[2], rows[6], rows[10], 0.0f, rows[3], rows[7], rows[11], 1.0f};
}

// a x b for column-major 4x4 matrices.
inline std::array<float, 16> multiply(const std::array<float, 16>& a, const std::array<float, 16>& b) {
    std::array<float, 16> out{};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) {
                sum += a[k * 4 + r] * b[c * 4 + k];
            }
            out[c * 4 + r] = sum;
        }
    }
    return out;
}

} // namespace openbl::render
