#include "openbl/game/glass_sounds.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace openbl::game {

void GlassSounds::broke(const formats::Vec3& at, float area, bool first, bool scripted) {
    if (area <= 0.0f || (first && scripted)) {
        return;
    }
    Cue cue;
    cue.at = at;
    if (first) {
        // What the maps' own breaking windows play.
        cue.path = "environmental/city/glass breaks.wav";
        cue.volume = std::clamp(0.7f + area / 6000.0f, 0.7f, 1.0f);
        cue.pitch = random(0.95f, 1.06f);
    } else {
        // More of it going: shorter, and quieter the less it is.
        cue.path = "area/santa_monica/ocean_house/chandelier_shatter.wav";
        cue.volume = std::clamp(0.25f + area / 2500.0f, 0.25f, 0.8f);
        cue.pitch = random(0.92f, 1.15f);
    }
    // One for a window's breaks at the same moment, the loudest.
    if (!breaks_.empty()) {
        if (cue.volume > breaks_.back().volume) {
            breaks_.back() = cue;
        }
        return;
    }
    if (!first && since_break_ < kBetweenBreaks) {
        return;
    }
    breaks_.push_back(cue);
}

std::vector<GlassSounds::Cue> GlassSounds::update(float dt, const std::vector<GlassDebris::Landing>& landings) {
    since_tinkle_ += dt;
    since_break_ += dt;
    std::vector<Cue> out = std::move(breaks_);
    breaks_.clear();
    if (!out.empty()) {
        since_break_ = 0.0f;
    }
    if (landings.empty() || since_tinkle_ < kBetweenTinkles) {
        return out;
    }
    // The hardest of them stands for the rest.
    const auto loud = [](const GlassDebris::Landing& l) { return l.speed * std::sqrt(l.area); };
    const auto hardest = std::max_element(landings.begin(), landings.end(),
                                          [&](const auto& a, const auto& b) { return loud(a) < loud(b); });
    const float volume = std::clamp(loud(*hardest) / 1600.0f, 0.0f, 0.38f) * random(0.7f, 1.0f);
    if (volume < 0.02f) {
        return out;
    }
    // The last shards falling, at the ends of the game's recordings of glass
    // breaking. (Its bottle knocks, sped up, sound like dropped cartridges:
    // a hard knock and even bounces.)
    static constexpr struct {
        const char* path;
        float from, until;
    } kShards[] = {{"environmental/city/glass breaks.wav", 1.27f, 1.54f},
                   {"environmental/city/glass breaks.wav", 1.66f, 1.88f},
                   {"environmental/city/glass breaks.wav", 1.43f, 1.66f},
                   {"area/downtown/malkavian/glass breaking.wav", 1.64f, 1.92f},
                   {"area/santa_monica/ocean_house/chandelier_shatter.wav", 0.76f, 0.92f},
                   {"area/santa_monica/ocean_house/chandelier_shatter.wav", 0.84f, 0.97f}};
    const auto& shard = kShards[std::min(static_cast<std::size_t>(random(0.0f, 6.0f)), std::size(kShards) - 1)];
    Cue cue;
    cue.path = shard.path;
    cue.part = {shard.from, shard.until};
    cue.at = hardest->at;
    cue.volume = volume;
    cue.pitch = std::clamp(1.3f - std::sqrt(hardest->area) * 0.05f, 0.85f, 1.3f) * random(0.92f, 1.08f);
    cue.soundlevel = 75;
    out.push_back(cue);
    since_tinkle_ = 0.0f;
    return out;
}

void GlassSounds::clear() {
    breaks_.clear();
    since_tinkle_ = since_break_ = 1e9f;
}

} // namespace openbl::game
