#include "openbl/anim/animation.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace openbl::anim {

using formats::MdlBonePose;
using formats::MdlFile;
using formats::MdlSequence;

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// Position of `value` along a grid axis of `cells` entries: lower cell and fraction.
std::pair<std::int32_t, float> grid_position(const formats::MdlPoseParameter* param, float start, float end, float value,
                                             std::int32_t cells) {
    if (cells <= 1 || end == start) {
        return {0, 0.0f};
    }
    const float lo = std::min(start, end), hi = std::max(start, end);
    if (param && param->wrap > 0 && (value < lo || value > hi)) {
        value = lo + std::fmod(std::fmod(value - lo, param->wrap) + param->wrap, param->wrap);
    }
    const float s = std::clamp((value - start) / (end - start), 0.0f, 1.0f) * static_cast<float>(cells - 1);
    const auto i = std::min(static_cast<std::int32_t>(s), cells - 2);
    return {i, s - static_cast<float>(i)};
}

} // namespace

MdlBonePose blend(const MdlBonePose& a, const MdlBonePose& b, float t) {
    MdlBonePose out;
    for (std::size_t k = 0; k < 3; ++k) {
        out.position[k] = a.position[k] + (b.position[k] - a.position[k]) * t;
    }
    const float d = a.rotation[0] * b.rotation[0] + a.rotation[1] * b.rotation[1] + a.rotation[2] * b.rotation[2] +
                    a.rotation[3] * b.rotation[3];
    const float sign = d < 0 ? -1.0f : 1.0f;
    float len = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        out.rotation[k] = a.rotation[k] + (sign * b.rotation[k] - a.rotation[k]) * t;
        len += out.rotation[k] * out.rotation[k];
    }
    len = std::sqrt(len);
    if (len > 0) {
        for (float& c : out.rotation) {
            c /= len;
        }
    }
    return out;
}

BlendSample blend_sample(const MdlFile& file, const MdlSequence& seq, std::span<const float> params) {
    std::array<std::pair<std::int32_t, float>, 2> axis{};
    for (std::size_t k = 0; k < 2; ++k) {
        const std::int32_t p = seq.blend_param[k];
        const bool valid = p >= 0 && static_cast<std::size_t>(p) < file.pose_parameters.size();
        const float value = valid && static_cast<std::size_t>(p) < params.size() ? params[static_cast<std::size_t>(p)] : 0.0f;
        axis[k] = grid_position(valid ? &file.pose_parameters[static_cast<std::size_t>(p)] : nullptr, seq.blend_start[k],
                                seq.blend_end[k], value, seq.grid[k]);
    }
    BlendSample out;
    if (seq.blend_animations.empty()) {
        out.animations[0] = seq.animation;
        out.weights[0] = 1;
        return out;
    }
    float total = 0;
    std::size_t n = 0;
    for (std::int32_t di = 0; di < 2; ++di) {
        for (std::int32_t dj = 0; dj < 2; ++dj) {
            const std::int32_t i = std::min(axis[0].first + di, seq.grid[0] - 1);
            const std::int32_t j = std::min(axis[1].first + dj, seq.grid[1] - 1);
            const float w = (di ? axis[0].second : 1 - axis[0].second) * (dj ? axis[1].second : 1 - axis[1].second);
            const std::int32_t a = seq.blend(i, j);
            if (w <= 0 || a < 0 || static_cast<std::size_t>(a) >= file.animations.size()) {
                continue;
            }
            // Merge repeats of the same cell (grids of size 1 along an axis).
            bool merged = false;
            for (std::size_t m = 0; m < n; ++m) {
                if (out.animations[m] == a) {
                    out.weights[m] += w;
                    merged = true;
                }
            }
            if (!merged) {
                out.animations[n] = a;
                out.weights[n++] = w;
            }
            total += w;
        }
    }
    if (total <= 0) {
        out = {};
        out.animations[0] = seq.animation;
        out.weights[0] = seq.animation >= 0 ? 1.0f : 0.0f;
        return out;
    }
    for (float& w : out.weights) {
        w /= total;
    }
    return out;
}

float sequence_duration(const MdlFile& file, const MdlSequence& seq) {
    if (seq.animation < 0 || static_cast<std::size_t>(seq.animation) >= file.animations.size()) {
        return 0;
    }
    const auto& a = file.animations[static_cast<std::size_t>(seq.animation)];
    return a.frame_count > 1 && a.fps > 0 ? static_cast<float>(a.frame_count - 1) / a.fps : 0.0f;
}

float sequence_duration(const MdlFile& file, const MdlSequence& seq, std::span<const float> params) {
    const BlendSample sample = blend_sample(file, seq, params);
    float cps = 0;
    for (std::size_t k = 0; k < sample.animations.size(); ++k) {
        const std::int32_t a = sample.animations[k];
        if (a < 0 || static_cast<std::size_t>(a) >= file.animations.size() || sample.weights[k] <= 0) {
            continue;
        }
        const auto& anim = file.animations[static_cast<std::size_t>(a)];
        if (anim.frame_count > 1 && anim.fps > 0) {
            cps += sample.weights[k] * anim.fps / static_cast<float>(anim.frame_count - 1);
        }
    }
    return cps > 0 ? 1.0f / cps : sequence_duration(file, seq);
}

float sequence_ground_speed(const MdlFile& file, const MdlSequence& seq, std::span<const float> params) {
    const BlendSample sample = blend_sample(file, seq, params);
    float x = 0, y = 0;
    for (std::size_t k = 0; k < sample.animations.size(); ++k) {
        const std::int32_t a = sample.animations[k];
        if (a < 0 || static_cast<std::size_t>(a) >= file.animations.size() || sample.weights[k] <= 0) {
            continue;
        }
        const auto& moves = file.animations[static_cast<std::size_t>(a)].movements;
        if (!moves.empty()) {
            x += sample.weights[k] * moves.back().displacement[0];
            y += sample.weights[k] * moves.back().displacement[1];
        }
    }
    const float duration = sequence_duration(file, seq, params);
    return duration > 0 ? std::sqrt(x * x + y * y) / duration : 0.0f;
}

float sequence_ground_speed(const MdlFile& file, const MdlSequence& seq) {
    const float duration = sequence_duration(file, seq);
    if (duration <= 0) {
        return 0;
    }
    // Each movement piece's displacement is from the start of the animation:
    // the last one's is the whole.
    const auto& moves = file.animations[static_cast<std::size_t>(seq.animation)].movements;
    if (moves.empty()) {
        return 0;
    }
    const auto& d = moves.back().displacement;
    return std::sqrt(d[0] * d[0] + d[1] * d[1]) / duration;
}

std::size_t pick_weighted(std::span<const int> weights, std::uint32_t& seed) {
    std::size_t pick = 0;
    int total = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const int weight = weights[i] < 0 ? -weights[i] : weights[i];
        total += weight;
        seed = seed * 1664525u + 1013904223u;
        // RandomInt(0, total - 1) < weight (each weight-0 one taking the place while the sum is 0).
        if (total == 0 || static_cast<int>((seed >> 8) % static_cast<std::uint32_t>(total)) < weight) {
            pick = i;
        }
    }
    return pick;
}

std::array<float, 3> sequence_root_motion(const MdlFile& file, const MdlSequence& seq, float cycle) {
    if (seq.animation < 0 || static_cast<std::size_t>(seq.animation) >= file.animations.size()) {
        return {};
    }
    const auto& a = file.animations[static_cast<std::size_t>(seq.animation)];
    if (a.movements.empty() || a.frame_count < 2) {
        return {};
    }
    const float frame = std::clamp(cycle, 0.0f, 1.0f) * static_cast<float>(a.frame_count - 1);
    std::array<float, 3> from{};
    float from_frame = 0;
    for (const auto& m : a.movements) {
        const auto end = static_cast<float>(m.end_frame);
        if (frame <= end || &m == &a.movements.back()) {
            const float t = end > from_frame ? std::clamp((frame - from_frame) / (end - from_frame), 0.0f, 1.0f) : 1.0f;
            return {from[0] + (m.displacement[0] - from[0]) * t, from[1] + (m.displacement[1] - from[1]) * t,
                    from[2] + (m.displacement[2] - from[2]) * t};
        }
        from = m.displacement;
        from_frame = end;
    }
    return from;
}

std::vector<MdlBonePose> sample_sequence(const MdlFile& file, std::size_t sequence, float cycle,
                                         std::span<const float> params) {
    const MdlSequence& seq = file.sequences.at(sequence);
    const BlendSample sample = blend_sample(file, seq, params);
    std::vector<MdlBonePose> out;
    float accumulated = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        if (sample.animations[k] < 0 || sample.weights[k] <= 0) {
            continue;
        }
        const auto index = static_cast<std::size_t>(sample.animations[k]);
        const auto& anim = file.animations[index];
        std::vector<MdlBonePose> pose;
        if (anim.frame_count <= 1) {
            pose = file.sample_animation(index, 0);
        } else {
            const float frame = std::clamp(cycle, 0.0f, 1.0f) * static_cast<float>(anim.frame_count - 1);
            const auto f0 = std::min(static_cast<std::uint32_t>(frame), anim.frame_count - 2);
            const float t = frame - static_cast<float>(f0);
            pose = file.sample_animation(index, f0);
            const auto next = file.sample_animation(index, f0 + 1);
            for (std::size_t b = 0; b < pose.size(); ++b) {
                pose[b] = blend(pose[b], next[b], t);
            }
        }
        if (out.empty()) {
            out = std::move(pose);
        } else {
            // Running weighted average: blend toward the new pose by its share so far.
            const float share = sample.weights[k] / (accumulated + sample.weights[k]);
            for (std::size_t b = 0; b < out.size(); ++b) {
                out[b] = blend(out[b], pose[b], share);
            }
        }
        accumulated += sample.weights[k];
    }
    if (out.empty()) {
        out = formats::mdl_bind_pose(file.bones);
    }
    return out;
}

AnimationPlayer::AnimationPlayer(std::vector<formats::MdlBone> bones) : bones_(std::move(bones)) {}

void AnimationPlayer::play(std::shared_ptr<const MdlFile> file, std::size_t sequence, float time, float cycle_offset) {
    if (!file || sequence >= file->sequences.size()) {
        return;
    }
    const float fade = tracks_.empty() ? 0.0f : std::max(file->sequences[sequence].fade_in, 0.0f);
    const float duration = sequence_duration(*file, file->sequences[sequence], pose_values(*file));
    tracks_.push_back({std::move(file), sequence, time, cycle_offset, fade, time, 1.0f, duration});
}

void AnimationPlayer::retime(Track& t, float time) const {
    const float duration = sequence_duration(*t.file, t.file->sequences[t.sequence], pose_values(*t.file));
    if (duration == t.duration || duration <= 0) {
        return;
    }
    if (t.duration > 0) {
        t.cycle_offset += (time - t.cycle_start) * t.rate / t.duration;
        t.cycle_start = time;
    }
    t.duration = duration;
}

float AnimationPlayer::ground_speed() const {
    if (tracks_.empty()) {
        return 0.0f;
    }
    const Track& t = tracks_.back();
    return sequence_ground_speed(*t.file, t.file->sequences[t.sequence], pose_values(*t.file));
}

void AnimationPlayer::set_pose_parameter(std::string_view name, float value) {
    params_[lower(name)] = value;
}

void AnimationPlayer::set_rate(float time, float rate) {
    if (tracks_.empty()) {
        return;
    }
    Track& t = tracks_.back();
    retime(t, time);
    if (t.duration > 0) {
        t.cycle_offset += (time - t.cycle_start) * t.rate / t.duration;
    }
    t.cycle_start = time;
    t.rate = rate;
}

float AnimationPlayer::track_cycle(const Track& track, float time) const {
    const MdlSequence& seq = track.file->sequences[track.sequence];
    const float duration = track.duration > 0 ? track.duration : sequence_duration(*track.file, seq);
    if (duration <= 0) {
        return 0;
    }
    const float c = track.cycle_offset + (time - track.cycle_start) * track.rate / duration;
    if (seq.flags & formats::sequence_flags::Looping) {
        return c - std::floor(c);
    }
    return std::clamp(c, 0.0f, 1.0f);
}

float AnimationPlayer::cycle(float time) const {
    return tracks_.empty() ? 0.0f : track_cycle(tracks_.back(), time);
}

std::optional<AnimationPlayer::Current> AnimationPlayer::current() const {
    if (tracks_.empty()) {
        return std::nullopt;
    }
    const Track& t = tracks_.back();
    return Current{t.file.get(), t.sequence,
                   (t.file->sequences[t.sequence].flags & formats::sequence_flags::Looping) != 0};
}

void AnimationPlayer::rename_bones(const MdlFile* file, std::string from, std::string to) {
    renames_[file] = {std::move(from), std::move(to)};
    bone_maps_.erase(file);
}

const std::vector<int>& AnimationPlayer::bone_map(const MdlFile& file) {
    auto [it, inserted] = bone_maps_.try_emplace(&file);
    if (inserted && renames_.count(&file)) {
        const auto& [from, to] = renames_.at(&file);
        it->second.assign(bones_.size(), -1);
        for (std::size_t b = 0; b < bones_.size(); ++b) {
            const std::string& name = bones_[b].name;
            if (name.size() < to.size() || !formats::iequals(std::string_view(name).substr(0, to.size()), to)) {
                continue;
            }
            const std::string theirs = from + name.substr(to.size());
            for (std::size_t a = 0; a < file.bones.size(); ++a) {
                if (formats::iequals(file.bones[a].name, theirs)) {
                    it->second[b] = static_cast<int>(a);
                    break;
                }
            }
        }
    } else if (inserted) {
        it->second.assign(bones_.size(), -1);
        for (std::size_t b = 0; b < bones_.size(); ++b) {
            for (std::size_t a = 0; a < file.bones.size(); ++a) {
                if (formats::iequals(file.bones[a].name, bones_[b].name)) {
                    it->second[b] = static_cast<int>(a);
                    break;
                }
            }
        }
    }
    return it->second;
}

void AnimationPlayer::gesture(std::shared_ptr<const MdlFile> file, std::size_t sequence, float time, float duration) {
    if (!file || sequence >= file->sequences.size()) {
        return;
    }
    const MdlSequence& seq = file->sequences[sequence];
    const float length = duration > 0.0f ? duration : sequence_duration(*file, seq);
    if (length <= 0.0f) {
        return;
    }
    // Source's SetupLayer: blends of 0.2 of the cycle; none for a snapping sequence.
    const float blend = (seq.flags & formats::sequence_flags::Snap) != 0 ? 0.0f : 0.2f;
    gesture_ = Gesture{std::move(file), sequence, time, length, blend, std::nullopt, 0.0f};
}

void AnimationPlayer::end_gesture(float time, float seconds) {
    if (gesture_ && !gesture_->fade_start) {
        gesture_->fade_start = time;
        gesture_->fade = std::max(seconds, 0.0f);
    }
}

float AnimationPlayer::gesture_weight(float cycle, float blend) {
    float w = 1.0f;
    if (blend > 0.0f) {
        if (cycle < blend) {
            w = cycle / blend;
        } else if (cycle > 1.0f - blend) {
            w = (1.0f - cycle) / blend;
        }
    }
    w = std::clamp(w, 0.0f, 1.0f);
    return 3.0f * w * w - 2.0f * w * w * w;
}

std::vector<float> AnimationPlayer::pose_values(const MdlFile& file) const {
    std::vector<float> values(file.pose_parameters.size(), 0.0f);
    for (std::size_t p = 0; p < values.size(); ++p) {
        if (auto it = params_.find(lower(file.pose_parameters[p].name)); it != params_.end()) {
            values[p] = it->second;
        }
    }
    return values;
}

std::vector<MdlBonePose> AnimationPlayer::pose(float time) {
    // Drop tracks hidden under a fully faded-in later one.
    for (std::size_t i = tracks_.size(); i-- > 1;) {
        const Track& t = tracks_[i];
        if (t.fade_in <= 0 || time - t.start >= t.fade_in) {
            tracks_.erase(tracks_.begin(), tracks_.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    std::vector<MdlBonePose> out = formats::mdl_bind_pose(bones_);
    bool first = true;
    for (Track& track : tracks_) {
        retime(track, time); // A move blend turned to another way: that way's pace.
        const MdlFile& file = *track.file;
        const auto sampled = sample_sequence(file, track.sequence, track_cycle(track, time), pose_values(file));
        const float weight = first || track.fade_in <= 0 ? 1.0f : std::clamp((time - track.start) / track.fade_in, 0.0f, 1.0f);
        const auto& map = bone_map(file);
        for (std::size_t b = 0; b < bones_.size(); ++b) {
            if (map[b] >= 0) {
                out[b] = blend(out[b], sampled[static_cast<std::size_t>(map[b])], weight);
            }
        }
        first = false;
    }
    if (gesture_) {
        const Gesture& g = *gesture_;
        const float cycle = (time - g.start) / g.duration;
        const float faded = g.fade_start ? (g.fade > 0.0f ? 1.0f - (time - *g.fade_start) / g.fade : 0.0f) : 1.0f;
        if (cycle >= 1.0f || faded <= 0.0f) {
            gesture_.reset(); // Source's autokill: done at its cycle's end.
        } else if (cycle >= 0.0f) {
            const float weight = gesture_weight(cycle, g.blend) * std::min(faded, 1.0f);
            const auto sampled = sample_sequence(*g.file, g.sequence, cycle, pose_values(*g.file));
            const auto& map = bone_map(*g.file);
            for (std::size_t b = 0; b < bones_.size(); ++b) {
                if (map[b] >= 0) {
                    out[b] = blend(out[b], sampled[static_cast<std::size_t>(map[b])], weight);
                }
            }
        }
    }
    return out;
}

} // namespace openbl::anim
