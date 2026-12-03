#include "openbl/game/melee.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

MeleeAttack make_attack(const std::shared_ptr<const formats::MdlFile>& file, std::size_t index) {
    const formats::MdlSequence& s = file->sequences[index];
    MeleeAttack a;
    a.label = s.label;
    a.directions = s.attack_directions;
    a.next = s.combo_next;
    a.blocked = s.blocked_activity;
    a.window = s.combo_window;
    a.duration = anim::sequence_duration(*file, s);
    a.range = s.melee_range;
    a.sweep = s.melee_sweep;
    a.weight = s.activity_weight;
    a.travel = anim::sequence_root_motion(*file, s, 1.0f)[0];
    a.file = file;
    a.sequence = index;
    for (const formats::MdlMeleeHit& h : s.melee_hits) {
        // The records of value 1 (with 1, 1, -1, -1, -1 after it) mark
        // something else; the others are the striking bones and their reach.
        if (h.value <= 1.0f || h.bone < 0) {
            continue;
        }
        a.hits.push_back(
            {h.start_cycle, h.end_cycle >= h.start_cycle ? h.end_cycle : 1.0f, h.bone, h.value, h.reaction_choices});
    }
    return a;
}

} // namespace

MeleeMoves MeleeMoves::load(const vfs::GameFileSystem& files, const std::string& model, std::string_view weapon) {
    MeleeMoves moves;
    moves.weapon_ = std::string(weapon);
    const std::string ground = "ACT_MELEE_ATTACK_" + std::string(weapon);
    const std::string air = "ACT_MELEE_AIR_ATTACK_" + std::string(weapon);
    // Depth first through the includes, the first sequence of a label
    // counting (as the model's own sequences come first).
    std::vector<std::string> stack{model}, seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto data = files.read(path);
        if (!data) {
            continue;
        }
        std::shared_ptr<const formats::MdlFile> file;
        try {
            file = std::make_shared<const formats::MdlFile>(formats::parse_mdl(*data));
        } catch (const formats::FormatError&) {
            continue;
        }
        for (std::size_t i = 0; i < file->sequences.size(); ++i) {
            const formats::MdlSequence& s = file->sequences[i];
            if (s.animation < 0 || moves.find(s.label)) {
                continue;
            }
            const std::string_view act = s.activity_name;
            const auto begins = [&](std::string_view head) {
                return act.size() >= head.size() && formats::iequals(act.substr(0, head.size()), head);
            };
            if (begins("ACT_BLOCK") || begins("ACT_PREBLOCK") || begins("ACT_DODGE") || begins("ACT_KNOCKBACK")) {
                // All of them (the first of an activity answers it; others
                // by label, as flight_sequence's).
                moves.reactions_.emplace_back(s.activity_name, make_attack(file, i));
                continue;
            }
            const bool on_ground = formats::iequals(s.activity_name, ground);
            const bool in_air = formats::iequals(s.activity_name, air);
            // Combo steps keep their own activity (e.g. a 2COMBO one); keep
            // every attack-like sequence of the weapon for them.
            const bool step = !s.melee_hits.empty() && s.activity_name.find(weapon) != std::string::npos;
            if (!on_ground && !in_air && !step) {
                continue;
            }
            moves.all_.push_back(make_attack(file, i));
            if (on_ground) {
                moves.ground_.push_back(moves.all_.back());
            } else if (in_air) {
                moves.air_.push_back(moves.all_.back());
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(*it);
        }
    }
    return moves;
}

const MeleeAttack* MeleeMoves::find(std::string_view label) const {
    for (const MeleeAttack& a : all_) {
        if (formats::iequals(a.label, label)) {
            return &a;
        }
    }
    return nullptr;
}

std::string_view flight_sequence(std::string_view activity) {
    static constexpr std::pair<std::string_view, std::string_view> kFlights[] = {
        {"ACT_KNOCKBACK_FLYING_INTO_BACK", "knockback_flyinggut_into_back"},
        {"ACT_KNOCKBACK_FLYING_INTO_FORWARD", "knockback_flyinggut_into_front"},
        {"ACT_KNOCKBACK_FLYING_INTO_LEFT", "knockback_flyinggut_into_left"},
        {"ACT_KNOCKBACK_FLYING_INTO_RIGHT", "knockback_flyinggut_into_right"},
        {"ACT_KNOCKBACK_FLYING_IDLE", "knockback_flyinggut_idle"},
        {"ACT_KNOCKBACK_FLYING_LAND", "knockback_flyinggut_land_back"},
        {"ACT_KNOCKBACK_FLYING_WALL_HIT", "knockback_flyinggut_wall_hit"},
        {"ACT_KNOCKBACK_FLYING_WALL_FALL", "knockback_flyinggut_wall_fall"},
        {"ACT_KNOCKBACK_FLYING_WALL_LAND", "knockback_flyinggut_wall_land"},
    };
    for (const auto& [act, label] : kFlights) {
        if (formats::iequals(act, activity)) {
            return label;
        }
    }
    return {};
}

const MeleeAttack* MeleeMoves::reaction(std::string_view activity) const {
    if (const std::string_view label = flight_sequence(activity); !label.empty()) {
        for (const auto& [act, attack] : reactions_) {
            if (formats::iequals(attack.label, label)) {
                return &attack;
            }
        }
    }
    // The weapon's own, the plain one, then the shared ones the weapon
    // classes' activity tables fall back on: the knockbacks some attacks
    // name (ACT_Knockback_biguppercutleft, the Chang brothers') exist only
    // as ACT_KNOCKBACK_BIGUPPERCUTLEFT_MELEESHARED_ONEHAND and _TWOHAND.
    const bool two = weapon_ == "SLEDGEHAMMER" || weapon_ == "BUSHHOOK";
    for (const std::string& name :
         {std::string(activity) + "_" + weapon_, std::string(activity),
          std::string(activity) + (two ? "_MELEESHARED_TWOHAND" : "_MELEESHARED_ONEHAND"),
          std::string(activity) + (two ? "_MELEESHARED_ONEHAND" : "_MELEESHARED_TWOHAND")}) {
        for (const auto& [act, attack] : reactions_) {
            if (formats::iequals(act, name)) {
                return &attack;
            }
        }
    }
    return nullptr;
}

const MeleeAttack* MeleeMoves::choose(std::uint32_t held, bool airborne) const {
    const std::vector<MeleeAttack>& candidates = airborne && !air_.empty() ? air_ : ground_;
    const std::uint32_t moving = held & buttons::Movement;
    const MeleeAttack* none = nullptr;
    const MeleeAttack* ahead = nullptr;
    const MeleeAttack* side = nullptr;
    for (const MeleeAttack& a : candidates) {
        if (a.directions == -1) {
            continue;
        }
        // (Later matches replace earlier ones, as in the original's loop.)
        if (a.directions == 0) {
            none = &a;
            if (moving == 0) {
                return find(a.label);
            }
            continue;
        }
        const std::uint32_t matched = held & static_cast<std::uint32_t>(a.directions);
        if (matched == 0) {
            continue;
        }
        if (matched == moving) {
            return find(a.label);
        }
        if (matched & (buttons::Forward | buttons::Back)) {
            ahead = &a;
        } else if (matched & (buttons::MoveLeft | buttons::MoveRight)) {
            side = &a;
        }
    }
    const MeleeAttack* pick = ahead ? ahead : side ? side : none;
    return pick ? find(pick->label) : nullptr;
}

void MeleeFighter::start(const MeleeAttack& attack, float time) {
    current_ = &attack;
    queued_ = nullptr;
    started_ = time;
    last_start_ = time;
    ++count_;
}

void MeleeFighter::recoil(const MeleeAttack& recoil, float time) {
    current_ = &recoil;
    queued_ = nullptr;
    started_ = time;
    ++count_;
}

void MeleeFighter::attack(const MeleeMoves& moves, std::uint32_t held, bool airborne, float time) {
    if (current_) {
        const float cycle = current_->duration > 0 ? (time - started_) / current_->duration : 1.0f;
        if (!queued_ && !current_->next.empty() && cycle >= current_->window[0] && cycle <= current_->window[1]) {
            queued_ = moves.find(current_->next);
        }
        return;
    }
    if (time - last_start_ < attack_rate) {
        return;
    }
    if (const MeleeAttack* a = moves.choose(held, airborne)) {
        current_ = a;
        started_ = time;
        last_start_ = time;
        ++count_;
    }
}

std::array<float, 2> MeleeFighter::root_velocity(float time, float yaw) const {
    if (!current_ || current_->duration <= 0) {
        return {};
    }
    const formats::MdlSequence& seq = current_->file->sequences[current_->sequence];
    const float cycle = (time - started_) / current_->duration;
    const float step = 1.0f / 60.0f / current_->duration;
    const auto a = anim::sequence_root_motion(*current_->file, seq, std::max(cycle - step, 0.0f));
    const auto b = anim::sequence_root_motion(*current_->file, seq, std::min(cycle + step, 1.0f));
    const float span = (std::min(cycle + step, 1.0f) - std::max(cycle - step, 0.0f)) * current_->duration;
    if (span <= 0) {
        return {};
    }
    const float x = (b[0] - a[0]) / span, y = (b[1] - a[1]) / span;
    const float r = yaw / kDegrees, c = std::cos(r), s = std::sin(r);
    return {c * x - s * y, s * x + c * y};
}

std::vector<MeleeStrike> MeleeFighter::update(const MeleeMoves&, float time, const formats::Vec3& feet, float yaw) {
    std::vector<MeleeStrike> out;
    if (!current_) {
        return out;
    }
    float cycle = current_->duration > 0 ? (time - started_) / current_->duration : 1.0f;
    if (queued_ && cycle >= current_->window[2]) {
        // The combo goes on.
        current_ = queued_;
        queued_ = nullptr;
        started_ = time;
        last_start_ = time;
        ++count_;
        cycle = 0.0f;
    }
    if (cycle >= 1.0f) {
        current_ = nullptr;
        queued_ = nullptr;
        return out;
    }
    std::vector<formats::MdlBonePose> pose;
    std::vector<formats::MdlMatrix> world;
    const float y = yaw / kDegrees;
    const float c = std::cos(y), s = std::sin(y);
    for (const MeleeHitWindow& h : current_->hits) {
        if (cycle < h.start || cycle > h.end) {
            continue;
        }
        if (world.empty()) {
            const std::vector<float> params(current_->file->pose_parameters.size(), 0.0f);
            try {
                pose = anim::sample_sequence(*current_->file, current_->sequence, cycle, params);
                world = formats::mdl_world_transforms(current_->file->bones, pose);
            } catch (const formats::FormatError&) {
                return out;
            }
        }
        if (static_cast<std::size_t>(h.bone) >= world.size()) {
            continue;
        }
        // Model space (x forward, y left) into the world.
        const auto& m = world[static_cast<std::size_t>(h.bone)];
        const float x = m[0][3], ly = m[1][3], z = m[2][3];
        out.push_back({{feet[0] + c * x - s * ly, feet[1] + s * x + c * ly, feet[2] + z}, h.radius, &h});
    }
    return out;
}

} // namespace openbl::game
