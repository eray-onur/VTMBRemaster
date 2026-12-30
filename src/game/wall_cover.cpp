#include "openbl/game/wall_cover.hpp"

#include "openbl/game/npc_actions.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace openbl::game {
namespace {

using formats::Vec3;

constexpr float kDegrees = 57.29577951308232f;
constexpr float kHalf = 16.0f; // The player's box, across.
constexpr float kStandTall = 72.0f, kStep = 18.0f;
constexpr float kChest = 40.0f, kHead = 62.0f;
// How much deeper than its face a wall may step and be one wall still: a
// pillar's slab, its corner a hand behind it.
constexpr float kStepped = 24.0f;
constexpr float kBehind = 30.0f; // The wall must run this far back from its end.
constexpr float kSpeed = 200.0f, kTurn = 720.0f;
const Vec3 kLo{-kHalf, -kHalf, 0}, kHi{kHalf, kHalf, kStandTall};

Vec3 along(const Vec3& a, const Vec3& d, float by) { return {a[0] + d[0] * by, a[1] + d[1] * by, a[2] + d[2] * by}; }
Vec3 up(const Vec3& a, float by) { return {a[0], a[1], a[2] + by}; }
Vec3 facing(float yaw) { return {std::cos(yaw / kDegrees), std::sin(yaw / kDegrees), 0}; }
// To the side a wall ends, of one who faces it along `f`.
Vec3 aside(const Vec3& f, bool left) { return left ? Vec3{-f[1], f[0], 0} : Vec3{f[1], -f[0], 0}; }
float eased(float t) { return t * t * (3.0f - 2.0f * t); }
float turn(float from, float to) { return std::remainder(to - from, 360.0f); }

// Whether the wall hides who stands at `at`, `off` from it, facing it along
// `f`: something that stops a bullet, no further than a step in its face,
// before chest and head.
bool hidden(const Vec3& at, const Vec3& f, float off, const CoverTrace& trace) {
    for (const float h : {kChest, kHead}) {
        const Vec3 from = up(at, h);
        const CoverHit t = trace(from, along(from, f, off + kStepped), {}, {}, true);
        if (t.fraction >= 1.0f || t.start_solid) {
            return false;
        }
    }
    return true;
}

// Room to lean out from `spot`, and to look past the wall there.
bool open_beside(const CoverSpot& spot, const CoverTrace& trace) {
    const Vec3 f = facing(spot.yaw), s = aside(f, spot.left);
    const Vec3 lo{-5, -5, -5}, hi{5, 5, 5};
    const Vec3 eye = up(spot.feet, 64.0f - WallCover::kLeanDown);
    const Vec3 out = along(eye, s, WallCover::kLeanSide + (spot.left ? WallCover::kStepLeft : WallCover::kStepRight) + 4.0f);
    if (trace(eye, out, lo, hi, true).fraction < 1.0f) {
        return false;
    }
    return trace(out, along(out, f, spot.off + 32.0f), {-2, -2, -2}, {2, 2, 2}, true).fraction >= 1.0f;
}

bool same(std::string_view a, std::string_view b) { return a == b; }

} // namespace

float cover_outward(const CoverSpot& spot, float yaw) {
    const float off = turn(spot.yaw, yaw); // To the left.
    return spot.left ? off : -off;
}

std::optional<CoverSpot> find_wall_cover(const Vec3& feet, float yaw, const CoverTrace& trace,
                                         std::optional<bool> side) {
    std::vector<std::pair<Vec3, float>> seen; // The walls looked at: normal, and distance from the origin.
    std::optional<CoverSpot> best;
    float best_score = 1e9f;
    const Vec3 chest = up(feet, kChest);
    for (int i = 0; i < 24; ++i) {
        const Vec3 ray = facing(yaw + 15.0f * static_cast<float>(i));
        const float reach = WallCover::kReach + kHalf;
        const CoverHit met = trace(chest, along(chest, ray, reach), {}, {}, true);
        const float flat = std::hypot(met.normal[0], met.normal[1]);
        if (met.fraction >= 1.0f || met.start_solid || flat < 0.95f) {
            continue; // Nothing, or no upright wall.
        }
        const Vec3 n{met.normal[0] / flat, met.normal[1] / flat, 0};
        const Vec3 at = along(chest, ray, reach * met.fraction);
        const float plane = at[0] * n[0] + at[1] * n[1];
        // (The same face met again further along is looked at again: another
        // wall may stand in line with it.)
        if (std::any_of(seen.begin(), seen.end(), [&](const auto& o) {
                return o.first[0] * n[0] + o.first[1] * n[1] > 0.99f && std::abs(o.second - plane) < 2.0f && best;
            })) {
            continue;
        }
        seen.emplace_back(n, plane);
        CoverSpot spot;
        spot.yaw = std::atan2(-n[1], -n[0]) * kDegrees;
        const Vec3 f{-n[0], -n[1], 0};
        // As close as the player's box, which does not turn, comes to it.
        spot.off = kHalf * (std::abs(n[0]) + std::abs(n[1])) + 1.0f;
        const Vec3 start{at[0] + n[0] * spot.off, at[1] + n[1] * spot.off, feet[2]};
        for (const bool left : {false, true}) {
            if (side && *side != left) {
                continue;
            }
            spot.left = left;
            const float outward = cover_outward(spot, yaw);
            if (outward < WallCover::kFarthestIn || outward > WallCover::kFarthestOut) {
                continue; // It would not hide them from what they look at.
            }
            const Vec3 s = aside(f, left);
            if (!hidden(start, f, spot.off, trace)) {
                continue;
            }
            // Along the wall to its end.
            constexpr float kPace = 4.0f;
            float in = 0.0f, out = -1.0f;
            for (float d = kPace; d <= 2.0f * WallCover::kReach; d += kPace) {
                const Vec3 a = up(along(start, s, d - kPace), kChest), b = up(along(start, s, d), kChest);
                if (trace(a, b, {}, {}, true).fraction < 1.0f) {
                    break; // Into a corner.
                }
                if (!hidden(along(start, s, d), f, spot.off, trace)) {
                    out = d;
                    break;
                }
                in = d;
            }
            if (out < 0.0f) {
                continue;
            }
            for (int k = 0; k < 5; ++k) {
                const float mid = (in + out) * 0.5f;
                (hidden(along(start, s, mid), f, spot.off, trace) ? in : out) = mid;
            }
            // The place, on its floor, with room to stand: back from the wall
            // where it juts out beside its end (a step in it), and with the
            // wall running on far enough beside it.
            const float off = spot.off;
            bool stands = false;
            for (float back = 0.0f; back <= kStepped && !stands; back += 4.0f) {
                const Vec3 end = along(along(start, s, in), f, -back);
                bool runs = true;
                for (float d = 2.0f; d <= kBehind && runs; d += 7.0f) {
                    runs = hidden(along(end, s, -d), f, off + back, trace);
                }
                const Vec3 place = along(end, s, -WallCover::kInside);
                const CoverHit floor = trace(up(place, kStep), up(place, -kStep), kLo, kHi, false);
                stands = runs && !floor.start_solid && floor.fraction < 1.0f && floor.normal[2] >= 0.7f;
                if (stands) {
                    spot.off = off + back;
                    spot.feet = up(place, kStep - 2.0f * kStep * floor.fraction);
                }
            }
            if (!stands) {
                spot.off = off;
                continue;
            }
            const float far = std::hypot(spot.feet[0] - feet[0], spot.feet[1] - feet[1]);
            const CoverSpot found = spot;
            spot.off = off; // (The other side's look begins at the wall.)
            if (far > WallCover::kReach || !open_beside(found, trace)) {
                continue;
            }
            // The way there, straight, or over a step.
            const auto way = [&](float raised) {
                const CoverHit t = trace(up(feet, raised), up(found.feet, raised), kLo, kHi, false);
                return t.fraction >= 1.0f && !t.start_solid;
            };
            if (!way(1.0f) && !way(kStep)) {
                continue;
            }
            // Near, and with what is looked at past the end: from straight
            // at the wall to well along it.
            const float aside_by = std::max({0.0f, -10.0f - outward, outward - 70.0f});
            const float score = far + aside_by * 1.5f;
            if (score < best_score) {
                best_score = score;
                best = found;
            }
        }
    }
    return best;
}

bool wall_cover_holds(const CoverSpot& spot, const CoverTrace& trace) {
    return hidden(spot.feet, facing(spot.yaw), spot.off, trace) && open_beside(spot, trace);
}

CoverMoves cover_moves(std::string_view item, bool left, bool female, const ActivitySet& have) {
    std::vector<std::string> sets = player_weapon_tables(item);
    if (sets.empty()) {
        return {};
    }
    // Then those of a gun held alike.
    const bool long_gun = std::any_of(sets.begin(), sets.end(), [](const std::string& t) {
        return same(t, "TWOHANDED") || same(t, "SUBMACHINEGUN") || same(t, "FLAMETHROWER") || same(t, "STEYR");
    });
    for (const char* other : long_gun ? std::array{"TWOHANDED", "STEYR", "CROSSBOW"} : std::array{"SMITH", "ANACONDA", "STEYR"}) {
        sets.emplace_back(other);
    }
    const std::vector<std::string> hides = sets;
    if (female && left) {
        // The women's own moves to the left but the Steyr's and the
        // crossbow's are of no use here: they begin out and end where they
        // stand (smith_lean_left_into: the head from 27 units aside to -2).
        std::erase_if(sets, [](const std::string& t) { return !same(t, "STEYR") && !same(t, "CROSSBOW"); });
        sets.emplace_back("STEYR");
    }
    const std::string lean = left ? "ACT_LEAN_LEFT_" : "ACT_LEAN_RIGHT_";
    CoverMoves m;
    for (const std::string& t : sets) {
        const std::string out = lean + "INTO_" + t, aim = lean + "IDLE_" + t, in = lean + "OUTOF_" + t,
                          attack = (left ? "ACT_RANGE_ATTACK_LEANING_LEFT_" : "ACT_RANGE_ATTACK_LEANING_RIGHT_") + t;
        if (have.contains(out) && have.contains(aim) && have.contains(in) && have.contains(attack)) {
            m.out = out;
            m.aim = aim;
            m.in = in;
            m.attack = attack;
            break;
        }
    }
    if (!m) {
        return {};
    }
    std::vector<std::string> idles;
    for (const std::string& t : hides) {
        idles.push_back("ACT_CORNER_COVER_IDLE_" + t);
    }
    m.hidden = first_present(idles, have);
    return m.hidden.empty() ? CoverMoves{} : m;
}

CoverMoves over_cover_moves(std::string_view item, bool low, const ActivitySet& have) {
    std::vector<std::string> sets = player_weapon_tables(item);
    if (sets.empty()) {
        return {};
    }
    const bool long_gun = std::any_of(sets.begin(), sets.end(), [](const std::string& t) {
        return same(t, "TWOHANDED") || same(t, "SUBMACHINEGUN") || same(t, "FLAMETHROWER") || same(t, "STEYR") ||
               same(t, "CROSSBOW");
    });
    for (const char* other : long_gun ? std::array{"TWOHANDED", "STEYR"} : std::array{"PISTOL", "STEYR"}) {
        sets.emplace_back(other);
    }
    // The first set with every one of `names`.
    const auto with = [&](std::initializer_list<const char*> names) {
        for (const std::string& t : sets) {
            if (std::all_of(names.begin(), names.end(), [&](const char* n) { return have.contains(n + t); })) {
                return t;
            }
        }
        return std::string();
    };
    const std::string down = low ? "ACT_CRUNCH_" : "ACT_MIDCRUNCH_";
    const std::string idle = down + "IDLE_", into = down + "INTO_", outof = down + "OUTOF_";
    const std::string hides = with({idle.c_str(), into.c_str(), outof.c_str()});
    const std::string aims = with({"ACT_MIDCROUCH_", "ACT_RANGE_ATTACK_MIDCROUCHED_"});
    if (hides.empty() || aims.empty()) {
        return {};
    }
    CoverMoves m;
    m.hidden = idle + hides;
    m.out = outof + hides;
    m.in = into + hides;
    m.aim = "ACT_MIDCROUCH_" + aims;
    m.attack = "ACT_RANGE_ATTACK_MIDCROUCHED_" + aims;
    return m;
}

bool WallCover::take(const Vec3& feet, float yaw, const CoverTrace& trace) {
    const auto spot = find_wall_cover(feet, yaw, trace);
    if (!spot) {
        return false;
    }
    take(*spot, feet, yaw);
    return true;
}

void WallCover::take(const CoverSpot& spot, const Vec3& feet, float yaw) {
    leave();
    spot_ = spot;
    step_ = Step::Going;
    body_yaw_ = yaw;
    last_ = feet;
}

void WallCover::leave() { *this = WallCover{}; }

Vec3 WallCover::lean() const {
    if (step_ != Step::None && spot_.over) {
        const float d = eased(ducked_);
        return {0, 0, -(spot_.low ? kDownLow : kDownHalf) * d - (step_ == Step::Out ? kDownOut * (1.0f - d) : 0.0f)};
    }
    if (step_ == Step::None || share_ <= 0.0f) {
        return {};
    }
    const float t = eased(share_);
    const Vec3 s = aside(facing(spot_.yaw), spot_.left);
    return {s[0] * kLeanSide * t, s[1] * kLeanSide * t, -kLeanDown * t};
}

Vec3 WallCover::stepped() const {
    if (step_ == Step::None || spot_.over) {
        return {};
    }
    const Vec3 s = aside(facing(spot_.yaw), spot_.left);
    return along({}, s, (spot_.left ? kStepLeft : kStepRight) * eased(share_));
}

bool WallCover::update(const Controls& c, const CoverTrace& trace) {
    drive_ = {};
    if (step_ == Step::None) {
        return false;
    }
    const auto over = [&] {
        leave();
        return false;
    };
    since_ += c.seconds;
    // The keys: away from the wall or out past its end, and the cover is
    // left; the other way along it, to its other end if that is as near (a
    // pillar), else left too; into it, nothing. Not those still held from
    // before it was taken.
    if (c.forward == 0.0f && c.side == 0.0f) {
        keys_up_ = true;
    } else if (keys_up_) {
        const Vec3 f = facing(c.yaw), r = aside(f, false), wall = facing(spot_.yaw), out = aside(wall, spot_.left);
        const float len = std::hypot(c.forward, c.side);
        const Vec3 wish{(f[0] * c.forward + r[0] * c.side) / len, (f[1] * c.forward + r[1] * c.side) / len, 0};
        const float away = -(wish[0] * wall[0] + wish[1] * wall[1]), past = wish[0] * out[0] + wish[1] * out[1];
        if (away > 0.5f || past > 0.7f) {
            return over();
        }
        if (spot_.over && past < -0.7f) {
            return over();
        }
        if (past < -0.7f) {
            const bool was = spot_.left;
            const auto other = find_wall_cover(c.feet, spot_.yaw, trace, !was);
            if (!other || std::abs(turn(other->yaw, spot_.yaw)) > 5.0f) {
                return over();
            }
            const float yaw = body_yaw_;
            leave();
            spot_ = *other;
            step_ = Step::Going;
            body_yaw_ = yaw;
            last_ = c.feet;
        }
    }
    const float outward = cover_outward(spot_, c.yaw);
    if (c.out && (spot_.over ? std::abs(outward) > kFarthestOver : outward > kFarthestOut || outward < kFarthestIn)) {
        return over(); // At what is behind them: a shot as ever.
    }
    check_ += c.seconds;
    if (check_ >= 0.2f) {
        check_ = 0.0f;
        if (spot_.over ? c.gone : !wall_cover_holds(spot_, trace)) {
            return over();
        }
    }

    // To the spot, and kept there; or out of it with the lean.
    const Vec3 to = along(spot_.feet, stepped(), 1.0f);
    const float dx = to[0] - c.feet[0], dy = to[1] - c.feet[1], far = std::hypot(dx, dy);
    if (std::abs(spot_.feet[2] - c.feet[2]) > 2.0f * kStep || far > kReach + kHalf) {
        return over(); // Moved by something else.
    }
    if (far > 0.25f && c.seconds > 0.0f) {
        const float speed = std::min(kSpeed, far / c.seconds);
        drive_ = {dx / far * speed, dy / far * speed};
        const float moved = std::hypot(c.feet[0] - last_[0], c.feet[1] - last_[1]);
        stuck_ = moved < 0.25f * kSpeed * c.seconds && far > 4.0f ? stuck_ + c.seconds : 0.0f;
        if (stuck_ > 0.3f) {
            return over(); // Someone or something in the way.
        }
    } else {
        stuck_ = 0.0f;
    }
    last_ = c.feet;
    if (step_ == Step::Going && far <= 4.0f) {
        step_ = Step::Hidden;
    }

    // Out while a shot is wanted and a little after, else in.
    linger_ = c.out ? kLinger : std::max(linger_ - c.seconds, 0.0f);
    if (step_ == Step::Hidden && c.out) {
        step_ = Step::Out;
    } else if (step_ == Step::Out && linger_ <= 0.0f) {
        step_ = Step::Hidden;
    }
    share_ = step_ == Step::Out ? std::min(share_ + c.seconds / kOutSeconds, 1.0f)
                                : std::max(share_ - c.seconds / kInSeconds, 0.0f);

    const float duck = c.seconds / (step_ == Step::Out ? kOutSeconds : kInSeconds);
    ducked_ = step_ == Step::Hidden ? std::min(ducked_ + duck, 1.0f) : std::max(ducked_ - duck, 0.0f);

    // Facing the wall, and out, somewhat towards what is aimed at: the moves
    // lean to the body's side, so not all the way.
    float want = spot_.yaw;
    if (step_ == Step::Out) {
        const float by = spot_.over ? std::clamp(outward, -60.0f, 60.0f) : std::clamp(outward, -20.0f, 40.0f);
        want += spot_.left ? by : -by;
    }
    body_yaw_ += std::clamp(turn(body_yaw_, want), -kTurn * c.seconds, kTurn * c.seconds);
    return true;
}

} // namespace openbl::game
