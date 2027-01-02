#include "openbl/game/sound_player.hpp"

#include "openbl/audio/loudness.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"

#include <cmath>
#include <vector>

namespace openbl::game {

audio::Stereo sound_gains(const sim::World& world, const sim::Sound& sound, const Listener& listener,
                          const formats::Vec3& aside) {
    const sim::Player* player = world.player();
    if (player && sound.source == player->id()) {
        return {sound.volume, sound.volume};
    }
    const formats::Vec3 at = world.sound_position(sound);
    const float dx = at[0] - listener.position[0];
    const float dy = at[1] - listener.position[1];
    const float dz = at[2] - listener.position[2];
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float gain = sound.volume * audio::distance_gain(sound.soundlevel, distance);
    float dot = 0.0f;
    if (sound.soundlevel != 0 && distance > 0.001f) {
        dot = (listener.right[0] * dx + listener.right[1] * dy + listener.right[2] * dz) / distance +
              listener.right[0] * aside[0] + listener.right[1] * aside[1] + listener.right[2] * aside[2];
        dot = std::clamp(dot, -1.0f, 1.0f);
    }
    const audio::Stereo s = audio::pan(gain, dot);
    return {2.0f * s.left, 2.0f * s.right};
}

float sound_front(const sim::World& world, const sim::Sound& sound, const Listener& listener,
                  const formats::Vec3& aside) {
    const sim::Player* player = world.player();
    if ((player && sound.source == player->id()) || sound.soundlevel == 0) {
        return 1.0f;
    }
    const formats::Vec3 at = world.sound_position(sound);
    const float dx = at[0] - listener.position[0];
    const float dy = at[1] - listener.position[1];
    const float dz = at[2] - listener.position[2];
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (distance <= 0.001f) {
        return 1.0f;
    }
    return std::clamp((listener.forward[0] * dx + listener.forward[1] * dy + listener.forward[2] * dz) / distance +
                          listener.forward[0] * aside[0] + listener.forward[1] * aside[1] + listener.forward[2] * aside[2],
                      -1.0f, 1.0f);
}

float room_share(const sim::World& world, const sim::Sound& sound, const Listener& listener,
                 std::optional<audio::RoomRange>& latched, const audio::Mixer::RoomMix& mix) {
    // A dry sound (0x800) or one whose name starts with '>' has none, and
    // latches nothing.
    if (sound.dry || sound.path.starts_with('>')) {
        return 0.0f;
    }
    if (!latched) {
        latched = audio::room_range(mix.min, mix.max, mix.db_min, mix.mixdrop, sound.soundlevel);
    }
    // The listener's own sounds are 12 units off, along its view
    // (SND_Spatialize 0x2011e915: the forward vector x 12).
    float distance = 12.0f;
    const sim::Player* player = world.player();
    if (!player || sound.source != player->id()) {
        const formats::Vec3 at = world.sound_position(sound);
        const float dx = at[0] - listener.position[0];
        const float dy = at[1] - listener.position[1];
        const float dz = at[2] - listener.position[2];
        distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    return audio::room_share(*latched, distance);
}

namespace {

// A sound with a place away from the listener: its distance.
std::optional<float> placed_distance(const sim::World& world, const sim::Sound& sound, const Listener& listener) {
    const sim::Player* player = world.player();
    if ((player && sound.source == player->id()) || sound.soundlevel == 0) {
        return std::nullopt;
    }
    const formats::Vec3 at = world.sound_position(sound);
    return std::hypot(at[0] - listener.position[0], at[1] - listener.position[1], at[2] - listener.position[2]);
}

} // namespace

float distance_muffle(float distance) {
    constexpr float kNear = 256.0f, kFall = 2200.0f, kMost = 0.7f;
    return distance <= kNear ? 0.0f : kMost * (1.0f - std::exp((kNear - distance) / kFall));
}

float echo_share(const sim::World& world, const sim::Sound& sound, const Listener& listener) {
    if (sound.dry || sound.no_pause || sound.soundlevel == 0 || sound.path.starts_with('>')) {
        return 0.0f;
    }
    // The player's own: as at arm's length.
    const float distance = placed_distance(world, sound, listener).value_or(0.0f);
    return 0.5f + 0.5f * std::min(distance / 800.0f, 1.0f);
}

float Doppler::update(const formats::Vec3& at, const formats::Vec3& listener, float dt) {
    if (!known_) {
        known_ = true;
        last_ = at;
        since_ = 0;
        return 1.0f;
    }
    if (dt <= 0.0f) {
        return 1.0f / (1.0f - now_);
    }
    // Over a twentieth of a second at least: the world moves in steps.
    constexpr float kSpan = 0.05f, kEase = 0.1f;
    constexpr float kFastest = 3000.0f; // Past it, it was put there.
    constexpr float kLeast = 0.005f;    // Of sound's speed: nothing below it.
    since_ += dt;
    if (since_ >= kSpan) {
        const formats::Vec3 v{(at[0] - last_[0]) / since_, (at[1] - last_[1]) / since_, (at[2] - last_[2]) / since_};
        const formats::Vec3 d{listener[0] - at[0], listener[1] - at[1], listener[2] - at[2]};
        const float far = std::hypot(d[0], d[1], d[2]);
        target_ = 0.0f;
        if (far > 1.0f && std::hypot(v[0], v[1], v[2]) < kFastest) {
            const float toward = (v[0] * d[0] + v[1] * d[1] + v[2] * d[2]) / far / kSound;
            target_ = std::fabs(toward) <= kLeast ? 0.0f : toward - std::copysign(kLeast, toward);
        }
        last_ = at;
        since_ = 0.0f;
    }
    now_ += (target_ - now_) * (1.0f - std::exp(-dt / kEase));
    return 1.0f / (1.0f - now_);
}

namespace {

using sim::SoundId;
// Both sides' gains together under this: not heard (a sound past its range
// keeps a thousandth of its volume, which is twice that here).
constexpr float kHeard = 0.004f;

} // namespace

float obscured_target(const sim::World& world, const sim::Sound& sound, const Listener& listener) {
    return obscured_gain(obscured_traces(world, sound, listener));
}

float obscured_gain(int traces) {
    if (traces <= 1) {
        return 1.0f;
    }
    constexpr float kObscuredDb = -2.7f; // snd_obscured_gain_dB.
    return std::pow(10.0f, kObscuredDb * static_cast<float>(traces - 1) / 20.0f);
}

int obscured_traces(const sim::World& world, const sim::Sound& sound, const Listener& listener) {
    const sim::Player* player = world.player();
    if ((player && sound.source == player->id()) || sound.soundlevel == 0) {
        return 0;
    }
    const formats::Vec3 at = world.sound_position(sound);
    const formats::Vec3& from = listener.position;
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Moveable;
    const auto blocked = [&](const formats::Vec3& to) {
        const sim::Trace t = world.trace(from, to, {0, 0, 0}, {0, 0, 0}, kMask, sound.source,
                                         player ? player->id() : sim::kNoEntity);
        return !t.start_solid && t.fraction < 0.99f;
    };
    if (!blocked(at)) {
        return 0;
    }
    // Across the line of sight: a horizontal axis and the one above it.
    float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-3f) {
        return 0;
    }
    dx /= len;
    dy /= len;
    dz /= len;
    float sx = -dy, sy = dx, sz = 0.0f;
    const float sl = std::sqrt(sx * sx + sy * sy);
    if (sl < 1e-3f) {
        sx = 1.0f;
        sy = 0.0f;
    } else {
        sx /= sl;
        sy /= sl;
    }
    const float ux = sy * dz - sz * dy, uy = sz * dx - sx * dz, uz = sx * dy - sy * dx;
    constexpr float kRadius = 138.0f;
    int count = 1;
    for (const auto& [a, b] : {std::pair{1.0f, 0.0f}, std::pair{-1.0f, 0.0f}, std::pair{0.0f, 1.0f},
                               std::pair{0.0f, -1.0f}}) {
        const formats::Vec3 to{at[0] + kRadius * (a * sx + b * ux), at[1] + kRadius * (a * sy + b * uy),
                               at[2] + kRadius * (a * sz + b * uz)};
        count += blocked(to) ? 1 : 0;
    }
    return count;
}

HeardPast heard_past(const sim::World& world, const sim::Sound& sound, const Listener& listener, int traces,
                     const std::optional<SoundWays::Way>& way) {
    HeardPast out;
    out.gain = obscured_gain(traces);
    out.muffle = obscured_muffle(traces);
    if (traces == 0 || !way) {
        return out;
    }
    const formats::Vec3 at = world.sound_position(sound);
    const formats::Vec3 d{at[0] - listener.position[0], at[1] - listener.position[1], at[2] - listener.position[2]};
    const float distance = std::hypot(d[0], d[1], d[2]);
    const float open = audio::distance_gain(sound.soundlevel, distance);
    if (distance < 1.0f || open <= 0.0f) {
        return out;
    }
    // Round a corner the lows bend and the highs do not: 6 dB and a quarter
    // of the muffle for each right angle.
    const float corners = way->bend / 1.5707963f;
    const float shut = (1.0f - way->through) / (1.0f - SoundWays::kThroughShut);
    const float round = audio::distance_gain(sound.soundlevel, std::max(way->length, distance)) / open * way->through *
                        std::pow(10.0f, -std::min(6.0f * corners, 15.0f) / 20.0f);
    const float dull = 1.0f - (1.0f - std::min(0.25f * corners, 0.7f)) * (1.0f - 0.6f * std::clamp(shut, 0.0f, 1.0f));
    // Where it is heard from goes by the stronger, the wall's own share
    // counted as a thick one's (-20 dB): the ear takes a sound to come from
    // where it comes clear.
    constexpr float kWall = 0.1f;
    out.share = round * round / (round * round + kWall * kWall);
    out.gain = std::min(std::hypot(out.gain, round), 1.0f);
    out.muffle = std::min(out.muffle, out.muffle + (dull - out.muffle) * out.share);
    for (int k = 0; k < 3; ++k) {
        out.aside[k] = out.share * (way->toward[k] - d[k] / distance);
    }
    out.farther = out.share * std::max(way->length - distance, 0.0f);
    return out;
}

Slowed slowed(float rate) {
    const float r = std::max(rate, 1.0f);
    return {std::pow(r, -0.6f), 0.75f * (1.0f - 1.0f / r)};
}

Softened softened(std::string_view path) {
    if (formats::normalize_game_path(path).ends_with("environmental/machines/floresent light2.wav")) {
        return {0.4f, 0.6f}; // -8 dB, and past 3.3 kHz next to nothing.
    }
    return {};
}

float rumble_gain(std::optional<float> calm_lufs) {
    // The file is at -13.1 LUFS, 3 more from both sides.
    constexpr float kFile = -10.1f, kUnder = 6.0f, kAlone = -34.0f;
    return std::pow(10.0f, (std::clamp(calm_lufs.value_or(kAlone), -45.0f, -22.0f) - kUnder - kFile) / 20.0f);
}

formats::AudioClip seamless(const formats::AudioClip& clip, double seconds) {
    const std::size_t channels = clip.channels, frames = clip.frames();
    const std::size_t cross = std::min(static_cast<std::size_t>(seconds * clip.sample_rate), frames / 2);
    const std::size_t kept = frames - cross;
    formats::AudioClip out = clip;
    out.samples.resize(kept * channels);
    for (std::size_t i = 0; i < cross; ++i) {
        // Two parts of a noise are unlike: their powers add up.
        const float t = static_cast<float>(i) / static_cast<float>(cross) * 1.5707963f;
        for (std::size_t c = 0; c < channels; ++c) {
            const float v = std::sin(t) * static_cast<float>(clip.samples[i * channels + c]) +
                            std::cos(t) * static_cast<float>(clip.samples[(kept + i) * channels + c]);
            out.samples[i * channels + c] = static_cast<std::int16_t>(std::clamp(std::lround(v), -32768L, 32767L));
        }
    }
    return out;
}

SoundPlayer::~SoundPlayer() {
    stop_all();
}

void SoundPlayer::stop_all() {
    for (const auto& [id, p] : playing_) {
        mixer_.stop(p.handle);
    }
    playing_.clear();
    stop_storm();
    music_.stop();
    music_tracks_ = {};
    mixer_.stop(rumble_);
    rumble_ = 0;
    hunted_ = 0;
    world_ = nullptr;
}

void SoundPlayer::stop_storm() {
    for (audio::Mixer::Sound& s : rain_) {
        mixer_.stop(s);
        s = 0;
    }
    for (const audio::Mixer::Sound s : thunder_) {
        mixer_.stop(s);
    }
    thunder_.clear();
    claps_.clear();
    storm_ = {};
    storm_state_ = {};
    own_rain_ = 0;
}

void SoundPlayer::update_storm(const sim::World& world, const Listener& l, float dt) {
    if (!storm_sounds_) {
        if (storm_state_.rain > 0.0f || own_rain_ > 0.0f || !thunder_.empty() || !claps_.empty()) {
            stop_storm();
        }
        return;
    }
    if (dt <= 0.0f) {
        return; // Paused: they hold.
    }
    const Slowed slow = slowed(slowed_by_);
    storm_state_ = storm_.update(world, l, dt);
    const float rain = storm_state_.rain;
    // As loud in the open as sm_hub_1's own loop (its volume, 4 of 10); the
    // four sides, at their own speeds, add up as unlike sounds do.
    constexpr float kLoud = 0.4f;
    constexpr float kPitch[4] = {0.94f, 1.0f, 1.05f, 1.11f};
    constexpr float kHalf = 0.70710678f;
    constexpr float kWay[4][2] = {{kHalf, kHalf}, {-kHalf, kHalf}, {-kHalf, -kHalf}, {kHalf, -kHalf}};
    bool all = true;
    for (std::size_t i = 0; i < rain_.size(); ++i) {
        const bool roof = i == 4;
        const RainVoice& v = roof ? storm_state_.heard.roof : storm_state_.heard.sides[i];
        audio::Mixer::Voice voice;
        float right = 0, front = 1;
        if (!roof) {
            // A whole side of the street, not a point: panned part way.
            right = 0.7f * (kWay[i][0] * l.right[0] + kWay[i][1] * l.right[1]);
            front = kWay[i][0] * l.forward[0] + kWay[i][1] * l.forward[1];
        }
        const audio::Stereo g = audio::pan(kLoud * rain * v.gain * (roof ? 1.0f : 0.5f), right);
        voice.left = 2.0f * g.left;
        voice.right = 2.0f * g.right;
        voice.muffle = v.muffle;
        voice.front = front;
        voice.pitch = !roof ? kPitch[i] : storm_state_.heard.hard_roof ? 1.25f : 0.8f;
        voice.pitch *= slow.pitch;
        voice.muffle = 1.0f - (1.0f - voice.muffle) * (1.0f - slow.muffle);
        voice.loop = voice.pausable = true;
        voice.echo = roof && room_reverb_ ? 0.5f : 0.0f;
        if (rain_[i]) {
            mixer_.set_gains(rain_[i], voice.left, voice.right);
            mixer_.set_muffle(rain_[i], voice.muffle);
            mixer_.set_front(rain_[i], voice.front);
            mixer_.set_pitch(rain_[i], voice.pitch);
            mixer_.set_echo(rain_[i], voice.echo);
        } else if (rain > 0.0f) {
            bool pending = false;
            if (Clip c = clip(roof ? "area/santa_monica/rain_moderate_loop.wav" : "area/santa_monica/rain_light_loop.wav",
                              pending)) {
                rain_[i] = mixer_.play(std::move(c), voice);
            }
        }
        all = all && rain_[i] != 0;
    }
    // The map's own loop goes once these play.
    own_rain_ = std::clamp(own_rain_ + (all && rain > 0.0f ? dt : -dt) / 0.5f, 0.0f, 1.0f);
    claps_.insert(claps_.end(), storm_state_.claps.begin(), storm_state_.claps.end());
    std::erase_if(thunder_, [&](audio::Mixer::Sound s) { return !mixer_.playing(s); });
    std::erase_if(claps_, [&](const StormSounds::Clap& t) {
        bool pending = false;
        Clip c = clip(t.path, pending);
        if (c) {
            audio::Mixer::Voice v;
            v.left = t.left;
            v.right = t.right;
            v.front = t.front;
            v.pitch = t.pitch * slow.pitch;
            v.muffle = 1.0f - (1.0f - t.muffle) * (1.0f - slow.muffle);
            v.pausable = true;
            v.echo = room_reverb_ ? 0.3f : 0.0f;
            thunder_.push_back(mixer_.play(std::move(c), v));
        }
        return !pending;
    });
}

void SoundPlayer::set_even_voices(bool on) {
    if (on == even_voices_) {
        return;
    }
    even_voices_ = on;
    // The lines decoded are decoded again as they are next asked for.
    std::erase_if(clips_, [](const auto& entry) {
        return VoiceLevels::is_line(entry.first) &&
               entry.second.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
}

float fight_track_cut(float calm_lufs, float calm_volume, float lufs, float volume) {
    constexpr float kOver = 4.0f, kMost = 4.0f;
    if (calm_volume <= 0.0f || volume <= 0.0f) {
        return 0.0f;
    }
    const float over = lufs - calm_lufs + 20.0f * std::log10(volume / calm_volume);
    return -std::clamp(over - kOver, 0.0f, kMost);
}

const sim::StandIn* SoundPlayer::stand_in(const std::string& path) const {
    const sim::StandIn* in = sim::sound_stand_in(path);
    return in && !files_.exists("sound/" + formats::normalize_game_path(path)) ? in : nullptr;
}

void SoundPlayer::set_restored_sounds(bool on) {
    if (on == restored_sounds_) {
        return;
    }
    restored_sounds_ = on;
    // The lost sounds start, or stop.
    std::erase_if(playing_, [&](const auto& entry) {
        const auto it = world_ ? world_->sounds().find(entry.first) : decltype(world_->sounds().end()){};
        if (!world_ || it == world_->sounds().end() || !stand_in(it->second.path)) {
            return false;
        }
        mixer_.stop(entry.second.handle);
        return true;
    });
    std::erase_if(clips_, [&](const auto& entry) { return stand_in(entry.first) != nullptr; });
    loudness_.clear();
}

std::optional<float> SoundPlayer::track_loudness(const std::string& path) {
    const sim::StandIn* in = restored_sounds_ ? stand_in(path) : nullptr;
    const std::string file = in ? std::string(in->file) : formats::normalize_game_path(path);
    auto it = loudness_.find(file);
    if (it == loudness_.end()) {
        bool pending = false;
        Clip c = clip(file, pending);
        if (pending) {
            return std::nullopt;
        }
        it = loudness_
                 .emplace(file, std::async(std::launch::async,
                                           [c = std::move(c)] { return c ? audio::loudness(*c) : std::nullopt; })
                                    .share())
                 .first;
    }
    if (it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready || !it->second.get()) {
        return std::nullopt;
    }
    return *it->second.get() + (in ? 20.0f * std::log10(in->gain) : 0.0f);
}

float SoundPlayer::fight_balance(const std::string& calm, float calm_volume, const std::string& path, float volume) {
    const auto from = track_loudness(calm), own = track_loudness(path);
    return from && own ? std::pow(10.0f, fight_track_cut(*from, calm_volume, *own, volume) / 20.0f) : 1.0f;
}

void SoundPlayer::update_hunted(const sim::World& world, float dt) {
    // In over two and a half seconds; out in one, a fight's music coming in.
    const bool hunted = hunted_music_ && world.sound_schemes().hunted();
    hunted_ = std::clamp(hunted_ + (hunted ? dt / 2.5f : -dt), 0.0f, 1.0f);
    music_.set_hunted(hunted_);
    // The rumble goes by the calm track, which is measured before a hunt.
    const auto& calm = world.sound_schemes().tracks()[sim::SoundSchemes::kMusic];
    const auto lufs = hunted_music_ && !calm.file.empty() ? track_loudness(calm.file) : std::nullopt;
    const float level = rumble_gain(lufs ? std::optional(*lufs + 20.0f * std::log10(std::max(calm.full, 0.01f)))
                                         : std::nullopt);
    if (hunted_ <= 0.0f) {
        mixer_.stop(rumble_);
        rumble_ = 0;
        return;
    }
    if (!rumble_clip_) {
        bool pending = false;
        if (const Clip file = clip("environmental/spooky/lowrumble.wav", pending)) {
            rumble_clip_ = std::make_shared<const formats::AudioClip>(seamless(*file, 2.0));
        }
    }
    const float gain = level * hunted_ * hunted_;
    if (rumble_) {
        mixer_.set_gains(rumble_, gain, gain);
    } else if (rumble_clip_) {
        audio::Mixer::Voice v;
        v.left = v.right = gain;
        v.loop = true;
        v.dry = true;
        rumble_ = mixer_.play(rumble_clip_, v);
    }
}

void SoundPlayer::update_music(const sim::World& world, const Listener& listener, float dt) {
    using Schemes = sim::SoundSchemes;
    if (!music_on_beat_) {
        if (music_.voices() || !music_tracks_[0].file.empty()) {
            music_.stop();
            music_tracks_ = {};
        }
        return;
    }
    const Schemes& schemes = world.sound_schemes();
    const auto& tracks = schemes.tracks();
    const Schemes::Track& calm = tracks[Schemes::kMusic];
    const auto seconds = [](const Schemes::Track& t) { return t.rate > 0.0f ? t.full / t.rate : 2.0f; };
    for (std::size_t i = 0; i < music_tracks_.size(); ++i) {
        const Schemes::Track& from = tracks[Schemes::kMusic + i];
        Music::Track& t = music_tracks_[i];
        if (from.file.empty() || schemes.map_fight()) { // (The map plays a fight's track itself.)
            t = {};
            continue;
        }
        const sim::StandIn* in = restored_sounds_ ? stand_in(from.file) : nullptr;
        std::string file = in ? std::string(in->file) : formats::normalize_game_path(from.file);
        if (file != t.file) {
            t = {};
            t.file = std::move(file);
        }
        if (!t.clip) {
            bool pending = false;
            t.clip = clip(t.file, pending);
            if (!t.clip && !pending) {
                t = {}; // Lost, or not to be read: silence.
                continue;
            }
        }
        t.level = from.full * (in ? in->gain : 1.0f);
        if (balanced_music_ && i != Music::kCalm && !calm.file.empty() && calm.file != from.file) {
            t.level *= fight_balance(calm.file, calm.full, from.file, from.full);
        }
        t.seconds = seconds(from);
        t.dry = from.dry;
        t.no_pause = from.no_pause;
    }
    float fade_out = 2.0f;
    for (const Schemes::Track& t : schemes.fading()) {
        if (t.music) {
            fade_out = seconds(t);
        }
    }
    // Lost by all who are after them, the player has the calm music, dulled.
    const Schemes::Mood mood =
        hunted_music_ && schemes.hunted() && !calm.file.empty() ? Schemes::Mood::Calm : schemes.mood();
    // Heard on the player, as the world's own.
    sim::Sound on_player;
    on_player.source = world.player() ? world.player()->id() : sim::kNoEntity;
    music_.update(music_tracks_,
                  mood == Schemes::Mood::Combat  ? Music::kCombat
                  : mood == Schemes::Mood::Alert ? Music::kAlert
                                                 : Music::kCalm,
                  fade_out, dt, [&, mix = mixer_.room_mix()](bool dry, std::optional<audio::RoomRange>& latched) {
                      on_player.dry = dry;
                      return room_share(world, on_player, listener, latched, mix);
                  });
}

formats::AudioClip SoundPlayer::evened(formats::AudioClip clip, const std::string& path) {
    const float db = even_voices_ ? levels_.decibels(path) : 0.0f;
    return db == 0.0f ? std::move(clip) : audio::louder(clip, db);
}

SoundPlayer::Clip SoundPlayer::clip(const std::string& path, bool& pending) {
    if (const sim::StandIn* in = restored_sounds_ ? stand_in(path) : nullptr) {
        return clip(std::string(in->file), pending);
    }
    // A file a script wrote since is read anew (a mod that copies each club's
    // song over one file and then has it played); what plays plays on.
    for (const std::string& changed : files_.changed_since(files_turn_)) {
        if (changed.starts_with("sound/")) {
            const std::string file = changed.substr(6);
            clips_.erase(file);
            std::erase_if(parts_, [&](const auto& part) { return formats::normalize_game_path(part.first.first) == file; });
            std::erase_if(loudness_, [&](const auto& l) { return formats::normalize_game_path(l.first) == file; });
        }
    }
    const std::string key = formats::normalize_game_path(path);
    auto it = clips_.find(key);
    if (it == clips_.end()) {
        std::promise<Clip> none;
        std::shared_future<Clip> future;
        if (auto data = files_.read("sound/" + key)) {
            const bool mp3 = key.ends_with(".mp3");
            future = std::async(std::launch::async, [data = std::move(*data), mp3, key, levels = even_voices_ && VoiceLevels::is_line(key) ? &levels_ : nullptr]() -> Clip {
                         try {
                             formats::AudioClip c = mp3 ? formats::decode_mp3(data) : formats::decode_wav(data);
                             if (const float db = levels ? levels->decibels(key) : 0.0f; db != 0.0f) {
                                 c = audio::louder(c, db);
                             }
                             return std::make_shared<const formats::AudioClip>(std::move(c));
                         } catch (const formats::FormatError&) {
                             return nullptr;
                         }
                     }).share();
        } else {
            none.set_value(nullptr);
            future = none.get_future().share();
        }
        it = clips_.emplace(key, std::move(future)).first;
    }
    pending = it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    return pending ? nullptr : it->second.get();
}

SoundPlayer::Clip SoundPlayer::clip(const sim::Sound& sound, bool& pending) {
    Clip whole = clip(sound.path, pending);
    if (!whole || !sound.part) {
        return whole;
    }
    Clip& made = parts_[{sound.path, *sound.part}];
    if (!made) {
        made = std::make_shared<const formats::AudioClip>(audio::part(*whole, sound.part->first, sound.part->second));
    }
    return made;
}

std::optional<float> SoundPlayer::position(sim::SoundId id) const {
    const auto it = playing_.find(id);
    if (it == playing_.end() || !it->second.handle || !mixer_.playing(it->second.handle)) {
        return std::nullopt;
    }
    return mixer_.position(it->second.handle);
}

std::vector<SpatialPass::Change> SpatialPass::update(const sim::World& world, const Listener& l, double now) {
    if (dir_ == 0 && sub_ == 0 && std::fabs(now - last_) < 0.25) {
        return {};
    }
    if (++sub_ == 3) {
        sub_ = 0;
        if (++dir_ >= 2) {
            dir_ = 0;
        }
    }
    // The direction: to the side, or half of the side a quarter ahead or
    // behind (not unit length: the length counts).
    const float side = dir_ == 0 ? -1.0f : 1.0f;
    formats::Vec3 d{};
    for (int k = 0; k < 3; ++k) {
        const float r = side * l.right[k];
        d[k] = sub_ == 0 ? r : sub_ == 1 ? 0.5f * (r + 0.5f * l.forward[k]) : 0.5f * (r - 0.5f * l.forward[k]);
    }
    const formats::Vec3& start = l.position;
    const formats::Vec3 end{start[0] + d[0] * 1200.0f, start[1] + d[1] * 1200.0f, start[2] + d[2] * 1200.0f};
    // The world alone (CTraceFilterWorldOnly, 0x2011b701), mask 0x4091: the
    // map's brushes and displacements. engine.dll's TraceRay returns before
    // the static props for a world-only filter (0x2006a8b9), so they are left
    // out too.
    const sim::Trace t =
        world.collision().trace(0, start, end, {0, 0, 0}, {0, 0, 0}, 0x4091 | sim::contents::SkipProps);
    float dist = 1200.0f;
    if (t.fraction < 1.0f || t.all_solid || t.start_solid) {
        const float dx = t.end[0] - start[0], dy = t.end[1] - start[1], dz = t.end[2] - start[2];
        dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    distance_[static_cast<std::size_t>(dir_ * 3 + sub_)] = audio::dsp::ftol(dist);
    if (sub_ != 0 || dir_ != 0) {
        return {};
    }
    // RelChange (0x2011aee0): how far apart, as a share.
    const auto change = [](float a, float b) -> float {
        const int ia = audio::dsp::ftol(a);
        if (ia == 0) {
            return audio::dsp::ftol(b) == 0 ? 0.0f : 1.0f;
        }
        if (audio::dsp::ftol(b) == 0) {
            return 1.0f;
        }
        const float r = a > b ? b / a : a / b;
        return static_cast<float>(1.0 - r);
    };
    // SetSpatialDelay (0x2011af60): 1 - dist / 600, which MDY_Mod turns into
    // a delay of dist / 1200 of the preset's 100 ms.
    const auto value = [](float dist) {
        float v = static_cast<float>(dist / 1200.0);
        v = static_cast<float>(v - 1.0);
        v = v + v;
        v = static_cast<float>(v + 1.0);
        return static_cast<float>(v * -1.0);
    };
    std::vector<Change> out;
    for (int ch = 0; ch < 2; ++ch) {
        const int sum = distance_[static_cast<std::size_t>(ch * 3)] + distance_[static_cast<std::size_t>(ch * 3 + 1)] +
                        distance_[static_cast<std::size_t>(ch * 3 + 2)];
        const float mean = static_cast<float>(static_cast<double>(sum) / 3.0);
        const float before = mean_[static_cast<std::size_t>(ch)];
        if (before != mean && audio::dsp::ftol(mean) != 0 && !(change(mean, before) < 0.1) && (ch & 1)) {
            float a = mean < 600.0 ? mean : 600.0f;
            const float partner = mean_[static_cast<std::size_t>(ch - 1)];
            float b = partner < 600.0 ? partner : 600.0f;
            float mid = static_cast<float>((b + a) / 2.0);
            mid = mid / 2.0f;
            const float diff = b - a;
            const int apart = std::abs(audio::dsp::ftol(diff));
            if (static_cast<float>(apart) < mid) {
                if (b > a) {
                    b = (mid - diff) + b;
                } else {
                    a = (mid - diff) + a;
                }
            }
            out.push_back({ch - 1, value(b)});
            out.push_back({ch, value(a)});
        }
        mean_[static_cast<std::size_t>(ch)] = mean;
    }
    last_ = now;
    return out;
}

HeardPast SoundPlayer::heard_now(const sim::World& world, const sim::Sound& sound, const Listener& listener) {
    const int traces = obscured_traces(world, sound, listener);
    if (traces == 0 || !distance_effects_) {
        return heard_past(world, sound, listener, traces, std::nullopt);
    }
    // Its search goes on in update.
    if (ways_coming_.valid() && ways_coming_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        ways_ = ways_coming_.get();
    }
    if (!ways_) {
        return heard_past(world, sound, listener, traces, std::nullopt);
    }
    // The ways out of here again once the listener has moved, and four times
    // a second for the doors.
    constexpr float kMoved = 24.0f;
    constexpr double kAgain = 0.25;
    const formats::Vec3& at = listener.position;
    const float moved = std::hypot(at[0] - flooded_at_[0], at[1] - flooded_at_[1], at[2] - flooded_at_[2]);
    constexpr float kElsewhere = 200.0f; // Not walked there: a cut, a teleport.
    if (flooded_ < 0.0 || moved > kElsewhere) {
        ways_->flood(at, world.sound_blockers(), world.collision());
        flooded_at_ = at;
        flooded_ = clock_;
    } else if (!ways_->searching() && (clock_ - flooded_ >= kAgain || moved > kMoved)) {
        ways_->begin(at, world.sound_blockers(), world.collision());
        flooded_at_ = at;
        flooded_ = clock_;
    }
    return heard_past(world, sound, listener, traces, ways_->way(at, world.sound_position(sound)));
}

std::optional<HeardPast> SoundPlayer::past(SoundId id) const {
    const auto it = playing_.find(id);
    if (it == playing_.end() || !it->second.traced) {
        return std::nullopt;
    }
    HeardPast out;
    out.gain = it->second.obscured;
    out.muffle = it->second.muffle;
    out.aside = it->second.aside;
    out.farther = it->second.farther;
    return out;
}

void SoundPlayer::update(const sim::World* world, const Listener& listener, bool paused, float dt) {
    clock_ += dt;
    if (world != world_) {
        // Another map (or none): its sounds are not these.
        stop_all();
        world_ = world;
        ways_.reset();
        flooded_ = -1.0;
        ways_coming_ = {};
        if (world) {
            ways_coming_ = std::async(std::launch::async, [tree = SoundWays::tree(world->bsp())]() mutable {
                return std::make_unique<SoundWays>(std::move(tree));
            });
        }
    }
    mixer_.set_paused(paused);
    if (!world) {
        mixer_.set_room_reverb({});
        return;
    }
    // The room round the listener (OpenBL's); it stays as it was while paused.
    if (!room_reverb_) {
        room_ = {};
    } else if (dt > 0.0f) {
        room_ = probe_.update(*world, listener.position, listener.right);
    }
    mixer_.set_room_reverb(room_);
    // The fight's tracks are measured before there is a fight.
    if (balanced_music_ && dt > 0.0f) {
        using Schemes = sim::SoundSchemes;
        const auto& tracks = world->sound_schemes().tracks();
        if (!tracks[Schemes::kMusic].file.empty()) {
            for (const auto slot : {Schemes::kMusic, Schemes::kCombat, Schemes::kAlert}) {
                if (!tracks[slot].file.empty()) {
                    track_loudness(tracks[slot].file);
                }
            }
        }
    }
    // The spatial pass runs with the game (the client active).
    if (dt > 0.0f) {
        for (const SpatialPass::Change& c : spatial_.update(*world, listener, clock_)) {
            mixer_.set_spatial(c.channel, c.value);
        }
    }
    // The search for the ways round the walls, a piece of it a frame.
    if (ways_ && dt > 0.0f) {
        constexpr std::size_t kPiece = 200;
        ways_->step(kPiece);
    }
    {
        const sim::Player* p = world->player();
        float rate = p && p->character() ? sim::celerity_rate(*p->character()) : 1.0f;
        if (rate > 1.0f) { // In its last second the world swells back towards its own pace.
            rate = 1.0f + (rate - 1.0f) * (1.0f - 0.7f * sim::celerity_ending(*p->character(), world->allow_renewables()));
        }
        slowed_by_ += (rate - slowed_by_) * std::min(dt / 0.08f, 1.0f);
        if (std::abs(rate - slowed_by_) < 0.002f) {
            slowed_by_ = rate;
        }
    }
    const Slowed slow = slowed(slowed_by_);
    update_storm(*world, listener, dt);
    update_hunted(*world, dt);
    update_music(*world, listener, dt);
    const auto& sounds = world->sounds();
    const audio::Mixer::RoomMix room_mix = mixer_.room_mix();
    for (auto it = playing_.begin(); it != playing_.end();) {
        if (!sounds.contains(it->first)) {
            mixer_.stop(it->second.handle);
            it = playing_.erase(it);
        } else {
            ++it;
        }
    }
    // Behind walls: two sounds are traced again each frame, in turn, as the
    // engine traces two channels a frame; a sound too far to be heard (at
    // the floor its level falls to) is passed over, and starts afresh when
    // it is heard again.
    const auto heard = [](const audio::Stereo& g) { return g.left + g.right > kHeard; };
    SoundId turn[2] = {0, 0};
    if (dt > 0.0f && !sounds.empty()) {
        auto it = sounds.upper_bound(trace_turn_);
        int found = 0;
        for (std::size_t n = 0; n < sounds.size() && found < 2; ++n, ++it) {
            if (it == sounds.end()) {
                it = sounds.begin();
            }
            const auto p = playing_.find(it->first);
            if (p != playing_.end() && !p->second.failed && p->second.traced &&
                heard(sound_gains(*world, it->second, listener))) {
                turn[found++] = it->first;
                trace_turn_ = it->first;
            }
        }
    }
    for (const auto& [id, sound] : sounds) {
        if (sound.music && music_on_beat_) {
            // Heard from music_; what was playing before the option was on stops.
            if (const auto it = playing_.find(id); it != playing_.end()) {
                mixer_.stop(it->second.handle);
                playing_.erase(it);
            }
            continue;
        }
        const auto [entry, fresh] = playing_.try_emplace(id);
        Playing& p = entry->second;
        if (fresh && restored_sounds_) {
            p.lost = stand_in(sound.path);
        }
        if (fresh) {
            p.soft = softened(sound.path);
        }
        if (p.failed) {
            continue;
        }
        audio::Stereo gains = sound_gains(*world, sound, listener);
        // A new sound is traced at once and starts at its target (OpenBL's);
        // its gain eases toward each later one over a quarter of a second.
        if (!heard(gains)) {
            p.traced = false;
        } else if (dt > 0.0f && (!p.traced || id == turn[0] || id == turn[1])) {
            const HeardPast past = heard_now(*world, sound, listener);
            p.obscured_target = past.gain;
            p.muffle_target = past.muffle;
            p.aside_target = past.aside;
            p.farther_target = past.farther;
            if (!p.traced) {
                p.obscured = p.obscured_target;
                p.muffle = p.muffle_target;
                p.aside = p.aside_target;
                p.farther = p.farther_target;
                p.traced = true;
            }
        }
        p.obscured += (p.obscured_target - p.obscured) * std::min(dt / 0.25f, 1.0f);
        p.muffle += (p.muffle_target - p.muffle) * std::min(dt / 0.25f, 1.0f);
        p.farther += (p.farther_target - p.farther) * std::min(dt / 0.25f, 1.0f);
        for (int k = 0; k < 3; ++k) {
            p.aside[k] += (p.aside_target[k] - p.aside[k]) * std::min(dt / 0.25f, 1.0f);
        }
        if (p.aside != formats::Vec3{}) {
            gains = sound_gains(*world, sound, listener, p.aside);
        }
        // A fight's track against the calm one (OpenBL's): from its start, or
        // over about half a second where that was not known yet.
        const float balance = balanced_music_ && sound.partner
                                  ? fight_balance(sound.partner->path, sound.partner->volume, sound.path,
                                                  sound.partner->own_volume)
                                  : 1.0f;
        p.balance += (balance - p.balance) * (p.handle ? std::min(dt / 0.5f, 1.0f) : 1.0f);
        gains.left *= p.obscured * p.balance;
        gains.right *= p.obscured * p.balance;
        if (p.lost) {
            gains.left *= p.lost->gain;
            gains.right *= p.lost->gain;
        }
        if (balanced_music_) {
            gains.left *= p.soft.gain;
            gains.right *= p.soft.gain;
        }
        if (own_rain_ > 0.0f && !placed_distance(*world, sound, listener) && StormSounds::replaces(sound.path)) {
            gains.left *= 1.0f - own_rain_;
            gains.right *= 1.0f - own_rain_;
        }
        const std::optional<float> distance = placed_distance(*world, sound, listener);
        float pitch = sound.pitch, muffle = p.muffle;
        if (hunted_ > 0.0f && id == world->sound_schemes().tracks()[sim::SoundSchemes::kMusic].sound) {
            // The calm music, Music on the Beat off.
            gains.left *= Music::hunted_gain(hunted_);
            gains.right *= Music::hunted_gain(hunted_);
            muffle = Music::hunted_muffle(hunted_);
        }
        if (distance && distance_effects_) {
            muffle = 1.0f - (1.0f - muffle) * (1.0f - distance_muffle(*distance + p.farther));
            pitch *= p.doppler.update(world->sound_position(sound), listener.position, dt);
        }
        if (balanced_music_) {
            muffle = 1.0f - (1.0f - muffle) * (1.0f - p.soft.muffle);
        }
        if (distance || id == world->sound_schemes().tracks()[sim::SoundSchemes::kAmbient].sound) {
            pitch *= slow.pitch;
            muffle = 1.0f - (1.0f - muffle) * (1.0f - slow.muffle);
        }
        const float echo = room_reverb_ ? echo_share(*world, sound, listener) : 0.0f;
        if (p.handle) {
            mixer_.set_gains(p.handle, gains.left, gains.right);
            mixer_.set_pitch(p.handle, pitch);
            mixer_.set_echo(p.handle, echo);
            mixer_.set_room(p.handle, room_share(*world, sound, listener, p.room, room_mix));
            mixer_.set_muffle(p.handle, muffle);
            mixer_.set_front(p.handle, sound_front(*world, sound, listener, p.aside));
            continue;
        }
        bool pending = false;
        Clip c = clip(sound, pending);
        if (!c) {
            p.failed = !pending;
            continue;
        }
        audio::Mixer::Voice v;
        v.left = gains.left;
        v.right = gains.right;
        v.pitch = pitch;
        v.loop = sound.loop || p.lost; // The lost files marked loops of their own.
        // What the player does in a window that pauses the game (a weapon
        // equipped, money gained) is heard at once.
        const bool in_window = paused && !sound.loop && world->player() && sound.source == world->player()->id();
        v.pausable = !sound.no_pause && !in_window;
        v.dry = sound.dry;
        v.room = room_share(*world, sound, listener, p.room, room_mix);
        v.muffle = muffle;
        v.echo = echo;
        v.placed = distance.has_value();
        v.front = sound_front(*world, sound, listener, p.aside);
        p.handle = mixer_.play(std::move(c), v);
        p.failed = p.handle == 0;
    }
    // Decoded files no sound plays any more go once they take much room.
    std::size_t bytes = 0;
    for (const auto& [key, f] : clips_) {
        if (f.wait_for(std::chrono::seconds(0)) == std::future_status::ready && f.get()) {
            bytes += f.get()->samples.size() * sizeof(std::int16_t);
        }
    }
    constexpr std::size_t kKeep = std::size_t{256} << 20;
    if (bytes > kKeep) {
        std::erase_if(clips_, [](const auto& entry) {
            const auto& f = entry.second;
            return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready && f.get().use_count() <= 1;
        });
    }
}

} // namespace openbl::game
