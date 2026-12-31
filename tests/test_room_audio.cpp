// OpenBL's own sound: the room reverb, headphones, even voices, distance
// (docs/AUDIO.md).
#include "openbl/audio/binaural.hpp"
#include "openbl/audio/loudness.hpp"
#include "openbl/audio/mixer.hpp"
#include "openbl/audio/reverb.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/game/room_probe.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/game/voice_levels.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <random>

using namespace openbl;

namespace {

constexpr int kRate = audio::Mixer::kRate;
constexpr float kPi = 3.14159265f;

double energy(const std::vector<float>& pairs, double from, double to) {
    double sum = 0;
    const auto end = std::min(static_cast<std::size_t>(to * kRate) * 2, pairs.size());
    for (std::size_t i = static_cast<std::size_t>(from * kRate) * 2; i < end; ++i) {
        sum += static_cast<double>(pairs[i]) * pairs[i];
    }
    return sum;
}
double decibels(double a, double b) {
    return 10.0 * std::log10(a / b);
}

// `seconds` of noise in 512-frame buffers, then silence to `total`: what a
// room gives back.
std::vector<float> reverb_of(audio::RoomReverb& reverb, double seconds, double total) {
    std::mt19937 rng(1);
    std::normal_distribution<float> noise(0.0f, 1000.0f);
    std::vector<float> out;
    float low[2] = {0, 0};
    const int buffers = static_cast<int>(total * kRate / 512);
    for (int b = 0; b < buffers; ++b) {
        std::vector<float> in(1024, 0.0f), back(1024, 0.0f);
        if (b * 512 < seconds * kRate) {
            // Mostly under 1 kHz, where the lines' low-passes take little.
            for (std::size_t i = 0; i < in.size(); ++i) {
                low[i % 2] += 0.13f * (noise(rng) - low[i % 2]);
                in[i] = low[i % 2] / std::sqrt(0.13f / (2.0f - 0.13f));
            }
        }
        reverb.process(in.data(), back.data(), 512);
        out.insert(out.end(), back.begin(), back.end());
    }
    return out;
}

formats::AudioClip sine(float hz, float peak, float seconds, std::uint32_t rate = 48000) {
    formats::AudioClip c;
    c.sample_rate = rate;
    c.channels = 1;
    for (std::size_t i = 0; i < static_cast<std::size_t>(seconds * static_cast<float>(rate)); ++i) {
        c.samples.push_back(static_cast<std::int16_t>(
            std::lround(32767.0f * peak * std::sin(2.0f * kPi * hz * static_cast<float>(i) / static_cast<float>(rate)))));
    }
    return c;
}

std::vector<float> render(audio::Mixer& mixer, double seconds) {
    std::vector<float> out;
    for (int f = 0; f < seconds * kRate; f += 512) {
        std::vector<float> b(1024);
        mixer.render(b.data(), 512);
        out.insert(out.end(), b.begin(), b.end());
    }
    return out;
}

} // namespace

TEST_CASE("Room reverb: a sound dies away in the room's time, at its level") {
    for (const float seconds : {0.4f, 1.5f, 3.0f}) {
        for (const float size : {2.0f, 6.0f, 20.0f}) {
            if (size / seconds > 20.0f) {
                continue; // So few echoes in its time that each is a step of its own.
            }
            CAPTURE(seconds);
            CAPTURE(size);
            audio::RoomReverb reverb;
            reverb.set_room({size, seconds, 16000.0f, 0.3f});
            const double on = 1.0 + 2.0 * seconds;
            const std::vector<float> out = reverb_of(reverb, on, on + seconds);
            // Steady: 0.3 of the noise's 1000, less what the highs lose.
            const double rms = std::sqrt(energy(out, on - 0.5, on) / kRate);
            CHECK(rms > 0.5 * 300 * std::sqrt(2.0));
            CHECK(rms < 1.4 * 300 * std::sqrt(2.0));
            // From an eighth of the time after to five eighths: 30 dB, or
            // more as the highs go sooner.
            const double w = seconds / 10.0;
            const double fell = decibels(energy(out, on + seconds * 0.15, on + seconds * 0.15 + w),
                                         energy(out, on + seconds * 0.65, on + seconds * 0.65 + w));
            MESSAGE("size " << size << " m, " << seconds << " s: rms " << rms / std::sqrt(2.0) << ", fell " << fell << " dB");
            CHECK(fell > 25.0);
            CHECK(fell < 48.0);
        }
    }
}

TEST_CASE("Room reverb: none asked for, none given; a change of room does not click or grow") {
    audio::RoomReverb reverb;
    CHECK(reverb.silent());
    CHECK(energy(reverb_of(reverb, 0.5, 0.5), 0, 1) == 0.0);
    std::mt19937 rng(2);
    std::vector<float> in(1024), out(1024);
    float last = 0, most = 0, step = 0;
    for (int b = 0; b < 1500; ++b) {
        if (b % 60 == 0) {
            const float big = static_cast<float>((b / 60) % 5);
            reverb.set_room({1.5f + 6.0f * big, 0.3f + 0.7f * big, 5000.0f, 0.3f});
        }
        for (int f = 0; f < 512; ++f) {
            in[2 * f] = in[2 * f + 1] = 1000.0f * std::sin(2.0f * kPi * 220.0f * static_cast<float>(b * 512 + f) / kRate);
        }
        std::fill(out.begin(), out.end(), 0.0f);
        reverb.process(in.data(), out.data(), 512);
        for (int f = 0; f < 512; ++f) {
            most = std::max(most, std::fabs(out[2 * f]));
            step = std::max(step, std::fabs(out[2 * f] - last));
            last = out[2 * f];
        }
    }
    CHECK(most < 1500.0f);
    // A 220 Hz tone moves 0.031 of its height a sample.
    CHECK(step < most * 0.08f);
    reverb.set_room({4.0f, 0.5f, 5000.0f, 0.0f});
    std::fill(in.begin(), in.end(), 0.0f);
    for (int b = 0; b < 200; ++b) {
        reverb.process(in.data(), out.data(), 512);
    }
    CHECK(reverb.silent());
}

TEST_CASE("Room reverb: the lows and the highs die in their own time") {
    // How far a tone's reverb falls in half a second, in a room of 1.5 s.
    const auto fell = [](float hz, float low, float high) {
        audio::RoomReverb reverb;
        audio::RoomAcoustics room{6.0f, 1.5f, 16000.0f, 0.3f};
        room.low = low;
        room.high = high;
        reverb.set_room(room);
        std::vector<float> out;
        for (int b = 0; b < 300; ++b) {
            std::vector<float> in(1024, 0.0f), back(1024, 0.0f);
            for (int f = 0; f < 512 && b < 200; ++f) {
                in[2 * f] = in[2 * f + 1] = 1000.0f * std::sin(2.0f * kPi * hz * static_cast<float>(b * 512 + f) / kRate);
            }
            reverb.process(in.data(), back.data(), 512);
            out.insert(out.end(), back.begin(), back.end());
        }
        const double end = 200 * 512.0 / kRate;
        return decibels(energy(out, end + 0.1, end + 0.3), energy(out, end + 0.6, end + 0.8));
    };
    CHECK(fell(700.0f, 1.0f, 1.0f) == doctest::Approx(20.0).epsilon(0.25));
    CHECK(fell(700.0f, 2.0f, 0.4f) == doctest::Approx(20.0).epsilon(0.35));
    CHECK(fell(70.0f, 2.0f, 0.4f) < 14.0);
    CHECK(fell(70.0f, 0.5f, 1.0f) > 28.0);
    CHECK(fell(8000.0f, 1.0f, 0.4f) > 35.0);
    CHECK(fell(8000.0f, 1.0f, 1.0f) < 28.0);
}

TEST_CASE("Room reverb: a wall's echo comes when it should, from its side, and makes the whole no louder") {
    audio::RoomAcoustics room{20.0f, 1.5f, 16000.0f, 0.3f};
    room.echoes[0] = {0.05f, 0.1f, 0.6f};
    room.tail = std::sqrt(1.0f - (0.01f + 0.36f) / 2.0f);
    audio::RoomReverb reverb;
    reverb.set_room(room);
    std::vector<float> out;
    for (int b = 0; b < 200; ++b) {
        std::vector<float> in(1024, 0.0f), back(1024, 0.0f);
        if (b == 100) {
            in[0] = in[1] = 10000.0f; // A click, once the room is there.
        }
        reverb.process(in.data(), back.data(), 512);
        out.insert(out.end(), back.begin(), back.end());
    }
    const auto at = [&](double seconds, int side) {
        return std::fabs(out[(100 * 512 + static_cast<std::size_t>(std::lround(seconds * kRate))) * 2 + side]);
    };
    CHECK(at(0.05, 1) > 1000.0f);
    CHECK(at(0.05, 1) > 4.0f * at(0.05, 0));
    CHECK(at(0.04, 1) < 10.0f);
    // A steady noise's reverb is as loud with it as without.
    audio::RoomReverb with, without;
    with.set_room(room);
    room.echoes = {};
    room.tail = 1.0f;
    without.set_room(room);
    CHECK(std::fabs(decibels(energy(reverb_of(with, 6.0, 6.0), 4, 6), energy(reverb_of(without, 6.0, 6.0), 4, 6))) < 0.8);
}

TEST_CASE("Room reverb: it costs the audio thread little") {
    audio::RoomReverb reverb;
    audio::RoomAcoustics room{6.0f, 1.5f, 8000.0f, 0.3f, 1.6f, 0.5f};
    for (std::size_t i = 0; i < room.echoes.size(); ++i) {
        room.echoes[i] = {0.01f + 0.01f * static_cast<float>(i), 0.2f, 0.2f};
    }
    reverb.set_room(room);
    const auto start = std::chrono::steady_clock::now();
    reverb_of(reverb, 2.0, 2.0);
    const double share = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() / 2.0;
    MESSAGE("the reverb takes " << share * 100.0 << "% of the time it sounds");
    CHECK(share < 0.5); // (This build is not optimised.)
}

TEST_CASE("Rooms: the first echoes are the near walls' own") {
    // A room of 10 x 10 x 3 m, the listener 1.6 m up and 2 m from the wall
    // at -x, looking along +y: that wall is on the left.
    const formats::Vec3 at{0.0f, 0.0f, 1.6f / 0.0254f};
    const float lo[3] = {-2.0f, -5.0f, -1.6f}, hi[3] = {8.0f, 5.0f, 1.4f};
    std::vector<game::RoomRay> rays;
    for (int i = 0; i < 64; ++i) {
        const float z = 1.0f - (2.0f * static_cast<float>(i) + 1.0f) / 64.0f, r = std::sqrt(1.0f - z * z);
        const float turn = static_cast<float>(i) * kPi * (3.0f - std::sqrt(5.0f));
        const float d[3] = {r * std::cos(turn), r * std::sin(turn), z};
        game::RoomRay ray{1e9f, 1.0f, 0.03f, false, 0.02f, 0.06f};
        for (int a = 0; a < 3; ++a) {
            const float t = (d[a] > 0 ? hi[a] : lo[a]) / d[a];
            if (t < ray.distance) {
                ray.distance = t;
                ray.slant = std::fabs(d[a]);
                ray.normal = {};
                ray.normal[static_cast<std::size_t>(a)] = d[a] > 0 ? -1.0f : 1.0f;
                ray.plane = (d[a] > 0 ? -1.0f : 1.0f) * ((d[a] > 0 ? hi[a] : lo[a]) + (a == 2 ? 1.6f : 0.0f));
            }
        }
        rays.push_back(ray);
    }
    audio::RoomAcoustics room = game::room_acoustics(rays.data(), rays.size());
    CHECK(room.low > 1.0f);  // Stone: a dark tail.
    CHECK(room.high < 0.9f);
    game::first_echoes(room, rays.data(), rays.size(), at, {1.0f, 0.0f, 0.0f});
    float power = 0.0f;
    bool left = false, right = false, floor = false;
    int count = 0;
    for (const audio::FirstEcho& e : room.echoes) {
        power += (e.left * e.left + e.right * e.right) / 2.0f;
        count += e.left + e.right > 0.0f;
        left = left || (std::fabs(e.seconds - 4.0f / 343.0f) < 1e-3f && e.left > 2.0f * e.right);
        right = right || (std::fabs(e.seconds - 16.0f / 343.0f) < 1e-3f && e.right > 2.0f * e.left);
        floor = floor || std::fabs(e.seconds - 3.2f / 343.0f) < 1e-4f;
    }
    CHECK(count == 5); // Four walls and the ceiling.
    CHECK(left);
    CHECK(right);
    CHECK_FALSE(floor);
    CHECK(power <= game::kEchoShare + 1e-4f);
    CHECK(power + room.tail * room.tail == doctest::Approx(1.0f));
    // Tile keeps its highs longer than stone, and carpet nothing for long.
    const auto of = [&](game::Absorption a) {
        for (auto& r : rays) {
            r.low = a.low;
            r.absorbed = a.mid;
            r.high = a.high;
        }
        return game::room_acoustics(rays.data(), rays.size());
    };
    formats::SurfaceProperty tile, stone;
    tile.game_material = 'T';
    stone.game_material = 'C';
    const auto highs = [&](const formats::SurfaceProperty& s) {
        const audio::RoomAcoustics r = of(game::absorption(s));
        return r.seconds * r.high;
    };
    CHECK(highs(tile) > 1.05f * highs(stone));
    CHECK(of({0.08f, 0.35f, 0.6f}).seconds < 0.4f * of(game::absorption(stone)).seconds);
    // The same way under an open sky: nothing to come back.
    for (auto& r : rays) {
        r.open = true;
    }
    room = game::room_acoustics(rays.data(), rays.size());
    game::first_echoes(room, rays.data(), rays.size(), at, {1.0f, 0.0f, 0.0f});
    CHECK(room.echoes == decltype(room.echoes){});
}

TEST_CASE("Headphones: the far ear hears later and duller") {
    const audio::EarPath ahead = audio::ear_path(0.0f), near = audio::ear_path(1.0f), far = audio::ear_path(-1.0f);
    CHECK(near.delay == doctest::Approx(0.0f));
    // Woodworth's 0.66 ms for a head of 8.75 cm.
    CHECK((far.delay - near.delay) / kRate * 1000.0f == doctest::Approx(0.656f).epsilon(0.01));
    CHECK(ahead.highs == doctest::Approx(1.0f));
    CHECK(near.highs > 2.0f);
    CHECK(far.highs < 0.5f);
    const auto level = [](float hz, float side) {
        audio::Binaural ears;
        double l = 0, r = 0;
        for (int b = 0; b < 20; ++b) {
            ears.start(side, 512);
            for (int f = 0; f < 512; ++f) {
                float a, c;
                ears.next(std::sin(2.0f * kPi * hz * static_cast<float>(b * 512 + f) / kRate), a, c);
                if (b >= 4) {
                    l += a * a;
                    r += c * c;
                }
            }
        }
        return std::pair{decibels(l, 0.5 * 16 * 512), decibels(r, 0.5 * 16 * 512)};
    };
    // Ahead: as it was.
    CHECK(level(3000.0f, 0.0f).first == doctest::Approx(0.0).epsilon(0.6));
    // From the right: low notes in both ears alike, highs apart.
    CHECK(std::fabs(level(80.0f, 1.0f).second - level(80.0f, 1.0f).first) < 0.5);
    CHECK(level(6000.0f, 1.0f).second - level(6000.0f, 1.0f).first > 12.0);
}

TEST_CASE("Loudness: BS.1770's own check, and lines made louder without clipping") {
    // A 997 Hz sine at full scale in one channel: -3.01 LUFS.
    CHECK(*audio::loudness(sine(997.0f, 1.0f, 3.0f)) == doctest::Approx(-3.01).epsilon(0.02));
    CHECK(*audio::loudness(sine(997.0f, 0.1f, 3.0f, 22050)) == doctest::Approx(-23.01).epsilon(0.02));
    CHECK_FALSE(audio::loudness(sine(997.0f, 0.0f, 1.0f)));
    // Silence between words does not count.
    formats::AudioClip gap = sine(997.0f, 0.1f, 3.0f);
    gap.samples.resize(gap.samples.size() * 2, 0);
    CHECK(*audio::loudness(gap) == doctest::Approx(-23.0).epsilon(0.03));

    const formats::AudioClip quiet = sine(440.0f, 0.2f, 1.0f);
    CHECK(*audio::loudness(audio::louder(quiet, 6.0f)) - *audio::loudness(quiet) == doctest::Approx(6.0).epsilon(0.01));
    CHECK(*audio::loudness(audio::louder(quiet, -4.0f)) - *audio::loudness(quiet) == doctest::Approx(-4.0).epsilon(0.01));
    // Near full scale: held under it, its shape kept (no flat tops).
    const formats::AudioClip loud = audio::louder(sine(440.0f, 0.8f, 1.0f), 6.0f);
    int top = 0, flat = 0;
    for (std::size_t i = 1; i < loud.samples.size(); ++i) {
        top = std::max(top, std::abs(static_cast<int>(loud.samples[i])));
        flat += std::abs(static_cast<int>(loud.samples[i])) > 30000 && loud.samples[i] == loud.samples[i - 1];
    }
    CHECK(top <= 31700);
    CHECK(top > 30000);
    CHECK(flat < 900); // At most a pair to a peak.
}

TEST_CASE("The mixer: the room reverb, headphones and what leaves a sound as it was") {
    auto clip = std::make_shared<const formats::AudioClip>(sine(1000.0f, 0.2f, 0.3f, kRate));
    const auto play = [&](auto&& set) {
        audio::Mixer mixer(false);
        audio::Mixer::Voice v;
        set(mixer, v);
        CHECK(mixer.play(clip, v) != 0);
        return render(mixer, 1.0);
    };
    const audio::RoomAcoustics hall{8.0f, 1.5f, 8000.0f, 0.3f};
    const auto plain = play([](audio::Mixer&, audio::Mixer::Voice&) {});
    CHECK(energy(plain, 0.35, 1.0) == 0.0);
    // Fed to the room, it rings on after its end.
    const auto echoing = play([&](audio::Mixer& m, audio::Mixer::Voice& v) {
        m.set_room_reverb(hall);
        v.echo = 1.0f;
    });
    CHECK(energy(echoing, 0.35, 1.0) > 0.001 * energy(plain, 0.0, 0.3));
    CHECK(energy(echoing, 0.35, 1.0) < 0.1 * energy(plain, 0.0, 0.3));
    // Not fed, dry, Environmental Effects off, or in a room the map names.
    const auto same = [&](const std::vector<float>& out) {
        float most = 0;
        for (std::size_t i = 0; i < out.size(); ++i) {
            most = std::max(most, std::fabs(out[i] - plain[i]));
        }
        return most < 1e-7f; // 24 bits.
    };
    CHECK(same(play([&](audio::Mixer& m, audio::Mixer::Voice&) { m.set_room_reverb(hall); })));
    CHECK(same(play([&](audio::Mixer& m, audio::Mixer::Voice& v) {
        m.set_room_reverb(hall);
        v.echo = 1.0f;
        v.dry = true;
    })));
    CHECK(play([&](audio::Mixer& m, audio::Mixer::Voice& v) {
              m.set_room_reverb(hall);
              v.echo = 1.0f;
              m.set_dsp_enabled(false);
          }) == plain);
    CHECK(play([&](audio::Mixer& m, audio::Mixer::Voice& v) {
              m.set_room_reverb(hall);
              v.echo = 1.0f;
              m.set_room_dsp(5);
          }) == plain);
    // Headphones: what has no place is as it was; what has is in both ears.
    CHECK(play([&](audio::Mixer& m, audio::Mixer::Voice&) { m.set_headphones(true); }) == plain);
    const auto side = [&](bool on) {
        const auto out = play([&](audio::Mixer& m, audio::Mixer::Voice& v) {
            m.set_headphones(on);
            m.set_3d(false);
            v.placed = true;
            v.left = 0.0f;
            v.right = 2.0f;
        });
        double l = 0, r = 0;
        for (std::size_t i = 0; i < out.size(); i += 2) {
            l += out[i] * out[i];
            r += out[i + 1] * out[i + 1];
        }
        return std::pair{l, r};
    };
    CHECK(side(false).first == 0.0);
    CHECK(side(true).first > 0.0);
    CHECK(side(true).second > 2.0 * side(true).first);
    // What is recorded is what is mixed.
    audio::Mixer mixer(false);
    mixer.record();
    mixer.play(*clip);
    CHECK(render(mixer, 0.5) == mixer.take_recording());
}

TEST_CASE("Rooms: size and time from what is round the listener") {
    // A ball of concrete 5 m in radius: V / S = r / 3.
    std::vector<game::RoomRay> rays(64, {5.0f, 1.0f, 0.03f, false});
    const audio::RoomAcoustics ball = game::room_acoustics(rays.data(), rays.size());
    CHECK(ball.size == doctest::Approx(5.0f));
    CHECK(ball.seconds == doctest::Approx(0.161f * (5.0f / 3.0f) / 0.10f).epsilon(0.01));
    CHECK(ball.level > 0.3f);
    // Carpet all round: short, quiet and dull.
    for (auto& r : rays) {
        r.absorbed = 0.35f;
    }
    const audio::RoomAcoustics soft = game::room_acoustics(rays.data(), rays.size());
    CHECK(soft.seconds < 0.7f);
    CHECK(soft.damping < ball.damping);
    // The sky over half of it.
    for (std::size_t i = 0; i < 32; ++i) {
        rays[i] = {60.0f, 1.0f, 1.0f, true};
    }
    const audio::RoomAcoustics street = game::room_acoustics(rays.data(), rays.size());
    CHECK(street.level < 0.3f * ball.level);
}

TEST_CASE("Distance: far sounds muffled, moving ones raised and lowered") {
    CHECK(game::distance_muffle(200.0f) == 0.0f);
    CHECK(audio::Mixer::muffle_cutoff(game::distance_muffle(1000.0f)) > 9000.0f);
    CHECK(game::distance_muffle(1e6f) == doctest::Approx(0.7f));
    const auto pitch = [](float speed, float dt) {
        game::Doppler d;
        float p = 1.0f;
        float x = 5000.0f;
        for (float t = 0; t < 1.0f; t += dt) {
            p = d.update({x, 0, 0}, {0, 0, 0}, dt);
            x -= speed * dt;
        }
        return p;
    };
    CHECK(pitch(1350.0f, 1 / 60.0f) == doctest::Approx(1.0f / (1.0f - 0.095f)).epsilon(0.005));
    CHECK(pitch(1350.0f, 1 / 300.0f) == doctest::Approx(1.0f / (1.0f - 0.095f)).epsilon(0.005));
    CHECK(pitch(-1350.0f, 1 / 60.0f) < 0.93f);
    CHECK(pitch(50.0f, 1 / 60.0f) == 1.0f);   // Walking: nothing.
    CHECK(pitch(9000.0f, 1 / 60.0f) == 1.0f); // Put somewhere else.
}

TEST_CASE("Voice levels integration: the game's quietest and loudest characters") {
    auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem files(*dir);
    game::VoiceLevels levels(files);
    CHECK(game::VoiceLevels::is_line("Character\\dlg\\Santa Monica\\doris\\line1_col_e.mp3"));
    CHECK(levels.decibels("music/x.mp3") == 0.0f);
    float least = 100, most = -100;
    std::map<std::string, std::string> folders;
    for (const std::string& p : files.list_files()) {
        if (game::VoiceLevels::is_line(p)) {
            folders.emplace(p.substr(0, p.rfind('/')), p);
        }
    }
    CHECK(folders.size() > 90);
    double worst = 0, all = 0;
    for (const auto& [folder, path] : folders) {
        const auto start = std::chrono::steady_clock::now();
        const float db = levels.decibels(path);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        worst = std::max(worst, ms);
        all += ms;
        CHECK(std::fabs(db) <= 6.0f);
        CHECK(levels.decibels(path) == db);
        if (db < least || db > most) {
            MESSAGE(folder << " " << db);
        }
        least = std::min(least, db);
        most = std::max(most, db);
    }
    MESSAGE(folders.size() << " characters, measured in " << all / static_cast<double>(folders.size()) << " ms, the slowest in " << worst);
    CHECK(least < -3.0f);
    CHECK(most > 3.0f);
}

TEST_CASE("Rooms integration: a street is open, rooms ring by their size and surfaces") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::map<std::string, audio::RoomAcoustics> rooms;
    for (const char* map : {"hw_hub_1", "sm_pawnshop_1", "la_museum_1", "hw_ash_sewer_1", "ch_temple_2"}) {
        game::Session session(gfs, {});
        session.start(map);
        const sim::World& w = session.world();
        REQUIRE(w.player());
        game::RoomProbe probe;
        const auto start = std::chrono::steady_clock::now();
        audio::RoomAcoustics r;
        for (int i = 0; i < 16; ++i) {
            r = probe.update(w, w.player()->eye(), {0, -1, 0});
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        MESSAGE(std::string(map) << ": " << r.size << " m, " << r.seconds << " s, " << r.damping << " Hz, level " << r.level << "; "
                    << ms << " ms for all " << game::RoomProbe::kRays << " rays, preset " << w.player()->room_dsp(w));
        CHECK(r.seconds >= 0.15f);
        CHECK(r.seconds <= 4.0f);
        // Standing still, it settles where it is.
        audio::RoomAcoustics again;
        for (int i = 0; i < 64; ++i) {
            again = probe.update(w, w.player()->eye(), {0, -1, 0});
        }
        CHECK(again.size == doctest::Approx(r.size));
        rooms.emplace(map, r);
    }
    CHECK(rooms.at("hw_hub_1").level < rooms.at("la_museum_1").level);
}

TEST_CASE("Balanced mix: loud peaks are turned down, a quiet mix goes through as it is") {
    // Quiet: the same samples, kDelay frames later, whatever the buffers.
    const std::size_t delay = audio::Limiter::kDelay;
    std::vector<float> quiet(2 * 5000);
    for (std::size_t i = 0; i < quiet.size(); ++i) {
        quiet[i] = 30000.0f * std::sin(static_cast<float>(i) * 0.05f);
    }
    audio::Limiter limiter;
    std::vector<float> out = quiet;
    for (int at = 0; at < 5000; at += 700) {
        limiter.process(&out[static_cast<std::size_t>(at) * 2], nullptr, std::min(700, 5000 - at));
        CHECK(limiter.least() == 1.0f);
    }
    bool same = true;
    for (std::size_t i = delay * 2; i < out.size(); ++i) {
        same = same && out[i] == quiet[i - delay * 2];
    }
    CHECK(same);
    // Bursts at three times full scale over it, in either pair: nothing over
    // the top, both pairs turned down alike, no jump of the gain, and as it
    // was a second later.
    std::vector<float> front(2 * 60000, 8000.0f), rear(2 * 60000, 4000.0f);
    for (std::size_t i = 10000; i < 10400; ++i) {
        front[2 * i] = i % 2 ? 98000.0f : -98000.0f;
        rear[2 * (i + 2000)] = -90000.0f;
    }
    audio::Limiter four;
    four.process(front.data(), rear.data(), 60000);
    CHECK(four.least() < 0.35f);
    float most = 0, step = 0;
    bool alike = true;
    for (std::size_t i = delay; i < 60000; ++i) {
        most = std::max({most, std::fabs(front[2 * i]), std::fabs(rear[2 * i])});
        alike = alike && std::fabs(front[2 * i + 1] - 2.0f * rear[2 * i + 1]) < 0.01f;
        if (i > delay) {
            step = std::max(step, std::fabs(front[2 * i + 1] - front[2 * i - 1]));
        }
    }
    CHECK(most <= audio::Limiter::kTop + 1.0f);
    CHECK(most > audio::Limiter::kTop * 0.98f);
    CHECK(alike);
    CHECK(step < 8000.0f * 0.02f);
    CHECK(front[2 * 9000 + 1] == 8000.0f);
    CHECK(front[2 * 59999 + 1] > 7990.0f);

    // In the mixer: two loud tones at once are cut off without it.
    auto loud = std::make_shared<const formats::AudioClip>(sine(500.0f, 0.9f, 0.5f, kRate));
    const auto play = [&](bool on) {
        audio::Mixer mixer(false);
        mixer.set_limiter(on);
        mixer.play(loud, {});
        mixer.play(loud, {});
        return render(mixer, 0.4);
    };
    const auto cut = play(false), kept = play(true);
    const auto at_top = [](const std::vector<float>& v) {
        return std::ranges::count_if(v, [](float s) { return std::fabs(s) >= 0.999f; });
    };
    CHECK(at_top(cut) > 1000);
    CHECK(at_top(kept) == 0);
}
