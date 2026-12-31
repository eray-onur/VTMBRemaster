#include "openbl/anim/animation.hpp"
#include "openbl/anim/bone_chains.hpp"
#include "openbl/anim/flex.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <memory>

using namespace openbl;
using namespace openbl::formats;

namespace {

// A 9 x 1 grid across move_yaw -180..180 (like Andrei's run), animations 0..8.
MdlFile run_grid() {
    MdlFile file;
    file.pose_parameters.push_back({"move_yaw", 0, -180, 180, 360});
    file.animations.resize(9);
    for (auto& a : file.animations) {
        a.frame_count = 17;
        a.fps = 30;
    }
    MdlSequence seq;
    seq.grid = {9, 1};
    for (int i = 0; i < 9; ++i) {
        seq.blend_animations.push_back(i);
    }
    seq.blend_param = {0, -1};
    seq.blend_start = {-180, 0};
    seq.blend_end = {180, 0};
    file.sequences.push_back(seq);
    return file;
}

float weight_of(const anim::BlendSample& s, std::int32_t animation) {
    float w = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        w += s.animations[k] == animation ? s.weights[k] : 0.0f;
    }
    return w;
}

float pose_distance(const std::vector<MdlBonePose>& a, const std::vector<MdlBonePose>& b) {
    float d = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t k = 0; k < 3; ++k) {
            d = std::max(d, std::abs(a[i].position[k] - b[i].position[k]));
        }
        const float dot = std::abs(a[i].rotation[0] * b[i].rotation[0] + a[i].rotation[1] * b[i].rotation[1] +
                                   a[i].rotation[2] * b[i].rotation[2] + a[i].rotation[3] * b[i].rotation[3]);
        d = std::max(d, 1.0f - std::min(dot, 1.0f));
    }
    return d;
}

} // namespace

TEST_CASE("Animation blend grid weights") {
    const MdlFile file = run_grid();
    const MdlSequence& seq = file.sequences[0];
    auto at = [&](float yaw) {
        const float params[] = {yaw};
        return anim::blend_sample(file, seq, params);
    };
    CHECK(weight_of(at(0), 4) == doctest::Approx(1.0f));
    CHECK(weight_of(at(22.5f), 4) == doctest::Approx(0.5f));
    CHECK(weight_of(at(22.5f), 5) == doctest::Approx(0.5f));
    CHECK(weight_of(at(-180), 0) == doctest::Approx(1.0f));
    CHECK(weight_of(at(180), 8) == doctest::Approx(1.0f));
    // Looping parameter: 200 wraps to -160, 4/9 of the way from cell 0 to cell 1.
    CHECK(weight_of(at(200), 1) == doctest::Approx(4.0f / 9.0f));
    CHECK(weight_of(at(200), 0) == doctest::Approx(5.0f / 9.0f));
    // No value given: 0, the centre.
    CHECK(weight_of(anim::blend_sample(file, seq, {}), 4) == doctest::Approx(1.0f));

    // A broken cell drops out and the rest renormalises.
    MdlFile broken = file;
    broken.sequences[0].blend_animations[5] = -1;
    const float params[] = {22.5f};
    const auto s = anim::blend_sample(broken, broken.sequences[0], params);
    CHECK(weight_of(s, 4) == doctest::Approx(1.0f));

    CHECK(anim::sequence_duration(file, seq) == doctest::Approx(16.0f / 30.0f));
}

TEST_CASE("Animation pose blending takes the shorter arc") {
    MdlBonePose a, b;
    a.rotation = {0, 0, 0, 1};
    b.rotation = {0, 0, 0, -1}; // The same rotation, opposite sign.
    const auto m = anim::blend(a, b, 0.5f);
    CHECK(std::abs(m.rotation[3]) == doctest::Approx(1.0f));
    b.position = {10, 0, 0};
    CHECK(anim::blend(a, b, 0.25f).position[0] == doctest::Approx(2.5f));
}

TEST_CASE("Animation integration: Andrei's run blends across move_yaw and fades from idle") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto data = gfs.read("models/character/monster/andrei/andrei.mdl");
    REQUIRE(data);
    const auto file = std::make_shared<MdlFile>(parse_mdl(*data));
    auto find = [&](std::string_view label) {
        for (std::size_t s = 0; s < file->sequences.size(); ++s) {
            if (iequals(file->sequences[s].label, label)) {
                return s;
            }
        }
        FAIL("sequence not found: " << label);
        return std::size_t{0};
    };
    const std::size_t run = find("run"), idle = find("idle");
    REQUIRE(file->sequences[run].grid[0] == 9);
    std::size_t move_yaw = 0;
    while (file->pose_parameters[move_yaw].name != "move_yaw") {
        ++move_yaw;
    }
    std::vector<float> params(file->pose_parameters.size(), 0.0f);
    auto sample = [&](float yaw, float cycle) {
        params[move_yaw] = yaw;
        return anim::sample_sequence(*file, run, cycle, params);
    };
    // Both ends of the grid are run_180.
    CHECK(pose_distance(sample(-180, 0.3f), sample(180, 0.3f)) < 1e-4f);
    // Between two cells the pose lies between them.
    const float half = pose_distance(sample(0, 0.3f), sample(22.5f, 0.3f));
    const float full = pose_distance(sample(0, 0.3f), sample(45, 0.3f));
    CHECK(half > 0);
    CHECK(half < full);

    // The player fades from idle to run over run's fade-in time.
    anim::AnimationPlayer player(file->bones);
    player.play(file, idle, 0.0f);
    player.play(file, run, 1.0f);
    std::vector<float> zero(file->pose_parameters.size(), 0.0f);
    const float fade = file->sequences[run].fade_in;
    REQUIRE(fade > 0);
    const auto idle_pose = anim::sample_sequence(*file, idle, std::fmod(1.0f / anim::sequence_duration(*file, file->sequences[idle]), 1.0f), zero);
    CHECK(pose_distance(player.pose(1.0f), idle_pose) < 1e-4f);
    const float later = 1.0f + fade;
    // At move_yaw 0 the run paces by its forward column (run_0), not the
    // first (run_180).
    const float pass = anim::sequence_duration(*file, file->sequences[run], zero);
    const auto run_pose = anim::sample_sequence(*file, run, std::fmod(fade / pass, 1.0f), zero);
    CHECK(pose_distance(player.pose(later), run_pose) < 1e-4f);
    CHECK(player.cycle(later) == doctest::Approx(std::fmod(fade / pass, 1.0f)));
}

// Source's CAnimationLayer weight: up over the first fifth, down over the
// last, eased; a snapping gesture at full weight throughout.
TEST_CASE("Animation: a gesture's weight over its cycle") {
    using P = anim::AnimationPlayer;
    CHECK(P::gesture_weight(0.0f, 0.2f) == doctest::Approx(0.0f));
    CHECK(P::gesture_weight(0.1f, 0.2f) == doctest::Approx(0.5f)); // 3 (1/4) - 2 (1/8).
    CHECK(P::gesture_weight(0.05f, 0.2f) == doctest::Approx(3 * 0.0625f - 2 * 0.015625f));
    CHECK(P::gesture_weight(0.2f, 0.2f) == doctest::Approx(1.0f));
    CHECK(P::gesture_weight(0.5f, 0.2f) == doctest::Approx(1.0f));
    CHECK(P::gesture_weight(0.9f, 0.2f) == doctest::Approx(0.5f));
    CHECK(P::gesture_weight(1.0f, 0.2f) == doctest::Approx(0.0f));
    CHECK(P::gesture_weight(0.0f, 0.0f) == doctest::Approx(1.0f));
    CHECK(P::gesture_weight(0.99f, 0.0f) == doctest::Approx(1.0f));
}

TEST_CASE("Animation integration: a gesture over an idle, stretched to its event") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto data = gfs.read("models/character/monster/andrei/andrei.mdl");
    REQUIRE(data);
    const auto file = std::make_shared<MdlFile>(parse_mdl(*data));
    std::size_t run = 0, idle = 0;
    for (std::size_t s = 0; s < file->sequences.size(); ++s) {
        run = iequals(file->sequences[s].label, "run") ? s : run;
        idle = iequals(file->sequences[s].label, "idle") ? s : idle;
    }
    const std::vector<float> zero(file->pose_parameters.size(), 0.0f);
    const float idle_length = anim::sequence_duration(*file, file->sequences[idle]);
    auto idle_at = [&](float t) {
        return anim::sample_sequence(*file, idle, std::fmod(t / idle_length, 1.0f), zero);
    };
    anim::AnimationPlayer player(file->bones);
    player.play(file, idle, 0.0f);
    // The run as a gesture from 1 s, stretched to 4 s: one pass.
    player.gesture(file, run, 1.0f, 4.0f);
    CHECK(player.gesturing());
    CHECK(pose_distance(player.pose(1.0f), idle_at(1.0f)) < 1e-4f); // Weight 0 at its start.
    // In the middle it is all gesture, at the middle of its cycle.
    CHECK(pose_distance(player.pose(3.0f), anim::sample_sequence(*file, run, 0.5f, zero)) < 1e-4f);
    // Part way in: between the two.
    const auto blended = player.pose(1.4f);
    CHECK(pose_distance(blended, idle_at(1.4f)) > 1e-3f);
    CHECK(pose_distance(blended, anim::sample_sequence(*file, run, 0.1f, zero)) > 1e-3f);
    // At its end the idle shows again, and the gesture is gone.
    CHECK(pose_distance(player.pose(5.0f), idle_at(5.0f)) < 1e-4f);
    CHECK_FALSE(player.gesturing());
    // Cut short: fades out over the time given.
    player.gesture(file, run, 6.0f, 4.0f);
    player.end_gesture(8.0f, 0.5f);
    const auto half = player.pose(8.25f);
    CHECK(pose_distance(half, idle_at(8.25f)) > 1e-3f);
    CHECK(pose_distance(player.pose(8.5f), idle_at(8.5f)) < 1e-4f);
    CHECK_FALSE(player.gesturing());
}

// Source's AddGesture: autokilled layers at their own length, one playing
// started over, at most four layers with gesture()'s among them; each
// layer's cycle for its events.
TEST_CASE("Animation integration: gestures added over the sequence, four layers at most") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto data = gfs.read("models/character/monster/mingxiao/mingxiao.mdl");
    REQUIRE(data);
    const auto file = std::make_shared<MdlFile>(parse_mdl(*data));
    std::size_t idle = 0;
    std::vector<std::size_t> regrow; // Front right, front left, mid right, mid left, back right, back left.
    for (const char* act : {"ACT_TENTACLE_REGROW_FRONT_RIGHT", "ACT_TENTACLE_REGROW_FRONT_LEFT",
                            "ACT_TENTACLE_REGROW_MID_RIGHT", "ACT_TENTACLE_REGROW_MID_LEFT",
                            "ACT_TENTACLE_REGROW_BACK_RIGHT", "ACT_TENTACLE_REGROW_BACK_LEFT"}) {
        for (std::size_t s = 0; s < file->sequences.size(); ++s) {
            if (iequals(file->sequences[s].activity_name, act)) {
                regrow.push_back(s);
            }
        }
    }
    for (std::size_t s = 0; s < file->sequences.size(); ++s) {
        idle = iequals(file->sequences[s].label, "idle") ? s : idle;
    }
    REQUIRE(regrow.size() == 6);
    // 39 frames at 4 fps: 9.5 s (38 frames on). Its chain off as it begins, on again at 0.79.
    const MdlSequence& fr = file->sequences[regrow[0]];
    CHECK(anim::sequence_duration(*file, fr) == doctest::Approx(9.5f));
    REQUIRE(fr.events.size() == 2);
    CHECK(fr.events[0].id == anim::kEventPhysicsChainOff);
    CHECK(fr.events[0].cycle == doctest::Approx(0.0f));
    CHECK(fr.events[1].id == anim::kEventPhysicsChainOn);
    CHECK(fr.events[1].cycle == doctest::Approx(0.789474f));
    CHECK(iequals(fr.events[0].options, "Bip01 R MainTenticleRoot"));

    anim::AnimationPlayer player(file->bones);
    player.play(file, idle, 0.0f);
    const auto idle_only = [&](float t) {
        anim::AnimationPlayer plain(file->bones);
        plain.play(file, idle, 0.0f);
        return plain.pose(t);
    };
    CHECK(player.add_gesture(file, regrow[0], 0.0f));
    CHECK(player.add_gesture(file, regrow[1], 1.0f));
    const auto layers = player.layers(2.0f);
    REQUIRE(layers.size() == 2);
    CHECK(layers[0].cycle == doctest::Approx(2.0f / 9.5f));
    CHECK(layers[1].cycle == doctest::Approx(1.0f / 9.5f));
    // It moves her tentacles over the idle.
    CHECK(pose_distance(player.pose(4.0f), idle_only(4.0f)) > 1e-3f);
    // The first again: started over, no new layer.
    CHECK(player.add_gesture(file, regrow[0], 3.0f));
    REQUIRE(player.layers(3.0f).size() == 2);
    CHECK(player.layers(3.0f)[0].start == doctest::Approx(3.0f));
    // Two more fill the four; a fifth is not added. gesture()'s takes one.
    CHECK(player.add_gesture(file, regrow[2], 3.0f));
    CHECK(player.add_gesture(file, regrow[3], 3.0f));
    CHECK_FALSE(player.add_gesture(file, regrow[4], 3.0f));
    CHECK(player.layers(3.5f).size() == 4);
    // Each gone at its end: the second at 10.5, the rest at 12.5.
    CHECK(player.layers(11.0f).size() == 3);
    player.pose(11.0f);
    CHECK(player.add_gesture(file, regrow[4], 11.0f));
    CHECK_FALSE(player.add_gesture(file, regrow[5], 11.0f));
    CHECK(player.layers(13.0f).size() == 1);
    // After all of them, the idle alone.
    CHECK(pose_distance(player.pose(21.0f), idle_only(21.0f)) < 1e-4f);
    CHECK(player.layers(21.0f).empty());
    // gesture()'s counts among the four.
    player.gesture(file, idle, 22.0f, 5.0f);
    CHECK(player.add_gesture(file, regrow[0], 22.0f));
    CHECK(player.add_gesture(file, regrow[1], 22.0f));
    CHECK(player.add_gesture(file, regrow[2], 22.0f));
    CHECK_FALSE(player.add_gesture(file, regrow[3], 22.0f));
    CHECK(player.layers(23.0f).size() == 4);
    // Stretched to the seconds asked for.
    CHECK(player.add_gesture(file, regrow[0], 40.0f, 1.5f));
    REQUIRE(player.layers(40.75f).size() == 1);
    CHECK(player.layers(40.75f)[0].cycle == doctest::Approx(0.5f));
    CHECK(player.layers(41.6f).empty());
}

TEST_CASE("Animation integration: a gun's shot laid over the player's aim moves the arms, and is gone after it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // The player's sequences are in the body's includes.
    std::shared_ptr<const MdlFile> file;
    std::vector<std::string> stack{"models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl"};
    std::size_t aim = 0, shot = 0;
    while (!stack.empty() && !file) {
        const auto f = gfs.model(stack.back());
        stack.pop_back();
        if (!f) {
            continue;
        }
        for (std::size_t s = 0; s < f->sequences.size(); ++s) {
            aim = iequals(f->sequences[s].activity_name, "ACT_AIM_GLOCK") ? s : aim;
            shot = iequals(f->sequences[s].activity_name, "ACT_RANGE_ATTACK_LAYER_GLOCK") ? s : shot;
        }
        if (shot != 0) {
            file = f;
        }
        for (const std::string& inc : f->include_models) {
            stack.push_back(inc);
        }
    }
    REQUIRE(file);
    const float length = anim::sequence_duration(*file, file->sequences[shot]);
    CHECK(length == doctest::Approx(15.0f / 30.0f).epsilon(0.05)); // 15 frames at 30.
    CHECK((file->sequences[shot].flags & sequence_flags::Snap) != 0); // No blend in or out.
    anim::AnimationPlayer aiming(file->bones), shooting(file->bones);
    aiming.play(file, aim, 0.0f);
    shooting.play(file, aim, 0.0f);
    shooting.gesture(file, shot, 1.0f, length);
    float most = 0.0f;
    for (const float t : {1.05f, 1.1f, 1.2f}) {
        most = std::max(most, pose_distance(shooting.pose(t), aiming.pose(t)));
    }
    // The upper body takes the shot's two-handed pose (some 50 degrees at
    // the upper arms and hands from the aim's one-handed one).
    CHECK(most > 0.05f);
    CHECK(pose_distance(shooting.pose(1.0f + length + 0.01f), aiming.pose(1.0f + length + 0.01f)) < 1e-4f);
    CHECK_FALSE(shooting.gesturing());
}

// client.dll 0x10097be8 to 0x10097d84: the last things in the pose.
TEST_CASE("Animation: a jerk from a hit, up in a tenth of a second and down in three, three at once") {
    using Player = anim::AnimationPlayer;
    CHECK(Player::flinch_weight(-0.01f) == 0.0f);
    CHECK(Player::flinch_weight(0.05f) == doctest::Approx(0.5f));
    CHECK(Player::flinch_weight(0.1f) == doctest::Approx(1.0f));
    CHECK(Player::flinch_weight(0.25f) == doctest::Approx(0.5f));
    CHECK(Player::flinch_weight(0.4f) == doctest::Approx(0.0f).epsilon(1e-4));
    CHECK(Player::flinch_weight(2.0f) == 0.0f);

    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // The people's shared models have the two, of both sexes; both here.
    for (const char* body : {"models/character/npc/common/cop/cop.mdl",
                             "models/character/pc/female/brujah/armor0/brujah_female_armor_0.mdl"}) {
        CAPTURE(body);
        std::shared_ptr<const MdlFile> file;
        std::vector<std::string> stack{body};
        std::size_t head = 0, torso = 0;
        while (!stack.empty() && !file) {
            const auto f = gfs.model(stack.back());
            stack.pop_back();
            if (!f) {
                continue;
            }
            bool both[2] = {false, false};
            for (std::size_t s = 0; s < f->sequences.size(); ++s) {
                if (iequals(f->sequences[s].activity_name, "ACT_HIT_HEAD")) {
                    head = s;
                    both[0] = true;
                } else if (iequals(f->sequences[s].activity_name, "ACT_HIT_TORSO")) {
                    torso = s;
                    both[1] = true;
                }
            }
            if (both[0] && both[1]) {
                file = f;
            }
            for (const std::string& inc : f->include_models) {
                stack.push_back(inc);
            }
        }
        REQUIRE(file);
        std::size_t idle = 0;
        while (idle < file->sequences.size() && (idle == head || idle == torso)) {
            ++idle;
        }
        REQUIRE(idle < file->sequences.size());
        for (const std::size_t hit : {head, torso}) {
            anim::AnimationPlayer still(file->bones), struck(file->bones), turned(file->bones);
            still.play(file, idle, 0.0f);
            struck.play(file, idle, 0.0f);
            turned.play(file, idle, 0.0f);
            struck.flinch(file, hit, 1.0f, 0.0f);
            turned.flinch(file, hit, 1.0f, 120.0f);
            CHECK(pose_distance(struck.pose(0.99f), still.pose(0.99f)) < 1e-4f); // Not yet.
            const float half = pose_distance(struck.pose(1.05f), still.pose(1.05f));
            const float most = pose_distance(struck.pose(1.1f), still.pose(1.1f));
            CHECK(half > 1e-4f);
            CHECK(most > half);
            // From another side another way.
            CHECK(pose_distance(struck.pose(1.1f), turned.pose(1.1f)) > 1e-4f);
            CHECK(pose_distance(struck.pose(1.41f), still.pose(1.41f)) < 1e-4f); // Over.
        }
    }
}

// Source's SelectWeightedSequence, as NPCs pick their idle among misc.mdl's
// ACT_IDLE sequences (fidget01..03 weight 1, idle01 weight 30).
TEST_CASE("Animation: sequences picked by weight") {
    const int idles[] = {1, 1, 1, 30};
    std::uint32_t seed = 12345;
    int counts[4] = {};
    for (int i = 0; i < 33000; ++i) {
        ++counts[anim::pick_weighted(idles, seed)];
    }
    // About 30/33 of the picks are idle01, about 1/33 each fidget.
    CHECK(counts[3] > 29000);
    CHECK(counts[3] < 31000);
    for (int i = 0; i < 3; ++i) {
        CHECK(counts[i] > 700);
        CHECK(counts[i] < 1300);
    }
    // Negative weights count as their size; zero weights only while nothing weighs.
    const int signs[] = {-3, 0, 3};
    int picked[3] = {};
    for (int i = 0; i < 6000; ++i) {
        ++picked[anim::pick_weighted(signs, seed)];
    }
    CHECK(picked[1] == 0);
    CHECK(picked[0] > 2500);
    CHECK(picked[2] > 2500);
    const int none[] = {0, 0};
    CHECK(anim::pick_weighted(none, seed) == 1);
    CHECK(anim::pick_weighted(std::span<const int>{}, seed) == 0);
}

TEST_CASE("Flex rules and mesh flex ramps") {
    // upper_right_raiser = right_lid_raiser * (1 - 0.8 * c1) * (1 - c2), then a flex reading it.
    MdlFile file;
    file.flex_names = {"upper_right_raiser", "half"};
    file.flex_controllers = {{"eyelid", "right_lid_raiser", 0, 1}, {"eyelid", "c1", 0, 1}, {"eyelid", "c2", -1, 1}};
    using Op = MdlFlexOp;
    MdlFlexRule rule{0,
                     {{Op::Controller, 0, 0}, {Op::Const, 0, 1}, {Op::Const, 0, 0.8f}, {Op::Controller, 1, 0}, {Op::Mul, 0, 0},
                      {Op::Sub, 0, 0}, {Op::Mul, 0, 0}, {Op::Const, 0, 1}, {Op::Controller, 2, 0}, {Op::Sub, 0, 0}, {Op::Mul, 0, 0}}};
    MdlFlexRule half{1, {{Op::Flex, 0, 0}, {Op::Const, 0, 2}, {Op::Div, 0, 0}}};
    file.flex_rules = {rule, half};

    auto controllers = anim::default_flex_controllers(file);
    CHECK(anim::set_flex_controller(file, controllers, "RIGHT_LID_RAISER", 1.0f));
    CHECK(anim::set_flex_controller(file, controllers, "c1", 0.5f));
    CHECK(anim::set_flex_controller(file, controllers, "c2", 5.0f)); // Clamped to 1.
    CHECK_FALSE(anim::set_flex_controller(file, controllers, "missing", 1.0f));
    auto w = anim::evaluate_flex_rules(file, controllers);
    CHECK(w[0] == doctest::Approx(0.0f));
    anim::set_flex_controller(file, controllers, "c2", 0.25f);
    w = anim::evaluate_flex_rules(file, controllers);
    CHECK(w[0] == doctest::Approx(1.0f * (1 - 0.4f) * 0.75f));
    CHECK(w[1] == doctest::Approx(w[0] / 2));

    const std::array<float, 4> ramp{0, 1, 10, 11};
    CHECK(anim::mesh_flex_scale(ramp, 0.0f) == 0.0f);
    CHECK(anim::mesh_flex_scale(ramp, 0.5f) == doctest::Approx(0.5f));
    CHECK(anim::mesh_flex_scale(ramp, 5.0f) == 1.0f);
    CHECK(anim::mesh_flex_scale(ramp, 10.5f) == doctest::Approx(0.5f));
    CHECK(anim::mesh_flex_scale({-11, -10, -0.27f, 0.18f}, -5.0f) == 1.0f); // An eyelid's lower ramp.
}

// Source's R_StudioEyelidFACS: a lid's height on the eye as it looks.
TEST_CASE("Flex: eyelids follow where the eye looks") {
    MdlFile file;
    file.flex_names = {"lowerer", "neutral", "raiser", "upper_lid"};
    MdlEyeball eye;
    eye.radius = 0.5f;
    eye.up = {0, 0, 1};
    eye.forward = {-1, 0, 0}; // Into the head: the eye looks along +x.
    eye.upper_flexes = {0, 1, 2};
    eye.upper_targets = {-0.244f, 0.167f, 0.385f};
    eye.upper_lid_flex = 3;
    eye.lower_flexes = {-1, -1, -1};
    file.body_parts.resize(1);
    file.body_parts[0].models.resize(1);
    file.body_parts[0].models[0].eyeballs.push_back(eye);
    std::vector<float> w = {0, 1, 0, 0}; // At rest: the neutral height.
    anim::apply_eyelids(file, w);
    CHECK(w[3] == doctest::Approx(0.167f));
    const float a = std::asin(0.167f / 0.5f);
    // Looking ahead: the same.
    const std::array<float, 3> ahead[] = {{0, 0, 1}};
    anim::apply_eyelids(file, w, ahead);
    CHECK(w[3] == doctest::Approx(0.167f));
    // Looking up 20 degrees (the eye's up tips back, towards its forward):
    // the lid rises with it, radius sin(a + 20).
    const float p = 20.0f / 57.29578f;
    const std::array<float, 3> up[] = {{-std::sin(p), 0, std::cos(p)}};
    anim::apply_eyelids(file, w, up);
    CHECK(w[3] == doctest::Approx(0.5f * std::sin(a + p)));
    // Looking down: it drops.
    const std::array<float, 3> down[] = {{std::sin(p), 0, std::cos(p)}};
    anim::apply_eyelids(file, w, down);
    CHECK(w[3] == doctest::Approx(0.5f * std::sin(a - p)));
}

TEST_CASE("Flex integration: every model's rules evaluate to finite weights") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t models = 0, weights = 0, non_finite = 0;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".mdl") || !path.starts_with("models/character")) {
            continue;
        }
        const auto data = gfs.read(path);
        MdlFile mdl;
        try {
            mdl = parse_mdl(*data);
        } catch (const FormatError&) {
            continue;
        }
        if (mdl.flex_rules.empty()) {
            continue;
        }
        ++models;
        auto controllers = anim::default_flex_controllers(mdl);
        for (std::size_t i = 0; i < controllers.size(); ++i) {
            controllers[i] = mdl.flex_controllers[i].max; // Everything at full.
        }
        for (float v : anim::evaluate_flex_rules(mdl, controllers)) {
            ++weights;
            non_finite += !std::isfinite(v);
        }
    }
    MESSAGE(models << " character models with flex rules, " << weights << " flex weights");
    CHECK(models > 100);
    CHECK(non_finite == 0);
}

TEST_CASE("Animation: Blood Boil's throb, each bone swelling across itself on its own beat") {
    const auto bone = [](const char* name, int parent, float x) {
        MdlBone b;
        b.name = name;
        b.parent = parent;
        b.position = {x, 0, 0};
        return b;
    };
    // A forearm whose hand lies 10 units along its x; the hand's own child
    // (a finger) only 1 unit off: too near for a bulge.
    const std::vector<MdlBone> bones{bone("Forearm", -1, 0), bone("Hand", 0, 10), bone("Finger", 1, 1)};
    const anim::Throb t = anim::make_throb(bones, 3);
    REQUIRE(t.frequency.size() == 3);
    for (float f : t.frequency) {
        CHECK(f >= 8.0f);
        CHECK(f <= 12.0f);
    }
    // The forearm: 1.5 across its x (y and z), unchanged along it.
    CHECK(t.bulge[0][0][0] == doctest::Approx(1.0f));
    CHECK(t.bulge[0][1][1] == doctest::Approx(1.5f));
    CHECK(t.bulge[0][2][2] == doctest::Approx(1.5f));
    CHECK(t.bulge[0][0][3] == doctest::Approx(0.0f));
    // The hand (its child 1 unit off) and the finger (none): no bulge.
    for (std::size_t b : {std::size_t{1}, std::size_t{2}}) {
        CHECK(t.bulge[b][1][1] == doctest::Approx(1.0f));
        CHECK(t.bulge[b][2][2] == doctest::Approx(1.0f));
    }
    const MdlMatrix identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    // At its sine's top the forearm is all its bulge; the hand, placed at
    // 10 units, is not moved.
    std::vector<MdlMatrix> world{identity, identity, identity};
    world[1][0][3] = 10.0f;
    const float top = 3.14159265f / 2.0f / t.frequency[0];
    anim::apply_throb(t, top, world);
    CHECK(world[0][1][1] == doctest::Approx(1.5f).epsilon(0.001));
    CHECK(world[0][0][0] == doctest::Approx(1.0f));
    CHECK(world[1][0][3] == doctest::Approx(10.0f));
    // Where its sine is below nothing, nothing: held at 0, not shrunk.
    std::vector<MdlMatrix> low{identity, identity, identity};
    anim::apply_throb(t, 3.0f * top, low);
    CHECK(low[0][1][1] == doctest::Approx(1.0f));
}

TEST_CASE("Animation: two skeletons changing one into the other") {
    // A spine of two bones and an arm on one; the other has the spine twice
    // as long, turned a quarter about z at its root, and a tail instead.
    const auto bone = [](const char* name, int parent) {
        MdlBone b;
        b.name = name;
        b.parent = parent;
        return b;
    };
    const auto at = [](float x, float y, float z) { return MdlMatrix{{{1, 0, 0, x}, {0, 1, 0, y}, {0, 0, 1, z}}}; };
    const std::vector<MdlBone> man{bone("Root", -1), bone("Spine", 0), bone("Arm", 1)};
    const std::vector<MdlMatrix> man_world{at(0, 0, 10), at(0, 0, 20), at(5, 0, 20)};
    const std::vector<MdlBone> beast{bone("root", -1), bone("spine", 0), bone("Tail", 0)};
    // Turned a quarter about z: x to y, y to -x.
    const MdlMatrix turned{{{0, -1, 0, 0}, {1, 0, 0, 0}, {0, 0, 1, 10}}};
    MdlMatrix spine = turned;
    spine[2][3] = 30;
    MdlMatrix tail = turned;
    tail[1][3] = -8; // Eight units behind, along the root's own -x... its y in the world.
    const std::vector<MdlMatrix> beast_world{turned, spine, tail};
    const auto length = [](const MdlMatrix& m, int column) {
        return std::sqrt(m[0][column] * m[0][column] + m[1][column] * m[1][column] + m[2][column] * m[2][column]);
    };

    // At the start the man stands as he does and the beast stands as the
    // man: its spine at his height, its root scaled to his (10 for its 20).
    anim::SkeletonMorph m = anim::morph_skeletons(man, man_world, beast, beast_world, 0.0f);
    REQUIRE(m.from.size() == 3);
    REQUIRE(m.to.size() == 3);
    CHECK(m.from[1][2][3] == doctest::Approx(20).epsilon(0.001));
    CHECK(m.to[1][2][3] == doctest::Approx(20).epsilon(0.001));
    CHECK(length(m.to[0], 0) == doctest::Approx(0.5).epsilon(0.001));
    CHECK(m.to[0][0][0] == doctest::Approx(0.5).epsilon(0.001)); // Not turned yet.
    CHECK(length(m.from[0], 0) == doctest::Approx(1).epsilon(0.001));
    // The man's arm, which the beast has none of, whole; the beast's tail,
    // which the man has none of, nothing.
    CHECK(length(m.from[2], 0) == doctest::Approx(1).epsilon(0.001));
    CHECK(length(m.to[2], 0) == doctest::Approx(0).epsilon(0.001));

    // At the end the other way round: the man as the beast (his spine at
    // 30, turned, his root twice its length), his arm gone, the tail whole.
    m = anim::morph_skeletons(man, man_world, beast, beast_world, 1.0f);
    CHECK(m.from[1][2][3] == doctest::Approx(30).epsilon(0.001));
    CHECK(m.to[1][2][3] == doctest::Approx(30).epsilon(0.001));
    CHECK(length(m.from[0], 0) == doctest::Approx(2).epsilon(0.001));
    CHECK(m.from[0][1][0] == doctest::Approx(2).epsilon(0.001)); // Its x axis along y: turned.
    CHECK(length(m.to[0], 0) == doctest::Approx(1).epsilon(0.001));
    CHECK(length(m.from[2], 0) == doctest::Approx(0).epsilon(0.001));
    CHECK(length(m.to[2], 0) == doctest::Approx(1).epsilon(0.001));
    CHECK(m.to[2][1][3] == doctest::Approx(-8).epsilon(0.001));

    // Half way both stand alike: the spine at 25, the root turned an eighth,
    // the man's 1.5 times its length and the beast's three quarters.
    m = anim::morph_skeletons(man, man_world, beast, beast_world, 0.5f);
    CHECK(m.from[1][2][3] == doctest::Approx(25));
    CHECK(m.to[1][2][3] == doctest::Approx(25));
    CHECK(length(m.from[0], 0) == doctest::Approx(1.5));
    CHECK(length(m.to[0], 0) == doctest::Approx(0.75));
    CHECK(m.from[0][0][0] / 1.5f == doctest::Approx(std::sqrt(0.5f)));
    CHECK(m.to[0][0][0] / 0.75f == doctest::Approx(std::sqrt(0.5f)));
    CHECK(length(m.from[2], 0) == doctest::Approx(0.5));
    CHECK(length(m.to[2], 0) == doctest::Approx(0.5));
    // The arm keeps its place on the spine, which is not scaled into it:
    // five units along the spine's own x, the spine an eighth turned.
    CHECK(m.from[2][2][3] == doctest::Approx(25));
    CHECK(std::hypot(m.from[2][0][3], m.from[2][1][3]) == doctest::Approx(5));
}

TEST_CASE("Animation integration: a move blend's pace is the way it steps, not its first column's") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto data = gfs.read("models/character/shared/male/move_and_ranged.mdl");
    REQUIRE(data);
    const auto file = std::make_shared<MdlFile>(parse_mdl(*data));
    std::size_t walk = 0;
    while (walk < file->sequences.size() && !iequals(file->sequences[walk].label, "walk")) {
        ++walk;
    }
    REQUIRE(walk < file->sequences.size());
    const MdlSequence& seq = file->sequences[walk];
    REQUIRE(seq.grid[0] == 9);
    std::size_t move_yaw = 0;
    while (file->pose_parameters[move_yaw].name != "move_yaw") {
        ++move_yaw;
    }
    std::vector<float> params(file->pose_parameters.size(), 0.0f);
    // The first column is the backward walk: 46 frames at 30, 34.9 units/s.
    CHECK(anim::sequence_duration(*file, seq) == doctest::Approx(1.5f));
    CHECK(anim::sequence_ground_speed(*file, seq) == doctest::Approx(34.89f).epsilon(0.001));
    // Forward (move_yaw 0) is its own: 37 frames, 1.2 s a pass, 53.8 units/s.
    CHECK(anim::sequence_duration(*file, seq, params) == doctest::Approx(1.2f));
    CHECK(anim::sequence_ground_speed(*file, seq, params) == doctest::Approx(53.81f).epsilon(0.001));
    params[move_yaw] = -180;
    CHECK(anim::sequence_duration(*file, seq, params) == doctest::Approx(1.5f));
    // Between two ways, the cycles a second weighed half and half.
    params[move_yaw] = 22.5f;
    CHECK(anim::sequence_duration(*file, seq, params) == doctest::Approx(1.0f / (0.5f / 1.2f + 0.5f / (32.0f / 30.0f))));

    // The player walks forward at the forward walk's pace, and turned to
    // walk backward goes on at the backward one's from then.
    anim::AnimationPlayer player(file->bones);
    player.play(file, walk, 0.0f);
    CHECK(player.ground_speed() == doctest::Approx(53.81f).epsilon(0.001));
    player.pose(0.0f);
    CHECK(player.cycle(0.6f) == doctest::Approx(0.5f));
    player.set_pose_parameter("move_yaw", -180);
    player.pose(0.6f);
    CHECK(player.cycle(0.6f + 0.375f) == doctest::Approx(0.75f));
}

// Bloodlines' sequence layers (client.dll 0x10089c40): the bone weights
// opening each per-bone record are 1 in every animation of a sequence that
// is no layer (so weight 0 zeroing a bone touches only layers), and the
// layers weigh only some bones.
TEST_CASE("Animation integration: layer sequences weigh some bones, the rest weigh all") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t models = 0, plain_with_zero = 0, layers = 0, layers_partial = 0;
    for (const std::string& path : gfs.list_files()) {
        if (path.size() < 4 || path.rfind("models/character/", 0) != 0 || path.substr(path.size() - 4) != ".mdl") {
            continue;
        }
        const auto data = gfs.read(path);
        if (!data) {
            continue;
        }
        MdlFile file;
        try {
            file = parse_mdl(*data);
        } catch (const formats::FormatError&) {
            continue;
        }
        ++models;
        std::vector<bool> is_layer(file.sequences.size(), false);
        for (const auto& s : file.sequences) {
            for (const std::int32_t l : s.layers) {
                if (l >= 0 && static_cast<std::size_t>(l) < is_layer.size()) {
                    is_layer[static_cast<std::size_t>(l)] = true;
                }
            }
        }
        for (std::size_t i = 0; i < file.sequences.size(); ++i) {
            const auto& s = file.sequences[i];
            if (s.animation < 0) {
                continue;
            }
            std::size_t zero = 0;
            for (std::size_t b = 0; b < file.bones.size(); ++b) {
                zero += file.bone_weight(static_cast<std::size_t>(s.animation), b) == 0.0f ? 1 : 0;
            }
            if (is_layer[i]) {
                ++layers;
                layers_partial += zero > 0 ? 1 : 0;
            } else if (zero > 0) {
                if (plain_with_zero < 5) {
                    MESSAGE(path << ": " << s.label << " has " << zero << " bones of weight 0");
                }
                ++plain_with_zero;
            }
        }
    }
    MESSAGE(models << " models; " << layers << " layer sequences, " << layers_partial << " weighing some bones only; "
                   << plain_with_zero << " other sequences with weight-0 bones");
    CHECK(models > 100);
    CHECK(layers_partial > 0);
}

// The player's gun stance: anaconda_ready lays anaconda_aim_layer over the
// body (client.dll 0x10089c40), steered by aim_pitch, which moves the arms
// and spine but not the legs; the walk adds the delta bob.
TEST_CASE("Animation integration: a sequence's layers, the aim layer following aim_pitch") {
    auto game = test::game_dir();
    if (!game) {
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto data = gfs.read("models/character/shared/female/move_and_ranged.mdl");
    REQUIRE(data);
    const MdlFile file = parse_mdl(*data);
    const auto find = [&](std::string_view label) -> std::size_t {
        for (std::size_t s = 0; s < file.sequences.size(); ++s) {
            if (iequals(file.sequences[s].label, label)) {
                return s;
            }
        }
        return file.sequences.size();
    };
    const auto bone = [&](std::string_view name) -> std::size_t {
        for (std::size_t b = 0; b < file.bones.size(); ++b) {
            if (iequals(file.bones[b].name, name)) {
                return b;
            }
        }
        return file.bones.size();
    };
    const std::size_t ready = find("anaconda_ready"), aim = find("anaconda_aim_layer");
    REQUIRE(ready < file.sequences.size());
    REQUIRE(aim < file.sequences.size());
    CHECK(file.sequences[ready].layers.size() == 1);
    std::size_t pitch = file.pose_parameters.size();
    for (std::size_t p = 0; p < file.pose_parameters.size(); ++p) {
        if (iequals(file.pose_parameters[p].name, "aim_pitch")) {
            pitch = p;
        }
    }
    REQUIRE(pitch < file.pose_parameters.size());
    std::vector<float> params(file.pose_parameters.size(), 0.0f);
    params[pitch] = -45.0f;
    const auto up = anim::sample_sequence(file, ready, 0.0f, params);
    params[pitch] = 45.0f;
    const auto down = anim::sample_sequence(file, ready, 0.0f, params);
    const auto differs = [&](std::size_t b) {
        float d = 0;
        for (std::size_t k = 0; k < 4; ++k) {
            d += std::abs(up[b].rotation[k] - down[b].rotation[k]);
        }
        return d > 0.01f;
    };
    const std::size_t arm = bone("Bip01 R UpperArm"), calf = bone("Bip01 L Calf");
    REQUIRE(arm < file.bones.size());
    REQUIRE(calf < file.bones.size());
    CHECK(differs(arm));
    CHECK_FALSE(differs(calf));
    // The walk's delta bob: weighted on some bones only, and STUDIO_DELTA | STUDIO_POST.
    const std::size_t bob = find("anaconda_bobble_delta");
    REQUIRE(bob < file.sequences.size());
    CHECK(file.sequences[bob].flags == 0x14);
}

TEST_CASE("Animation integration: a bigger skeleton keeps its size in the shared moves") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // The Sheriff's skeleton is a male one 1.385 times as big; the raid
    // has him in d_thaum_idle, which the shared male moves hold. Their
    // positions are offsets from the shared file's bind, laid on his own:
    // on the file's he took the male's size, 82 units tall with his feet
    // 17 units under the ground (his over-the-shoulder shot sat low).
    const auto sheriff = std::make_shared<const formats::MdlFile>(
        formats::parse_mdl(*gfs.read("models/character/npc/unique/Downtown/Sheriff/Sheriff.mdl")));
    const auto shared = std::make_shared<const formats::MdlFile>(
        formats::parse_mdl(*gfs.read("models/character/shared/male/move_and_ranged.mdl")));
    std::size_t idle = shared->sequences.size();
    for (std::size_t s = 0; s < shared->sequences.size(); ++s) {
        idle = formats::iequals(shared->sequences[s].label, "d_thaum_idle") ? s : idle;
    }
    REQUIRE(idle < shared->sequences.size());
    anim::AnimationPlayer player(sheriff->bones);
    player.play(shared, idle, 0.0f);
    const auto world = formats::mdl_world_transforms(sheriff->bones, player.pose(0.5f));
    float head = 0.0f, foot = 1e9f;
    for (std::size_t b = 0; b < sheriff->bones.size(); ++b) {
        const std::string& name = sheriff->bones[b].name;
        if (name == "Bip01 Head") {
            head = world[b][2][3];
        } else if (name == "Bip01 L Foot" || name == "Bip01 R Foot") {
            foot = std::min(foot, world[b][2][3]);
        }
    }
    MESSAGE("head " << head << ", lower foot " << foot);
    CHECK(head > 85.0f);
    CHECK(foot > 0.0f);
    CHECK(foot < 10.0f);
}

// A choreographed scene's own model is posed from its own header
// (CalcBonePosition adds the values to that file's bind), so its root
// positions stand as they are: the tutorial's alley fight puts Jack's
// skeleton (the cinematic's Bip02) 771 units up at its start and on the
// ground by a fifth of the way in. Laid on Jack's own bind instead (as an
// included shared move is), he sank 760 units under the alley.
TEST_CASE("Animation integration: a scene's model places each actor's renamed root where the scene has it") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto scene_data = gfs.read("models/cinematic/tutorial/jack_VS_sabbat.mdl");
    const auto jack_data = gfs.read("models/character/npc/unique/Downtown/Smiling_Jack/Smiling_Jack.mdl");
    REQUIRE(scene_data);
    REQUIRE(jack_data);
    const auto scene = std::make_shared<MdlFile>(parse_mdl(*scene_data));
    const MdlFile jack = parse_mdl(*jack_data);
    REQUIRE(scene->sequences.size() == 1);
    std::size_t root = jack.bones.size();
    for (std::size_t b = 0; b < jack.bones.size(); ++b) {
        root = jack.bones[b].name == "Bip01" ? b : root;
    }
    REQUIRE(root < jack.bones.size());
    const float duration = anim::sequence_duration(*scene, scene->sequences[0]);
    anim::AnimationPlayer player(jack.bones);
    player.rename_bones(scene.get(), "Bip02", "Bip01");
    player.play(scene, 0, 0.0f);
    const auto at = [&](float cycle) { return mdl_world_transforms(jack.bones, player.pose(cycle * duration))[root][2][3]; };
    CHECK(at(0.0f) == doctest::Approx(771.8f).epsilon(0.01));
    CHECK(at(0.2f) == doctest::Approx(12.75f).epsilon(0.05));
    CHECK(at(0.5f) == doctest::Approx(34.0f).epsilon(0.05));
}
