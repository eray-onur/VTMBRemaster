#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_bodies.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/session.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <map>
#include <random>

using namespace openbl;

namespace {

game::DispositionParams neutral() {
    game::DispositionParams d;
    d.name = "Neutral";
    d.animation = "neutral";
    d.talking_threshold = 0.15f;
    d.talking_chance = 65;
    d.standing_threshold = 3.0f;
    d.standing_chance = 80;
    d.fidget_chance = 50;
    return d;
}

constexpr float kLoop = 200.0f / 30.0f;

// The shared stances' Neutral: three 201-frame loops and the one transition.
std::optional<game::StanceSequence> find(std::string_view label) {
    for (const char* k : {"1", "2", "3"}) {
        if (formats::iequals(label, std::string("stance_neutral_idle_") + k)) {
            return game::StanceSequence{std::string("Stance_Neutral_Idle_") + k, kLoop, true};
        }
        if (formats::iequals(label, std::string("stance_fid_idle_") + k)) {
            return game::StanceSequence{std::string("Stance_Fid_Idle_") + k, kLoop, true};
        }
        if (formats::iequals(label, std::string("stance_fid_fidget_") + k)) {
            return game::StanceSequence{std::string("Stance_Fid_Fidget_") + k, 4.0f, true};
        }
    }
    if (formats::iequals(label, "stance_neutral_trans_1_2")) {
        return game::StanceSequence{"Stance_Neutral_Trans_1_2", 1.0f, false};
    }
    return std::nullopt;
}

game::ConversationBody body(std::uint32_t seed) {
    return game::ConversationBody(find, [] { return std::optional(game::StanceSequence{"idle01", 2.5f, true}); }, seed);
}

// The share of sequence ends at which the stance changed.
float changes(game::ConversationBody::Picks picks) {
    auto b = body(11);
    b.set_disposition(neutral(), 0.0f);
    b.begin(0.0f);
    int ends = 0, changed = 0;
    float now = 0.0f;
    int stance = b.stance();
    auto shown = b.number();
    std::string label = b.label();
    while (ends < 20000) {
        // To the end of what is shown: a loop, or the transition.
        now += formats::iequals(label, "Stance_Neutral_Trans_1_2") ? 1.0f : kLoop;
        b.update(now + 0.001f, false, picks);
        ++ends;
        changed += b.stance() != stance;
        stance = b.stance();
        if (b.number() != shown) {
            shown = b.number();
            label = b.label();
            now += 0.001f;
        }
    }
    return static_cast<float>(changed) / static_cast<float>(ends);
}

} // namespace

TEST_CASE("NPC owner: the first fact in the schedule's order") {
    using game::NpcOwner;
    CHECK(game::npc_owner({}) == NpcOwner::Idle);
    CHECK(game::npc_owner({.gone = true, .dead = true}) == NpcOwner::Gone);
    CHECK(game::npc_owner({.dead = true, .held = true}) == NpcOwner::Dead);
    CHECK(game::npc_owner({.held = true, .talking = true}) == NpcOwner::Held);
    CHECK(game::npc_owner({.scripted = true, .talking = true, .fighting = true}) == NpcOwner::Scripted);
    CHECK(game::npc_owner({.talking = true, .fighting = true}) == NpcOwner::Talking);
    CHECK(game::npc_owner({.fighting = true, .reacting = true}) == NpcOwner::Fighting);
    CHECK(game::npc_owner({.reacting = true, .patrolling = true}) == NpcOwner::Reacting);
    CHECK(game::npc_owner({.patrolling = true}) == NpcOwner::Patrolling);
    CHECK(game::disposition_idle_class("npc_VVampire"));
    CHECK(game::disposition_idle_class("npc_vpedestrian"));
    CHECK(game::disposition_idle_class("npc_VCop"));
    CHECK_FALSE(game::disposition_idle_class("npc_VRat"));
    CHECK_FALSE(game::disposition_idle_class("npc_VZombie"));
    CHECK_FALSE(game::disposition_idle_class("npc_payphone"));
}

// vampire.dll picks twice in a think outside conversations (SetActivity,
// then MaintainActivity): figures from a simulation of its code.
TEST_CASE("NPC bodies: idle, stances change about twice as often as in a conversation") {
    const float twice = changes(game::ConversationBody::Picks::Twice);
    CHECK(twice > 0.82f);
    CHECK(twice < 0.90f);
    const float once = changes(game::ConversationBody::Picks::Once);
    CHECK(once > 0.40f);
    CHECK(once < 0.48f);

    // A first pick's fidget is undone by the second: none shows.
    game::DispositionParams fid = neutral();
    fid.name = "Fid";
    fid.animation = "fid";
    fid.fidget_chance = 101;
    fid.standing_chance = 0;
    auto twice_body = body(3), once_body = body(3);
    twice_body.set_disposition(fid, 0.0f);
    once_body.set_disposition(fid, 0.0f);
    twice_body.begin(0.0f);
    once_body.begin(0.0f);
    int fidgets_twice = 0, fidgets_once = 0;
    for (int i = 1; i <= 40; ++i) {
        twice_body.update(static_cast<float>(i) * 7.0f, false, game::ConversationBody::Picks::Twice);
        once_body.update(static_cast<float>(i) * 7.0f, false, game::ConversationBody::Picks::Once);
        fidgets_twice += twice_body.label().find("Fidget") != std::string::npos;
        fidgets_once += once_body.label().find("Fidget") != std::string::npos;
    }
    CHECK(fidgets_twice == 0);
    CHECK(fidgets_once == 20); // Every other end.

    // A stance begun part-way through its cycle ends that much sooner.
    auto phased = body(5);
    phased.set_disposition(neutral(), 0.0f);
    phased.begin(10.0f, 0.25f);
    CHECK(phased.start_cycle() == 0.25f);
    const auto n = phased.number();
    const int stance = phased.stance();
    phased.update(10.0f + 0.74f * kLoop, false);
    CHECK(phased.number() == n);
    CHECK(phased.stance() == stance);
    // Back from something else: a pick at once.
    phased.expire(11.0f);
    for (int i = 0; i < 40 && phased.stance() == stance; ++i) {
        phased.expire(11.0f + static_cast<float>(i) * 4.0f);
        phased.update(11.0f + static_cast<float>(i) * 4.0f, false);
    }
    CHECK(phased.stance() != stance);
    CHECK(phased.start_cycle() == 0.0f);
}

TEST_CASE("NPC bodies: idle NPCs show their stances and roll to look around every 5 seconds") {
    game::NpcBodies bodies([](sim::EntityId, std::string_view label) { return find(label); },
                           [](sim::EntityId) { return std::optional(game::StanceSequence{"idle01", 2.5f, true}); });
    const game::DispositionParams d = neutral();
    CHECK(bodies.has_stances(1, "neutral"));
    CHECK_FALSE(bodies.has_stances(1, "lily")); // The heaviest idle stands in.
    std::mt19937 rng(4);
    const auto seen = [](sim::EntityId) { return true; };
    const auto unseen = [](sim::EntityId) { return false; };
    // Two NPCs: each starts its stance at a cycle of its own.
    std::vector<game::NpcBodies::Idle> idle{{1, &d, false, 0}, {2, &d, false, 0}};
    bodies.update(0.0f, idle, seen, rng);
    REQUIRE(bodies.shown(1));
    REQUIRE(bodies.shown(2));
    CHECK(bodies.shown(1)->label == "Stance_Neutral_Idle_1");
    CHECK(bodies.shown(1)->start_cycle != bodies.shown(2)->start_cycle);
    CHECK_FALSE(bodies.shown(3));
    // Taken by something else: no longer shown; the signature tells.
    const auto before = bodies.signature();
    idle.pop_back();
    bodies.update(0.1f, idle, seen, rng);
    CHECK_FALSE(bodies.shown(2));
    CHECK(bodies.signature() != before);
    bodies.keep(2); // Talked to: shown by its conversation.
    CHECK(bodies.shown(2));

    // The look-around roll: a calm NPC 10 in 100, one that has met five
    // enemies 30 in 100; none unseen; one roll every 5 seconds.
    int calm = 0, wary = 0, hidden = 0, rolls = 0;
    std::vector<game::NpcBodies::Idle> lookers{{5, &d, true, 0}, {6, &d, true, 5}, {7, &d, false, 0}};
    std::vector<game::NpcBodies::Idle> out_of_view{{8, &d, true, 0}};
    for (int i = 0; i < 100000; ++i) {
        const float now = 1.0f + static_cast<float>(i) * 0.5f;
        for (const sim::EntityId id : bodies.update(now, lookers, seen, rng)) {
            calm += id == 5;
            wary += id == 6;
            CHECK(id != 7);
        }
        rolls += i % 10 == 0;
    }
    for (int i = 0; i < 1000; ++i) {
        hidden += static_cast<int>(bodies.update(60000.0f + static_cast<float>(i) * 5.0f, out_of_view, unseen, rng).size());
    }
    CHECK(calm > rolls * 8 / 100);
    CHECK(calm < rolls * 12 / 100);
    CHECK(wary > rolls * 27 / 100);
    CHECK(wary < rolls * 33 / 100);
    CHECK(hidden == 0);
}

TEST_CASE("NPC bodies integration: the diner's Killer idles in his stances, Doris walks her places") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    game::Session session(fs, {"Gangrel", false, [](std::string_view) {}, {}});
    session.start("sm_diner_1");
    sim::World& world = session.world();
    game::NpcActions actions(fs);
    game::NpcBodies bodies(
        [&](sim::EntityId id, std::string_view label) -> std::optional<game::StanceSequence> {
            const auto s = actions.sequence(world, id, label);
            return s ? std::optional(game::StanceSequence{s->label, s->duration, s->looping}) : std::nullopt;
        },
        [&](sim::EntityId id) -> std::optional<game::StanceSequence> {
            const auto s = actions.heaviest(world, id, "ACT_IDLE");
            return s ? std::optional(game::StanceSequence{s->label, s->duration, s->looping}) : std::nullopt;
        });
    const sim::EntityId killer = world.find_by_name("Killer").front();
    const sim::EntityId doris = world.find_by_name("Doris").front();
    CHECK(game::disposition_idle_class(world.entity(killer)->classname()));
    CHECK(world.entity(killer)->number("use_interesting") == 0);
    CHECK(world.entity(doris)->number("use_interesting") == 1); // Interesting places: not built.
    CHECK(bodies.has_stances(killer, "neutral"));
    const auto table = game::resolve_dispositions(session.dispositions());
    const game::DispositionParams& d = table[game::find_disposition(table, "Neutral", 1)];
    std::mt19937 rng(1);
    const std::vector<game::NpcBodies::Idle> idle{{killer, &d, false, 0}};
    int changes = 0;
    std::uint32_t number = 0;
    for (int i = 0; i <= 600; ++i) {
        bodies.update(static_cast<float>(i) * 0.1f, idle, {}, rng);
        const auto shown = bodies.shown(killer);
        REQUIRE(shown);
        CHECK(formats::iequals(shown->label.substr(0, 15), "Stance_Neutral_"));
        changes += i > 0 && shown->number != number;
        number = shown->number;
    }
    // A minute: about eight changes of stance (one every 7.4 s).
    CHECK(changes >= 4);
    CHECK(changes <= 13);
}
