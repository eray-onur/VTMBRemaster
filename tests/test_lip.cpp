#include "openbl/anim/flex.hpp"
#include "openbl/anim/lipsync.hpp"
#include "openbl/formats/lip.hpp"
#include "openbl/formats/expressions.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <map>

using namespace openbl;
using namespace openbl::formats;

namespace {

std::string utf16(std::string_view ascii_with_newline) {
    std::string out;
    for (char c : ascii_with_newline) {
        out += c;
        out += '\0';
    }
    return out;
}

} // namespace

TEST_CASE("Text encodings") {
    const std::string u16 = std::string("H\0i\0 \0\x19\x20", 8) + std::string("\x3d\xd8\x00\xde", 4); // "Hi ’" + U+1F600
    CHECK(utf16le_to_utf8(std::as_bytes(std::span(u16.data(), u16.size()))) == "Hi \xE2\x80\x99\xF0\x9F\x98\x80");
    const std::string lone = std::string("\x00\xd8", 2);
    CHECK(utf16le_to_utf8(std::as_bytes(std::span(lone.data(), lone.size()))) == "\xEF\xBF\xBD");
    CHECK(cp1252_to_utf8("caf\xe9 \x92") == "caf\xC3\xA9 \xE2\x80\x99");
}

TEST_CASE("LIP sections") {
    // The caption text contains a newline byte (0x0a as the low byte of U+010A)
    // to prove it is read by byte count, not by line.
    const std::string caption = utf16("\"Hi!\"") + std::string("\x0a\x01", 2);
    const std::string text = "VERSION 1.2\r\nPLAINTEXT\r\n{\r\nHi! How are you?\r\n}\r\nWORDS\r\n{\r\n"
                             "WORD Hi 0.064 0.272\r\n{\r\n104 hh 0.064 0.144 1.000 0\r\n618 ih 0.144 0.272 1.000 1\r\n}\r\n"
                             "WORD how 0.300 0.400\r\n{\r\n104 hh 0.300 0.400 1.000\r\n}\r\n"
                             "}\r\nEMPHASIS\r\n{\r\n}\r\nCLOSECAPTION\r\n{\r\nenglish\r\n{\r\nPHRASE unicode " +
                             std::to_string(caption.size()) + " " + caption + " 0.080 2.112\r\n}\r\n}\r\n" +
                             "OPTIONS\r\n{\r\nvoice_duck 1\r\nspeaker_name Tin Can Bill\r\n}\r\n";
    const auto lip = parse_lip(text);
    CHECK(lip.diagnostics.empty());
    CHECK(lip.version == "1.2");
    CHECK(lip.plaintext == "Hi! How are you?");
    REQUIRE(lip.words.size() == 2);
    CHECK(lip.words[0].text == "Hi");
    REQUIRE(lip.words[0].phonemes.size() == 2);
    CHECK(lip.words[0].phonemes[1].code == U'ɪ'); // 618 = U+026A, IPA "ɪ"
    CHECK(lip.words[0].phonemes[1].name == "ih");
    CHECK(lip.words[0].phonemes[1].flags == 1);
    CHECK(lip.words[1].phonemes[0].flags == 0); // Five-column form.
    REQUIRE(lip.captions.size() == 1);
    CHECK(lip.captions[0].language == "english");
    CHECK(lip.captions[0].text == "\"Hi!\"\xC4\x8A");
    CHECK(lip.captions[0].end == doctest::Approx(2.112f));
    REQUIRE(lip.options.size() == 2);
    CHECK(lip.options[1] == std::pair<std::string, std::string>("speaker_name", "Tin Can Bill"));
}

TEST_CASE("LIP damage is reported, not fatal") {
    const auto lip = parse_lip("VERSION 1.2\nWORDS\n{\nWORD a 0 x\n{\n}\nWORD b 0 1\n{\n1 2 3\n}\n}\nBOGUS\n{\nx\n}\n");
    CHECK(lip.words.size() == 1);
    CHECK(lip.diagnostics.size() == 3);
}

TEST_CASE("LIP integration: every lip-sync file in the real install parses") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t files = 0, words = 0, phonemes = 0, captions = 0, diagnostics = 0, backwards = 0;
    std::map<std::string, std::size_t> versions;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".lip")) {
            continue;
        }
        INFO(path);
        const auto data = gfs.read(path);
        const auto lip = parse_lip({reinterpret_cast<const char*>(data->data()), data->size()});
        ++files;
        ++versions[lip.version];
        CHECK(lip.diagnostics.empty());
        diagnostics += lip.diagnostics.size();
        words += lip.words.size();
        captions += lip.captions.size();
        for (const auto& w : lip.words) {
            phonemes += w.phonemes.size();
            backwards += w.end < w.start;
        }
    }
    MESSAGE(files << " lip files (" << versions["1.0"] << "/" << versions["1.1"] << "/" << versions["1.2"]
                  << " v1.0/1.1/1.2), " << words << " words, " << phonemes << " phonemes, " << captions
                  << " captions, " << backwards << " words ending before they start");
    CHECK(files == 5441);
    CHECK(captions == files);
    CHECK(diagnostics == 0);
}

TEST_CASE("Lip-sync: phonemes blended over their filtered length, own sets by name") {
    LipFile lip;
    LipWord word;
    word.phonemes.push_back({U'a', "aa", 0.0f, 0.2f, 1.0f, 0});
    word.phonemes.push_back({U'm', "m", 0.2f, 0.25f, 1.0f, 0});
    lip.words.push_back(word);
    ExpressionSet defaults;
    defaults.keys = {"Jaw_Drop", "lip_closer"};
    defaults.expressions.push_back({"aa", U'a', {0.8f, 0.0f}, {1.0f, 1.0f}, {}});
    defaults.expressions.push_back({"m", U'm', {0.0f, 1.0f}, {1.0f, 1.0f}, {}});
    ExpressionSet own;
    own.keys = {"jaw_drop"};
    own.expressions.push_back({"AA", U'?', {0.5f}, {1.0f}, {}});

    // Window: "aa" lasts 0.2, held to 0.1; "m" lasts 0.05, raised to 0.065.
    // At 0.05 "aa" covers its whole window [0.05, 0.15]; "m" starts after it.
    auto f = anim::lip_sync(lip, {&defaults, nullptr}, 0.05f, 0.065f, 0.1f);
    CHECK(f["jaw_drop"] == doctest::Approx(0.8f));
    CHECK(f.count("lip_closer") == 0);
    // At 0.15: "aa" covers [0.15, 0.2] of [0.15, 0.25], half; "m" covers
    // (0.2 - 0.15) / 0.065 of its window up to its end... clipped at 1.
    f = anim::lip_sync(lip, {&defaults, nullptr}, 0.15f, 0.065f, 0.1f);
    CHECK(f["jaw_drop"] == doctest::Approx(0.4f));
    CHECK(f["lip_closer"] == doctest::Approx(1.0f - (0.2f - 0.15f) / 0.065f));
    // The model's own set replaces "aa" by name, whatever its code.
    f = anim::lip_sync(lip, {&defaults, &own}, 0.05f, 0.065f, 0.1f);
    CHECK(f["jaw_drop"] == doctest::Approx(0.5f));
    // After the last phoneme: nothing.
    CHECK(anim::lip_sync(lip, {&defaults, &own}, 0.3f, 0.065f, 0.1f).empty());
}

TEST_CASE("Lip-sync integration: the diner's speakers move their own mouths") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto read = [&](const std::string& path) {
        const auto data = fs.read(path);
        REQUIRE(data);
        return *data;
    };
    struct Speaker {
        std::string model, own, defaults, line;
        float min, max;
    };
    for (const Speaker& s : {
             Speaker{"models/character/npc/unique/santa_monica/serial_killer/serial_killer.mdl",
                     "expressions/serial_killer_phonemes.vfe", "expressions/phonemes_male.vfe",
                     "sound/character/dlg/santa monica/killer/line161_col_e.lip", 0.065f, 0.1f},
             Speaker{"models/character/npc/unique/santa_monica/doris/doris.mdl", "expressions/doris_phonemes.vfe",
                     "expressions/phonemes.vfe", "sound/character/dlg/santa monica/doris/line1_col_e.lip", 0.08f,
                     0.1f},
         }) {
        CAPTURE(s.model);
        const auto mdl = parse_mdl(read(s.model));
        CHECK(mdl.phoneme_filter_min == doctest::Approx(s.min));
        CHECK(mdl.phoneme_filter_max == doctest::Approx(s.max));
        // At rest the eyelids sit at their neutral heights, where no lid
        // morph applies: the face is the model's own.
        REQUIRE_FALSE(mdl.body_parts.front().models.front().eyeballs.empty());
        const auto rest = anim::evaluate_flex_rules(mdl, anim::default_flex_controllers(mdl));
        for (const auto& part : mdl.body_parts) {
            for (const auto& model : part.models) {
                for (const auto& eye : model.eyeballs) {
                    CHECK(rest[static_cast<std::size_t>(eye.upper_lid_flex)] == doctest::Approx(eye.upper_targets[1]));
                    CHECK(rest[static_cast<std::size_t>(eye.lower_lid_flex)] == doctest::Approx(eye.lower_targets[1]));
                    // The iris projection's data: unit up and forward at right
                    // angles (the eye rests looking along -forward, out of the
                    // head on the side where the eyeballs sit), the iris
                    // spanning about half the eyeball.
                    const auto& u = eye.up;
                    const auto& f = eye.forward;
                    CHECK(u[0] * u[0] + u[1] * u[1] + u[2] * u[2] == doctest::Approx(1.0f).epsilon(0.001));
                    CHECK(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] == doctest::Approx(1.0f).epsilon(0.001));
                    CHECK(u[0] * f[0] + u[1] * f[1] + u[2] * f[2] == doctest::Approx(0.0f).epsilon(0.001));
                    CHECK(-f[1] * eye.origin[1] > 0.0f);
                    CHECK(eye.iris_scale > 1.5f);
                    CHECK(eye.iris_scale < 2.5f);
                    CHECK(eye.z_offset == 0.0f);
                }
                for (const auto& mesh : model.meshes) {
                    for (const auto& f : mesh.flexes) {
                        CAPTURE(mdl.flex_names[static_cast<std::size_t>(f.flex)]);
                        CHECK(anim::mesh_flex_scale(f.targets, rest[static_cast<std::size_t>(f.flex)]) ==
                              doctest::Approx(0.0f));
                    }
                }
            }
        }
        const auto defaults = parse_vfe(read(s.defaults));
        const auto own = parse_vfe(read(s.own));
        const auto lip_data = read(s.line);
        const auto lip = parse_lip({reinterpret_cast<const char*>(lip_data.data()), lip_data.size()});
        REQUIRE_FALSE(lip.words.empty());
        // Through the line: every key is one of the model's controllers, and
        // the jaw opens somewhere.
        float jaw = 0.0f;
        for (float t = 0.0f; t < lip.words.back().end; t += 0.02f) {
            for (const auto& [key, value] : anim::lip_sync(lip, {&defaults, &own}, t, mdl.phoneme_filter_min,
                                                           mdl.phoneme_filter_max)) {
                bool found = false;
                for (const auto& c : mdl.flex_controllers) {
                    found = found || iequals(c.name, key);
                }
                CAPTURE(key);
                CHECK(found);
                if (key == "jaw_drop") {
                    jaw = std::max(jaw, value);
                }
            }
        }
        CHECK(jaw > 0.2f);
    }
}

TEST_CASE("Blinks: closed fully once in 0.3 s, open before and after") {
    CHECK(anim::blink_weight(-0.1f) == 0.0f);
    CHECK(anim::blink_weight(0.0f) == doctest::Approx(0.0f).epsilon(0.01));
    CHECK(anim::blink_weight(0.3f) == 0.0f);
    CHECK(anim::blink_weight(0.5f) == 0.0f);
    float most = 0.0f;
    for (float s = 0.0f; s < 0.3f; s += 0.001f) {
        most = std::max(most, anim::blink_weight(s));
    }
    CHECK(most == doctest::Approx(1.0f).epsilon(0.01));
    // Shut when cos x = 1/4: x = acos(0.25), 0.3 - x * 0.6 / pi seconds in.
    CHECK(anim::blink_weight(0.3f - std::acos(0.25f) * 0.6f / 3.14159265f) == doctest::Approx(1.0f));
}
