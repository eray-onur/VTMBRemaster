#include "openbl/anim/bone_chains.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl;
using formats::MdlMatrix;

namespace {

constexpr float kPi = 3.14159265f;

MdlMatrix at(float x, float y, float z) { return {{{1, 0, 0, x}, {0, 1, 0, y}, {0, 0, 1, z}}}; }
MdlMatrix identity() { return at(0, 0, 0); }

// A root, and from it a chain of three bones `apart` units apart along +x
// (each bone's tip reaching the next; the last as long as the one before).
formats::MdlFile arm(float gravity, float damping, float spring, float max_angle, float apart = 0.5f) {
    formats::MdlFile mdl;
    const float xs[] = {0, 0, apart, 2 * apart};
    for (int b = 0; b < 4; ++b) {
        formats::MdlBone bone;
        bone.name = "bone" + std::to_string(b);
        bone.parent = b - 1;
        bone.pose_to_bone = at(-xs[b], 0, 0);
        mdl.bones.push_back(bone);
    }
    mdl.bone_chains.push_back({1, -1, 60.0f, gravity, damping, spring, max_angle});
    return mdl;
}
std::vector<MdlMatrix> bind(const formats::MdlFile& mdl) {
    std::vector<MdlMatrix> out;
    for (const auto& bone : mdl.bones) {
        out.push_back(at(-bone.pose_to_bone[0][3], -bone.pose_to_bone[1][3], -bone.pose_to_bone[2][3]));
    }
    return out;
}

std::array<float, 3> origin(const MdlMatrix& m) { return {m[0][3], m[1][3], m[2][3]}; }
// Degrees below the horizontal of a bone's +x.
float below(const MdlMatrix& m) { return std::asin(std::clamp(-m[2][0], -1.0f, 1.0f)) * 180.0f / kPi; }
// Degrees between two bones' +x.
float between(const MdlMatrix& a, const MdlMatrix& b) {
    const float d = a[0][0] * b[0][0] + a[1][0] * b[1][0] + a[2][0] * b[2][0];
    return std::acos(std::clamp(d, -1.0f, 1.0f)) * 180.0f / kPi;
}

// Runs the chains `seconds` at `fps` on an unmoving pose; the last frame's bones.
std::vector<MdlMatrix> run(anim::BoneChains& chains, const std::vector<MdlMatrix>& pose, float seconds, float fps,
                           std::uint32_t disabled = 0, float start = 1.0f) {
    std::vector<MdlMatrix> bones = pose;
    const int frames = static_cast<int>(seconds * fps + 0.5f);
    for (int i = 0; i <= frames; ++i) {
        bones = pose;
        chains.update(start + static_cast<float>(i) / fps, disabled, bones, identity(), -1000.0f);
    }
    return bones;
}

} // namespace

TEST_CASE("Bone chains: a chain droops under gravity, each link at most its largest angle from its rest") {
    const formats::MdlFile mdl = arm(3.0f, 0.9f, 0.3f, 30.0f); // The Gangrel's dreads' parameters.
    anim::BoneChains chains(mdl);
    REQUIRE(chains.size() == 1);
    CHECK(chains[0].bones() == std::vector<std::int32_t>{1, 2, 3});
    const auto bones = run(chains, bind(mdl), 3.0f, 60.0f);
    // The first link turns down from the horizontal to its limit; each one
    // after turns from where the one before holds it by no more.
    CHECK(below(bones[1]) == doctest::Approx(30.0f).epsilon(0.01));
    CHECK(between(bones[1], bones[2]) <= 30.01f);
    CHECK(between(bones[2], bones[3]) <= 30.01f);
    CHECK(below(bones[2]) > below(bones[1]));
    // Turned, not stretched: each bone still where its parent's tip is.
    const auto a = origin(bones[1]), b = origin(bones[2]);
    CHECK(std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]) == doctest::Approx(0.5f).epsilon(0.001));
    CHECK(origin(bones[1]) == origin(bind(mdl)[1]));
}

TEST_CASE("Bone chains: a link nudged less than 0.57 degrees from its rest stays at rest") {
    // 4-unit links: a substep's fall under gravity 3 (0.01 units) turns them
    // 0.14 degrees, under the solve's threshold (|cross|² < 0.0001), and the
    // point goes back to the resting tip with no motion kept. Animated
    // characters' motion (and a restart's first solve, toward a direction
    // made of rounding) carries links past it.
    const formats::MdlFile mdl = arm(3.0f, 0.9f, 0.3f, 30.0f, 4.0f);
    anim::BoneChains chains(mdl);
    const auto bones = run(chains, bind(mdl), 2.0f, 60.0f);
    CHECK(below(bones[1]) == 0.0f);
}

TEST_CASE("Bone chains: without gravity a chain rests where the animation holds it") {
    const formats::MdlFile mdl = arm(0.0f, 0.9f, 2.0f, 30.0f);
    anim::BoneChains chains(mdl);
    const auto bones = run(chains, bind(mdl), 2.0f, 60.0f);
    for (int b = 1; b < 4; ++b) {
        CHECK(below(bones[static_cast<std::size_t>(b)]) == doctest::Approx(0.0f).epsilon(0.001));
    }
}

TEST_CASE("Bone chains: a chain fades in over 0.2 s from the animation, and out again when turned off") {
    const formats::MdlFile mdl = arm(3.0f, 0.9f, 0.3f, 30.0f);
    anim::BoneChains chains(mdl);
    const auto pose = bind(mdl);
    // The first update only takes the pose.
    auto bones = pose;
    chains.update(1.0f, 0, bones, identity(), -1000.0f);
    CHECK(below(bones[1]) == 0.0f);
    bones = run(chains, pose, 1.0f, 60.0f, 0, 1.0f);
    CHECK(below(bones[1]) == doctest::Approx(30.0f).epsilon(0.01));
    // Off: halfway back to the animation after 0.1 s, all the way after 0.2 s.
    bones = run(chains, pose, 0.1f, 60.0f, 1u, 2.0f);
    CHECK(below(bones[1]) == doctest::Approx(15.0f).epsilon(0.05));
    bones = run(chains, pose, 0.2f, 60.0f, 1u, 2.1f);
    CHECK(below(bones[1]) == 0.0f);
    // On again: in from the animation over 0.2 s.
    bones = run(chains, pose, 0.05f, 60.0f, 0, 2.3f);
    CHECK(below(bones[1]) < 0.25f * 30.0f + 0.1f);
    bones = run(chains, pose, 1.0f, 60.0f, 0, 2.35f);
    CHECK(below(bones[1]) == doctest::Approx(30.0f).epsilon(0.01));
}

TEST_CASE("Bone chains: a chain turned off from the start never moves") {
    const formats::MdlFile mdl = arm(3.0f, 0.9f, 0.3f, 30.0f);
    anim::BoneChains chains(mdl);
    const auto bones = run(chains, bind(mdl), 1.0f, 60.0f, 1u);
    CHECK(bones == bind(mdl));
}

TEST_CASE("Bone chains: a chain's tip swings behind as its root moves, and settles at once when reset") {
    const formats::MdlFile mdl = arm(0.0f, 0.9f, 0.3f, 90.0f);
    anim::BoneChains chains(mdl);
    auto pose = bind(mdl);
    run(chains, pose, 1.0f, 60.0f);
    // The root moved half a unit along +y in a frame: the chain trails toward -y.
    for (int b = 0; b < 4; ++b) {
        pose[static_cast<std::size_t>(b)][1][3] += 0.5f;
    }
    auto bones = pose;
    chains.update(2.0f + 1.0f / 60.0f, 0, bones, identity(), -1000.0f);
    CHECK(bones[3][1][3] < pose[3][1][3] - 0.1f);
    // Reset, it settles from where the animation holds it (OpenBL's: the
    // original settles from where its tips trailed).
    chains.reset();
    bones = pose;
    chains.update(2.0f + 2.0f / 60.0f, 0, bones, identity(), -1000.0f);
    CHECK(bones[3][1][3] == doctest::Approx(pose[3][1][3]).epsilon(0.01));
}

TEST_CASE("Bone chains: the table's chains and the chain an event names") {
    const formats::MdlFile mdl = arm(3.0f, 0.9f, 0.3f, 30.0f);
    const anim::BoneChains chains(mdl);
    CHECK(chains.find(1) == 0);
    CHECK(chains.find(2) == -1);
    // A chain whose first bone has no parent has no links.
    formats::MdlFile rootless = mdl;
    rootless.bone_chains[0].bone = 0;
    anim::BoneChains none(rootless);
    CHECK(none[0].bones().empty());
}

TEST_CASE("Bone chains integration: the Gangrel's dreads hang down, not splayed as bound") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto data = gfs.read("models/character/pc/male/gangrel/armor_0/gangrel_male_armor_0.mdl");
    REQUIRE(data);
    const formats::MdlFile mdl = formats::parse_mdl(*data);
    // Twelve dreads, each two or three bones, all alike.
    REQUIRE(mdl.bone_chains.size() == 12);
    for (const auto& chain : mdl.bone_chains) {
        CHECK(mdl.bones[static_cast<std::size_t>(chain.bone)].name.starts_with("Bone"));
        CHECK(chain.end_bone == -1);
        CHECK(chain.gravity == 3.0f);
        CHECK(chain.damping == doctest::Approx(0.9f));
        CHECK(chain.spring == doctest::Approx(0.3f));
        CHECK(chain.max_angle == 30.0f);
    }
    CHECK(mdl.bones[static_cast<std::size_t>(mdl.bone_chains[0].bone)].name == "Bone01");
    anim::BoneChains chains(mdl);
    const std::vector<MdlMatrix> pose = formats::mdl_bind_transforms(mdl.bones);
    // Each dread's first bone: degrees from straight down toward its next.
    const auto droop = [&](const std::vector<MdlMatrix>& bones) {
        float sum = 0.0f;
        for (std::size_t c = 0; c < chains.size(); ++c) {
            const auto& list = chains[c].bones();
            REQUIRE(list.size() >= 2);
            const auto a = origin(bones[static_cast<std::size_t>(list[0])]);
            const auto b = origin(bones[static_cast<std::size_t>(list[1])]);
            const float d[] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            sum += std::acos(std::clamp(-d[2] / std::hypot(d[0], d[1], d[2]), -1.0f, 1.0f)) * 180.0f / kPi;
        }
        return sum / static_cast<float>(chains.size());
    };
    const float bound = droop(pose);
    const float hung = droop(run(chains, pose, 2.0f, 60.0f));
    MESSAGE("dreads from straight down: bound " << bound << " degrees, hanging " << hung);
    CHECK(bound > 40.0f);
    CHECK(hung < bound - 20.0f);
}

TEST_CASE("Bone chains integration: the shipped models' chain tables") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto count = [&](const char* path) {
        const auto data = gfs.read(path);
        REQUIRE(data);
        return formats::parse_mdl(*data).bone_chains.size();
    };
    CHECK(count("models/character/monster/manbat/manbat.mdl") == 25);
    CHECK(count("models/character/monster/mingxiao/mingxiao.mdl") == 23);
    CHECK(count("models/character/pc/female/gangrel/armor0/gangrel_female_armor_0.mdl") == 2);
    CHECK(count("models/character/shared/male/npc_allsequences.mdl") == 0);
}

