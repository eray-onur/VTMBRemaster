#include "openbl/game/music.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace openbl::game {

const BeatGrid* beat_grid(std::string_view file, double seconds) {
    // Measured from the shipped files' onsets, each checked over the six
    // sixths of its length. Not here: those with no steady pulse.
    static constexpr BeatGrid kGrids[] = {
        {"music/chinatown/chinatown_theme.mp3", 369.006f, 0.056f, 159.6f},
        {"music/creepy_ambience_combat.mp3", 135.915f, 0.054f, 106.0f},
        {"music/crypts_combat.mp3", 140.069f, 0.049f, 138.0f},
        {"music/dangerous_places.mp3", 261.433f, 0.055f, 150.0f},
        {"music/dangerous_places_combat.mp3", 183.275f, 0.049f, 150.0f},
        {"music/dark_asia.mp3", 232.072f, 0.058f, 178.0f},
        {"music/dark_asia_combat.mp3", 150.857f, 0.058f, 96.0f},
        {"music/default_combat.mp3", 139.207f, 0.049f, 138.0f},
        {"music/disturbed_twisted_combat.mp3", 134.478f, 0.058f, 100.0f},
        {"music/downtown/downtown_theme.mp3", 259.135f, 0.058f, 178.0f},
        {"music/hollywood/asphole/asp_hole.mp3", 112.065f, 0.205f, 145.84f},
        {"music/hollywood/hollywood_theme.mp3", 335.047f, 0.192f, 118.0f},
        {"music/mission_impossible.mp3", 264.072f, 0.051f, 120.0f},
        {"music/mission_impossible_combat.mp3", 169.927f, 0.047f, 130.0f},
        {"music/music/creepy_ambience.wav", 148.518f, 0.178f, 146.0f},
        {"music/music/creepy_ambience_combat.wav", 139.844f, 0.0f, 103.0f},
        {"music/santa_monica/santa_monica_theme2.mp3", 304.431f, 0.099f, 150.0f},
        {"music/stems/mid_short cutscene87.mp3", 37.016f, 0.047f, 130.0f},
    };
    for (const BeatGrid& g : kGrids) {
        if (g.file == file) {
            return std::fabs(g.seconds - seconds) < 0.05 ? &g : nullptr;
        }
    }
    return nullptr;
}

std::pair<double, double> music_loop(const formats::AudioClip& clip, const BeatGrid* grid) {
    const std::size_t frames = clip.frames(), channels = clip.channels;
    const auto most = std::min(static_cast<std::size_t>(0.08 * clip.sample_rate), frames / 4);
    const auto silent = [&](std::size_t frame) {
        for (std::size_t c = 0; c < channels; ++c) {
            if (std::abs(static_cast<int>(clip.samples[frame * channels + c])) > 32) { // -60 dB.
                return false;
            }
        }
        return true;
    };
    std::size_t head = 0, tail = 0;
    while (head < most && silent(head)) {
        ++head;
    }
    while (tail < most && silent(frames - 1 - tail)) {
        ++tail;
    }
    // Longer than an encoder's: the track's own.
    head = head == most ? 0 : head;
    tail = tail == most ? 0 : tail;
    const double rate = clip.sample_rate, end = clip.seconds();
    const double first = static_cast<double>(head) / rate;
    if (grid) {
        // From the first sound: as long as the beats are, wherever in one it falls.
        const double beats = std::floor((end - first) / grid->beat() + 1e-3);
        const double last = first + beats * grid->beat();
        if (beats >= 1.0 && end - last < 1.0 / 16.0) {
            return {first, std::min(last, end)};
        }
    }
    return {first, end - static_cast<double>(tail) / rate};
}

namespace {

// Two unlike tracks crossing keep their loudness: the fade's quarter sine.
float gain_of(float level, float fade) {
    return level * std::sin(fade * std::numbers::pi_v<float> * 0.5f);
}

} // namespace

Music::Voice* Music::find(State state) {
    const auto it = std::ranges::find(voices_, state, &Voice::state);
    return it == voices_.end() ? nullptr : &*it;
}

void Music::leave(Voice& v, float seconds) {
    v.state = State::Leaving;
    v.rate = -1.0f / std::max(seconds, 0.05f);
}

void Music::start(const Track& track, Slot slot, bool mood_changed) {
    Voice v;
    v.slot = slot;
    v.file = track.file;
    v.level = track.level;
    v.seconds = track.seconds;
    v.grid = beat_grid(track.file, track.clip->seconds());
    audio::Mixer::Voice sound;
    sound.loop = true;
    sound.pausable = !track.no_pause;
    sound.dry = track.dry;
    double first = 0.0;
    if (!track.clip->loop) { // One the file marks is kept.
        sound.span = music_loop(*track.clip, v.grid);
        first = sound.span->first;
    }
    sound.start = first;
    // The calm music goes on from the bar it was in; a fight's begins with it.
    double lead = v.grid ? std::max(0.0, v.grid->first - first) : 0.0;
    if (const auto was = where_.find(v.file); slot == kCalm && was != where_.end()) {
        sound.start = was->second;
        if (v.grid) {
            sound.start = std::max(first, v.grid->first + std::floor((was->second - v.grid->first) / v.grid->bar()) *
                                                              v.grid->bar());
        }
        lead = 0.0;
    }
    const Voice* playing = find(State::Playing);
    audio::Mixer::Cue cue;
    if (mood_changed) {
        // A fight: on the beat, half there at once and all there in a second.
        // Its end: at the end of the bar, the two crossing.
        const bool calm = slot == kCalm;
        v.fade = calm ? 0.0f : 1.0f / 3.0f;
        v.rate = calm ? 1.0f / 2.5f : 2.0f / 3.0f;
        v.out = calm ? 2.5f : 1.2f;
        if (playing && playing->grid) {
            cue.on = playing->sound;
            cue.first = playing->grid->first;
            cue.period = calm ? playing->grid->bar() : playing->grid->beat();
            while (!calm && cue.period > kLongestWait) {
                cue.period *= 0.5;
            }
            cue.lead = lead;
        }
    } else {
        v.rate = 1.0f / std::max(track.seconds, 0.05f);
        v.out = track.seconds;
    }
    sound.left = sound.right = gain_of(v.level, v.fade);
    v.sound = mixer_.play_on(track.clip, sound, cue);
    v.state = State::Waiting; // Until the mixer has got to it.
    voices_.push_back(std::move(v));
}

void Music::update(const std::array<Track, 3>& tracks, Slot now, float fade_out, float dt, const RoomShare& room) {
    const Track& want = tracks[now];
    // The one waiting for its beat: it has come, or is no longer wanted.
    if (Voice* w = find(State::Waiting); w && w->file != want.file) {
        mixer_.stop(w->sound);
        std::erase_if(voices_, [](const Voice& v) { return v.state == State::Waiting; });
    }
    Voice* playing = find(State::Playing);
    if (want.file.empty()) {
        if (playing) {
            // The mood has no music, or the scheme has gone.
            leave(*playing, tracks[playing->slot].file == playing->file ? playing->seconds : fade_out);
        }
    } else if (playing && playing->file == want.file) {
        playing->slot = now;
    } else if (!find(State::Waiting) && want.clip) {
        const bool mood_changed = playing && playing->slot != now && tracks[playing->slot].file == playing->file;
        const auto back = std::ranges::find_if(
            voices_, [&](const Voice& v) { return v.state == State::Leaving && v.file == want.file; });
        if (back != voices_.end()) {
            // It has not gone yet: it comes back.
            const float seconds = mood_changed ? 1.2f : want.seconds;
            if (playing) {
                leave(*playing, seconds);
            }
            back->state = State::Playing;
            back->slot = now;
            back->rate = 1.0f / std::max(seconds, 0.05f);
        } else {
            start(want, now, mood_changed);
        }
    }
    if (Voice* w = find(State::Waiting); w && !mixer_.waiting(w->sound)) {
        if (Voice* p = find(State::Playing)) {
            leave(*p, w->out);
        }
        w->state = State::Playing;
    }
    for (Voice& v : voices_) {
        const Track& t = tracks[v.slot];
        if (v.state != State::Leaving && t.file == v.file) {
            const float step = std::max(t.level, v.level) * dt / std::max(t.seconds, 0.05f);
            v.level += std::clamp(t.level - v.level, -step, step);
            v.seconds = t.seconds;
        }
        if (v.state != State::Waiting) {
            v.fade = std::clamp(v.fade + v.rate * dt, 0.0f, 1.0f);
        }
        if (v.state == State::Playing && v.slot == kCalm && mixer_.playing(v.sound)) {
            where_[v.file] = mixer_.position(v.sound);
        }
        const float dulled = v.slot == kCalm ? hunted_ : 0.0f;
        const float gain = gain_of(v.level, v.fade) * hunted_gain(dulled);
        mixer_.set_gains(v.sound, gain, gain);
        mixer_.set_muffle(v.sound, hunted_muffle(dulled));
        if (room) {
            mixer_.set_room(v.sound, room(t.dry, v.room));
        }
    }
    std::erase_if(voices_, [&](const Voice& v) {
        const bool gone = v.state == State::Leaving && v.fade <= 0.0f;
        if (gone) {
            mixer_.stop(v.sound);
        }
        return gone;
    });
}

void Music::stop() {
    for (const Voice& v : voices_) {
        mixer_.stop(v.sound);
    }
    voices_.clear();
    where_.clear();
}

std::string_view Music::playing() const {
    const auto it = std::ranges::find(voices_, State::Playing, &Voice::state);
    return it == voices_.end() ? std::string_view() : std::string_view(it->file);
}

float Music::position() const {
    const auto it = std::ranges::find(voices_, State::Playing, &Voice::state);
    return it == voices_.end() ? 0.0f : mixer_.position(it->sound);
}

} // namespace openbl::game
