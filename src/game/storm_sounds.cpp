#include "openbl/game/storm_sounds.hpp"

#include "openbl/audio/spatial.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace openbl::game {
namespace {

constexpr float kRings[3] = {120.0f, 320.0f, 640.0f};
constexpr float kRingWeights[3] = {1.0f, 0.6f, 0.3f};
constexpr float kRoofReach = 450.0f; // A roof this far up is not heard.

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return c == '\\' ? '/' : static_cast<char>(std::tolower(c));
    });
    return out;
}

// Where place `i` lies from the listener, across the ground.
std::array<float, 2> offset(std::size_t i) {
    if (i == 0) {
        return {0, 0};
    }
    // The middle of each eighth, so that two fall to each side.
    const float turn = (static_cast<float>((i - 1) % 8) + 0.5f) * 3.14159265f / 4.0f;
    const float r = kRings[(i - 1) / 8];
    return {r * std::cos(turn), r * std::sin(turn)};
}

RainPlace look(const sim::World& world, const formats::Vec3& ear, std::size_t i) {
    const formats::BspFile& bsp = world.bsp();
    const auto [dx, dy] = offset(i);
    const sim::EntityId player = world.player() ? world.player()->id() : sim::kNoEntity;
    const auto trace = [&](const formats::Vec3& a, const formats::Vec3& b) {
        return world.trace(a, b, {0, 0, 0}, {0, 0, 0},
                           sim::contents::Solid | sim::contents::Window | sim::contents::Moveable, player);
    };
    // Down to the first outdoor leaf (contents 0x800) with the sky above it,
    // as the rain is drawn (game::RainCover).
    formats::Vec3 p{ear[0] + dx, ear[1] + dy, ear[2] + 1000.0f};
    const float bottom = ear[2] - 500.0f;
    while (p[2] > bottom && (bsp.leafs.empty() || (bsp.leafs[bsp.leaf_at(p)].contents & 0x800) == 0)) {
        p[2] -= 50.0f;
    }
    if (p[2] <= bottom) {
        return {};
    }
    const sim::Trace up = trace(p, {p[0], p[1], p[2] + 16384.0f});
    const auto texinfo = static_cast<std::size_t>(up.texinfo);
    const bool sky = up.fraction >= 1.0f ||
                     (up.texinfo >= 0 && texinfo < bsp.texinfos.size() &&
                      (bsp.texinfos[texinfo].flags & (formats::surf_flags::Sky | formats::surf_flags::Sky2D)) != 0);
    if (up.start_solid || !sky) {
        return {};
    }
    const sim::Trace down = trace(p, {p[0], p[1], bottom});
    if (down.start_solid || down.fraction >= 1.0f) {
        return {};
    }
    RainPlace place;
    place.rained = true;
    place.above = down.end[2] - ear[2];
    const char m = down.texinfo >= 0 ? world.surface(down.texinfo).game_material : 'M'; // A prop's hull: as metal.
    place.hard = m == 'M' || m == 'P' || m == 'V' || m == 'X' || m == 'G' || m == 'Y';
    const sim::Trace way = trace(ear, {down.end[0], down.end[1], down.end[2] + 8.0f});
    place.clear = !way.start_solid && way.fraction >= 0.99f;
    return place;
}

} // namespace

Thunder thunder(float metres, float open) {
    const float shut = 1.0f - std::clamp(open, 0.0f, 1.0f);
    Thunder t;
    t.delay = metres / 343.0f;
    t.gain = 0.45f * std::pow(800.0f / std::max(metres, 800.0f), 0.6f) * (1.0f - 0.7f * shut);
    // The highs are lost on the way, and to the walls.
    t.muffle = std::clamp(0.1f + 0.1f * metres / 1000.0f + 0.45f * shut, 0.0f, 0.95f);
    return t;
}

RainHeard StormSounds::rain_heard(const Places& places) {
    RainHeard out;
    std::array<float, 4> clear{}, through{};
    float open = 0, all = 0;
    const float whole = 2.0f * (kRingWeights[0] + kRingWeights[1] + kRingWeights[2]); // A side's.
    for (std::size_t i = 1; i < kPlaces; ++i) {
        const RainPlace& p = places[i];
        const float w = kRingWeights[(i - 1) / 8];
        const std::size_t side = ((i - 1) % 8) / 2;
        all += w;
        if (p.rained && p.clear) {
            clear[side] += w / whole;
            open += w;
        } else if (p.rained) {
            // Through what is between: less from other floors.
            through[side] += w / whole * std::exp(-std::fabs(p.above) / 300.0f);
        }
    }
    for (std::size_t s = 0; s < 4; ++s) {
        const float dull = 0.25f * through[s];
        out.sides[s].gain = std::min(clear[s] + dull, 1.0f);
        out.sides[s].muffle = clear[s] + dull > 0.0f ? 0.75f * dull / (clear[s] + dull) : 0.0f;
    }
    out.open = std::sqrt(open / all); // Half shut in is still mostly out.
    const RainPlace& over = places[0];
    if (over.rained && !over.clear && over.above > 0.0f && over.above < kRoofReach) {
        out.roof.gain = 0.8f * (1.0f - over.above / kRoofReach);
        out.roof.muffle = over.hard ? 0.2f : 0.5f;
        out.hard_roof = over.hard;
    }
    return out;
}

bool StormSounds::replaces(std::string_view path) {
    const std::string p = lower(path);
    return p.ends_with("rain_light_loop.wav") || p.ends_with("weather/rain1.wav");
}

float StormSounds::between(float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(random_);
}

const StormSounds::State& StormSounds::update(const sim::World& world, const Listener& l, float dt) {
    state_.claps.clear();
    const bool fresh = &world != world_;
    if (fresh) {
        world_ = &world;
        pending_.reset();
        quiet_ = 0;
        state_.thunders = 0;
        flashes_.clear();
        for (const sim::EntityId id : world.find_by_class("env_sprite")) {
            const sim::Entity* e = world.entity(id);
            if (e && lower(e->value("model")).find("lightningglow") != std::string::npos) {
                flashes_.push_back(id);
            }
        }
        lit_.assign(flashes_.size(), true); // One already on is no new flash.
    }
    // How hard it rains, as the enhanced rain takes it.
    float rain = 0;
    for (const sim::EntityId id : world.ids_of<sim::EnvParticle>()) {
        const auto* e = static_cast<const sim::EnvParticle*>(world.entity(id));
        if (e && !e->removed() && !e->hidden() && e->on() && e->attach_type() == 11) {
            rain = std::max(rain, e->rate_scale_at(world.time()));
        }
    }
    // The Ocean House's inside has a storm of its own.
    for (const auto& [id, sound] : world.sounds()) {
        if (lower(sound.path).ends_with("stormynight.wav")) {
            rain = 0;
        }
    }
    const bool needed = rain > 0.0f || !flashes_.empty();
    const float moved = std::hypot(l.position[0] - at_[0], l.position[1] - at_[1], l.position[2] - at_[2]);
    const bool elsewhere = fresh || moved > 200.0f;
    at_ = l.position;
    if (needed) {
        for (std::size_t n = elsewhere ? kPlaces : 1; n > 0; --n) {
            places_[next_] = look(world, l.position, next_);
            next_ = (next_ + 1) % kPlaces;
        }
    }
    const RainHeard now = needed ? rain_heard(places_) : RainHeard{};
    const float k = elsewhere ? 1.0f : 1.0f - std::exp(-dt / 0.35f);
    const auto ease = [k](RainVoice& v, const RainVoice& to) {
        v.gain += (to.gain - v.gain) * k;
        v.muffle += (to.muffle - v.muffle) * k;
    };
    for (std::size_t s = 0; s < 4; ++s) {
        ease(state_.heard.sides[s], now.sides[s]);
    }
    ease(state_.heard.roof, now.roof);
    state_.heard.hard_roof = now.roof.gain > 0.0f ? now.hard_roof : state_.heard.hard_roof;
    state_.heard.open += (now.open - state_.heard.open) * k;
    state_.rain += (rain - state_.rain) * (fresh ? 1.0f : 1.0f - std::exp(-dt / 0.5f));

    quiet_ = std::max(quiet_ - dt, 0.0f);
    for (std::size_t i = 0; i < flashes_.size(); ++i) {
        const sim::Entity* e = world.entity(flashes_[i]);
        const bool on = e && !e->removed() && !e->hidden();
        if (on && !lit_[i] && !pending_ && quiet_ <= 0.0f) {
            // The maps flash about every other second: thunder follows one
            // of them now and then, the rest being too far off to hear.
            Pending p;
            p.metres = between(700.0f, 3500.0f);
            p.in = thunder(p.metres, 1.0f).delay;
            const auto skies = world.find_by_class("sky_camera"); // They hang in the 3D skybox.
            const sim::Entity* sky = skies.empty() ? nullptr : world.entity(skies.front());
            const formats::Vec3 from = sky ? sky->origin() : l.position;
            const formats::Vec3 to = e->origin();
            const float x = to[0] - from[0], y = to[1] - from[1], len = std::hypot(x, y);
            p.way = len > 1.0f ? formats::Vec3{x / len, y / len, 0.0f} : formats::Vec3{1, 0, 0};
            pending_ = p;
        }
        lit_[i] = on;
    }
    if (pending_ && (pending_->in -= dt) <= 0.0f) {
        const Thunder t = thunder(pending_->metres, state_.heard.open);
        const formats::Vec3& w = pending_->way;
        const audio::Stereo g = audio::pan(t.gain, 0.6f * (w[0] * l.right[0] + w[1] * l.right[1]));
        // The short claps near, the long roll far.
        const char* path = pending_->metres > 1800.0f ? "area/santa_monica/thunder_heavy1.wav"
                           : pending_->metres > 1100.0f ? "area/santa_monica/thunder_heavy2.wav"
                                                        : "area/santa_monica/thunder_heavy3.wav";
        state_.claps.push_back({path, 2.0f * g.left, 2.0f * g.right, w[0] * l.forward[0] + w[1] * l.forward[1],
                                between(0.82f, 1.0f), t.muffle});
        ++state_.thunders;
        pending_.reset();
        quiet_ = between(8.0f, 22.0f);
    }
    return state_;
}

} // namespace openbl::game
