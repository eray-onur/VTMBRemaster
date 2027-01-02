#include "openbl/audio/spatial.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/entity_io.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/sound_scheme.hpp"
#include "openbl/formats/surface_properties.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/formats/vpk.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <thread>

using namespace openbl;

namespace {

formats::BspFile map_from(std::string_view entities) {
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(entities);
    return bsp;
}

// The sounds a world plays, by file.
std::multiset<std::string> playing(const sim::World& world) {
    std::multiset<std::string> out;
    for (const auto& [id, s] : world.sounds()) {
        out.insert(s.path);
    }
    return out;
}

// A 16-bit mono PCM WAV of `frames` silent frames at 22,050 Hz, marking a
// loop over all of them ("smpl") if asked.
std::vector<std::byte> pcm_wav(std::uint32_t frames, bool loop) {
    std::vector<std::byte> d;
    auto raw = [&](const void* p, std::size_t n) {
        const auto* b = static_cast<const std::byte*>(p);
        d.insert(d.end(), b, b + n);
    };
    auto u16 = [&](std::uint16_t v) { raw(&v, 2); };
    auto u32 = [&](std::uint32_t v) { raw(&v, 4); };
    raw("RIFF", 4);
    u32(0);
    raw("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(1);
    u32(22050);
    u32(44100);
    u16(2);
    u16(16);
    raw("data", 4);
    u32(frames * 2);
    d.resize(d.size() + frames * 2);
    if (loop) {
        raw("smpl", 4);
        u32(36 + 24);
        for (int i = 0; i < 7; ++i) {
            u32(0);
        }
        u32(1);
        u32(0);
        for (const std::uint32_t v : {0u, 0u, 0u, frames - 1, 0u, 0u}) {
            u32(v);
        }
    }
    return d;
}

const sim::Sound* sound_of(const sim::World& world, std::string_view path) {
    for (const auto& [id, s] : world.sounds()) {
        if (s.path == path) {
            return &s;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Sound levels and distance falloff as the original's engine computes them") {
    // vampire.dll: 20 log10(radius / 36) + 40, truncated.
    CHECK(sim::soundlevel_for_radius(1250) == 70);
    CHECK(sim::soundlevel_for_radius(1600) == 72);
    CHECK(sim::soundlevel_for_radius(36) == 40);
    CHECK(sim::soundlevel_for_radius(0) == 0);
    // engine.dll's gain: 1 everywhere for level 0.
    CHECK(audio::distance_gain(0, 5000) == 1.0f);
    // 75 dB at 36 units: relative distance 0.180, gain 5.55, compressed to
    // 1 - 1 / (11.31 x 5.55^2.5).
    CHECK(audio::distance_gain(75, 36) == doctest::Approx(0.99878).epsilon(1e-4));
    // At 1000 units: 1 / (1000 x 0.00494 x 10^(4 x 0.833 / 20)) = 0.1379.
    CHECK(audio::distance_gain(75, 1000) == doctest::Approx(0.13792).epsilon(1e-3));
    // It falls with distance, and never to zero.
    float last = 2;
    for (float d = 10; d < 20000; d *= 1.5f) {
        const float g = audio::distance_gain(70, d);
        CHECK(g <= last);
        CHECK(g > 0);
        last = g;
    }
    CHECK(audio::distance_gain(70, 19000) == doctest::Approx(0.001f));
    // Two speakers: in front, half each; hard right, all on the right.
    CHECK(audio::pan(1, 0).left == doctest::Approx(0.5f));
    CHECK(audio::pan(1, 0).right == doctest::Approx(0.5f));
    CHECK(audio::pan(0.8f, 1).right == doctest::Approx(0.8f));
    CHECK(audio::pan(0.8f, 1).left == doctest::Approx(0.0f));
    // Four speakers (the original's snd_surround split): ahead all front,
    // behind all rear, beside half each; the shares always sum to 1.
    CHECK(audio::front_rear(1).front == doctest::Approx(1.0f));
    CHECK(audio::front_rear(-1).rear == doctest::Approx(1.0f));
    CHECK(audio::front_rear(0).front == doctest::Approx(0.5f));
    CHECK(audio::front_rear(0.3f).front + audio::front_rear(0.3f).rear == doctest::Approx(1.0f));
    // On two speakers (OpenBL's): muffled only behind, most straight behind.
    CHECK(audio::rear_muffle(1) == 0.0f);
    CHECK(audio::rear_muffle(0) == 0.0f);
    CHECK(audio::rear_muffle(-1) == doctest::Approx(audio::kRearMuffle));
    CHECK(audio::rear_muffle(-0.5f) == doctest::Approx(audio::kRearMuffle / 2));
    // The speakers' layouts: the rear pair to the back (sides on 7, both on
    // 8), nothing on the centre or the LFE.
    const float front[2] = {1, 2}, rear[2] = {3, 4};
    float out[8];
    audio::spread(front, rear, 1, 4, out);
    CHECK((out[0] == 1 && out[1] == 2 && out[2] == 3 && out[3] == 4));
    audio::spread(front, rear, 1, 6, out);
    CHECK((out[0] == 1 && out[1] == 2 && out[2] == 0 && out[3] == 0 && out[4] == 3 && out[5] == 4));
    audio::spread(front, rear, 1, 7, out);
    CHECK((out[4] == 0 && out[5] == 3 && out[6] == 4));
    audio::spread(front, rear, 1, 8, out);
    CHECK(out[4] == doctest::Approx(3 * 0.70710678f));
    CHECK(out[7] == doctest::Approx(4 * 0.70710678f));
    audio::spread(front, nullptr, 1, 5, out);
    CHECK((out[0] == 1 && out[1] == 2 && out[2] == 0 && out[3] == 0 && out[4] == 0));
}

TEST_CASE("Sound schemes: blocks, defaults and limits as vampire.dll reads them") {
    const auto doc = formats::parse_keyvalues(R"(SoundScheme
{
    SchemeParams { "RandomSoundCount" "9" "RoomDSP" "300" }
    Music { "Filename" "music/Santa_Monica/Santa_Monica_Theme2.mp3" "Volume" "40" "NoPause" "1" }
    Combat { "Filename" "music/Default_Combat.mp3" }
    Ambient { "Filename" "area/first.wav" }
    Ambient { "Filename" "Area\Downtown\Downtown_Main.wav" "Volume" "250" "Dry" "0" }
    RandomSound
    {
        "Filename" "environmental/animals/cat_1.wav"
        "PitchMin" "95" "PitchMax" "110"
        "Volume" "50" "Frequency" "5"
        "AudibleRadius" "3000" "DistMin" "500" "DistMax" "1000"
        "HeightMin" "0" "HeightMax" "700"
    }
    RandomSound { "Filename" "environmental/city/car alarm.wav" }
    Unknown { "Filename" "nothing.wav" }
})");
    const formats::SoundScheme s = formats::parse_sound_scheme(doc);
    CHECK(s.random_sound_count == 6);
    CHECK(s.room_dsp == 255);
    REQUIRE(s.music);
    CHECK(s.music->volume == doctest::Approx(0.4f));
    CHECK(s.music->no_pause);
    CHECK(s.music->dry); // Tracks are dry unless they say not.
    REQUIRE(s.combat);
    CHECK(s.combat->volume == doctest::Approx(0.5f)); // Volume 50 unless given.
    REQUIRE(s.ambient);
    CHECK(s.ambient->file == "Area\\Downtown\\Downtown_Main.wav"); // The later block wins.
    CHECK(s.ambient->volume == 1.0f);
    CHECK_FALSE(s.ambient->dry);
    CHECK_FALSE(s.alert);
    REQUIRE(s.random_sounds.size() == 2);
    const auto& cat = s.random_sounds[0];
    CHECK(cat.pitch_min == 95);
    CHECK(cat.pitch_max == 110);
    CHECK(cat.frequency == 5);
    CHECK(cat.audible_radius == 3000);
    CHECK(cat.height_max == 700);
    CHECK(cat.angle_max == 360);
    const auto& alarm = s.random_sounds[1];
    CHECK(alarm.volume == doctest::Approx(0.2f));
    CHECK(alarm.frequency == 10);
    CHECK(alarm.audible_radius == 1600);
    CHECK(alarm.dist_min == 800);
    CHECK(alarm.dist_max == 1400);
    CHECK(alarm.height_min == 20);
    CHECK_FALSE(alarm.dry);
}

TEST_CASE("Sound schemes: tracks fade, the same file carries on, the mood picks the music") {
    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" })");
    sim::World world(bsp);
    world.start();
    sim::SoundSchemes& schemes = world.sound_schemes();
    formats::SoundScheme a;
    a.ambient = formats::SchemeTrack{"area/street.wav", 0.4f};
    a.music = formats::SchemeTrack{"music/theme.mp3", 0.5f};
    a.combat = formats::SchemeTrack{"music/combat.mp3", 0.8f};
    schemes.fade_in(world, a, 2.0f);
    world.advance(1.0);
    // Halfway up, the music; the combat track waits silent.
    const auto& tracks = schemes.tracks();
    CHECK(tracks[sim::SoundSchemes::kMusic].volume == doctest::Approx(0.25f));
    CHECK(tracks[sim::SoundSchemes::kAmbient].volume == doctest::Approx(0.2f));
    CHECK(tracks[sim::SoundSchemes::kCombat].volume == 0.0f);
    CHECK(playing(world) == std::multiset<std::string>{"area/street.wav", "music/theme.mp3"});
    world.advance(2.0);
    CHECK(tracks[sim::SoundSchemes::kMusic].volume == doctest::Approx(0.5f));
    const sim::Sound* music = sound_of(world, "music/theme.mp3");
    REQUIRE(music);
    CHECK(music->loop);
    CHECK(music->soundlevel == 0);
    CHECK(music->volume == doctest::Approx(0.5f));

    // A fight: the combat music fades up at its rate (0.8 over 2 s), the
    // music down; 15 s after the last of it, back.
    world.note_combat();
    world.advance(1.0);
    CHECK(schemes.mood() == sim::SoundSchemes::Mood::Combat);
    CHECK(tracks[sim::SoundSchemes::kCombat].volume == doctest::Approx(0.4f));
    CHECK(tracks[sim::SoundSchemes::kMusic].volume == doctest::Approx(0.25f));
    // It knows the calm track it takes over from.
    const sim::Sound* fight = sound_of(world, "music/combat.mp3");
    REQUIRE(fight);
    CHECK(fight->partner == sim::Sound::Partner{"music/theme.mp3", 0.5f, 0.8f});
    world.advance(14.5);
    CHECK(schemes.mood() == sim::SoundSchemes::Mood::Calm);
    CHECK(tracks[sim::SoundSchemes::kMusic].volume == doctest::Approx(0.5f));
    CHECK(tracks[sim::SoundSchemes::kCombat].volume == 0.0f);
    CHECK_FALSE(sound_of(world, "music/combat.mp3"));

    // Another scheme with the same music: it carries on (the same sound);
    // a new ambient loop fades in as the old one fades out.
    const sim::SoundId music_id = tracks[sim::SoundSchemes::kMusic].sound;
    formats::SoundScheme b;
    b.ambient = formats::SchemeTrack{"area/sewer.wav", 0.6f};
    b.music = formats::SchemeTrack{"music/theme.mp3", 0.3f};
    schemes.fade_in(world, b, 1.0f);
    world.advance(0.5);
    CHECK(tracks[sim::SoundSchemes::kMusic].sound == music_id);
    // Lower: at once, held to its new full volume as vampire.dll holds it.
    CHECK(tracks[sim::SoundSchemes::kMusic].volume == doctest::Approx(0.3f));
    CHECK(tracks[sim::SoundSchemes::kAmbient].volume == doctest::Approx(0.3f));
    REQUIRE(schemes.fading().size() == 1);
    CHECK(schemes.fading()[0].file == "area/street.wav");
    CHECK(schemes.fading()[0].volume == doctest::Approx(0.2f));
    world.advance(1.0);
    CHECK(schemes.fading().empty());
    CHECK(playing(world) == std::multiset<std::string>{"area/sewer.wav", "music/theme.mp3"});
    // Faded out: silence.
    schemes.fade_out(world, 0.5f);
    world.advance(1.0);
    CHECK(world.sounds().empty());
}

TEST_CASE("Sound schemes: silent while the map plays a fight's track of its own, as in the cemetery's last minute") {
    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" }
{ "classname" "ambient_generic" "targetname" "intense" "message" "Music/Creepy_Ambience_Combat.mp3" "health" "10" "spawnflags" "49" }
{ "classname" "ambient_generic" "targetname" "stem" "message" "Music/Stems/stem12.mp3" "health" "10" "spawnflags" "49" })");
    sim::World world(bsp);
    world.start();
    sim::SoundSchemes& schemes = world.sound_schemes();
    formats::SoundScheme a;
    a.ambient = formats::SchemeTrack{"area/wind.wav", 0.4f};
    a.music = formats::SchemeTrack{"music/theme.mp3", 0.5f};
    a.combat = formats::SchemeTrack{"music/crypts_combat.mp3", 0.8f};
    schemes.fade_in(world, a, 1.0f);
    const auto input = [&](const char* name, const char* what) {
        world.fire_input(world.find_by_name(name).front(), what, "", sim::kNoEntity, sim::kNoEntity);
    };
    world.note_combat();
    input("stem", "PlaySound"); // A stem goes over the music.
    world.advance(2.0);
    const auto& tracks = schemes.tracks();
    CHECK_FALSE(schemes.map_fight());
    CHECK(tracks[sim::SoundSchemes::kCombat].volume == doctest::Approx(0.8f));
    input("intense", "PlaySound");
    world.note_combat();
    world.advance(2.0);
    CHECK(schemes.map_fight());
    CHECK(tracks[sim::SoundSchemes::kCombat].volume == 0.0f);
    CHECK(tracks[sim::SoundSchemes::kAmbient].volume == doctest::Approx(0.4f));
    CHECK(sound_of(world, "music/crypts_combat.mp3") == nullptr);
    // It is over: the scheme's again.
    for (const auto& [id, sound] : std::map(world.sounds().begin(), world.sounds().end())) {
        if (sound.path.find("Creepy") != std::string::npos) {
            world.stop_sound(id);
        }
    }
    world.note_combat();
    world.advance(2.0);
    CHECK_FALSE(schemes.map_fight());
    CHECK(tracks[sim::SoundSchemes::kCombat].volume == doctest::Approx(0.8f));
}

TEST_CASE("ambient_soundscheme: one at a time is on, so one replaced can be faded in again") {
    test::TempDir tmp;
    const auto scheme = [&](std::string_view name, std::string_view text) {
        std::vector<std::byte> bytes(text.size());
        std::memcpy(bytes.data(), text.data(), text.size());
        test::write_raw(tmp.path() / "Vampire" / "sound" / "schemes" / name, bytes);
    };
    scheme("street.txt", R"("SoundScheme" { "Music" { "Filename" "music/calm.mp3" "Volume" "50" } })");
    scheme("vision.txt", R"("SoundScheme" { "Music" { "Filename" "music/dread.mp3" "Volume" "50" }
"Combat" { "Filename" "music/fight.mp3" "Volume" "50" } })");
    formats::write_vpk(tmp.path() / "Vampire" / "pack000.vpk", {});
    const vfs::GameFileSystem files(tmp.path());
    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" }
{ "classname" "ambient_soundscheme" "targetname" "street" "scheme_file" "sound/schemes/street.txt" "start_enabled" "1" }
{ "classname" "ambient_soundscheme" "targetname" "vision" "scheme_file" "sound/schemes/vision.txt" })");
    sim::World world(bsp);
    world.set_files(&files);
    world.start();
    world.advance(2.5);
    CHECK(playing(world) == std::multiset<std::string>{"music/calm.mp3"});
    const auto input = [&](std::string_view name, std::string_view what) {
        world.entity(world.find(name).front())->input(world, what, "1", sim::kNoEntity, sim::kNoEntity);
    };
    // Prelude II's church: no FadeOut between them, and a fight in the second.
    input("vision", "FadeIn");
    world.note_combat();
    world.advance(1.5);
    CHECK(playing(world) == std::multiset<std::string>{"music/fight.mp3"});
    // The first again, the mood still the fight's: the fight's track goes.
    input("street", "FadeIn");
    world.advance(1.5);
    CHECK(world.sounds().empty());
    // The replaced one's FadeOut is no longer its to give.
    input("vision", "FadeOut");
    world.advance(15.0);
    CHECK(playing(world) == std::multiset<std::string>{"music/calm.mp3"});
}

TEST_CASE("ambient_generic: loops, one-shots, silence, volume and fades") {
    // A game folder with the sounds: 22,050 Hz mono, of these lengths; the
    // hum marks a loop.
    test::TempDir tmp;
    auto sound = [&](std::string_view name, double seconds, bool loop = false) {
        test::write_raw(tmp.path() / "Vampire" / "sound" / name, pcm_wav(static_cast<std::uint32_t>(seconds * 22050), loop));
    };
    sound("Environmental/hum.wav", 0.5, true);
    for (const char* name : {"radio.wav", "wind.wav", "gone.wav", "voice.wav"}) {
        sound(name, 5.0);
    }
    sound("bang.wav", 0.3);
    sound("shout.wav", 0.3);
    formats::write_vpk(tmp.path() / "Vampire" / "pack000.vpk", {});
    const vfs::GameFileSystem files(tmp.path());

    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" }
{ "classname" "ambient_generic" "targetname" "hum" "message" "Environmental/hum.wav" "health" "6" "radius" "1250" "pitch" "90" "origin" "10 20 30" "spawnflags" "0" }
{ "classname" "ambient_generic" "targetname" "bang" "message" "bang.wav" "health" "10" "radius" "400" "spawnflags" "48" }
{ "classname" "ambient_generic" "targetname" "shout" "message" "shout.wav" "health" "10" "spawnflags" "33" }
{ "classname" "ambient_generic" "targetname" "radio" "message" "radio.wav" "health" "10" "spawnflags" "17" "flag_force_looping" "1" }
{ "classname" "ambient_generic" "targetname" "wind" "message" "wind.wav" "health" "10" "spawnflags" "16" "fadein" "1" "fadeout" "0.5" "volstart" "2" }
{ "classname" "ambient_generic" "targetname" "gone" "message" "gone.wav" "health" "10" "spawnflags" "0" }
{ "classname" "info_target" "targetname" "speaker" "origin" "100 200 300" }
{ "classname" "ambient_generic" "targetname" "voice" "message" "voice.wav" "spawnflags" "0" "SourceEntityName" "speaker" })");
    sim::World world(bsp);
    world.set_files(&files);
    world.start();
    world.advance(0.1);
    // Looping and not silent at the start: on. Its file marks a loop, so it
    // plays until stopped.
    const sim::Sound* hum = sound_of(world, "Environmental/hum.wav");
    REQUIRE(hum);
    CHECK(hum->volume == doctest::Approx(0.6f));
    CHECK(hum->soundlevel == 70);
    CHECK(hum->pitch == doctest::Approx(0.9f));
    CHECK_FALSE(hum->loop); // Not forced: the file's own loop.
    CHECK_FALSE(hum->end);
    CHECK(world.sound_position(*hum) == formats::Vec3{10, 20, 30});
    const sim::Sound* voice = sound_of(world, "voice.wav");
    REQUIRE(voice);
    CHECK(world.sound_position(*voice) == formats::Vec3{100, 200, 300});
    CHECK(voice->soundlevel == 70); // Radius 1250 unless given.
    CHECK(voice->volume == 1.0f);   // Health 10 unless given.
    // Killed, it takes its sound with it, though it is heard from another
    // (the Ocean House's falling elevator: Elev_Fall_Sound, killed as it lands).
    world.queue_input("voice", "Kill", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(sound_of(world, "voice.wav"));
    CHECK_FALSE(sound_of(world, "bang.wav"));
    CHECK_FALSE(sound_of(world, "radio.wav"));

    // A one-shot does not start with the map, though spawnflag 16 (silent)
    // is not set: only its input plays it (0x101ac930).
    CHECK_FALSE(sound_of(world, "shout.wav"));
    world.queue_input("shout", "PlaySound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.0);
    CHECK(sound_of(world, "shout.wav"));

    // A one-shot plays through its file's length, once per PlaySound.
    world.queue_input("bang", "PlaySound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.0);
    REQUIRE(sound_of(world, "bang.wav"));
    CHECK(*sound_of(world, "bang.wav")->end - sound_of(world, "bang.wav")->start == doctest::Approx(0.3));
    world.advance(0.2);
    CHECK(sound_of(world, "bang.wav"));
    world.advance(0.2);
    CHECK_FALSE(sound_of(world, "bang.wav"));
    world.queue_input("bang", "PlaySound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.0);
    CHECK(sound_of(world, "bang.wav"));

    // Forced looping, heard everywhere; Volume; ToggleSound.
    world.queue_input("radio", "PlaySound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    const sim::Sound* radio = sound_of(world, "radio.wav");
    REQUIRE(radio);
    CHECK(radio->loop);
    CHECK(radio->soundlevel == 0);
    world.queue_input("radio", "Volume", "3", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK(sound_of(world, "radio.wav")->volume == doctest::Approx(0.3f));
    world.queue_input("radio", "ToggleSound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(sound_of(world, "radio.wav"));

    // Fading in from volstart (20) by int(20 / 1) = 20 every 0.2 s, out by
    // int(20 / 0.5) = 40.
    world.queue_input("wind", "PlaySound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.05);
    REQUIRE(sound_of(world, "wind.wav"));
    CHECK(sound_of(world, "wind.wav")->volume == doctest::Approx(0.2f));
    world.advance(0.2);
    CHECK(sound_of(world, "wind.wav")->volume == doctest::Approx(0.4f));
    world.advance(1.0);
    CHECK(sound_of(world, "wind.wav")->volume == doctest::Approx(1.0f));
    world.queue_input("wind", "StopSound", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.25);
    REQUIRE(sound_of(world, "wind.wav"));
    CHECK(sound_of(world, "wind.wav")->volume == doctest::Approx(0.6f));
    world.advance(1.0);
    CHECK_FALSE(sound_of(world, "wind.wav"));

    // Killed: its sound goes with it.
    REQUIRE(sound_of(world, "gone.wav"));
    world.queue_input("gone", "Kill", "", 0, sim::kNoEntity, sim::kNoEntity);
    world.advance(0.1);
    CHECK_FALSE(sound_of(world, "gone.wav"));
}

// The Clan Quest Mod copies each club's song over one file and then plays it.
TEST_CASE("A sound file a script writes is heard as it is now, one that was missing too") {
    test::TempDir tmp;
    std::filesystem::create_directories(tmp.path() / "Vampire");
    formats::write_vpk(tmp.path() / "Vampire" / "pack000.vpk", {});
    vfs::GameFileSystem files(tmp.path());
    const auto write = [&](const char* name, std::uint32_t frames) {
        test::write_raw(tmp.path() / "written" / name, pcm_wav(frames, false));
        files.set_written("sound/music/Club.wav", tmp.path() / "written" / name);
    };
    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" })");
    sim::World world(bsp);
    world.set_files(&files);
    world.start();
    audio::Mixer mixer(false);
    game::SoundPlayer player(mixer, files);
    player.set_distance_effects(false);
    const game::Listener ear{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    std::vector<float> out(882);
    // How far into the file it gets, at most: its length, all but a step.
    const auto played = [&] {
        const sim::SoundId id = world.play_sound(0, "Music/Club.wav");
        float last = 0;
        for (int i = 0; i < 300; ++i) {
            player.update(&world, ear, false, 0.01f);
            mixer.render(out.data(), 441);
            if (const auto at = player.position(id)) {
                last = std::max(last, *at);
            } else if (last == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1)); // Decoding.
            }
        }
        world.stop_sound(id);
        player.update(&world, ear, false, 0.01f);
        return last;
    };
    CHECK_FALSE(world.sound_file("Music/Club.wav"));
    CHECK(played() == 0.0f);
    write("a.wav", 11025);
    REQUIRE(world.sound_file("Music/Club.wav"));
    CHECK(world.sound_file("Music/Club.wav")->seconds == doctest::Approx(0.5f));
    CHECK(played() == doctest::Approx(0.5f).epsilon(0.05));
    write("b.wav", 22050);
    CHECK(world.sound_file("Music/Club.wav")->seconds == doctest::Approx(1.0f));
    CHECK(played() == doctest::Approx(1.0f).epsilon(0.05));
}

TEST_CASE("Sound gains: the listener hears from where a sound is") {
    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" }
{ "classname" "info_target" "targetname" "a" "origin" "0 -500 0" })");
    sim::World world(bsp);
    world.start();
    sim::Sound s;
    s.source = world.find("a").front();
    s.volume = 0.5f;
    s.soundlevel = 75;
    // Facing +x, right is -y: the sound is to the right.
    const game::Listener listener{{0, 0, 0}, {0, -1, 0}};
    const audio::Stereo g = game::sound_gains(world, s, listener);
    CHECK(g.left == doctest::Approx(0.0f));
    CHECK(g.right == doctest::Approx(2 * 0.5f * audio::distance_gain(75, 500)));
    // Heard everywhere: in front, at its volume.
    s.soundlevel = 0;
    const audio::Stereo e = game::sound_gains(world, s, listener);
    CHECK(e.left == doctest::Approx(0.5f));
    CHECK(e.right == doctest::Approx(0.5f));
}

TEST_CASE("Sound schemes integration: every scheme the maps name, and Santa Monica's") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // Every scheme file parses, and every file it names exists.
    std::size_t schemes = 0, files = 0, missing = 0;
    for (const auto& path : gfs.list_files()) {
        if (!path.starts_with("sound/schemes/") || !path.ends_with(".txt")) {
            continue;
        }
        const auto data = gfs.read(path);
        const formats::SoundScheme s = formats::parse_sound_scheme(
            formats::parse_keyvalues(std::string(reinterpret_cast<const char*>(data->data()), data->size())));
        ++schemes;
        auto check = [&](const std::string& file) {
            ++files;
            missing += !gfs.exists("sound/" + file); // Missing from the shipped data too.
        };
        for (const auto* t : {&s.ambient, &s.music, &s.combat, &s.alert}) {
            if (*t && !(*t)->file.empty()) {
                check((*t)->file);
            }
        }
        for (const auto& r : s.random_sounds) {
            check(r.file);
        }
    }
    MESSAGE(schemes << " schemes naming " << files << " sounds, " << missing << " missing");
    CHECK(schemes == 147);
    CHECK(files > 1500);
    CHECK(missing < 100);

    // Santa Monica: its theme and street ambience fade in and loop, its
    // random sounds play around the player.
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    for (int i = 0; i < 600; ++i) {
        session.advance(0.1);
    }
    const sim::World& world = session.world();
    const auto& tracks = world.sound_schemes().tracks();
    CHECK(tracks[sim::SoundSchemes::kMusic].file == "music/Santa_Monica/Santa_Monica_Theme2.mp3");
    CHECK(tracks[sim::SoundSchemes::kMusic].volume == doctest::Approx(0.4f));
    CHECK(tracks[sim::SoundSchemes::kCombat].file == "music/Default_Combat.mp3");
    CHECK(tracks[sim::SoundSchemes::kAlert].file == "music/music/police_alert.mp3");
    const sim::Sound* theme = sound_of(world, "music/Santa_Monica/Santa_Monica_Theme2.mp3");
    REQUIRE(theme);
    CHECK(theme->no_pause);
    CHECK(world.sound_file("music/Santa_Monica/Santa_Monica_Theme2.mp3").value_or(sim::World::SoundFile{}).seconds > 60.0f);
    // Random sounds: never more at once than the scheme allows (2), each
    // over after its file's length.
    CHECK(world.sound_schemes().random_playing() <= 2);
    std::size_t randoms = 0;
    for (const auto& [id, s] : world.sounds()) {
        if (!s.loop && s.source == sim::kNoEntity) {
            ++randoms;
            REQUIRE(s.end);
            CHECK(*s.end - s.start == doctest::Approx(world.sound_file(s.path)->seconds / s.pitch));
        }
    }
    CHECK(randoms <= 2);
}

TEST_CASE("Surface properties: repeated keys, base and default") {
    const formats::SurfaceProperties props(formats::parse_keyvalues(R"(
"default" { "stepleft" "Surfaces/StepLeft1.wav" "stepright" "Surfaces/StepRight1.wav" "bullet_norm_impact" "Surfaces/b.wav" }
"dirt" { "stepleft" "Surfaces/Dirt/StepLeft1.wav" "stepleft" "Surfaces/Dirt/StepLeft2.wav" "gamematerial" "D" }
"carpet" { "base" "dirt" "stepleft" "Surfaces/carpet/StepLeft1.wav" }
"quiet" { "stepleft" "null.wav" }
)"));
    CHECK(props.size() == 4);
    const auto& dirt = props.find("Dirt");
    CHECK(dirt.all("stepleft").size() == 2);
    CHECK(dirt.game_material == 'D');
    CHECK(dirt.all("bullet_norm_impact").front() == "Surfaces/b.wav"); // From default.
    // Its own steps replace the base's; the rest comes from the base.
    const auto& carpet = props.find("carpet");
    CHECK(carpet.all("stepleft") == std::vector<std::string>{"Surfaces/carpet/StepLeft1.wav"});
    CHECK(carpet.game_material == 'D');
    CHECK(carpet.all("stepright").front() == "Surfaces/StepRight1.wav");
    CHECK(props.find("no such surface").all("stepleft").front() == "Surfaces/StepLeft1.wav");
    CHECK(props.find("quiet").game_material == 'C');
}

TEST_CASE("Footsteps integration: the player's steps on the street, as the original times them") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // Every surface the shipped file lists resolves, each with its steps.
    sim::World* w = nullptr;
    game::Session session(gfs, {});
    session.start("hw_hub_1");
    w = &session.world();
    CHECK(w->surface_properties().size() > 60);
    CHECK(w->surface_properties().find("concrete").all("stepleft").size() == 4);
    sim::Player& player = *w->player();
    // Running forward (the run's 188.5 units a second, the original's too,
    // short of the 220 the steps count as running): a step every 400 ms,
    // feet in turn.
    sim::UserCommand cmd;
    cmd.forward = 1;
    // The way with the most room ahead.
    float best = -1;
    for (int k = 0; k < 16; ++k) {
        const float yaw = k * 22.5f, rad = yaw * 3.14159265f / 180.0f;
        const auto f = player.feet();
        const formats::Vec3 up{f[0], f[1], f[2] + 18};
        const sim::Trace t = w->trace(up, {up[0] + 1000 * std::cos(rad), up[1] + 1000 * std::sin(rad), up[2]},
                                      player.mins(), player.maxs(), sim::contents::PlayerSolid, player.id());
        if (t.fraction > best) {
            best = t.fraction;
            cmd.yaw = yaw;
        }
    }
    std::vector<std::string> steps;
    std::set<sim::SoundId> seen;
    for (int i = 0; i < 80; ++i) {
        player.move(*w, cmd, 0.05f);
        w->advance(0.05);
        for (const auto& [id, s] : w->sounds()) {
            if (s.source == player.id() && !s.loop && seen.insert(id).second) {
                steps.push_back(s.path);
                CHECK(s.volume == doctest::Approx(0.1f));
            }
        }
    }
    MESSAGE(steps.size() << " steps, first " << (steps.empty() ? "" : steps.front()));
    REQUIRE_FALSE(steps.empty());
    CHECK(formats::normalize_game_path(steps.front()).starts_with("surfaces/concrete/")); // The asphalt.
    CHECK(steps.size() >= 8);
    CHECK(steps.size() <= 11);
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const std::string lower = formats::normalize_game_path(steps[i]);
        CHECK(lower.find(i % 2 == 0 ? "stepleft" : "stepright") != std::string::npos);
    }
}

TEST_CASE("Footsteps integration: the rungs' steps while climbing a ladder, none hanging still") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("hw_warrens_4");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    // The warrens' shaft (as test_sim.cpp's ladder test climbs it): onto
    // the rungs part-way up, its face at x 3032.
    const float yaw = 181;
    REQUIRE(player.teleport(w, {3049, -1216, 2760}));
    sim::UserCommand on;
    on.forward = 1;
    on.yaw = yaw;
    for (int i = 0; i < 10; ++i) {
        player.move(w, on, 0.05f);
    }
    REQUIRE(player.on_ladder());
    // The steps that start over some frames of a command.
    std::set<sim::SoundId> seen;
    for (const auto& [id, s] : w.sounds()) {
        seen.insert(id);
    }
    std::vector<std::string> steps;
    const auto climb = [&](const sim::UserCommand& cmd, int frames) {
        std::vector<std::string> now;
        for (int i = 0; i < frames; ++i) {
            player.move(w, cmd, 0.05f);
            w.advance(0.05);
            for (const auto& [id, s] : w.sounds()) {
                if (s.source == player.id() && !s.loop && seen.insert(id).second) {
                    now.push_back(formats::normalize_game_path(s.path));
                    CHECK(s.volume == doctest::Approx(0.175f)); // 0.35 x footstep_pc_vol.
                }
            }
        }
        steps.insert(steps.end(), now.begin(), now.end());
        return now.size();
    };
    sim::UserCommand hold;
    hold.yaw = yaw;
    // Hanging still: none, however long.
    CHECK(climb(hold, 20) == 0);
    CHECK(player.on_ladder());
    // Climbing: one at once, then every 450 ms (350 and the ladder's 100).
    sim::UserCommand up = hold;
    up.forward = 1;
    CHECK(climb(up, 18) == 2);
    // Stopped part-way through the wait: none; moving again (down), the
    // next as soon as the wait is out.
    CHECK(climb(hold, 5) == 0);
    sim::UserCommand down = hold;
    down.forward = -1;
    CHECK(climb(down, 1) == 1);
    CHECK(climb(down, 8) == 0);
    CHECK(climb(down, 1) == 1);
    CHECK(player.on_ladder());
    REQUIRE(steps.size() == 4);
    for (std::size_t i = 0; i + 1 < steps.size(); ++i) {
        CHECK(steps[i].starts_with("surfaces/ladder/"));
        // Feet in turn.
        CHECK((steps[i].find("stepleft") != std::string::npos) != (steps[i + 1].find("stepleft") != std::string::npos));
    }
}

TEST_CASE("Effect sounds integration: schemes, doors, items, NPC voices") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    auto lower = [](const std::string& s) { return formats::normalize_game_path(s); };

    // The folder schemes: numbered variants, a plain file, the parent's.
    CHECK(lower(w.scheme_sound("weapons/melee/katana", "swish")).starts_with("weapons/melee/katana/swish_"));
    CHECK(lower(w.scheme_sound("weapons/melee/baton", "swish")).starts_with("weapons/melee/swish_"));
    CHECK(lower(w.scheme_sound("usable/openable/standard_door", "open")) == "usable/openable/standard_door/open.wav");
    CHECK(w.scheme_sound("usable/openable/standard_door", "no such sound").empty());

    // Items: the activation's, the magazine's, the item's own.
    const sim::EntityId player = w.player()->id();
    auto played = [&](sim::SoundId id) { return id && w.sounds().contains(id) ? lower(w.sounds().at(id).path) : ""; };
    CHECK(played(sim::play_item_sound(w, "item_w_glock_17c", "attack", player)) == "weapons/ranged/glock/attack_1.wav");
    CHECK(played(sim::play_item_sound(w, "item_w_glock_17c", "reload", player)) == "weapons/ranged/glock/reload.wav");
    CHECK(played(sim::play_item_sound(w, "item_w_katana", "attack", player)).starts_with("weapons/melee/katana/swish_"));
    CHECK(sim::play_item_sound(w, "item_w_glock_17c", "no such sound", player) == 0);
    CHECK(sim::impact_group(w, "item_w_katana") == "blade");
    CHECK(sim::impact_group(w, "item_w_glock_17c") == "bullet");
    const auto& flesh = w.surface_properties().find("flesh");
    CHECK(played(sim::play_impact_sound(w, flesh, "blade", sim::ImpactOutcome::Crit, player, {}))
              .starts_with("surfaces/flesh/blade_crit_impact"));
    // A victim with Blood Shield up: the shield's hit, whatever struck it.
    CHECK(played(sim::play_impact_sound(w, flesh, "bullet", sim::ImpactOutcome::Norm, player, {}, true))
              .starts_with("disciplines/thaumaturgy/blood shield/hit_"));

    // A door with a sound group: open as it starts, close once shut.
    sim::EntityId door = sim::kNoEntity;
    for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
        const sim::Entity* e = w.entity(id);
        if (e && e->classname() == "func_door_rotating" && formats::iequals(e->value("soundgroup"), "standard_door") &&
            (e->spawnflags() & 256) && !(e->spawnflags() & 2048) && e->value("targetname").empty()) {
            door = id;
            break;
        }
    }
    REQUIRE(door != sim::kNoEntity);
    std::multiset<std::string> heard;
    auto listen = [&](double seconds) {
        std::set<sim::SoundId> seen;
        for (double t = 0; t < seconds; t += 0.05) {
            w.advance(0.05);
            for (const auto& [id, s] : w.sounds()) {
                if (s.source == door && seen.insert(id).second) {
                    heard.insert(lower(s.path));
                }
            }
        }
    };
    w.entity(door)->use(w, player);
    listen(0.1);
    CHECK(heard.contains("usable/openable/standard_door/open.wav"));
    listen(3.0);
    w.entity(door)->use(w, player);
    listen(3.0);
    CHECK(heard.contains("usable/openable/standard_door/close.wav"));

    // The infobar's sounds: money, humanity.
    auto newest = [&](std::string_view input, std::string_view parameter) {
        std::set<sim::SoundId> had;
        for (const auto& [id, s] : w.sounds()) {
            had.insert(id);
        }
        w.fire_input(player, input, parameter, player, player);
        for (const auto& [id, s] : w.sounds()) {
            if (!had.contains(id)) {
                return lower(s.path);
            }
        }
        return std::string();
    };
    CHECK(newest("MoneyAdd", "20") == "interface/infobar/money_gained.wav");
    CHECK(newest("HumanityAdd", "-1") == "interface/infobar/humanity_loss.wav");

    // NPC voices: the entity's sound group under its gender; pain, death.
    sim::EntityId npc = sim::kNoEntity;
    for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
        const sim::Entity* e = w.entity(id);
        if (e && sim::npc_character_class(e->classname()) && w.character(id)) {
            npc = id;
            break;
        }
    }
    REQUIRE(npc != sim::kNoEntity);
    const std::string folder = sim::character_sound_folder(w, npc);
    MESSAGE(w.entity(npc)->classname() << " " << w.entity(npc)->value("model") << ": " << folder);
    CHECK(folder.starts_with("character/"));
    std::set<sim::SoundId> before;
    for (const auto& [id, s] : w.sounds()) {
        before.insert(id);
    }
    w.hurt_npc(npc, 1000, 0, player);
    bool death = false;
    for (const auto& [id, s] : w.sounds()) {
        death = death || (!before.contains(id) && s.source == npc && lower(s.path).find("death") != std::string::npos);
    }
    CHECK(death);
}

TEST_CASE("Discipline sounds integration: activate, the loop while it lasts, deactivate") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {}); // Brujah: Celerity.
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Character& c = *w.player()->character();
    c.set("BloodPool", 10);
    auto playing = [&]() {
        std::multiset<std::string> out;
        for (const auto& [id, s] : w.sounds()) {
            if (s.source == w.player()->id()) {
                out.insert(formats::normalize_game_path(s.path) + (s.loop ? " loop" : ""));
            }
        }
        return out;
    };
    REQUIRE(sim::activate_discipline(c, "Celerity") == sim::Activation::Activated);
    w.advance(0.1);
    CHECK(playing().contains("disciplines/celerity/activate.wav"));
    CHECK(playing().contains("disciplines/celerity/maintain.wav loop"));
    sim::end_discipline(c, "Celerity");
    w.advance(0.1);
    CHECK(playing().contains("disciplines/celerity/deactivate.wav"));
    CHECK_FALSE(playing().contains("disciplines/celerity/maintain.wav loop"));
}

TEST_CASE("NPC footsteps integration: a running NPC steps on its run's footstep events") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    game::NpcActions actions(gfs);
    sim::EntityId runner = sim::kNoEntity;
    for (sim::EntityId id = 0; id < w.entity_count() && runner == sim::kNoEntity; ++id) {
        const sim::Entity* e = w.entity(id);
        if (e && sim::npc_character_class(e->classname()) && !e->hidden() && actions.loop(w, id, "ACT_RUN", 0.0f)) {
            runner = id;
        }
    }
    REQUIRE(runner != sim::kNoEntity);
    std::set<sim::SoundId> steps;
    for (int i = 1; i <= 60; ++i) {
        actions.update(w, i * 0.05f);
        w.advance(0.0);
        for (const auto& [id, s] : w.sounds()) {
            if (s.source == runner && formats::normalize_game_path(s.path).find("step") != std::string::npos) {
                steps.insert(id);
            }
        }
        w.advance(0.05);
    }
    MESSAGE(w.entity(runner)->value("model") << ": " << steps.size() << " steps in 3 s");
    CHECK(steps.size() >= 4);
}

TEST_CASE("Sound integration: a turning door is heard from where it hangs") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = formats::parse_bsp(*fs.read("maps/sm_pawnshop_1.bsp"));
    sim::World w(bsp);
    w.set_files(&fs);
    w.start();
    w.advance(0.1);
    // The haven's door: its origin is its hinge, and its model's box is
    // about that.
    const auto doors = w.find_by_name("havenrm");
    REQUIRE(doors.size() == 1);
    REQUIRE(w.entity(doors[0])->use(w, sim::kNoEntity));
    w.advance(0.05);
    const sim::Sound* opening = nullptr;
    for (const auto& [id, s] : w.sounds()) {
        if (s.source == doors[0]) {
            opening = &s;
        }
    }
    REQUIRE(opening);
    CHECK(formats::iequals(opening->path, "usable/openable/standard_door/open.wav"));
    // Heard from the door's middle, 25 units along from the hinge (not from
    // near the map's origin, three thousand units away).
    const formats::Vec3 at = w.sound_position(*opening);
    CHECK(std::hypot(at[0] + 2008.5f, at[1] + 2584.0f, at[2] - 199.0f) < 40.0f);
}

TEST_CASE("Sound occlusion: clear in the open; behind walls 2.7 dB less for each blocked trace past the first") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    REQUIRE(w.player());
    const formats::Vec3 eye = w.player()->eye();
    const game::Listener listener{eye, {0, -1, 0}};
    int open = 0, walled = 0;
    for (int k = 0; k < 16; ++k) {
        const float a = static_cast<float>(k) * 3.14159265f / 8.0f;
        const formats::Vec3 dir{std::cos(a), std::sin(a), 0.0f};
        const formats::Vec3 far{eye[0] + dir[0] * 300.0f, eye[1] + dir[1] * 300.0f, eye[2]};
        const sim::Trace t = w.trace(eye, far, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid | sim::contents::Moveable);
        sim::Sound s;
        s.soundlevel = 75;
        if (t.fraction >= 1.0f) {
            // In the open, a step ahead: heard whole.
            s.origin = {eye[0] + dir[0] * 40.0f, eye[1] + dir[1] * 40.0f, eye[2]};
            CHECK(game::obscured_target(w, s, listener) == doctest::Approx(1.0f));
            CHECK(game::obscured_traces(w, s, listener) == 0);
            ++open;
            continue;
        }
        // Well behind the wall: the centre and some offsets blocked.
        const float d = t.fraction * 300.0f + 400.0f;
        s.origin = {eye[0] + dir[0] * d, eye[1] + dir[1] * d, eye[2]};
        const float g = game::obscured_target(w, s, listener);
        CHECK(g <= 1.0f);
        // OpenBL's: muffled by the share of the five traces blocked, the
        // straight one among them.
        const int traces = game::obscured_traces(w, s, listener);
        CHECK(g == doctest::Approx(game::obscured_gain(traces)));
        if (traces > 0) {
            CHECK(game::obscured_muffle(traces) >= 0.2f);
        }
        if (g < 0.99f) {
            ++walled;
            // A whole number of 2.7 dB steps, at most four.
            const float steps = -20.0f * std::log10(g) / 2.7f;
            CHECK(std::abs(steps - std::round(steps)) < 1e-3f);
            CHECK(steps <= 4.0f + 1e-3f);
        }
    }
    MESSAGE(open << " open directions, " << walled << " walled");
    CHECK(walled >= 1);
    // Heard everywhere: never obscured.
    sim::Sound everywhere;
    everywhere.soundlevel = 0;
    everywhere.origin = {eye[0] + 2000.0f, eye[1], eye[2]};
    CHECK(game::obscured_target(w, everywhere, listener) == 1.0f);
    CHECK(game::obscured_muffle(game::obscured_traces(w, everywhere, listener)) == 0.0f);
    // The low-passes: about 11 kHz for a fifth (heard round a corner), 1 kHz with every trace blocked.
    CHECK(audio::Mixer::muffle_cutoff(0.2f) == doctest::Approx(10986.0f).epsilon(0.01));
    CHECK(audio::Mixer::muffle_cutoff(1.0f) == doctest::Approx(1000.0f));
}

namespace {

// The player's step sounds that start over some moves of a command, each
// with its time, file and volume.
struct HeardStep {
    double time;
    std::string path;
    float volume, pitch;
};

std::vector<HeardStep> walk_steps(sim::World& w, const sim::UserCommand& cmd, int frames, std::set<sim::SoundId>& seen) {
    sim::Player& player = *w.player();
    std::vector<HeardStep> heard;
    for (int i = 0; i < frames; ++i) {
        player.move(w, cmd, 0.05f);
        w.advance(0.05);
        for (const auto& [id, s] : w.sounds()) {
            if (s.source == player.id() && !s.loop && seen.insert(id).second) {
                heard.push_back({w.time(), formats::normalize_game_path(s.path), s.volume, s.pitch});
            }
        }
    }
    return heard;
}

} // namespace

TEST_CASE("Footsteps integration: ankle-deep water steps of its own, louder, on the ground or off it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("hw_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    // The gutter by the Hollywood sign's slope, a few units of water over a
    // sloping bed, walked along. On its slant the player keeps leaving the
    // ground for a move or two, which the water's steps do not mind.
    REQUIRE(player.teleport(w, {2594.5f, 380.0f, -1040.6f}));
    std::set<sim::SoundId> seen;
    walk_steps(w, {}, 10, seen);
    REQUIRE(player.water_level() == 1);
    sim::UserCommand cmd;
    cmd.forward = 1;
    cmd.yaw = 270;
    const std::vector<HeardStep> steps = walk_steps(w, cmd, 50, seen);
    CHECK(player.water_level() == 1);
    REQUIRE(steps.size() >= 5);
    for (std::size_t i = 0; i < steps.size(); ++i) {
        CAPTURE(steps[i].path);
        // The "water" surface's own, at full volume times footstep_pc_vol,
        // whatever the bed is (concrete here), at pitch 95 to 105.
        CHECK(steps[i].path.starts_with("surfaces/water/step"));
        CHECK(steps[i].volume == doctest::Approx(0.5f));
        CHECK(steps[i].pitch >= 0.95f);
        CHECK(steps[i].pitch <= 1.05f);
        CHECK(steps[i].path.find(i % 2 == 0 ? "stepleft" : "stepright") != std::string::npos);
        if (i >= 2) {
            // Faster than the water's 80, a step every 300 ms and the 100
            // water adds; never sooner.
            CHECK(steps[i].time - steps[i - 1].time >= 0.4 - 1e-6);
            CHECK(steps[i].time - steps[i - 1].time <= 0.45 + 1e-6);
        }
    }
}

TEST_CASE("Footsteps integration: wading and swimming, the \"wade\" steps every 700 ms, one in four a move late") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // The deepest water leaf among the maps with water (as the swimming test
    // of test_sim.cpp finds one).
    std::string map;
    formats::Vec3 bottom{};
    float depth = 0;
    for (const char* name : {"hw_warrens_2", "hw_hub_1", "la_hub_1", "ch_temple_2", "hw_warrens_4", "hw_ash_sewer_1"}) {
        const auto data = gfs.read(std::string("maps/") + name + ".bsp");
        if (!data) {
            continue;
        }
        const formats::BspFile bsp = formats::parse_bsp(*data);
        for (const formats::BspLeaf& leaf : bsp.leafs) {
            if (!(leaf.contents & formats::contents::Water) || (leaf.contents & formats::contents::Solid)) {
                continue;
            }
            const float d = static_cast<float>(leaf.maxs[2] - leaf.mins[2]);
            if (d > depth && leaf.maxs[0] - leaf.mins[0] >= 48 && leaf.maxs[1] - leaf.mins[1] >= 48) {
                depth = d;
                bottom = {(leaf.mins[0] + leaf.maxs[0]) * 0.5f, (leaf.mins[1] + leaf.maxs[1]) * 0.5f,
                          static_cast<float>(leaf.mins[2])};
                map = name;
            }
        }
        if (depth >= 80) {
            break;
        }
    }
    REQUIRE(depth >= 80);
    game::Session session(gfs, {});
    session.start(map);
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    REQUIRE(player.teleport(w, {bottom[0], bottom[1], bottom[2] + 2.0f}));
    std::set<sim::SoundId> seen;
    walk_steps(w, {}, 4, seen);
    REQUIRE(player.water_level() >= 2);
    // Swimming round in a tight circle (the pool is small).
    std::vector<HeardStep> steps;
    sim::UserCommand cmd;
    cmd.forward = 1;
    for (int i = 0; i < 80; ++i) {
        cmd.yaw = static_cast<float>(i) * 15.0f;
        const std::vector<HeardStep> now = walk_steps(w, cmd, 1, seen);
        steps.insert(steps.end(), now.begin(), now.end());
    }
    CHECK(player.water_level() >= 2);
    REQUIRE(steps.size() >= 4);
    int late = 0;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        CAPTURE(steps[i].path);
        CHECK(steps[i].path.starts_with("surfaces/wade/step"));
        CHECK(steps[i].volume == doctest::Approx(0.5f));
        if (i >= 1) {
            // 600 ms and the 100 water adds, or a move more for the one
            // the counter skips.
            const double gap = steps[i].time - steps[i - 1].time;
            CHECK(gap >= 0.7 - 1e-6);
            CHECK(gap <= 0.75 + 1e-6);
            late += gap > 0.7 + 1e-3 ? 1 : 0;
        }
    }
    CHECK(late >= 1);
}

TEST_CASE("Footsteps integration: a jump steps off half loud; landing steps by how fast it came down") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("hw_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    std::set<sim::SoundId> seen;
    walk_steps(w, {}, 10, seen);
    REQUIRE(player.on_ground());
    // A held jump, standing: the take-off's step at 0.5 (no footstep_pc_vol),
    // and the landing's at 0.65 (faster than 200 units a second, short of
    // half the safe fall's speed, sqrt(2 x 800 x 240) / 2, 310), no more.
    sim::UserCommand jump;
    jump.jump = true;
    std::vector<HeardStep> steps = walk_steps(w, jump, 4, seen);
    const std::vector<HeardStep> rest = walk_steps(w, {}, 30, seen);
    steps.insert(steps.end(), rest.begin(), rest.end());
    CHECK(player.on_ground());
    REQUIRE(steps.size() == 2);
    CHECK(steps[0].volume == doctest::Approx(0.5f));
    CHECK(steps[1].volume == doctest::Approx(0.65f));
    CHECK(steps[1].time - steps[0].time > 0.3);
    // Dropped from 200 units: past 310, short of 620, 0.85 and no damage.
    const int health = player.character()->current("Health");
    const formats::Vec3 at = player.feet();
    REQUIRE(player.teleport(w, {at[0], at[1], at[2] + 200.0f}));
    steps = walk_steps(w, {}, 40, seen);
    CHECK(player.on_ground());
    REQUIRE(steps.size() == 1);
    CHECK(steps[0].volume == doctest::Approx(0.85f));
    CHECK(player.character()->current("Health") == health);
}

TEST_CASE("Restored sounds integration: every lost file has a stand-in that shipped, and a mod's own file comes first") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    for (const char* lost :
         {"Area\\Santa_Monica\\Clinic\\clinic main bg4.wav", "Environmental/Fire/Fire_Roaring2.wav",
          "Environmental/Weather/Wind_Misc2_Loop.wav", "music/Creepy_Ambience.mp3", "music/creepy_ambience.wav",
          "sound\\Environmental\\Interior\\Room_Small.wav", "music/Santa_Monica/Santa_Monica_Theme.mp3",
          "Music\\Stems\\Vampire Extra Music Stem6.mp3"}) {
        CAPTURE(lost);
        const sim::StandIn* in = sim::sound_stand_in(lost);
        REQUIRE(in);
        CHECK_FALSE(fs.exists("sound/" + formats::normalize_game_path(lost)));
        CHECK(fs.exists("sound/" + std::string(in->file)));
        CHECK_FALSE(sim::sound_stand_in(in->file));
    }
    CHECK_FALSE(sim::sound_stand_in("music/crypts.mp3"));
    // One heard as another plays on until it is stopped, whatever it is.
    const formats::BspFile bsp = map_from(R"({ "classname" "worldspawn" })");
    sim::World world(bsp);
    world.set_files(&fs);
    world.start();
    sim::Sound fire;
    fire.path = "Environmental/Fire/Fire_Roaring2.wav";
    const sim::SoundId id = world.start_sound(fire);
    sim::Sound none;
    none.path = "environmental/machines/refrigerator_hum.wav";
    const sim::SoundId gone = world.start_sound(none);
    world.advance(1.0);
    CHECK(world.sounds().contains(id));
    CHECK_FALSE(world.sounds().contains(gone));
}

TEST_CASE("Balanced mix: a fight's track is brought down to 4 LU over the calm one, by 4 dB at most") {
    using game::fight_track_cut;
    // Nearer than that: as it is.
    CHECK(fight_track_cut(-20.5f, 0.5f, -18.1f, 0.5f) == 0.0f);
    CHECK(fight_track_cut(-15.0f, 0.8f, -14.0f, 0.4f) == 0.0f);
    // Mission Impossible: 7 over, 3 off.
    CHECK(fight_track_cut(-15.4f, 0.4f, -8.4f, 0.4f) == doctest::Approx(-3.0f));
    // The schemes' volumes count.
    CHECK(fight_track_cut(-15.0f, 0.5f, -14.0f, 0.8f) == doctest::Approx(-1.082f).epsilon(0.01));
    // Never more than 4 off, and nothing against silence.
    CHECK(fight_track_cut(-40.0f, 0.5f, -10.0f, 0.5f) == -4.0f);
    CHECK(fight_track_cut(-20.0f, 0.0f, -10.0f, 0.5f) == 0.0f);
}
