#include "openbl/game/hungry_hearts.hpp"

#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/frenzy.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbl::game {
namespace {

constexpr float kChest = 48.0f; // Over the feet.

float away(const sim::Entity& e, const sim::Player& p) {
    const formats::Vec3 a = e.position(), b = p.feet();
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

} // namespace

float HungryHearts::hunger(const sim::World& world) {
    const sim::Player* p = world.player();
    const sim::Character* c = p ? p->character() : nullptr;
    if (!c || !c->kindred || p->dead()) {
        return 0.0f;
    }
    constexpr int kLeast = sim::Frenzy::kNeedBlood;
    return static_cast<float>(std::clamp(kLeast - c->current("BloodPool"), 0, kLeast)) / static_cast<float>(kLeast);
}

void HungryHearts::choose(sim::World& world) {
    const sim::Player& p = *world.player();
    std::vector<std::pair<float, sim::EntityId>> near;
    for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->hidden() || e->removed() || !sim::npc_character_class(e->classname())) {
            continue;
        }
        const float d = away(*e, p);
        if (d > kReach) {
            continue;
        }
        const auto [known, fresh] = prey_.try_emplace(id);
        if (fresh) {
            known->second = sim::prey(world, id);
        }
        const sim::Character* c = world.character(id);
        if (known->second && c && !sim::dead(*c) && c->current("BloodPool") > 0) {
            // One that is heard gives way only to one a good deal nearer.
            near.emplace_back(d - (hearts_.contains(id) ? 96.0f : 0.0f), id);
        }
    }
    std::ranges::sort(near);
    near.resize(std::min(near.size(), kMost));
    for (auto& [id, h] : hearts_) {
        h.wanted = std::ranges::any_of(near, [&](const auto& n) { return n.second == id; });
    }
    for (const auto& [d, id] : near) {
        if (!hearts_.contains(id)) {
            Heart h;
            h.pitch = 0.92f + 0.2f * static_cast<float>(id * 37u % 100u) / 99.0f; // Always the same for the same one.
            hearts_.emplace(id, h);
            return; // One at a time: no two begin together.
        }
    }
}

void HungryHearts::update(sim::World& world, bool held, const Afraid& afraid, float dt) {
    if (world_ != &world) {
        stop(nullptr); // The last world took its sounds with it.
        world_ = &world;
    }
    if (dt <= 0.0f) {
        return;
    }
    const sim::Player* p = world.player();
    const float hungry = hunger(world);
    const sim::SoundSchemes& schemes = world.sound_schemes();
    held = held || hungry <= 0.0f || p->feeding() != sim::kNoEntity ||
           (schemes.mood() == sim::SoundSchemes::Mood::Combat && !schemes.hunted());
    next_ -= dt;
    if (held) {
        for (auto& [id, h] : hearts_) {
            h.wanted = false;
        }
        prey_.clear(); // Asked anew the next time.
        next_ = 0.0f;
    } else if (next_ <= 0.0f) {
        next_ = 0.35f;
        choose(world);
    }
    std::erase_if(hearts_, [&](auto& entry) {
        auto& [id, h] = entry;
        const sim::Entity* e = world.entity(id);
        const sim::Character* c = e && !e->removed() ? world.character(id) : nullptr;
        // Dead: it stops where it is.
        h.share = p && c && !sim::dead(*c) ? std::clamp(h.share + (h.wanted ? dt : -dt) / 0.8f, 0.0f, 1.0f) : 0.0f;
        if (h.share <= 0.0f) {
            world.stop_sound(h.sound);
            return true;
        }
        h.fright += std::clamp((afraid && afraid(id) ? 1.0f : 0.0f) - h.fright, -dt / 6.0f, dt / 1.5f);
        const float d = away(*e, *p);
        const float volume = h.share * (0.7f + 0.3f * hungry) * std::clamp((kReach - d) / kReach, 0.0f, 1.0f);
        const float pitch = h.pitch * (1.0f + 0.45f * h.fright);
        if (!h.sound || !world.sound_playing(h.sound)) {
            sim::Sound s;
            s.path = kFile;
            s.source = id;
            s.height = kChest;
            s.volume = volume;
            s.soundlevel = kLevel;
            s.pitch = pitch;
            s.loop = true;
            h.sound = world.start_sound(std::move(s));
        } else {
            world.set_sound_volume(h.sound, volume);
            world.set_sound_pitch(h.sound, pitch);
        }
        return false;
    });
}

void HungryHearts::stop(sim::World* world) {
    if (world && world == world_) {
        for (const auto& [id, h] : hearts_) {
            world->stop_sound(h.sound);
        }
    }
    hearts_.clear();
    prey_.clear();
    next_ = 0.0f;
    world_ = nullptr;
}

std::vector<sim::EntityId> HungryHearts::heard() const {
    std::vector<sim::EntityId> out;
    for (const auto& [id, h] : hearts_) {
        if (h.sound) {
            out.push_back(id);
        }
    }
    return out;
}

} // namespace openbl::game
