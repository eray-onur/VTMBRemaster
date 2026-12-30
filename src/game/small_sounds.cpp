#include "openbl/game/small_sounds.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace openbl::game {
namespace {

using From = SmallSound::From;

// The game's own files. None is a step, a voice, a door or a blow: nothing
// someone sneaking could take for an enemy.
constexpr SmallSound kCreak1{"area/hollywood/asian_theater/structure_creak_1.wav", -26.3f, 2.9f, 0, From::Surface, 2};
constexpr SmallSound kCreak2{"area/hollywood/asian_theater/structure_creak_2.wav", -32.1f, 3.3f, 0, From::Surface, 2};
constexpr SmallSound kCreak3{"area/hollywood/asian_theater/structure_creak_3.wav", -26.9f, 2.4f, 0, From::Surface, 2};
constexpr SmallSound kCreak4{"area/hollywood/asian_theater/structure_creak_4.wav", -28.8f, 4.2f, 0, From::Surface, 2};
constexpr SmallSound kCreak5{"area/hollywood/asian_theater/structure_creak_5.wav", -33.4f, 3.9f, 0, From::Surface, 2};
constexpr SmallSound kCreak6{"area/hollywood/asian_theater/structure_creak_6.wav", -29.7f, 5.4f, 0, From::Surface, 2};
constexpr SmallSound kRattle{"environmental/sewers/pipe rattle.wav", -25.5f, 7.0f, 1.0f, From::Beyond, 2};
constexpr SmallSound kStress{"environmental/sewers/pipe rattle stress.wav", -28.9f, 9.0f, 1.0f, From::Beyond, 3};
constexpr SmallSound kWater{"environmental/sewers/running_pipes.wav", -32.4f, 16.0f, 2.0f, From::Beyond, 3};
constexpr SmallSound kWater5{"environmental/sewers/running_pipes5.wav", -34.8f, 14.0f, 2.0f, From::Beyond, 3};
constexpr SmallSound kWater6{"environmental/sewers/running_pipes6.wav", -24.3f, 14.0f, 2.0f, From::Beyond, 2};
constexpr SmallSound kVent{"environmental/sewers/pipes_air.wav", -38.2f, 10.0f, 3.0f, From::Surface, 4};
constexpr SmallSound kDraught{"area/hollywood/society_of_leopold/draft.wav", -26.8f, 12.0f, 3.0f, From::Surface, 4};
constexpr SmallSound kWindow1{"area/hollywood/giovanni_stronghold/spooky_windows1.wav", -19.3f, 9.5f, 3.0f,
                              From::Beyond, 2};
constexpr SmallSound kWindow2{"area/hollywood/giovanni_stronghold/spooky_windows2.wav", -21.5f, 13.5f, 3.0f,
                              From::Beyond, 2};
constexpr SmallSound kGust1{"environmental/weather/wind_gusts_1.wav", -18.6f, 12.0f, 2.0f, From::Beyond, 3};
constexpr SmallSound kGust2{"environmental/weather/wind_gusts_2.wav", -19.0f, 14.5f, 2.0f, From::Beyond, 3};
constexpr SmallSound kLift{"environmental/machines/service_elevator.wav", -30.2f, 10.5f, 1.0f, From::Beyond, 5};
constexpr SmallSound kLiftFar{"environmental/machines/elevator_operation.wav", -21.6f, 14.0f, 2.5f, From::Beyond, 5};
constexpr SmallSound kFlush{"environmental/interior/toiletflush5.wav", -32.4f, 8.4f, 0, From::Beyond, 2};
constexpr SmallSound kLantern{"environmental/machines/lantern_swing.wav", -27.5f, 8.0f, 2.0f, From::Air, 6};
constexpr SmallSound kPaper1{"area/chinatown/paper_lanterns1.wav", -35.7f, 9.0f, 2.0f, From::Air, 3};
constexpr SmallSound kPaper2{"area/chinatown/paper_lanterns2.wav", -35.7f, 9.0f, 2.0f, From::Air, 3};
constexpr SmallSound kChime1{"area/chinatown/asian_chimes1.wav", -16.0f, 4.0f, 0, From::Beyond, 1};
constexpr SmallSound kChime5{"area/chinatown/asian_chimes5.wav", -13.8f, 4.8f, 0, From::Beyond, 1};
constexpr SmallSound kClock{"environmental/machines/clock_chime_1.wav", -25.3f, 29.0f, 0, From::Beyond, 1};
constexpr SmallSound kRat1{"environmental/animals/rat_single1.wav", -39.7f, 0.3f, 0, From::Floor, 1};
// Too short to be measured: brought near the creaks by their peaks.
constexpr SmallSound kDrip1{"environmental/sewers/drip wet 01.wav", -24.0f, 0.3f, 0, From::Drip, 2};
constexpr SmallSound kDrip2{"environmental/sewers/drip wet 03.wav", -22.0f, 0.2f, 0, From::Drip, 2};
constexpr SmallSound kDrip3{"environmental/sewers/drip dry 01.wav", -26.0f, 0.1f, 0, From::Drip, 2};
constexpr SmallSound kDrip4{"environmental/sewers/drip dry 02.wav", -26.0f, 0.1f, 0, From::Drip, 2};

constexpr SmallSound kMansion[] = {kCreak1, kCreak2, kCreak3,  kCreak4, kCreak5,  kCreak6,
                                   kStress, kWater,  kDraught, kWindow1, kWindow2, kClock};
constexpr SmallSound kTheatre[] = {kCreak1, kCreak2, kCreak3, kCreak4, kCreak5, kCreak6, kDraught, kGust1, kPaper1, kPaper2};
constexpr SmallSound kHotel[] = {kLift, kLiftFar, kWater, kWater5, kStress, kFlush, kVent, kCreak2};
constexpr SmallSound kTower[] = {kLift, kLiftFar, kVent, kWater5, kGust1, kGust2};
constexpr SmallSound kMuseum[] = {kVent, kDraught, kWater5, kStress, kGust2, kCreak2, kCreak5};
constexpr SmallSound kGarage[] = {kDrip1, kDrip2, kDrip3, kDrip4, kRattle, kStress, kWater, kGust1};
constexpr SmallSound kTemple[] = {kLantern, kPaper1, kPaper2, kDraught, kCreak1, kCreak4, kCreak5, kChime1, kChime5};
constexpr SmallSound kUnderTemple[] = {kDrip1, kDrip2, kDrip3, kDrip4, kDraught, kLantern, kWindow2, kCreak6};
constexpr SmallSound kCrypt[] = {kDrip1, kDrip2, kDrip3, kDrip4, kDraught, kDraught, kWindow1, kWindow2, kRat1};
constexpr SmallSound kShop[] = {kWater, kWater5, kStress, kVent, kFlush};

constexpr float kPi = std::numbers::pi_v<float>;

} // namespace

std::optional<PlaceKind> place_kind(std::string_view map) {
    struct Entry {
        std::string_view map;
        PlaceKind kind;
    };
    using enum PlaceKind;
    static constexpr Entry kMaps[] = {
        {"la_malkavian_2", Mansion},   {"la_malkavian_3", Mansion},   {"la_malkavian_4", Mansion},
        {"la_chantry_1", Mansion},     {"sp_giovanni_2a", Mansion},   {"sp_giovanni_2b", Mansion},
        {"hw_chinese_1", Theatre},     {"la_empire_1", Hotel},        {"la_empire_2", Hotel},
        {"la_empire_3", Hotel},        {"la_skyline_1", Hotel},       {"la_ventruetower_1", Tower},
        {"la_ventruetower_1b", Tower}, {"la_ventruetower_2", Tower},  {"la_ventruetower_3", Tower},
        {"la_museum_1", Museum},       {"la_parkinggarage_1", Garage}, {"ch_temple_1", Temple},
        {"ch_temple_2", Temple},       {"ch_temple_3", UnderTemple},  {"ch_temple_4", UnderTemple},
        {"sp_giovanni_3", Crypt},      {"sp_giovanni_4", Crypt},      {"sp_giovanni_5", Crypt},
        {"ch_fishmarket_1", Shop},     {"ch_tsengs_1", Shop},         {"ch_ramen_1", Shop},
        {"hw_redspot_1", Shop},
    };
    const std::string name = formats::normalize_game_path(map);
    const auto it = std::ranges::find(kMaps, std::string_view(name), &Entry::map);
    return it == std::end(kMaps) ? std::nullopt : std::optional(it->kind);
}

std::span<const SmallSound> small_sounds(PlaceKind kind) {
    switch (kind) {
    case PlaceKind::Mansion: return kMansion;
    case PlaceKind::Theatre: return kTheatre;
    case PlaceKind::Hotel: return kHotel;
    case PlaceKind::Tower: return kTower;
    case PlaceKind::Museum: return kMuseum;
    case PlaceKind::Garage: return kGarage;
    case PlaceKind::Temple: return kTemple;
    case PlaceKind::UnderTemple: return kUnderTemple;
    case PlaceKind::Crypt: return kCrypt;
    case PlaceKind::Shop: return kShop;
    }
    return {};
}

std::optional<formats::Vec3> SmallSounds::place(const sim::World& world, const Listener& l, From from) {
    const sim::EntityId player = world.player() ? world.player()->id() : sim::kNoEntity;
    const auto trace = [&](const formats::Vec3& a, const formats::Vec3& b) {
        return world.trace(a, b, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid | sim::contents::Window | sim::contents::Moveable,
                           player);
    };
    const formats::BspFile& bsp = world.bsp();
    const auto sky = [&](const sim::Trace& t) {
        const auto i = static_cast<std::size_t>(t.texinfo);
        return t.fraction >= 1.0f ||
               (t.texinfo >= 0 && i < bsp.texinfos.size() &&
                (bsp.texinfos[i].flags & (formats::surf_flags::Sky | formats::surf_flags::Sky2D)) != 0);
    };
    const formats::Vec3& ear = l.position;
    // Under the open sky a house does not creak.
    if (sky(trace(ear, {ear[0], ear[1], ear[2] + 4096.0f}))) {
        return std::nullopt;
    }
    const float ahead = std::atan2(l.forward[1], l.forward[0]);
    for (int tries = 0; tries < 8; ++tries) {
        // Never where the player looks.
        const float turn = ahead + between(0.25f, 1.75f) * kPi;
        const formats::Vec3 way{std::cos(turn), std::sin(turn), 0.0f};
        const auto along = [&](float d, float up = 0.0f) {
            return formats::Vec3{ear[0] + way[0] * d, ear[1] + way[1] * d, ear[2] + up};
        };
        const sim::Trace t = trace(ear, along(1100.0f));
        if (t.start_solid || (t.fraction < 1.0f && sky(t))) {
            continue;
        }
        const float reach = t.fraction * 1100.0f;
        if (from == From::Beyond) {
            // In the next room, or further: what is there does not matter.
            return along(std::max(reach + 160.0f, 450.0f), between(-40.0f, 160.0f));
        }
        if (reach < 180.0f) {
            continue; // Too near to be small.
        }
        if (from == From::Surface && t.fraction < 1.0f && between(0, 1) < 0.5f) {
            return along(reach - 8.0f);
        }
        // Somewhere over there, up to the ceiling or down from it.
        const formats::Vec3 mid = along(between(0.6f, 0.95f) * reach);
        const sim::Trace up = trace(mid, {mid[0], mid[1], mid[2] + 700.0f});
        if (up.start_solid || sky(up)) {
            continue;
        }
        if (from == From::Surface || from == From::Air) {
            return formats::Vec3{mid[0], mid[1], up.end[2] - (from == From::Air ? 40.0f : 8.0f)};
        }
        const sim::Trace down = trace(mid, {mid[0], mid[1], mid[2] - 400.0f});
        if (down.start_solid || down.fraction >= 1.0f) {
            continue;
        }
        return formats::Vec3{mid[0], mid[1], down.end[2] + 8.0f};
    }
    return std::nullopt;
}

void SmallSounds::start(sim::World& world, const SmallSound& what, const formats::Vec3& at) {
    const float loud = kLoud + (what.from == From::Beyond ? kBeyond : 0.0f) + between(-3.0f, 2.0f);
    what_ = &what;
    at_ = at;
    age_ = 0;
    held_ = 1;
    // What a quiet file lacks at full volume, its sound level makes up.
    const float gain = loud - what.lufs;
    full_ = std::pow(10.0f, std::min(gain, 0.0f) / 20.0f);
    sim::Sound s;
    s.path = what.path;
    s.origin = at;
    s.volume = what.ease > 0.0f ? 0.0f : full_;
    s.soundlevel = kLevel + static_cast<int>(std::lround(std::max(gain, 0.0f)));
    s.pitch = between(0.93f, 1.05f);
    sound_ = world.start_sound(std::move(s));
}

void SmallSounds::stop(sim::World* world) {
    if (world && sound_) {
        world->stop_sound(sound_);
    }
    map_.clear();
    kind_.reset();
    sound_ = 0;
    what_ = nullptr;
    drips_ = 0;
}

void SmallSounds::update(sim::World& world, std::string_view map, const Listener& l, bool held, float dt) {
    if (dt <= 0.0f) {
        return;
    }
    if (map != map_) {
        stop(nullptr); // The last world took its sounds with it.
        map_ = map;
        kind_ = place_kind(map);
        wait_ = between(kLeast * 0.5f, kLeast);
        still_ = 0;
        last_ = l.position;
        started_ = 0;
        recent_.clear();
    }
    if (!kind_) {
        return;
    }
    held = held || world.sound_schemes().mood() != sim::SoundSchemes::Mood::Calm;
    const float dx = l.position[0] - last_[0], dy = l.position[1] - last_[1];
    if (dx * dx + dy * dy > 64.0f * 64.0f) {
        last_ = l.position;
        still_ = 0;
    }
    still_ += dt;
    if (sound_) {
        age_ += dt;
        held_ = std::clamp(held_ + (held ? -dt : dt), 0.0f, 1.0f);
        if (!world.sound_playing(sound_) || (what_->ease > 0.0f && age_ >= what_->seconds) || held_ <= 0.0f) {
            world.stop_sound(sound_);
            sound_ = 0;
        } else {
            const float in = what_->ease > 0.0f
                                 ? std::clamp(std::min(age_, what_->seconds - age_) / what_->ease, 0.0f, 1.0f)
                                 : 1.0f;
            world.set_sound_volume(sound_, full_ * in * held_);
        }
        return;
    }
    if (held) {
        wait_ = std::max(wait_, kLeast); // And a while after.
        drips_ = 0;
        return;
    }
    wait_ -= dt;
    if (wait_ > 0.0f) {
        return;
    }
    // The next drop in the same place.
    if (drips_ > 0) {
        --drips_;
        start(world, *what_, at_);
        wait_ = drips_ > 0 ? between(1.4f, 3.8f) : between(kLeast, kMost);
        return;
    }
    wait_ = between(kLeast, kMost) * (1.0f + (kStill - 1.0f) * std::clamp((still_ - 20.0f) / 60.0f, 0.0f, 1.0f));
    if (world.sound_schemes().random_sounds() > 1) {
        return; // The scheme in force has its own (a mod's, or the map's other).
    }
    const auto all = small_sounds(*kind_);
    std::vector<int> weights;
    for (const SmallSound& s : all) {
        weights.push_back(std::ranges::find(recent_, s.path) == recent_.end() ? s.weight : 0);
    }
    const SmallSound& what = all[std::discrete_distribution<std::size_t>(weights.begin(), weights.end())(rng_)];
    const auto at = place(world, l, what.from);
    if (!at) {
        wait_ = 3.0f; // In the open, or in a cupboard: soon again.
        return;
    }
    recent_.push_back(what.path);
    if (recent_.size() > 3) {
        recent_.pop_front();
    }
    start(world, what, *at);
    ++started_;
    if (what.from == From::Drip) {
        drips_ = std::uniform_int_distribution<int>(2, 6)(rng_);
        wait_ = between(1.4f, 3.8f);
    }
}

} // namespace openbl::game
