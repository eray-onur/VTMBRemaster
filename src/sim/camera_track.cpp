#include "openbl/sim/camera_track.hpp"

#include "classes.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

namespace openbl::sim {
namespace {

constexpr std::size_t kMaxKeys = 1024; // A chain that loops is walked no farther.
constexpr double kDue = 1e-6;
constexpr double kPast = 1e-4; // A cut made ahead is left this far behind (0x10454024).

const CameraKey* key_of(const World& world, EntityId id) {
    const auto* k = dynamic_cast<const CameraKey*>(world.entity(id));
    return k && !k->removed() ? k : nullptr;
}

float distance(const formats::Vec3& a, const formats::Vec3& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

} // namespace

CameraKey::CameraKey(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    roll_ = std::remainder(number("Roll"), 360.0f);
    // A lens outside 18 to 2000 is taken for the widest view (0x100cb750, as coded).
    const float lens = number("FocalLength", 28.2f);
    fov_ = lens < 18.0f || lens > 2000.0f ? 170.0f : fov_of(lens);
    time_control_ = number("TimeControl") != 0;
    move_speed_ = number("MoveSpeed");
    move_time_ = number("MoveTime");
    pause_ = number("Pause");
    rate_in_ = number("RateIn", 1.0f);
    rate_out_ = number("RateOut", 1.0f);
    corner_ = number("Corner") != 0;
}

bool CameraKey::is_track() const {
    return iequals(classname(), "camera_track");
}

float CameraKey::fov_of(float focal_length) {
    if (focal_length <= 8.95f) {
        return 170.0f;
    }
    return std::clamp(4.0f * std::asin(8.95f / focal_length) * 57.29577951308232f, 2.0f, 170.0f);
}

float CameraKey::ease(float f, float rate_out, float rate_in) {
    return rate_out * f + (3.0f - rate_in - 2.0f * rate_out) * f * f + (rate_in + rate_out - 2.0f) * f * f * f;
}

float CameraKey::spline(float a, float b, float c, float d, float s) {
    return 0.5f * (2.0f * b + (c - a) * s + (2.0f * a - 5.0f * b + 4.0f * c - d) * s * s +
                   (3.0f * b - a - 3.0f * c + d) * s * s * s);
}

void CameraKey::activate(World& world) {
    Entity::activate(world);
    CameraKey* next = nullptr;
    if (const std::string_view name = value("NextKey"); !name.empty()) {
        for (const EntityId id : world.find_by_name(name)) {
            if (auto* k = dynamic_cast<CameraKey*>(world.entity(id)); k && k != this) {
                next = k;
                next_ = id;
                k->prev_ = this->id();
                break;
            }
        }
    }
    // A cut: the little time it was given is spent standing, at the next
    // key if that pauses, else at this one; both ends are corners.
    if (time_control_ && move_time_ <= 0.05f) {
        if (move_time_ > 0) {
            if (next && next->pause_ > 0) {
                next->pause_ += move_time_;
            } else if (pause_ > 0) {
                pause_ += move_time_;
            }
        }
        move_time_ = 0;
        corner_ = true;
        if (next) {
            next->corner_ = true;
        }
    }
}

float CameraKey::travel_time(const CameraKey& next, float dist) const {
    if (time_control_) {
        return move_time_;
    }
    const float speed = next.corner_ ? move_speed_ : (move_speed_ + next.move_speed_) * 0.5f;
    return speed > 0 ? dist / speed : 0.0f;
}

std::optional<CameraKey::Sample> CameraKey::sample(const World& world, bool as_target, double time) const {
    const Play& play = plays_[as_target ? 1 : 0];
    if (!play.on) {
        return std::nullopt;
    }
    const auto at = [](const CameraKey& k) { return Sample{k.position(), k.fov_, k.roll_}; };
    double t = time - play.start - pause_;
    if (t < 0) {
        return at(*this);
    }
    const CameraKey* cur = this;
    for (std::size_t n = 0; n < kMaxKeys; ++n) {
        const CameraKey* next = key_of(world, cur->next_);
        if (!next) {
            break;
        }
        const formats::Vec3 a = cur->position(), b = next->position();
        const float dist = distance(a, b);
        const float T = cur->travel_time(*next, dist);
        if (T > t && dist > 0) {
            const float s = ease(static_cast<float>(t / T), cur->rate_out_, next->rate_in_);
            // The spline's outer points: the keys around, unless a corner ends it.
            const CameraKey* before = cur->corner_ ? nullptr : key_of(world, cur->prev_);
            const CameraKey* after = next->corner_ ? nullptr : key_of(world, next->next_);
            const CameraKey& k0 = before ? *before : *cur;
            const CameraKey& k3 = after ? *after : *next;
            const formats::Vec3 p0 = k0.position(), p3 = k3.position();
            Sample out;
            for (std::size_t i = 0; i < 3; ++i) {
                out.position[i] = spline(p0[i], a[i], b[i], p3[i], s);
            }
            out.fov = spline(k0.fov_, cur->fov_, next->fov_, k3.fov_, s);
            out.roll = spline(k0.roll_, cur->roll_, next->roll_, k3.roll_, s);
            return out;
        }
        if (T > 0) {
            t -= T;
        }
        t -= next->pause_;
        cur = next;
        if (t < 0) {
            break;
        }
    }
    return at(*cur);
}

std::vector<CameraKey::Step> CameraKey::schedule(const World& world, double start) const {
    std::vector<Step> steps;
    const auto at = [start](double t) { return start + t; };
    steps.push_back({start, id(), 0, false});
    double t = pause_;
    const CameraKey* cur = this;
    for (std::size_t n = 0; n < kMaxKeys; ++n) {
        const CameraKey* next = key_of(world, cur->next_);
        const bool cut = next && cur->travel_time(*next, distance(cur->position(), next->position())) <= 0;
        steps.push_back({at(t), cur->id(), 1, cut});
        if (!next) {
            break;
        }
        const float dist = distance(cur->position(), next->position());
        const float T = std::max(cur->travel_time(*next, dist), 0.0f);
        // Two keys in one place: the next is reached at once, the time passes all the same.
        steps.push_back({at(dist > 0 ? t + T : t), next->id(), 0, false});
        t += T + next->pause_;
        cur = next;
    }
    steps.push_back({at(t), id(), 2, false});
    return steps;
}

bool CameraKey::has_cut(bool as_target) const {
    const Play& play = plays_[as_target ? 1 : 0];
    const auto made = play.steps.begin() + static_cast<std::ptrdiff_t>(std::min(play.fired, play.steps.size()));
    return play.on && std::any_of(play.steps.begin(), made, [](const Step& s) { return s.cut; });
}

void CameraKey::cut_ahead(World& world, bool as_target) {
    Play& play = plays_[as_target ? 1 : 0];
    std::size_t i = play.fired;
    if (play.on && i < play.steps.size() && play.steps[i].kind == 0) {
        ++i; // On the way to the key.
    }
    if (!play.on || i >= play.steps.size() || !play.steps[i].cut) {
        return;
    }
    // Only a move that is given its time, as none: two keys in one place
    // are no cut here (0x100cc5ce, 0x100cc8ad).
    const auto* key = key_of(world, play.steps[i].key);
    const double left = play.steps[i].time - world.time();
    if (!key || !key->time_control_ || left > kCutAhead) {
        return;
    }
    play.start -= left + kPast;
    for (std::size_t n = play.fired; n < play.steps.size(); ++n) {
        play.steps[n].time -= left + kPast;
    }
    think(world);
}

void CameraKey::play(World& world, bool as_target) {
    Play& play = plays_[as_target ? 1 : 0];
    play.on = true;
    play.start = world.time();
    play.fired = 0;
    play.steps = schedule(world, play.start);
    think(world);
}

void CameraKey::schedule_think(World& world) {
    double next = std::numeric_limits<double>::infinity();
    for (const Play& play : plays_) {
        if (play.on && play.fired < play.steps.size()) {
            next = std::min(next, play.steps[play.fired].time);
        }
    }
    set_next_think(std::isfinite(next) ? std::optional<double>(std::max(next, world.time())) : std::nullopt);
}

void CameraKey::think(World& world) {
    for (std::size_t role = 0; role < plays_.size(); ++role) {
        Play& play = plays_[role];
        if (play.on && play.steps.empty()) {
            play.steps = schedule(world, play.start); // A loaded game's.
        }
        while (play.on && play.fired < play.steps.size() && play.steps[play.fired].time <= world.time() + kDue) {
            if (!world.camera_plays(id(), role == 1)) {
                play.on = false; // The camera has left the track.
                break;
            }
            const Step step = play.steps[play.fired++];
            if (step.kind == 2) {
                fire_output(world, "OnAnimationCompleted", id());
                // Not held at its end, a track gives the camera back, in
                // either role (0x100cc98c: the player's position track, or
                // its target track, being this one): the tutorial's
                // lockpicks shot ends so, its position track held.
                if (number("HoldAtEnd") == 0) {
                    world.restore_camera(0.0f);
                }
            } else if (Entity* key = world.entity(step.key); key && !key->removed()) {
                key->fire_output(world, step.kind == 0 ? "OnReachedKeyframe" : "OnLeavingKeyframe", id());
            }
        }
    }
    schedule_think(world);
}

bool CameraKey::input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) {
    if (!is_track()) {
        return false;
    }
    if (iequals(name, "PlayAsCameraPosition")) {
        world.play_camera(id(), false);
        return true;
    }
    if (iequals(name, "PlayAsCameraTarget")) {
        world.play_camera(id(), true);
        return true;
    }
    if (iequals(name, "RestoreCameraToPlayerControl")) {
        if (world.camera_plays(id(), false)) {
            world.restore_camera(std::strtof(std::string(parameter).c_str(), nullptr));
        }
        return true;
    }
    return false;
}

void CameraKey::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    static constexpr const char* kRoles[] = {"position", "target"};
    for (std::size_t role = 0; role < plays_.size(); ++role) {
        if (plays_[role].on) {
            formats::KvNode& p = formats::add_block(out, kRoles[role]);
            formats::add_number(p, "start", plays_[role].start);
            formats::add_number(p, "fired", static_cast<double>(plays_[role].fired));
        }
    }
}

void CameraKey::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    static constexpr const char* kRoles[] = {"position", "target"};
    for (std::size_t role = 0; role < plays_.size(); ++role) {
        plays_[role] = {};
        if (const formats::KvNode* p = formats::block_of(in, kRoles[role])) {
            plays_[role].on = true;
            plays_[role].start = formats::number_of(*p, "start");
            plays_[role].fired = static_cast<std::size_t>(formats::number_of(*p, "fired"));
        }
    }
}

namespace {

// camera_cinematic (vampire.dll's CBaseCineCam, datadesc 0x105463c0): a
// map's camera. Its keyvalues name a shot ("shotname") and the entities the
// shot's Named points follow ("startent", "endent", "target1", "target2");
// StartShot gives it the player's view and EndShot takes it back, called by
// I/O or by scripts as methods (World::start_shot). Its "point_player"
// (m_bForcePlayerLook, +0x5e8) turns the player toward what the camera
// looks at, but it is read on the camera that runs (0x1006fc56), and
// StartShot copies only m_bDrawPlayer onto that, so a map's never acts.
class CineCamera final : public Entity {
public:
    using Entity::Entity;
    bool input(World& world, std::string_view name, std::string_view, EntityId, EntityId) override {
        if (iequals(name, "StartShot")) {
            world.start_shot(id());
            return true;
        }
        if (iequals(name, "EndShot")) {
            world.end_shot(id());
            return true;
        }
        return false;
    }
};

} // namespace

void add_camera_classes(EntityClasses& classes) {
    classes["camera_track"] = make<CameraKey>();
    classes["camera_keyframe"] = make<CameraKey>();
    classes["camera_cinematic"] = make<CineCamera>();
}

} // namespace openbl::sim
