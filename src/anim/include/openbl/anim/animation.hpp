#pragma once

// Runtime animation of studio models: sampling sequences through their blend
// grids, and a player that fades between sequences. Works in local bone poses
// (formats::MdlBonePose); see docs/ANIMATION.md.

#include "openbl/formats/mdl.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace openbl::anim {

// Interpolates position linearly and rotation by normalised lerp along the shorter arc.
formats::MdlBonePose blend(const formats::MdlBonePose& a, const formats::MdlBonePose& b, float t);

// Up to four animations of a sequence's blend grid and their weights
// (bilinear between the two grid cells around each pose parameter's value).
struct BlendSample {
    std::array<std::int32_t, 4> animations{-1, -1, -1, -1};
    std::array<float, 4> weights{};
};

// `params` holds a value per pose parameter of `file` (missing entries count
// as 0). Values outside a parameter's range are clamped, except for looping
// parameters (wrap 360), which wrap into it. Broken grid entries (-1) are
// left out and the remaining weights renormalised.
BlendSample blend_sample(const formats::MdlFile& file, const formats::MdlSequence& sequence, std::span<const float> params);

// A sequence's animation events (MdlEvent, by cycle) crossed as its cycle
// moves from `from` to `to`: those at a cycle in (from, to]. A looping
// sequence whose cycle wrapped (to < from) crossed those in (from, 1] and
// [0, to]. `fn(const formats::MdlEvent&)` for each, in order.
template <typename F>
void events_between(const formats::MdlSequence& sequence, float from, float to, bool looping, F&& fn) {
    if (to < from && looping) {
        for (const formats::MdlEvent& ev : sequence.events) {
            if (ev.cycle > from && ev.cycle <= 1.0f) {
                fn(ev);
            }
        }
        for (const formats::MdlEvent& ev : sequence.events) {
            if (ev.cycle >= 0.0f && ev.cycle <= to) {
                fn(ev);
            }
        }
        return;
    }
    for (const formats::MdlEvent& ev : sequence.events) {
        if (ev.cycle > from && ev.cycle <= to) {
            fn(ev);
        }
    }
}

// Seconds for one pass through a sequence: (frames - 1) / fps of its first animation.
float sequence_duration(const formats::MdlFile& file, const formats::MdlSequence& sequence);
// How fast its first animation's root motion travels over the ground (units
// per second, Source's GetSequenceGroundSpeed); 0 without root motion.
float sequence_ground_speed(const formats::MdlFile& file, const formats::MdlSequence& sequence);
// The same at a pose of its blend (`params` as blend_sample takes them):
// seconds a pass takes, from the cycles a second of the animations blended
// weighed as the blend weighs them (Source's Studio_CPS), and the speed of
// their root motion blended likewise (Studio_SeqMovement over a cycle). A
// move blend's columns differ in length (the player's backward walk is 46
// frames, its forward walk 37), so this is not the first animation's.
float sequence_duration(const formats::MdlFile& file, const formats::MdlSequence& sequence, std::span<const float> params);
float sequence_ground_speed(const formats::MdlFile& file, const formats::MdlSequence& sequence,
                            std::span<const float> params);

// Picks one of several sequences by weight, as Source's
// SelectWeightedSequence picks among an activity's sequences: each in turn
// takes the place with a chance of its weight (its absolute value) over the
// weights seen so far; while they sum to 0, each takes it. Returns an index
// into `weights` (0 for an empty list). `seed` is the caller's generator
// state, advanced once per weight.
std::size_t pick_weighted(std::span<const int> weights, std::uint32_t& seed);
// How far its first animation's root motion has carried it by `cycle` (0 to
// 1), in model space (x forward, y left): along its movement pieces, each
// from its start speed to its end speed over its frames (Source's
// Studio_AnimPosition).
std::array<float, 3> sequence_root_motion(const formats::MdlFile& file, const formats::MdlSequence& sequence,
                                          float cycle);

// Two skeletons changing one into the other (the wolf form's change:
// client.dll's C_BaseAnimating does it for a body of render fx 30 and its
// double of 31, 0x10090237; docs/scripting/disciplines.md#the-war-form).
// `from_world` and `to_world` are the two's bones in model space as each
// stands; `t` is how far the change is, held within 0.0001 and 0.9999. Bones
// are matched by name. A matched bone of `from` takes its place and turn
// against its parent `t` of the way to its match's (and `to`'s 1 - t of the
// way back, so both stand alike), and is scaled toward the other's length
// (a bone's length: how far its farthest child lies): 1 + t (theirs / its
// own - 1), and the other way 1 + (1 - t) (its own / theirs - 1). A bone of
// `from` with no match shrinks to nothing (1 - t), one of `to` grows from it
// (t). Each bone's scale is of its own axes only, its children placed as if
// it had none.
struct SkeletonMorph {
    std::vector<formats::MdlMatrix> from, to;
};
// Blood Boil's throbbing (render fx 29, which Fx_Bloodthrob gives;
// client.dll 0x1008fb30 sets it up, 0x10090563 applies it;
// docs/scripting/disciplines.md#blood-boil). Each bone has a frequency
// (8 to 12, at random) and a bulge: 1.5 times across the line to its last
// child (its own child's bind position), unchanged along it; a bone with no
// child, or one nearer than 2 units, none.
struct Throb {
    std::vector<float> frequency;
    std::vector<formats::MdlMatrix> bulge; // In the bone's own space; identity for none.
};
Throb make_throb(const std::vector<formats::MdlBone>& bones, std::uint32_t seed);
// At `seconds` since it began, `world` (each bone in model space, as posed)
// throbbed: each bone by identity + (bulge - identity) * max(sin(seconds *
// frequency), 0) in its own space. Its children are not moved: the
// original throbs the bones after they are set up.
void apply_throb(const Throb& throb, float seconds, std::vector<formats::MdlMatrix>& world);

SkeletonMorph morph_skeletons(const std::vector<formats::MdlBone>& from_bones,
                              const std::vector<formats::MdlMatrix>& from_world,
                              const std::vector<formats::MdlBone>& to_bones,
                              const std::vector<formats::MdlMatrix>& to_world, float t);

// Local pose of every bone of `file` at `cycle` (0 to 1) of `sequence`,
// interpolating between frames and across the blend grid. Throws
// formats::FormatError on corrupt animation data.
std::vector<formats::MdlBonePose> sample_sequence(const formats::MdlFile& file, std::size_t sequence, float cycle,
                                                  std::span<const float> params);

// A bone's pose from another file's animation (a shared one an include
// brings) on the model's own bone of that name: its position the same
// offset from the model's bind as from that file's. A bigger skeleton
// (the Sheriff's, a male one 1.385 times as big) keeps its size in the
// shared moves, as footage of the original shows; laid on the file's bind
// positions it took the male's and sank 17 units into the ground.
formats::MdlBonePose on_own_bone(const formats::MdlBonePose& pose, const formats::MdlBone& theirs,
                                 const formats::MdlBone& ours);

// Plays sequences on one model, fading from the previous sequence over the
// new one's fade-in time. Sequences may come from the model's include files;
// poses are mapped to the model's bones by name.
class AnimationPlayer {
public:
    explicit AnimationPlayer(std::vector<formats::MdlBone> bones);

    // Starts `sequence` of `file` at `time` (seconds). `cycle_offset` (0-1)
    // starts it part-way, e.g. so crowds do not move in lockstep.
    void play(std::shared_ptr<const formats::MdlFile> file, std::size_t sequence, float time, float cycle_offset = 0);
    // What plays is over at once: the next sequence does not fade in from it.
    void cut() { tracks_.clear(); }
    // By name (case-insensitive), for the sequences' own files. Unknown names are ignored.
    void set_pose_parameter(std::string_view name, float value);
    // `file`'s bones stand for others (a choreographed scene's extra
    // animation model and its actor's bonerename, CBaseAnimating 0x100c7be0):
    // the model's bone named `to`... takes the file's named `from`... (the
    // Embrace's Sire: "Bip01 Spine" from "Bip02 Spine"); the file's bones
    // without the prefix animate nothing. Empty prefixes: bones matched by
    // name. Either way the file is a scene's own model, posed from its own
    // header (CalcBonePosition adds the values to that header's bind), so
    // its positions are taken as they stand, not laid on the model's bind
    // (on_own_bone): a cinematic places each actor's root in the scene.
    void rename_bones(const formats::MdlFile* file, std::string from, std::string to);
    // The current sequence plays `rate` times as fast from `time` on (1: as authored).
    void set_rate(float time, float rate);
    // The current sequence's ground speed at the pose parameters set now
    // (sequence_ground_speed with params); 0 if none plays.
    float ground_speed() const;

    bool playing() const { return !tracks_.empty(); }
    // Cycle (0-1) of the current sequence at `time`; finished non-looping sequences stay at 1.
    float cycle(float time) const;
    // The current sequence (the last played), for its events.
    struct Current {
        const formats::MdlFile* file = nullptr;
        std::size_t sequence = 0;
        bool looping = false;
        float start = 0; // When it was played (a sequence played again starts anew).
    };
    std::optional<Current> current() const;

    // A gesture over the sequences playing (Source's AddGestureSequence, as
    // a .vcd gesture event plays one): `sequence` of `file` from `time`,
    // stretched to `duration` seconds (0: its own length), played once. Its
    // weight eases in over the first fifth of its cycle and out over the
    // last (gesture_weight; a snapping sequence has none), and the pose
    // beneath blends toward it by that weight, so what plays under it shows
    // again as it ends. Replaces a gesture still playing.
    void gesture(std::shared_ptr<const formats::MdlFile> file, std::size_t sequence, float time, float duration);
    // The gesture playing fades out from `time` over `seconds` (its line cut short).
    void end_gesture(float time, float seconds);
    bool gesturing() const { return gesture_.has_value(); }
    // A gesture added over the others (Source's AddGesture: an NPC's own
    // code playing an activity as an overlay layer, Ming Xiao's regrowth),
    // `sequence` of `file` from `time` at its own length, or stretched to
    // `duration` seconds when over 0 (as AddGesture's), played once and
    // gone at its end (autokill), weighed as gesture()'s. The same sequence
    // playing already starts over (IsPlayingGesture, RestartGesture). Source
    // has four overlay layers, gesture()'s among them: with all four taken
    // nothing is added (AddLayeredSequence's -1). False if not added.
    static constexpr std::size_t kLayers = 4;
    bool add_gesture(std::shared_ptr<const formats::MdlFile> file, std::size_t sequence, float time, float duration = 0.0f);
    // A jerk from a hit (the client's m_Flinch layers, client.dll
    // 0x10097be8 to 0x10097d84; docs/scripting/melee.md#the-flinch): the
    // first frame of `sequence` (hit_head, hit_torso), its hit_yaw at `yaw`
    // for this alone, laid over everything else from `time` on, its weight
    // rising straight over kFlinchIn seconds and falling over kFlinchOut.
    // Three at once; one more takes the place of the one begun first.
    static constexpr std::size_t kFlinches = 3;
    static constexpr float kFlinchIn = 0.1f, kFlinchOut = 0.3f;
    void flinch(std::shared_ptr<const formats::MdlFile> file, std::size_t sequence, float time, float yaw);
    static float flinch_weight(float since);
    // The gestures playing at `time` (gesture()'s first, then those added),
    // for their animation events (CBaseAnimatingOverlay::DispatchAnimEvents
    // runs each layer's).
    struct Layer {
        const formats::MdlFile* file = nullptr;
        std::size_t sequence = 0;
        float start = 0;    // When it was played (one started over starts anew).
        float cycle = 0;    // Where it is at `time`, 0 to 1.
    };
    std::vector<Layer> layers(float time) const;
    // A gesture's weight at `cycle` (0 to 1): up over the first `blend` of
    // it and down over the last, eased (3w^2 - 2w^3), as Source's
    // CAnimationLayer::StudioFrameAdvance weighs a layer.
    static float gesture_weight(float cycle, float blend);

    // Local pose of the model's bones at `time`; the bind pose where nothing animates a bone.
    std::vector<formats::MdlBonePose> pose(float time);

private:
    struct Track {
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t sequence = 0;
        float start = 0;        // Seconds.
        float cycle_offset = 0; // The cycle at cycle_start (unwrapped).
        float fade_in = 0;      // Seconds to reach full weight.
        float cycle_start = 0;  // Seconds; from here the cycle advances at `rate`.
        float rate = 1;
        // Seconds a pass takes at the blend's pose as last seen; a change of
        // pose (pose()) re-times the cycle from then on.
        float duration = 0;
    };
    void retime(Track& track, float time) const;
    float track_cycle(const Track& track, float time) const;
    const std::vector<int>& bone_map(const formats::MdlFile& file);

    std::vector<formats::MdlBone> bones_;
    std::vector<Track> tracks_; // Oldest first; the last is the current sequence.
    struct Gesture {
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t sequence = 0;
        float start = 0, duration = 0, blend = 0.2f;
        std::optional<float> fade_start; // end_gesture()'s.
        float fade = 0;
    };
    std::optional<Gesture> gesture_;
    std::vector<Gesture> added_; // add_gesture()'s, oldest first.
    // Lays `g` over `out` at `time`; false once it is over (its cycle's end
    // or its fade's).
    bool overlay(const Gesture& g, float time, std::vector<formats::MdlBonePose>& out);
    // Lays `sampled`, a pose of `sequence` of `file`, over `out` at `weight`,
    // each bone by its weight in the sequence.
    void lay(const formats::MdlFile& file, std::size_t sequence, const std::vector<formats::MdlBonePose>& sampled,
             float weight, std::vector<formats::MdlBonePose>& out);
    struct Flinch {
        std::shared_ptr<const formats::MdlFile> file;
        std::size_t sequence = 0;
        float start = 0, yaw = 0;
    };
    std::vector<Flinch> flinches_; // flinch()'s, by when they began.
    std::vector<float> pose_values(const formats::MdlFile& file) const;
    std::unordered_map<std::string, float> params_; // Lowercase name -> value.
    std::unordered_map<const formats::MdlFile*, std::vector<int>> bone_maps_;
    std::unordered_map<const formats::MdlFile*, std::pair<std::string, std::string>> renames_; // From, to.
};

} // namespace openbl::anim
