#include "openbl/game/melee.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/sheriff.hpp"
#include "openbl/sim/world.hpp"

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
    a.dodge = s.dodge_activity;
    a.window = s.combo_window;
    a.duration = anim::sequence_duration(*file, s);
    a.range = s.melee_range;
    a.sweep = s.melee_sweep;
    a.weight = s.activity_weight;
    a.travel = anim::sequence_root_motion(*file, s, 1.0f)[0];
    a.file = file;
    a.sequence = index;
    // Its hit records: at most 20 (MeleeSwingStep reads no more); one whose
    // bone is not in the model strikes nothing.
    for (const formats::MdlMeleeHit& h : s.melee_hits) {
        if (a.hits.size() >= 20) {
            break;
        }
        MeleeHitWindow w;
        w.start = h.start_cycle;
        w.end = h.end_cycle;
        w.bone = h.bone;
        w.a = {h.value, h.params[0], h.params[1]};
        w.b = {h.params[2], h.params[3], h.params[4]};
        w.reactions = h.reaction_choices;
        a.hits.push_back(std::move(w));
    }
    return a;
}

} // namespace

float melee_middle(const std::vector<const MeleeAttack*>& attacks, float least, float most) {
    float sum = 0.0f;
    std::size_t boxes = 0;
    for (const MeleeAttack* a : attacks) {
        for (const std::array<float, 6>& box : a->sweep) {
            sum += (box[0] + box[3]) * 0.5f;
        }
        boxes += a->sweep.size();
    }
    return boxes == 0 ? 0.0f : std::max(std::min(sum / static_cast<float>(boxes), most), least);
}

MeleeMoves MeleeMoves::load(const vfs::GameFileSystem& files, const std::string& model, std::string_view weapon,
                            std::initializer_list<std::string_view> also) {
    MeleeMoves moves;
    moves.weapon_ = std::string(weapon);
    // No weapon: the plain activities (a model naming its attacks by no
    // weapon, as Andrei's beast does: ACT_MELEE_ATTACK), every sequence
    // with hit records a step.
    const std::string tail = weapon.empty() ? std::string() : "_" + std::string(weapon);
    const std::string ground = "ACT_MELEE_ATTACK" + tail;
    const std::string air = "ACT_MELEE_AIR_ATTACK" + tail;
    // Depth first through the includes, the first sequence of a label
    // counting (as the model's own sequences come first).
    std::vector<std::string> stack{model}, seen;
    // The sequences that are none of these by their activity, by label.
    std::vector<std::pair<std::shared_ptr<const formats::MdlFile>, std::size_t>> others;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const std::shared_ptr<const formats::MdlFile> file = files.model(path);
        if (!file) {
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
            const bool asked =
                std::any_of(also.begin(), also.end(), [&](std::string_view a) { return formats::iequals(act, a); });
            if (!on_ground && !in_air && !step && !asked) {
                others.emplace_back(file, i);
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
    // A combo's next attack is named by its label, whatever its activity:
    // the Unofficial Patch's claws (claws_chain_left2_attack_far) have none
    // on all but each chain's first. (By index: a step adds its own next.)
    for (std::size_t k = 0; k < moves.all_.size(); ++k) {
        const std::string next = moves.all_[k].next;
        if (next.empty() || moves.find(next)) {
            continue;
        }
        const auto step = std::find_if(others.begin(), others.end(), [&](const auto& o) {
            return formats::iequals(o.first->sequences[o.second].label, next);
        });
        if (step != others.end()) {
            moves.all_.push_back(make_attack(step->first, step->second));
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

std::vector<const MeleeAttack*> MeleeMoves::of_activity(std::string_view activity) const {
    std::vector<const MeleeAttack*> out;
    for (const MeleeAttack& a : all_) {
        if (a.file && a.sequence < a.file->sequences.size() &&
            formats::iequals(a.file->sequences[a.sequence].activity_name, activity)) {
            out.push_back(&a);
        }
    }
    return out;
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

void MeleeFighter::start(const MeleeAttack& attack, float time, float rate) {
    current_ = &attack;
    queued_ = nullptr;
    started_ = time;
    rate_ = rate > 0.0f ? rate : 1.0f;
    ++count_;
    going_on_ = false;
}

void MeleeFighter::go_on(const MeleeAttack& attack, float time, float rate) {
    const bool same = swing_ == &attack && struck_.size() == attack.hits.size();
    start(attack, time, rate);
    going_on_ = same;
}

void MeleeFighter::recoil(const MeleeAttack& recoil, float time) {
    current_ = &recoil;
    queued_ = nullptr;
    pressed_.reset();
    started_ = time;
    rate_ = 1.0f;
    ++count_;
    going_on_ = false;
}

bool MeleeFighter::attack(const MeleeMoves& moves, std::uint32_t held, bool airborne, float time) {
    if (current_) {
        const float cycle = current_->duration > 0 ? (time - started_) / pass() : 1.0f;
        if (!queued_ && !current_->next.empty() && cycle >= current_->window[0] && cycle <= current_->window[1]) {
            queued_ = moves.find(current_->next);
            return queued_ != nullptr;
        }
        return false;
    }
    if (const MeleeAttack* a = moves.choose(held, airborne)) {
        current_ = a;
        started_ = time;
        rate_ = 1.0f;
        ++count_;
        return true;
    }
    return false;
}

void MeleeFighter::press(const MeleeMoves& moves, std::uint32_t held, bool airborne, float time) {
    pressed_.reset();
    // One already waiting to follow on is all a press can ask for.
    if (!attack(moves, held, airborne, time) && current_ && !queued_) {
        pressed_ = Press{held, airborne, time};
    }
}

std::array<float, 2> MeleeFighter::root_velocity(float time, float yaw) const {
    if (!current_ || current_->duration <= 0) {
        return {};
    }
    const formats::MdlSequence& seq = current_->file->sequences[current_->sequence];
    const float cycle = (time - started_) / pass();
    const float step = 1.0f / 60.0f / pass();
    const auto a = anim::sequence_root_motion(*current_->file, seq, std::max(cycle - step, 0.0f));
    const auto b = anim::sequence_root_motion(*current_->file, seq, std::min(cycle + step, 1.0f));
    const float span = (std::min(cycle + step, 1.0f) - std::max(cycle - step, 0.0f)) * pass();
    if (span <= 0) {
        return {};
    }
    const float x = (b[0] - a[0]) / span, y = (b[1] - a[1]) / span;
    const float r = yaw / kDegrees, c = std::cos(r), s = std::sin(r);
    return {c * x - s * y, s * x + c * y};
}

std::array<float, 3> MeleeFighter::root_motion(float from, float to, float yaw) const {
    if (!current_ || current_->duration <= 0) {
        return {};
    }
    const formats::MdlSequence& seq = current_->file->sequences[current_->sequence];
    const float a = std::clamp((from - started_) / pass(), 0.0f, 1.0f);
    const float b = std::clamp((to - started_) / pass(), 0.0f, 1.0f);
    if (b <= a) {
        return {};
    }
    const auto p = anim::sequence_root_motion(*current_->file, seq, a);
    const auto q = anim::sequence_root_motion(*current_->file, seq, b);
    const float x = q[0] - p[0], y = q[1] - p[1];
    const float r = yaw / kDegrees, c = std::cos(r), s = std::sin(r);
    return {c * x - s * y, s * x + c * y, q[2] - p[2]};
}

namespace {

// Each record's segment (a, b) in the world, the attack posed at `cycle`
// (its own sequence, the pose parameters at rest, no layers) standing at
// `feet` facing `yaw`; one of 12 units or less is a point at its middle
// (MeleeSwingStep: ceil(length / 6) points, one if that is below 2). A
// record whose bone is not there: nullopt.
std::vector<std::optional<std::array<formats::Vec3, 2>>> segments(const MeleeAttack& attack, float cycle,
                                                                  const formats::Vec3& feet, float yaw) {
    std::vector<std::optional<std::array<formats::Vec3, 2>>> out(attack.hits.size());
    std::vector<formats::MdlMatrix> world;
    try {
        const std::vector<float> params(attack.file->pose_parameters.size(), 0.0f);
        world = formats::mdl_world_transforms(attack.file->bones,
                                              anim::sample_sequence(*attack.file, attack.sequence, cycle, params));
    } catch (const formats::FormatError&) {
        return out;
    }
    const float y = yaw / kDegrees;
    const float c = std::cos(y), s = std::sin(y);
    for (std::size_t r = 0; r < attack.hits.size(); ++r) {
        const MeleeHitWindow& h = attack.hits[r];
        if (h.bone < 0 || static_cast<std::size_t>(h.bone) >= world.size()) {
            continue;
        }
        const auto& m = world[static_cast<std::size_t>(h.bone)];
        // The bone's space into the model's (x forward, y left), then the world.
        const auto place = [&](const formats::Vec3& p) -> formats::Vec3 {
            const float x = m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3];
            const float ly = m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3];
            const float z = m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3];
            return {feet[0] + c * x - s * ly, feet[1] + s * x + c * ly, feet[2] + z};
        };
        std::array<formats::Vec3, 2> ab{place(h.a), place(h.b)};
        const float length = std::hypot(ab[1][0] - ab[0][0], ab[1][1] - ab[0][1], ab[1][2] - ab[0][2]);
        if (static_cast<int>(std::ceil(length / 6.0f)) < 2) {
            const formats::Vec3 mid{(ab[0][0] + ab[1][0]) * 0.5f, (ab[0][1] + ab[1][1]) * 0.5f,
                                    (ab[0][2] + ab[1][2]) * 0.5f};
            ab = {mid, mid};
        }
        out[r] = ab;
    }
    return out;
}

formats::Vec3 lerp(const formats::Vec3& a, const formats::Vec3& b, float t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

} // namespace

std::vector<MeleeStrike> MeleeFighter::update(const MeleeMoves& moves, float time, const formats::Vec3& feet, float yaw) {
    std::vector<MeleeStrike> out;
    if (pressed_ && (time - pressed_->time > kPressKept ||
                     attack(moves, pressed_->held, pressed_->airborne, time))) {
        pressed_.reset();
    }
    if (!current_) {
        swing_ = nullptr;
        return out;
    }
    float cycle = current_->duration > 0 ? (time - started_) / pass() : 1.0f;
    if (queued_ && cycle >= current_->window[2]) {
        // The combo goes on.
        current_ = queued_;
        queued_ = nullptr;
        started_ = time;
        ++count_;
        cycle = 0.0f;
    }
    if (current_ != swing_ || count_ != swing_count_) {
        // A new swing (MeleeSwingUpdate, 0x10346cd0): its segments where
        // they start, nothing struck yet (but by a pass before: go_on).
        swing_ = current_;
        swing_count_ = count_;
        swing_cycle_ = 0.0f;
        swing_time_ = started_;
        swing_feet_ = feet;
        swing_yaw_ = yaw;
        ends_.assign(current_->hits.size(), {feet, feet});
        for (std::size_t r = 0; const auto& ab : segments(*current_, 0.0f, feet, yaw)) {
            if (ab) {
                ends_[r] = *ab;
            }
            ++r;
        }
        if (!std::exchange(going_on_, false)) {
            struck_.assign(current_->hits.size(), {});
            forget_.clear();
        }
    }
    // A record past its stretch in the last update forgets whom it struck
    // only now: the caller weighed that update's strikes, made at its steps
    // before, against whom it had struck then (the original strikes at each
    // step, MeleeSwingUpdate; forgetting at once let a swing's last steps
    // in its stretch land a second blow).
    for (const std::size_t r : forget_) {
        if (r < struck_.size()) {
            struck_[r].clear();
        }
    }
    forget_.clear();
    // From the last step to now, a step each 10 ms at most (ceil(dt x
    // 100)): the cycle, the feet and the facing in between. A record in
    // its stretch over the step (its start at most the step's cycle, its
    // end at least the last's) strikes; one out of it forgets whom it
    // struck. (The original steps 0.1 s ahead of its animation, m_flAnimTime
    // less 0.1; OpenBL strikes where the swing is drawn.)
    const float now = std::min(cycle, 1.0f), before = swing_cycle_;
    const int steps = std::max(1, static_cast<int>(std::ceil((time - swing_time_) * 100.0f - 1e-3f)));
    for (int k = 1; now > before && k <= steps; ++k) {
        const float w = static_cast<float>(k) / static_cast<float>(steps);
        const float c = before + (now - before) * w;
        const float last = before + (now - before) * static_cast<float>(k - 1) / static_cast<float>(steps);
        if (c <= 0.0f) {
            continue;
        }
        const auto at = segments(*current_, c, lerp(swing_feet_, feet, w),
                                 swing_yaw_ + std::remainder(yaw - swing_yaw_, 360.0f) * w);
        for (std::size_t r = 0; r < current_->hits.size(); ++r) {
            const MeleeHitWindow& h = current_->hits[r];
            if (!at[r]) {
                continue;
            }
            const std::array<formats::Vec3, 2> was = ends_[r], is = *at[r];
            ends_[r] = is;
            if (!(h.start <= c && h.end >= last)) {
                if (last > h.end) {
                    if (std::find(forget_.begin(), forget_.end(), r) == forget_.end()) {
                        forget_.push_back(r);
                    }
                } else {
                    struck_[r].clear();
                }
                continue;
            }
            MeleeStrike s;
            s.hit = &h;
            s.record = r;
            const float length = std::hypot(is[1][0] - is[0][0], is[1][1] - is[0][1], is[1][2] - is[0][2]);
            const int points = std::max(1, static_cast<int>(std::ceil(length / 6.0f)));
            for (int i = 0; i < points; ++i) {
                // B's end first, to A's (the last).
                const float t = points > 1 ? 1.0f - static_cast<float>(i) / static_cast<float>(points - 1) : 0.0f;
                s.rays.push_back({lerp(was[0], was[1], t), lerp(is[0], is[1], t)});
            }
            s.mins = s.maxs = is[0];
            for (const formats::Vec3& p : {is[1], was[0], was[1]}) {
                for (int i = 0; i < 3; ++i) {
                    s.mins[static_cast<std::size_t>(i)] = std::min(s.mins[static_cast<std::size_t>(i)], p[static_cast<std::size_t>(i)]);
                    s.maxs[static_cast<std::size_t>(i)] = std::max(s.maxs[static_cast<std::size_t>(i)], p[static_cast<std::size_t>(i)]);
                }
            }
            out.push_back(std::move(s));
        }
        if (c >= 1.0f) {
            break;
        }
    }
    swing_cycle_ = std::max(now, before);
    swing_time_ = time;
    swing_feet_ = feet;
    swing_yaw_ = yaw;
    if (cycle >= 1.0f) {
        current_ = nullptr;
        queued_ = nullptr;
    }
    return out;
}

bool MeleeFighter::struck(const MeleeStrike& strike, std::uint32_t victim) const {
    return strike.record < struck_.size() &&
           std::find(struck_[strike.record].begin(), struck_[strike.record].end(), victim) != struck_[strike.record].end();
}

void MeleeFighter::mark_struck(const MeleeStrike& strike, std::uint32_t victim, bool all) {
    if (!swing_ || !strike.hit) {
        return;
    }
    for (std::size_t r = 0; r < struck_.size() && r < swing_->hits.size(); ++r) {
        const MeleeHitWindow& h = swing_->hits[r];
        if (all || (h.start <= strike.hit->end && h.end >= strike.hit->start)) {
            if (std::find(struck_[r].begin(), struck_[r].end(), victim) == struck_[r].end()) {
                struck_[r].push_back(victim);
            }
        }
    }
}

bool blow_throws(const std::array<std::vector<std::string>, 4>& reactions) {
    return std::any_of(reactions.begin(), reactions.end(), [](const std::vector<std::string>& side) {
        return std::any_of(side.begin(), side.end(), [](const std::string& activity) {
            return std::string_view(activity).starts_with("ACT_KNOCKBACK_FLYING_INTO");
        });
    });
}

std::string stagger_for(std::string_view activity) {
    constexpr std::string_view kThrow = "ACT_KNOCKBACK_FLYING_INTO";
    return activity.starts_with(kThrow) ? "ACT_KNOCKBACK_NORMAL_HIGH" + std::string(activity.substr(kThrow.size()))
                                        : std::string(activity);
}

void Guard::update(bool down, float time) {
    if (down && !down_) {
        raised_.reset();
        if (time - let_go_ >= kRest) {
            raised_ = time;
        }
    } else if (!down && down_) {
        let_go_ = time;
    }
    down_ = down;
}

GuardedBlow guard_blow(sim::DefenderReaction reaction, bool timed, bool giant, bool firm) {
    if (giant) {
        return {};
    }
    if (timed) {
        return {true, !firm, sim::DefenderReaction::Block};
    }
    return {sim::avoids(reaction), false, reaction};
}

bool strikes_through_guards(std::string_view classname) {
    return sim::werewolf_class(classname) || sim::gargoyle_class(classname) || sim::hengeyokai_class(classname) ||
           sim::manbat_class(classname) || sim::andrei_blood_class(classname) ||
           sim::tzimisce_creation_class(classname) || sim::tzimisce_headclaw_class(classname) ||
           sim::ming_xiao_class(classname) || sim::ming_xiao_tentacle_class(classname);
}

std::array<std::vector<std::string>, 4> staggers(std::array<std::vector<std::string>, 4> reactions) {
    for (std::vector<std::string>& side : reactions) {
        for (std::string& activity : side) {
            activity = stagger_for(activity);
        }
    }
    return reactions;
}

std::optional<formats::Vec3> strike_meets_box(const MeleeStrike& strike, const formats::Vec3& mins,
                                              const formats::Vec3& maxs) {
    for (const auto& [from, to] : strike.rays) {
        // A ray through the box (slabs), or starting in it.
        float enter = 0.0f, leave = 1.0f;
        bool misses = false;
        for (std::size_t i = 0; i < 3 && !misses; ++i) {
            const float d = to[i] - from[i];
            if (std::abs(d) < 1e-6f) {
                misses = from[i] < mins[i] || from[i] > maxs[i];
                continue;
            }
            float t0 = (mins[i] - from[i]) / d, t1 = (maxs[i] - from[i]) / d;
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            enter = std::max(enter, t0);
            leave = std::min(leave, t1);
            misses = enter > leave;
        }
        if (!misses) {
            return lerp(from, to, enter);
        }
    }
    return std::nullopt;
}

bool strike_overlaps(const MeleeStrike& strike, const formats::Vec3& mins, const formats::Vec3& maxs) {
    for (std::size_t i = 0; i < 3; ++i) {
        if (strike.maxs[i] < mins[i] || strike.mins[i] > maxs[i]) {
            return false;
        }
    }
    return true;
}

} // namespace openbl::game
