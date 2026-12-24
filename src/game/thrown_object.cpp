#include "openbl/game/thrown_object.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbl::game {

namespace {

struct Box {
    formats::Vec3 middle{}, half{};
};

// A body's box in the world.
Box body_box(const sim::PhysicsProps::Body& b) {
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (std::size_t c = 0; c < b.points.size(); ++c) {
        const formats::Vec3 v = sim::PhysicsProps::corner(b, c);
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], v[k]);
            hi[k] = std::max(hi[k], v[k]);
        }
    }
    Box box;
    for (int k = 0; k < 3; ++k) {
        box.middle[k] = (lo[k] + hi[k]) * 0.5f;
        box.half[k] = (hi[k] - lo[k]) * 0.5f;
    }
    return box;
}

} // namespace

void ThrownObject::start(sim::World& world, sim::EntityId object, float least) {
    stop(world);
    const sim::PhysicsProps::Body* b = world.physics().body(object);
    if (!b || b->points.empty()) {
        return;
    }
    object_ = object;
    at_ = world.time();
    least_ = least;
    speed_ = std::hypot(b->v[0], b->v[1], b->v[2]);
    was_ = from_ = body_box(*b).middle;
    world.physics().set_thrown(object, true);
}

void ThrownObject::stop(sim::World& world) {
    if (object_ != sim::kNoEntity) {
        world.physics().set_thrown(std::exchange(object_, sim::kNoEntity), false);
    }
}

int ThrownObject::step(sim::World& world, std::span<const Foe> foes) {
    if (!flying()) {
        return -1;
    }
    const sim::Entity* e = world.entity(object_);
    const sim::PhysicsProps::Body* b = world.physics().body(object_);
    if (!e || e->removed() || !b || b->points.empty() || world.time() - at_ > kFor) {
        stop(world);
        return -1;
    }
    const Box box = body_box(*b);
    from_ = std::exchange(was_, box.middle);
    // As fast as a step before: what it met has stopped it since.
    const float speed = std::hypot(b->v[0], b->v[1], b->v[2]);
    if (std::max(std::exchange(speed_, speed), speed) < least_) {
        stop(world);
        return -1;
    }
    // Its box, moved along from where it was, meeting someone's.
    const float way = std::hypot(box.middle[0] - from_[0], box.middle[1] - from_[1], box.middle[2] - from_[2]);
    const int steps = std::clamp(static_cast<int>(way / 8.0f) + 1, 1, 16);
    for (std::size_t n = 0; n < foes.size(); ++n) {
        const formats::Vec3 p = foes[n].feet(), mins = foes[n].mins(), maxs = foes[n].maxs();
        for (int i = 1; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            bool in = true;
            for (int k = 0; k < 3 && in; ++k) {
                const float c = from_[k] + (box.middle[k] - from_[k]) * t, half = box.half[k] + 2.0f;
                in = c + half > p[k] + mins[k] && c - half < p[k] + maxs[k];
            }
            if (in) {
                stop(world);
                return static_cast<int>(n);
            }
        }
    }
    return -1;
}

} // namespace openbl::game
