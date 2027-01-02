#include "openbl/formats/vdata.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/player_view.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <random>
#include <string>

using namespace openbl;

namespace {

const formats::DisciplineTarget* power(const std::vector<formats::DisciplineTarget>& all, std::string_view name) {
    for (const formats::DisciplineTarget& t : all) {
        if (t.name == name) {
            return &t;
        }
    }
    return nullptr;
}

// A point `distance` from `at`, on its level, with nothing of the world's
// between: where a bolt can fly.
formats::Vec3 clear_spot(const sim::World& w, const formats::Vec3& at, float distance) {
    for (int k = 0; k < 16; ++k) {
        const float a = static_cast<float>(k) * 3.14159265f / 8.0f;
        const formats::Vec3 to{at[0] + std::cos(a) * distance, at[1] + std::sin(a) * distance, at[2]};
        const sim::Trace tr = w.trace({at[0], at[1], at[2] + 56.0f}, {to[0], to[1], to[2] + 56.0f}, {-16, -16, -16},
                                      {16, 16, 16}, sim::contents::Solid | sim::contents::Window | sim::contents::Moveable);
        if (tr.fraction >= 1.0f && !tr.start_solid) {
            return to;
        }
    }
    FAIL("no clear spot");
    return at;
}

} // namespace

TEST_CASE("Discipline targets: the five files' thirty powers") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const std::vector<formats::DisciplineTarget> all = sim::Rules::load(fs).discipline_targets;
    REQUIRE(all.size() == 30);
    int animalism = 0, dementation = 0, dominate = 0, presence = 0, thaumaturgy = 0;
    for (const formats::DisciplineTarget& t : all) {
        animalism += t.discipline == "Animalism";
        dementation += t.discipline == "Dementation";
        dominate += t.discipline == "Dominate";
        presence += t.discipline == "Presence";
        thaumaturgy += t.discipline == "Thaumaturgy";
    }
    CHECK(animalism == 7); // Five powers and the communion's two returns.
    CHECK(dementation == 5);
    CHECK(dominate == 5);
    CHECK(presence == 5);
    CHECK(thaumaturgy == 8); // Five, the blood shot's return and the boil's two blasts.

    // Trance (Dominate 1): aimed at one within 600, a blood point, four
    // seconds before the next, ended by damage or a bump; its tables pick a
    // hit by the target's kind, with no chance to resist.
    const formats::DisciplineTarget* trance = power(all, "Trance");
    REQUIRE(trance);
    CHECK(trance->internal_name == "Dominate_Trance");
    CHECK(trance->level == 1);
    CHECK(trance->highlight_particle == "D_Target_Aura_Emitter");
    CHECK(trance->blood_cost == 1);
    CHECK_FALSE(trance->overt);
    CHECK(trance->supernatural_level == 0);
    CHECK(trance->recovery_time == doctest::Approx(4.0f));
    CHECK(trance->remove_on_damage);
    CHECK(trance->remove_on_bump);
    CHECK(trance->range == doctest::Approx(600.0f));
    CHECK(trance->source == "Self");
    CHECK(trance->affects == "Target");
    CHECK(formats::vdata_field(trance->filters, "Critter") == "1");
    CHECK(formats::vdata_field(trance->filters, "No_Self") == "1");
    REQUIRE(trance->tables.size() >= 10);
    CHECK(formats::vdata_field(trance->tables[0].filters, "Invulnerable") == "1");
    CHECK(trance->tables[0].default_hit == "Hit_Invulnerable");
    CHECK(trance->tables[0].chances.empty());
    bool strata_one = false;
    for (const formats::DisciplineTarget::Table& table : trance->tables) {
        if (formats::vdata_field(table.filters, "DisciplineStrata") == "1") {
            strata_one = table.default_hit == "Hit_Strata_1";
        }
    }
    CHECK(strata_one);
    CHECK(trance->source_instant.particles.size() == 2);
    CHECK(trance->source_instant.particles[0].name == "D_Dominate_Cast_Emitter1");
    CHECK(trance->source_instant.particles[0].attach_type == "BoneSinglePoint");
    CHECK(trance->source_instant.particles[0].attach_name == "Bip01 Head");
    CHECK_FALSE(trance->source_instant.particles[0].first_person);
    CHECK(trance->source_instant.particles[1].first_person);
    CHECK(trance->source_instant.particles[1].attach_type == "ScreenCenter");
    REQUIRE(trance->source_hit.sounds.size() == 1);
    CHECK(trance->source_hit.sounds[0] == "Disciplines/Dominate/Dominate_Mesmerize.wav");
    // Its hit on a human: the trance schedule for 10 to 14 seconds with its
    // particle on the head, disoriented when it ends or is broken.
    const formats::DisciplineBlock* human = trance->hit("Hit_Human");
    REQUIRE(human);
    CHECK(human->field("Dmg_Health") == "0%");
    CHECK(human->field("AI_Schedule") == "SCHED_TROIKA_D_TRANCE");
    CHECK(human->field("Duration") == "10-14");
    const formats::DisciplineBlock* effect = human->block("Effect_Tgt_Hit");
    REQUIRE(effect);
    REQUIRE(effect->particles.size() == 1);
    CHECK(effect->particles[0].name == "D_Dominate_Trance_Emitter");
    REQUIRE(human->block("OnEnd"));
    CHECK(human->block("OnEnd")->field("AI_Schedule") == "SCHED_TROIKA_DISORIENTED");
    REQUIRE(human->block("OnInterrupt"));
    REQUIRE(human->block("OnInterrupt")->block("Effect_Tgt_Hit"));
    CHECK(human->block("OnInterrupt")->block("Effect_Tgt_Hit")->particles[0].name == "D_Dominate_Trance_Broke_Emitter");
    CHECK(human->block("OnInterrupt")->block("Effect_Tgt_Hit")->particles[0].detach);
    // The strata inherit the human hit, shorter: the schedule, particles
    // and ends come along.
    const formats::DisciplineBlock* strata = trance->hit("Hit_Strata_1");
    REQUIRE(strata);
    CHECK(strata->field("Duration") == "7-10");
    CHECK(strata->field("AI_Schedule") == "SCHED_TROIKA_D_TRANCE");
    REQUIRE(strata->block("Effect_Tgt_Hit"));
    CHECK(strata->block("Effect_Tgt_Hit")->particles[0].name == "D_Dominate_Trance_Emitter");
    CHECK(strata->block("OnEnd"));
    // The bosses' no-effect hit inherits the supernaturals': three seconds
    // of the resist particles.
    const formats::DisciplineBlock* boss = trance->hit("Hit_Boss_NoEffect");
    REQUIRE(boss);
    CHECK(boss->field("Duration") == "3");
    REQUIRE(boss->block("Effect_Tgt_Hit"));
    CHECK(boss->block("Effect_Tgt_Hit")->particles.size() == 2);

    // Hysteria's supernaturals: a 40% chance of the hit, else the default.
    const formats::DisciplineTarget* hysteria = power(all, "Hysteria");
    REQUIRE(hysteria);
    bool chance = false;
    for (const formats::DisciplineTarget::Table& table : hysteria->tables) {
        if (formats::vdata_field(table.filters, "Supernatural") == "1" &&
            formats::vdata_field(table.filters, "No_Boss") == "1") {
            REQUIRE(table.chances.size() == 1);
            CHECK(table.chances[0].first == 40);
            CHECK(table.chances[0].second == "Hit_Supernatural");
            CHECK_FALSE(table.default_hit.empty());
            chance = true;
        }
    }
    CHECK(chance);

    // Blood Strike: a projectile, damage in percent, the blood's return cast
    // back from the target as the hit ends; the sixth stratum inherits the
    // fifth with less damage.
    const formats::DisciplineTarget* strike = power(all, "Blood Strike");
    REQUIRE(strike);
    CHECK(strike->overt);
    CHECK(strike->supernatural_level == 2);
    CHECK(strike->range == doctest::Approx(700.0f));
    REQUIRE(strike->projectile);
    CHECK(strike->projectile->field("Speed") == "650");
    CHECK(strike->projectile->field("Model") == "models\\weapons\\projectile\\Bolt.mdl");
    CHECK(strike->projectile->field("Particle") == "D_Thaumaturgy_Bloodshot_Emitter");
    REQUIRE(strike->projectile->sounds.size() == 1);
    const formats::DisciplineBlock* struck = strike->hit("Hit_Human");
    REQUIRE(struck);
    CHECK(struck->field("Dmg_Health") == "35%");
    CHECK(struck->field("AI_Schedule") == "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK");
    REQUIRE(struck->block("OnEnd"));
    CHECK(struck->block("OnEnd")->field("Gesture_Anim") == "ACT_FLINCH_CHEST");
    REQUIRE(struck->block("OnEnd")->block("Trigger_Casting"));
    CHECK(struck->block("OnEnd")->block("Trigger_Casting")->field("DisciplineFX") == "Thaumaturgy_BloodShot_Return");
    const formats::DisciplineBlock* sixth = strike->hit("Hit_Strata_6");
    REQUIRE(sixth);
    CHECK(sixth->field("Dmg_Health") == "2%");
    CHECK(sixth->field("Duration") == strike->hit("Hit_Strata_5")->field("Duration"));

    // Presence spreads from the caster, farther each level.
    const formats::DisciplineTarget* awe = power(all, "Presence-1");
    REQUIRE(awe);
    CHECK(awe->affects == "Radius");
    CHECK(awe->range == doctest::Approx(150.0f));
    CHECK(power(all, "Presence-5")->range == doctest::Approx(700.0f));
}

TEST_CASE("Discipline targets: the filters and the hit picked by kind, stratum and chance") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const std::vector<formats::DisciplineTarget> all = sim::Rules::load(fs).discipline_targets;
    const formats::DisciplineTarget* trance = power(all, "Trance");
    const formats::DisciplineTarget* hysteria = power(all, "Hysteria");
    REQUIRE(trance);
    REQUIRE(hysteria);
    sim::TargetKind human;
    human.critter = true;
    sim::TargetKind vampire = human;
    vampire.supernatural = true;
    vampire.strata = 1;
    sim::TargetKind boss = vampire;
    boss.boss = true;
    boss.strata = 5;
    sim::TargetKind nobody;
    // Trance: a human gets the human hit, a stratum-1 vampire its shorter
    // one, a boss nothing; no one who is not a character, nor the caster.
    CHECK(sim::pick_hit(*trance, human, 50) == "Hit_Human");
    CHECK(sim::pick_hit(*trance, vampire, 50) == "Hit_Strata_1");
    CHECK(sim::pick_hit(*trance, boss, 50) == "Hit_Strata_5");
    CHECK(sim::pick_hit(*trance, nobody, 50).empty());
    CHECK(sim::pick_hit(*trance, human, 50, true).empty());
    // Hysteria's chance table (supernaturals that are no boss: 40% the hit,
    // else none) comes after the strata tables, which take every stratum
    // the shipped templates use (0 to 7): a vampire of a stratum beyond
    // them reaches it.
    sim::TargetKind odd = vampire;
    odd.strata = 9;
    for (int roll = 0; roll <= 100; roll += 10) {
        const std::string table = sim::pick_hit(*hysteria, odd, roll);
        CHECK(table == (roll < 40 ? "Hit_Supernatural" : "Hit_Supernatural_NoEffect"));
    }
    CHECK(sim::pick_hit(*hysteria, vampire, 10) == "Hit_Strata_1");
    // The filters one by one.
    CHECK(sim::affects({{"Human", "1"}}, human, false, false, true));
    CHECK_FALSE(sim::affects({{"Human", "1"}}, vampire, false, false, true));
    CHECK_FALSE(sim::affects({{"Human", "1"}}, boss, false, false, true));
    CHECK(sim::affects({{"Supernatural", "1"}, {"No_Boss", "1"}}, vampire, false, false, true));
    CHECK_FALSE(sim::affects({{"Supernatural", "1"}, {"No_Boss", "1"}}, boss, false, false, true));
    CHECK(sim::affects({{"Boss", "1"}}, boss, false, false, true));
    CHECK_FALSE(sim::affects({{"No_Self", "1"}}, human, true, false, true));
    CHECK_FALSE(sim::affects({{"No_Friends", "1"}}, human, false, true, true));
    CHECK_FALSE(sim::affects({{"Primary_Target", "1"}}, human, false, false, false));
    CHECK_FALSE(sim::affects({{"Invulnerable", "1"}}, human, false, false, true));
    CHECK(sim::affects({{"No_Invulnerable", "1"}}, human, false, false, true));
    CHECK_FALSE(sim::affects({{"Player", "1"}}, human, false, false, true));
    CHECK(sim::affects({{"DisciplineStrata", "1"}}, vampire, false, false, true));
    CHECK_FALSE(sim::affects({{"DisciplineStrata", "2"}}, vampire, false, false, true));
    vampire.template_name = "VampireCritical";
    CHECK(sim::affects({{"CharTemplate", "VampireCritical"}}, vampire, false, false, true));
    CHECK_FALSE(sim::affects({{"CharTemplate", "Bach"}}, vampire, false, false, true));
    // Ranges and percents.
    std::mt19937 rng{7};
    CHECK(sim::roll_range("35%", rng) == doctest::Approx(35.0f));
    CHECK(sim::roll_range("3", rng) == doctest::Approx(3.0f));
    CHECK(sim::roll_range("-1", rng) == doctest::Approx(-1.0f));
    for (int i = 0; i < 20; ++i) {
        const float d = sim::roll_range("10-14", rng);
        CHECK(d >= 10.0f);
        CHECK(d <= 14.0f);
        const float p = sim::roll_range("19-35%", rng);
        CHECK(p >= 19.0f);
        CHECK(p <= 35.0f);
    }
}

TEST_CASE("Discipline targets integration: Trance and Blood Strike on a pedestrian") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    me.set("BloodPool", 5);
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    const std::vector<formats::DisciplineTarget>& all = w.rules()->discipline_targets;
    const formats::DisciplineTarget* trance = power(all, "Trance");
    const formats::DisciplineTarget* strike = power(all, "Blood Strike");
    REQUIRE(trance);
    REQUIRE(strike);
    // The aim: along the view, within the power's range.
    CHECK(sim::find_discipline_target(w, player, 0.0f, 0.0f, 600.0f) == victim);
    CHECK(sim::find_discipline_target(w, player, 0.0f, 0.0f, 50.0f) == sim::kNoEntity);
    CHECK(sim::find_discipline_target(w, player, 0.0f, 180.0f, 600.0f) == sim::kNoEntity);
    std::mt19937 rng{3};
    sim::DisciplineHits& hits = w.discipline_hits();
    // Trance: a blood point, the human hit for 10 to 14 seconds in the
    // trance schedule, then disoriented; another within four seconds waits.
    REQUIRE(hits.use(w, player, *trance, victim, rng) == sim::UseOutcome::Used);
    CHECK(me.current("BloodPool") == 4);
    REQUIRE(hits.hits().size() == 1);
    const sim::DisciplineHit* h = hits.on(victim);
    REQUIRE(h);
    CHECK(h->power == "Dominate_Trance");
    CHECK(h->table == "Hit_Human");
    CHECK(h->schedule == "SCHED_TROIKA_D_TRANCE");
    CHECK(h->end_schedule == "SCHED_TROIKA_DISORIENTED");
    CHECK(h->until >= w.time() + 10.0);
    CHECK(h->until <= w.time() + 14.0);
    CHECK(h->remove_on_damage);
    const auto begun = hits.take_begun();
    REQUIRE(begun.size() == 1);
    CHECK(begun[0].target == victim);
    CHECK(hits.use(w, player, *trance, victim, rng) == sim::UseOutcome::Recovering);
    CHECK(hits.ready_at("Dominate_Trance") == doctest::Approx(w.time() + 4.0));
    // The blood ring dims Trance while it recovers, not BrainWipe; and a
    // renewable discipline that is on.
    me.set("Dominate", 2);
    CHECK(sim::discipline_unready(w, me, {"Dominate", 1, "Trance"}));
    CHECK_FALSE(sim::discipline_unready(w, me, {"Dominate", 2, "BrainWipe"}));
    me.set("Celerity", 1);
    CHECK_FALSE(sim::discipline_unready(w, me, {"Celerity", 1, "Celerity"}, true));
    me.set("Active_Celerity", 1);
    CHECK(sim::discipline_unready(w, me, {"Celerity", 1, "Celerity"}, true));
    CHECK_FALSE(sim::discipline_unready(w, me, {"Celerity", 1, "Celerity"})); // The cvar off, its default.
    me.set("Active_Celerity", 0);
    w.advance(15.0);
    CHECK_FALSE(sim::discipline_unready(w, me, {"Dominate", 1, "Trance"}));
    CHECK(hits.hits().empty());
    const auto ended = hits.take_ended();
    REQUIRE(ended.size() == 1);
    CHECK_FALSE(ended[0].interrupted);
    // Trance again, broken by a blow.
    REQUIRE(hits.use(w, player, *trance, victim, rng) == sim::UseOutcome::Used);
    w.hurt_npc(victim, 1.0f, 0, player.id());
    CHECK(hits.hits().empty());
    REQUIRE(hits.take_ended().size() == 1);
    CHECK(hits.take_ended().empty());
    // Blood Strike: its bolt flies at 650 units a second and lands 35% of
    // the pedestrian's health, a supernatural act; two seconds on, the hit
    // ends and the blood shot's return flies back, two blood points to the
    // player when it arrives.
    const sim::Character& them = *w.character(victim);
    const int before = sim::hit_points(them);
    REQUIRE(hits.use(w, player, *strike, victim, rng) == sim::UseOutcome::Used);
    CHECK(me.current("BloodPool") == 2);
    CHECK(before == sim::hit_points(them)); // In flight.
    REQUIRE(hits.flights().size() == 1);
    CHECK(hits.flights()[0].name == "Blood Strike");
    CHECK(hits.flights()[0].particle == "D_Thaumaturgy_Bloodshot_Emitter");
    CHECK(hits.flights()[0].arrives > w.time());
    CHECK(hits.flights()[0].arrives < w.time() + 0.5);
    CHECK(hits.take_flights().size() == 1);
    w.advance(0.5);
    CHECK(hits.flights().empty());
    const int expected = static_cast<int>(std::round(them.current("Max_Health") * 0.35f));
    CHECK(before - sim::hit_points(them) == expected);
    CHECK(w.acts().supernatural >= 2);
    CHECK(w.acts().last_supernatural == "Blood Strike");
    REQUIRE(hits.hits().size() == 1);
    CHECK(hits.hits()[0].table == "Hit_Human");
    w.advance(2.5);
    REQUIRE(hits.flights().size() == 1);
    CHECK(hits.flights()[0].power == "Thaumaturgy_BloodShot_Return");
    CHECK(hits.flights()[0].target == player.id());
    w.advance(1.0);
    CHECK(hits.flights().empty());
    CHECK(me.current("BloodPool") == 4);
    // A hit on one who dies ends with them.
    me.set("BloodPool", 5);
    w.advance(5.0);
    REQUIRE(hits.use(w, player, *trance, victim, rng) == sim::UseOutcome::Used);
    hits.take_begun();
    hits.take_ended();
    w.hurt_npc(victim, 1.0e6f, 0, sim::kNoEntity);
    w.advance(0.1);
    CHECK(hits.hits().empty());
    CHECK(hits.take_ended().size() == 1);
    // No one aimed at, no blood.
    CHECK(hits.use(w, player, *trance, sim::kNoEntity, rng) == sim::UseOutcome::NoTarget);
    me.set("BloodPool", 0);
    w.advance(5.0);
    CHECK(hits.use(w, player, *trance, victim, rng) == sim::UseOutcome::NoBlood);
}

TEST_CASE("Discipline targets integration: the bats' return drains the one they fed on; a BloodCost effect") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    const formats::DisciplineTarget* communion = power(w.rules()->discipline_targets, "Bloodsuckers' Communion");
    REQUIRE(communion);
    sim::Character& them = *w.character(victim);
    them.set("BloodPool", 5);
    me.set("BloodPool", 8);
    std::mt19937 rng{3};
    sim::DisciplineHits& hits = w.discipline_hits();
    // Three blood; five seconds on the victim, then the bats fly back
    // (Animalism_Bloodsuckers_Return, or its stratum-1 twin) and land on
    // the player: Blood_Suck moves the victim's blood to the player (all of
    // it, or 40% with half its health off by Dmg_Health_Src).
    REQUIRE(hits.use(w, player, *communion, victim, rng) == sim::UseOutcome::Used);
    CHECK(me.current("BloodPool") == 5);
    const int health = sim::hit_points(them);
    for (int k = 0; k < 120 && !hits.hits().empty(); ++k) {
        w.advance(0.1);
    }
    REQUIRE(hits.flights().size() == 1);
    const std::string back = hits.flights()[0].power;
    CHECK(hits.flights()[0].target == player.id());
    for (int k = 0; k < 100 && !hits.flights().empty(); ++k) {
        w.advance(0.1);
    }
    REQUIRE(hits.flights().empty());
    if (back == "Animalism_Bloodsuckers_Return") {
        // Drained dry: dead, as the original's Die with no attacker.
        CHECK(me.current("BloodPool") == 10);
        CHECK(them.current("BloodPool") == 0);
        CHECK(sim::dead(them));
    } else {
        REQUIRE(back == "Animalism_Bloodsuckers_Return_Strata_1");
        CHECK(me.current("BloodPool") == 7);
        CHECK(them.current("BloodPool") == 3);
        CHECK(health - sim::hit_points(them) == static_cast<int>(std::round(them.current("Max_Health") * 0.5f)));
    }
    // "BloodCost N" on a power's discipline adds to its cost (0x101e0650):
    // the test history's Thaumaturgy 2 makes Blood Strike's one blood three.
    const formats::DisciplineTarget* strike = power(w.rules()->discipline_targets, "Blood Strike");
    REQUIRE(strike);
    const auto folk2 = w.find("pedestrian_female");
    const sim::EntityId other = folk2.empty() ? folk.back() : folk2.front();
    w.entity(other)->place(w, {at[0] + 100.0f, at[1] + 40.0f, at[2]}, 180.0f);
    me.add_effect("History (TEST Discipline Mods)");
    me.set("BloodPool", 5);
    REQUIRE(hits.use(w, player, *strike, other, rng) == sim::UseOutcome::Used);
    CHECK(me.current("BloodPool") == 2);
    me.remove_effect("History (TEST Discipline Mods)");
}

TEST_CASE("Discipline targets integration: Blood Boil's victim throbs, then bursts on those about it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    // Three pedestrians standing in the map, alive (the map's spawners hide
    // and show some as it runs: those shown after it has run a moment).
    w.advance(0.5);
    std::vector<sim::EntityId> folk;
    for (const sim::EntityId id : w.find_by_class("npc_VPedestrian")) {
        const sim::Entity* e = w.entity(id);
        const sim::Character* c = w.character(id);
        if (e && !e->hidden() && !e->removed() && c && !sim::dead(*c)) {
            folk.push_back(id);
        }
    }
    REQUIRE(folk.size() >= 3);
    const sim::EntityId victim = folk[0], near = folk[1], far = folk[2];
    const formats::Vec3 at = player.feet();
    // The victim 600 units off; one 100 units beyond it, one 400.
    const auto place = [&](sim::EntityId id, float x) { w.entity(id)->place(w, {at[0] + x, at[1], at[2]}, 180.0f); };
    place(victim, 600.0f);
    place(near, 700.0f);
    place(far, 1000.0f);
    w.advance(0.1);
    for (const sim::EntityId id : {victim, near, far}) {
        REQUIRE_FALSE(w.entity(id)->hidden());
    }
    me.set("Thaumaturgy", 5);
    me.set("BloodPool", 15);
    const formats::DisciplineTarget* boil = power(w.rules()->discipline_targets, "Blood Boil");
    REQUIRE(boil);
    sim::DisciplineHits& hits = w.discipline_hits();
    std::mt19937 rng{9};
    REQUIRE(hits.use(w, player, *boil, victim, rng) == sim::UseOutcome::Used);
    // Its hit: no time of its own, the explode schedule, Fx_Bloodthrob on it.
    REQUIRE(hits.hits().size() == 1);
    CHECK(hits.hits()[0].schedule == "SCHED_TROIKA_D_BLOODBOIL_EXPLODE");
    CHECK(hits.hits()[0].until < 0);
    CHECK(w.character(victim)->fx("Fx_Bloodthrob") == 1);
    // The schedule's end (TASK_DIE_EXPLODE_GIB): the burst. The one 100 units
    // off takes 150% and is blown apart; the one 400 off takes 120%, killed
    // but whole; the victim is gone, the player's kill.
    hits.take_bursts();
    hits.blood_explode(w, victim, player.id());
    const auto bursts = hits.take_bursts();
    REQUIRE(bursts.size() == 1);
    CHECK(bursts[0].victim == victim);
    CHECK(bursts[0].power == "Thaumaturgy_Bloodboil_Explode_Inner");
    CHECK(w.entity(victim)->removed());
    CHECK(w.entity(near)->removed());
    REQUIRE(w.character(far));
    CHECK(sim::dead(*w.character(far)));
    CHECK_FALSE(w.entity(far)->removed());
    w.advance(0.1);
    // Its corpse broken into pieces where it stood (the DeathGib's .phy).
    int pieces = 0;
    for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
        if (const sim::Entity* e = w.entity(id); e && !e->removed() &&
                                                 (e->classname() == "prop_physics" || e->classname() == "gib")) {
            const formats::Vec3 o = e->position();
            pieces += std::hypot(o[0] - (at[0] + 600.0f), o[1] - at[1]) < 300.0f;
        }
    }
    CHECK(pieces > 0);
}

TEST_CASE("Discipline targets integration: Blood Boil's victim plays its death through, whatever cuts in") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    w.advance(0.5);
    sim::EntityId victim = sim::kNoEntity;
    for (const sim::EntityId id : w.find_by_class("npc_VPedestrian")) {
        const sim::Entity* e = w.entity(id);
        const sim::Character* c = w.character(id);
        if (victim == sim::kNoEntity && e && !e->hidden() && !e->removed() && c && !sim::dead(*c)) {
            victim = id;
        }
    }
    REQUIRE(victim != sim::kNoEntity);
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 300.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    player.character()->set("Thaumaturgy", 5);
    player.character()->set("BloodPool", 15);
    const formats::DisciplineTarget* boil = power(w.rules()->discipline_targets, "Blood Boil");
    REQUIRE(boil);
    std::mt19937 rng{3};
    REQUIRE(w.discipline_hits().use(w, player, *boil, victim, rng) == sim::UseOutcome::Used);
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    actions.set_unmoved([&](sim::EntityId id) { return victims.doomed(id); });
    const auto begun = w.discipline_hits().take_begun();
    REQUIRE(begun.size() == 1);
    victims.begin(w, actions, combat, reactions, begun[0], 0.0f);
    CHECK(victims.doomed(victim));
    REQUIRE(actions.playing(victim));
    CHECK(actions.playing(victim)->sequence == "cauldron_death");
    // A blow does not make it flinch out of it (a frenzy's claws, in the
    // Sin Bin, cut it short: it burst as the flinch ended).
    CHECK(actions.react(w, victim, at, sim::DefenderReaction::Hit, nullptr, {}, false, 0.0f, 0.5f, rng).empty());
    CHECK(actions.playing(victim)->sequence == "cauldron_death");
    // Even with it stopped, the burst waits for the death's end (187 frames
    // at 30 fps).
    actions.stop(w, victim);
    victims.update(w, actions, combat, 1.0f);
    CHECK_FALSE(w.entity(victim)->removed());
    victims.update(w, actions, combat, 6.0f);
    CHECK_FALSE(w.entity(victim)->removed());
    victims.update(w, actions, combat, 6.3f);
    CHECK(w.entity(victim)->removed()); // Burst.
}

TEST_CASE("Discipline targets integration: Berserk and Trance cut their victim off from its squad while they "
          "hold it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_warehouse_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    w.advance(0.5);
    sim::EntityId victim = sim::kNoEntity;
    for (const sim::EntityId id : w.find_by_class("npc_VHumanCombatant")) {
        const sim::Entity* e = w.entity(id);
        const sim::Character* c = w.character(id);
        if (victim == sim::kNoEntity && e && !e->hidden() && !e->removed() && c && !sim::dead(*c) &&
            !w.squads().squad_of(id).empty()) {
            victim = id;
        }
    }
    REQUIRE(victim != sim::kNoEntity);
    const std::string squad(w.squads().squad_of(victim));
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 300.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    player.character()->set("Dementation", 4);
    player.character()->set("BloodPool", 15);
    const formats::DisciplineTarget* berserk = power(w.rules()->discipline_targets, "Berserk");
    REQUIRE(berserk);
    std::mt19937 rng{3};
    REQUIRE(w.discipline_hits().use(w, player, *berserk, victim, rng) == sim::UseOutcome::Used);
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    const auto begun = w.discipline_hits().take_begun();
    REQUIRE(begun.size() == 1);
    CHECK(begun[0].frenzy); // Hit_Human's "DoFrenzy" "1".
    CHECK_FALSE(begun[0].possession);
    victims.begin(w, actions, combat, reactions, begun[0], 0.0f);
    CHECK(w.squads().squad_of(victim).empty()); // DoFrenzy's disconnect (0x102c5370).
    auto& npc = dynamic_cast<sim::Npc&>(*w.entity(victim));
    CHECK_FALSE(npc.oblivious()); // SCHED_TROIKA_D_BERSERK has no TASK_MAKE_OBLIVIOUS.
    // Broken (its OnEnd's suicide would hold it again): back in its squad.
    sim::DisciplineHit broken = begun[0];
    broken.interrupted = true;
    victims.end(w, actions, combat, broken, 1.0f);
    CHECK(w.squads().squad_of(victim) == squad);

    // Trance: oblivious for its schedule, out of the squad, until the
    // disoriented end.
    player.character()->set("Dominate", 1);
    const formats::DisciplineTarget* trance = power(w.rules()->discipline_targets, "Trance");
    REQUIRE(trance);
    REQUIRE(w.discipline_hits().use(w, player, *trance, victim, rng) == sim::UseOutcome::Used);
    const auto tranced = w.discipline_hits().take_begun();
    REQUIRE(tranced.size() == 1);
    REQUIRE(tranced[0].schedule == "SCHED_TROIKA_D_TRANCE");
    victims.begin(w, actions, combat, reactions, tranced[0], 2.0f);
    CHECK(npc.oblivious());
    CHECK(w.squads().squad_of(victim).empty());
    victims.update(w, actions, combat, 2.5f);
    CHECK(npc.oblivious());
    victims.end(w, actions, combat, tranced[0], 3.0f); // Its time up: disoriented.
    victims.update(w, actions, combat, 3.1f);
    CHECK_FALSE(npc.oblivious());
    CHECK(w.squads().squad_of(victim) == squad);
}

// SCHED_TROIKA_DO_BLOODYEYE_ACTIVITY (vampire.dll 0x105e0c58): Bloodlines
// Prelude I's Divine Light.
TEST_CASE("Discipline targets integration: the bleeding eyes hold their victim while the hit lasts") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_warehouse_1");
    sim::World& w = session.world();
    w.advance(0.5);
    sim::DisciplineHit hit;
    for (const sim::EntityId id : w.find_by_class("npc_VHumanCombatant")) {
        const sim::Entity* e = w.entity(id);
        if (e && !e->hidden() && !e->removed()) {
            hit.target = id;
            break;
        }
    }
    REQUIRE(hit.target != sim::kNoEntity);
    hit.name = "Divine Light 1";
    hit.schedule = "SCHED_TROIKA_DO_BLOODYEYE_ACTIVITY";
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    victims.begin(w, actions, combat, reactions, hit, 0.0f);
    auto& npc = dynamic_cast<sim::Npc&>(*w.entity(hit.target));
    CHECK(npc.oblivious());
    CHECK(victims.held(hit.target));
    REQUIRE(actions.playing(hit.target));
    const std::string into = actions.playing(hit.target)->sequence;
    CHECK(into.find("bleedingeyes") != std::string::npos);
    victims.end(w, actions, combat, hit, 4.0f); // Its four seconds up: the way out, then dazed.
    actions.stop(w, hit.target);
    victims.update(w, actions, combat, 4.1f);
    victims.update(w, actions, combat, 30.0f);
    victims.update(w, actions, combat, 30.1f);
    victims.update(w, actions, combat, 60.0f);
    victims.update(w, actions, combat, 60.1f);
    CHECK_FALSE(npc.oblivious());
    CHECK_FALSE(victims.held(hit.target));
}

TEST_CASE("Discipline targets integration: a projectile's particle dies on its hit or lingers, as its block says") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, clear_spot(w, at, 150.0f), 0.0f);
    w.advance(0.1);
    me.set("Thaumaturgy", 1);
    me.set("BloodPool", 10);
    const formats::DisciplineTarget* strike = power(w.rules()->discipline_targets, "Blood Strike");
    REQUIRE(strike);
    sim::DisciplineHits& hits = w.discipline_hits();
    std::mt19937 rng{5};
    REQUIRE(hits.use(w, player, *strike, victim, rng) == sim::UseOutcome::Used);
    auto flights = hits.take_flights();
    REQUIRE(flights.size() == 1);
    CHECK(flights[0].particle == "D_Thaumaturgy_Bloodshot_Emitter");
    CHECK(flights[0].particle_dies_on_hit); // "ParticleDiesOnHit" "1".
    // Its hit's two seconds over, the blood comes back, its trail lingering.
    for (int i = 0; i < 60 && flights.empty() == false; ++i) {
        w.advance(0.1);
        for (const sim::DisciplineFlight& f : hits.take_flights()) {
            if (f.power == "Thaumaturgy_BloodShot_Return") {
                CHECK(f.particle == "D_Thaumaturgy_Bloodshot_Return_Emitter");
                CHECK_FALSE(f.particle_dies_on_hit); // "ParticleDiesOnHit" "0".
                CHECK(f.target == player.id());
                flights.clear();
            }
        }
    }
    CHECK(flights.empty());
}

TEST_CASE("Discipline targets integration: Presence about the player, its hits by nearness and its numbers") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = player.feet();
    // Set `away` units before the player, then every character has looked
    // (each does every 0.2 to 0.4 s).
    const auto stand = [&](float away) {
        for (int i = 0; i < 5; ++i) {
            w.entity(victim)->place(w, {at[0] + away, at[1], at[2]}, 180.0f);
            w.advance(0.1);
        }
        w.entity(victim)->place(w, {at[0] + away, at[1], at[2]}, 180.0f);
    };
    sim::DisciplineHits& hits = w.discipline_hits();
    hits.presence_beyond = false; // The original's (OpenBL's own: test_presence.cpp).
    sim::Character& them = *w.character(victim);
    const auto under = [&]() -> const sim::DisciplineHit* {
        for (const sim::DisciplineHit& h : hits.hits()) {
            if (h.aura && h.target == victim) {
                return &h;
            }
        }
        return nullptr;
    };
    const auto dazed = [&](const char* group) {
        return std::count(them.effects().begin(), them.effects().end(), std::string(group)) == 1;
    };
    // The data: the five powers' reaches, the discipline's effect radii.
    const std::vector<formats::DisciplineTarget>& all = w.rules()->discipline_targets;
    const float reach[5] = {150, 250, 350, 500, 700};
    for (int level = 1; level <= 5; ++level) {
        const formats::DisciplineTarget* p = power(all, "Presence-" + std::to_string(level));
        REQUIRE(p);
        CHECK(p->discipline == "Presence");
        CHECK(p->level == level);
        CHECK(p->range == reach[level - 1]);
    }
    const formats::StatDef* presence = w.rules()->stat("Presence");
    REQUIRE(presence);
    CHECK(presence->tables.at("Presence_Effect_Radius") == std::vector<int>{0, 512, 640, 768, 896, 1024});
    CHECK(presence->tables.at("Presence_Combat_Benefit") == std::vector<int>{0, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1});

    // Without it, nothing.
    stand(100.0f);
    CHECK(under() == nullptr);
    CHECK(them.presence_penalty == 0);

    // Presence 1: its group raises Fx_Presence, which is what has the
    // player's Presence about them. The pedestrian 100 units off is within
    // the power's 150: under its hit (the human one: no time of its own,
    // the level's group on it), and within the effect radius, its attack
    // feats down by the level.
    me.set("Presence", 1);
    me.set("BloodPool", 10);
    REQUIRE(sim::activate_discipline(me, "Presence") == sim::Activation::Activated);
    CHECK(me.fx("Fx_Presence") == 1);
    CHECK(me.current("BloodPool") == 9);
    const int brawl = *them.trait("Close_Combat_Brawl");
    const int soak = *them.trait("Soak_vs_Bashing");
    hits.take_begun();
    stand(100.0f);
    const sim::DisciplineHit* h = under();
    REQUIRE(h);
    CHECK(h->power == "Presence_Level1");
    CHECK(h->table == "Hit_Human");
    CHECK(h->caster == player.id());
    CHECK(h->until < 0);
    CHECK(h->effect == "Discipline (Presence-Level1)");
    CHECK(h->schedule.empty());
    CHECK(dazed("Discipline (Presence-Level1)"));
    CHECK(hits.take_begun().size() == 1); // Once: not again while it lasts.
    CHECK(them.presence_penalty == 1);
    CHECK(them.presence_benefit == 0);
    CHECK(*them.trait("Close_Combat_Brawl") < brawl);
    CHECK(*them.trait("Soak_vs_Bashing") == soak); // The three attack feats only.
    CHECK(me.current("BloodPool") == 9);           // The power's own BloodCost is not paid.
    // Out of the power's reach but within the radius (512): the hit ends,
    // unbroken, its group off; the penalty stays.
    hits.take_ended();
    stand(300.0f);
    CHECK(under() == nullptr);
    CHECK_FALSE(dazed("Discipline (Presence-Level1)"));
    {
        const auto ended = hits.take_ended();
        REQUIRE(ended.size() == 1);
        CHECK(ended[0].aura);
        CHECK_FALSE(ended[0].interrupted);
    }
    CHECK(them.presence_penalty == 1);
    CHECK(*them.trait("Close_Combat_Brawl") == std::max(brawl - 1, 0));
    // Out of the radius: nothing of it.
    stand(600.0f);
    CHECK(them.presence_penalty == 0);
    CHECK(*them.trait("Close_Combat_Brawl") == brawl);
    // Near again: the hit anew.
    stand(100.0f);
    CHECK(under() != nullptr);
    // A Trance cast on it lies beside Presence's hit, neither ending the other.
    me.set("Dominate", 1);
    const formats::DisciplineTarget* trance = power(all, "Trance");
    REQUIRE(trance);
    std::mt19937 rng{3};
    REQUIRE(hits.use(w, player, *trance, victim, rng) == sim::UseOutcome::Used);
    CHECK(hits.hits().size() == 2);
    CHECK(under() != nullptr);
    // Presence over: every hit of it ends and the numbers go; the Trance stays.
    sim::end_discipline(me, "Presence");
    CHECK(me.fx("Fx_Presence") == 0);
    w.advance(0.05);
    CHECK(under() == nullptr);
    CHECK(them.presence_penalty == 0);
    REQUIRE(hits.hits().size() == 1);
    CHECK(hits.hits()[0].name == "Trance");
    w.advance(20.0);
    CHECK(hits.hits().empty());

    // A follower of the player is a friend: no hit (the power's
    // No_Friends), and a benefit by how near it stands, of the radius' ten
    // bands (51.2 units each at level 1): 3, 2, 1.
    w.entity(victim)->input(w, "SetFollowerBoss", "!player", player.id(), player.id());
    me.set("BloodPool", 10);
    REQUIRE(sim::activate_discipline(me, "Presence") == sim::Activation::Activated);
    stand(100.0f);
    CHECK(under() == nullptr);
    CHECK(them.presence_penalty == 0);
    CHECK(them.presence_benefit == 3);
    CHECK(*them.trait("Close_Combat_Brawl") == brawl + 3);
    stand(300.0f);
    CHECK(them.presence_benefit == 2);
    stand(450.0f);
    CHECK(them.presence_benefit == 1);
    stand(600.0f);
    CHECK(them.presence_benefit == 0);
    sim::end_discipline(me, "Presence");
    w.advance(0.05);
    w.entity(victim)->input(w, "SetFollowerBoss", "", player.id(), player.id());

    // Presence 3: 350 units' reach, and one in five of those who come
    // within it is mesmerized: rolled once each time, not while it lasts.
    me.set("Presence", 3);
    me.set("BloodPool", 10);
    REQUIRE(sim::activate_discipline(me, "Presence") == sim::Activation::Activated);
    CHECK(me.current("Active_Presence") == 3);
    int mesmerized = 0, plain = 0;
    for (int i = 0; i < 40; ++i) {
        me.set("BloodPool", 10);
        if (me.current("Active_Presence") < 3) {
            REQUIRE(sim::activate_discipline(me, "Presence") == sim::Activation::Activated);
        }
        stand(100.0f); // (In plain sight; farther along, the street's furniture is in the way.)
        const sim::DisciplineHit* now = under();
        REQUIRE(now);
        CHECK(now->power == "Presence_Level3");
        CHECK(them.presence_penalty == 3);
        if (now->table == "Hit_Human_Mesmerized") {
            ++mesmerized;
            CHECK(now->schedule == "SCHED_TROIKA_D_MESMERIZE");
            CHECK(now->npc_flag == "D_CALM");
            CHECK(now->effect == "Discipline (Presence-Level3)"); // Inherited from Hit_Human.
        } else {
            ++plain;
            CHECK(now->table == "Hit_Human");
        }
        stand(400.0f);
        CHECK(under() == nullptr);
        CHECK(them.presence_penalty == 3); // 768 units' radius.
    }
    MESSAGE("Presence 3 on forty who came near: " << mesmerized << " mesmerized, " << plain << " dazed");
    CHECK(mesmerized >= 3);
    CHECK(mesmerized <= 14);
    CHECK(plain >= 26);
}

TEST_CASE("Discipline targets integration: an NPC's Presence, by a script, weighs on the player and helps its squad") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto folk = w.find("pedestrian_male");
    const auto cops = w.find_by_class("npc_VCop");
    REQUIRE_FALSE(folk.empty());
    REQUIRE_FALSE(cops.empty());
    const sim::EntityId bearer = folk.front(), other = cops.front();
    const formats::Vec3 at = player.feet();
    const auto stand = [&](float away) {
        for (int i = 0; i < 6; ++i) {
            w.entity(bearer)->place(w, {at[0] + away, at[1], at[2]}, 180.0f);
            w.entity(other)->place(w, {at[0] + away, at[1] + 60.0f, at[2]}, 180.0f);
            w.advance(0.1);
        }
    };
    sim::DisciplineHits& hits = w.discipline_hits();
    const auto under = [&](sim::EntityId id) -> const sim::DisciplineHit* {
        for (const sim::DisciplineHit& h : hits.hits()) {
            if (h.aura && h.target == id) {
                return &h;
            }
        }
        return nullptr;
    };
    stand(100.0f);
    CHECK(under(player.id()) == nullptr);
    w.take_shakes();
    w.take_view_kicks();
    const int brawl = *me.trait("Close_Combat_Brawl"), ranged = *me.trait("Ranged_Combat");

    // As la_bradbury_2's Sabbat are given it. The player within 350 units
    // takes the level's hit, its group with it; their attack feats are down
    // by the level; and their view shakes and is punched, a little.
    w.fire_input(bearer, "SetScriptedDiscipline", "presence 3", sim::kNoEntity, sim::kNoEntity);
    stand(100.0f);
    CHECK(w.character(bearer)->fx("Fx_Presence") >= 1);
    const sim::DisciplineHit* h = under(player.id());
    REQUIRE(h);
    CHECK(h->power == "Presence_Level3");
    CHECK(h->table == "Hit_Player_Supernatural");
    CHECK(h->caster == bearer);
    CHECK(std::count(me.effects().begin(), me.effects().end(), std::string("Discipline (Presence-Level3)")) == 1);
    CHECK(me.presence_penalty == 3);
    CHECK(me.presence_benefit == 0);
    CHECK(*me.trait("Close_Combat_Brawl") <= std::max(brawl - 3, 0));
    CHECK(*me.trait("Ranged_Combat") <= std::max(ranged - 3, 0));
    const auto shakes = w.take_shakes();
    REQUIRE_FALSE(shakes.empty());
    const float deep = (768.0f - 100.0f) / 768.0f;
    CHECK(shakes.back().amplitude == doctest::Approx(1.25f * deep).epsilon(0.02));
    CHECK(shakes.back().frequency == doctest::Approx(0.75f * deep).epsilon(0.02));
    const auto kicks = w.take_view_kicks();
    REQUIRE_FALSE(kicks.empty());
    for (const auto& k : kicks) {
        CHECK(std::abs(k[0]) <= 0.075f);
        CHECK(std::abs(k[1]) <= 0.075f);
    }
    // The bearer has nothing of its own; the officer by them is no friend.
    CHECK(under(bearer) == nullptr);
    CHECK(w.character(bearer)->presence_penalty == 0);
    CHECK(w.character(other)->presence_penalty == 3);

    // Farther than the power reaches, within the radius: the hit off, the
    // penalty left. Beyond it, nothing.
    stand(500.0f);
    CHECK(under(player.id()) == nullptr);
    CHECK(me.presence_penalty == 3);
    stand(900.0f);
    CHECK(me.presence_penalty == 0);
    CHECK(*me.trait("Close_Combat_Brawl") == brawl);

    // The player's own beside it: each weighs on the other.
    me.set("Presence", 1);
    me.set("BloodPool", 10);
    REQUIRE(sim::activate_discipline(me, "Presence") == sim::Activation::Activated);
    stand(100.0f);
    CHECK(me.presence_penalty == 3);
    CHECK(w.character(bearer)->presence_penalty == 1);
    CHECK(w.character(other)->presence_penalty == 3); // The higher of the two.
    REQUIRE(under(other));
    CHECK(under(other)->caster == bearer);
    sim::end_discipline(me, "Presence");
    stand(100.0f);
    CHECK(w.character(bearer)->presence_penalty == 0);
    CHECK(me.presence_penalty == 3);

    // Set to 0, or its bearer dead: over.
    w.fire_input(bearer, "SetScriptedDiscipline", "presence 0", sim::kNoEntity, sim::kNoEntity);
    stand(100.0f);
    CHECK(under(player.id()) == nullptr);
    CHECK(me.presence_penalty == 0);
    CHECK(*me.trait("Close_Combat_Brawl") == brawl);
    w.fire_input(bearer, "SetScriptedDiscipline", "presence 3", sim::kNoEntity, sim::kNoEntity);
    stand(100.0f);
    CHECK(me.presence_penalty == 3);
    w.kill_npc(bearer, sim::kNoEntity);
    w.advance(0.5);
    CHECK(under(player.id()) == nullptr);
    CHECK(me.presence_penalty == 0);
}

TEST_CASE("Discipline targets integration: Blood Shield takes half of each damage until its buffer is spent") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {"Tremere", false, {}, {}});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    me.set("BloodPool", 10);
    const formats::DisciplineTarget* shield = power(w.rules()->discipline_targets, "Bloodshield");
    REQUIRE(shield);
    CHECK(shield->level == 3);
    std::mt19937 rng{5};
    sim::DisciplineHits& hits = w.discipline_hits();
    // Cast on the caster: three blood, a buffer of 80 taking 50% of each
    // damage, Fx_Bloodshield on, with no end but the buffer's.
    REQUIRE(hits.use(w, player, *shield, sim::kNoEntity, rng) == sim::UseOutcome::Used);
    CHECK(me.current("BloodPool") == 7);
    const sim::DisciplineHit* h = hits.on(player.id());
    REQUIRE(h);
    CHECK(h->buffer);
    CHECK(h->until < 0);
    CHECK(me.current("HealthBuffer") == 80);
    CHECK(me.health_buffer_block_percent == 50);
    CHECK(me.fx("Fx_Bloodshield") == 1);
    // 30 points: the buffer takes 15, the player 15.
    const int before = me.current("Health");
    CHECK(player.hurt(w, 30.0f, 0) == 15);
    CHECK(me.current("Health") - before == 15);
    CHECK(me.current("HealthBuffer") == 65);
    // 131 points: a share of 65 or more is still blocked whole (65), and
    // the buffer is gone; the shield ends with it.
    CHECK(player.hurt(w, 131.0f, 0) == 66);
    CHECK(me.current("HealthBuffer") == 0);
    w.advance(0.1);
    CHECK(hits.on(player.id()) == nullptr);
    CHECK(me.fx("Fx_Bloodshield") == 0);
    CHECK(me.health_buffer_block_percent == 0);
    // Without it, damage goes on whole.
    CHECK(player.hurt(w, 4.0f, 0) == 4);
    // The end of every discipline (F8; 0x10147a60) ends it with its buffer
    // left, beside those in force, and leaves others' powers alone.
    me.set("BloodPool", 10);
    me.set("Celerity", 2);
    REQUIRE(hits.cast_on_self(w, "Thaumaturgy_Bloodshield", player.id()));
    REQUIRE(sim::begin_discipline(me, "Celerity", 2));
    const auto npc = w.ids_of<sim::Npc>();
    REQUIRE_FALSE(npc.empty());
    const bool other = hits.cast_on(w, "Thaumaturgy_Bloodshield", npc.front(), npc.front());
    player.end_disciplines(w);
    CHECK(hits.on(player.id()) == nullptr);
    CHECK(me.current("HealthBuffer") == 0);
    CHECK(me.fx("Fx_Bloodshield") == 0);
    CHECK(me.current("Active_Celerity") == 0);
    CHECK((hits.on(npc.front()) != nullptr) == other);
}

TEST_CASE("Discipline targets integration: Purge's damage lands on its callback, the event 4020") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    player.character()->set("BloodPool", 10);
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    const formats::DisciplineTarget* purge = nullptr;
    for (const formats::DisciplineTarget& p : w.rules()->discipline_targets) {
        purge = p.internal_name == "Thaumaturgy_Purge" ? &p : purge;
    }
    REQUIRE(purge);
    std::mt19937 rng{5};
    sim::DisciplineHits& hits = w.discipline_hits();
    sim::Character* c = w.character(victim);
    REQUIRE(c);
    const int full = sim::hit_points(*c);
    // The hit itself does no damage to a human (Hit_Human has none).
    REQUIRE(hits.use(w, player, *purge, victim, rng) == sim::UseOutcome::Used);
    const sim::DisciplineHit* h = hits.on(victim);
    REQUIRE(h);
    CHECK(h->table == "Hit_Human");
    CHECK(sim::hit_points(*c) == full);
    // Its callback, as the victim's vomit_into plays the event 4020: its
    // OnCallback's Dmg_Health, 30 to 50% of Max_Health.
    const float dealt = hits.callback(w, victim, "Thaumaturgy_Purge");
    const int max = c->current("Max_Health");
    CHECK(dealt >= std::round(max * 0.3f) - 1);
    CHECK(dealt <= std::round(max * 0.5f) + 1);
    CHECK(sim::hit_points(*c) < full);
    // Another power's name, or none in force: nothing.
    CHECK(hits.callback(w, victim, "Dominate_Trance") == 0.0f);
    w.advance(60.0);
    CHECK(hits.callback(w, victim, "Thaumaturgy_Purge") == 0.0f);
}

TEST_CASE("Tutorial integration: a level 1 Dominate sets the lesson's flag through OnActivateDominateLvl1") {
    auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sp_tutorial_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    player.character()->set("BloodPool", 10);
    // pc_0 (events_player): OnActivateDominateLvl1 ors cDominate1 into
    // G.Tutorial_Discflags, the lesson's check.
    if (w.find("blueblood").empty()) {
        w.fire_input(w.find("blueblood_maker").front(), "Spawn", "", sim::kNoEntity, sim::kNoEntity);
        w.advance(0.1);
    }
    REQUIRE_FALSE(w.find("blueblood").empty());
    const sim::EntityId victim = w.find("blueblood").front();
    const formats::Vec3 at = player.feet();
    w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    const formats::DisciplineTarget* trance = power(w.rules()->discipline_targets, "Trance");
    REQUIRE(trance);
    REQUIRE(trance->level == 1);
    auto flag = [&](const char* name) {
        const auto v = session.scripts().eval(std::string("(G.Tutorial_Discflags & ") + name + ") != 0");
        return v.value_or("<none>");
    };
    CHECK(flag("cDominate1") == "0");
    std::mt19937 rng{3};
    REQUIRE(w.discipline_hits().use(w, player, *trance, victim, rng) == sim::UseOutcome::Used);
    w.advance(0.1);
    CHECK(flag("cDominate1") == "1");
    CHECK(flag("cDominate2") == "0");
    CHECK(flag("cThaumaturgy1") == "0");
}

TEST_CASE("Auspex's focus: the insight amount eases as client.dll's GetInsightAmount, and shows nothing under 0.1") {
    game::InsightFocus f;
    CHECK(f.amount() == 0.0f);
    CHECK_FALSE(f.target());
    // Level 5: 255, so toward 0.8, at 0.8 a second.
    CHECK(game::insight_intensity(5) == 255);
    CHECK(game::insight_intensity(1) == 51);
    CHECK(game::insight_intensity(9) == 255);
    f.update(7u, 255, 0.1f);
    CHECK(f.amount() == doctest::Approx(0.0f)); // 0.08: under the floor.
    CHECK(f.target() == 7u);
    f.update(7u, 255, 0.1f);
    CHECK(f.amount() == doctest::Approx(0.16f));
    f.update(7u, 255, 5.0f);
    CHECK(f.amount() == doctest::Approx(0.8f)); // Never past it.
    // Another looked at: the amount carries on.
    f.update(9u, 255, 0.1f);
    CHECK(f.amount() == doctest::Approx(0.8f));
    CHECK(f.target() == 9u);
    // No one: the target goes at once, the amount fades.
    f.update(std::nullopt, 255, 0.5f);
    CHECK_FALSE(f.target());
    CHECK(f.amount() == doctest::Approx(0.4f));
    f.update(std::nullopt, 255, 0.4f);
    CHECK(f.amount() == 0.0f); // 0.08.
    // Level 1 eases to 0.16.
    game::InsightFocus low;
    low.update(3u, game::insight_intensity(1), 2.0f);
    CHECK(low.amount() == doctest::Approx(0.16f));
}

TEST_CASE("Auspex's focus: sharp up to the one looked at and eased from one to another") {
    game::InsightFocus f;
    f.update(7u, 255, 0.5f);
    CHECK(f.sharp_to(300.0f) == doctest::Approx(300.0f)); // The first is taken at once.
    f.update(9u, 255, 0.05f);
    const float on_the_way = f.sharp_to(900.0f);
    CHECK(on_the_way > 300.0f);
    CHECK(on_the_way < 600.0f);
    CHECK(f.sharp_to(900.0f) == doctest::Approx(on_the_way)); // No time has passed.
    f.update(9u, 255, 2.0f);
    CHECK(f.sharp_to(900.0f) == doctest::Approx(900.0f).epsilon(0.01));
    // No one any more: it stays there while the softness fades.
    f.update(std::nullopt, 255, 0.5f);
    CHECK(f.amount() > 0.0f);
    CHECK(f.sharp_to() == doctest::Approx(900.0f).epsilon(0.01));
    // Gone, and another looked at later: at once again.
    f.update(std::nullopt, 255, 2.0f);
    f.update(3u, 255, 0.5f);
    CHECK(f.sharp_to(100.0f) == doctest::Approx(100.0f));
}

TEST_CASE("Discipline targets integration: a Cone reaches those in front of the caster, within its MaxRadius") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto folk = w.find("pedestrian_male");
    REQUIRE(folk.size() >= 2);
    const sim::EntityId before = folk[0], behind = folk[1];
    const auto by_internal = [&](std::string_view name) -> const formats::DisciplineTarget* {
        for (const formats::DisciplineTarget& p : w.rules()->discipline_targets) {
            if (formats::iequals(p.internal_name, name)) {
                return &p;
            }
        }
        return nullptr;
    };
    sim::DisciplineHits hits;
    std::mt19937 rng{5};
    const auto reached = [&](sim::EntityId id) {
        return hits.on(id) != nullptr || std::any_of(hits.flights().begin(), hits.flights().end(),
                                                     [&](const sim::DisciplineFlight& f) { return f.target == id; });
    };
    // Looking along x, pitched `pitch` down.
    const auto look = [&](float pitch) {
        sim::UserCommand c;
        c.yaw = 0.0f;
        c.pitch = pitch;
        player.move(w, c, 1.0f / 60.0f);
    };
    look(0.0f);
    const formats::Vec3 at = player.feet();
    const auto stand = [&](sim::EntityId id, float x, float y, float z = 0.0f) {
        w.entity(id)->place(w, {at[0] + x, at[1] + y, at[2] + z}, 180.0f);
    };
    for (const char* name : {"Thaumaturgy_Blood_Salvo", "Animalism_Pestilence"}) {
        CAPTURE(name);
        const formats::DisciplineTarget* cone = by_internal(name);
        REQUIRE(cone);
        REQUIRE(formats::iequals(cone->affects, "Cone"));
        const float radius = static_cast<float>(std::atof(std::string(formats::vdata_field(cone->aoe, "MaxRadius")).c_str()));
        REQUIRE(radius >= 500.0f);
        const auto cast = [&](sim::EntityId aimed) {
            hits = {}; // A manager of its own: none of the last cast's hits, no recovery.
            me.set("BloodPool", 10);
            REQUIRE(hits.use(w, player, *cone, aimed, rng) == sim::UseOutcome::Used);
        };
        // One in front, one behind: the first alone. (Far to the side but
        // ahead is still in it.)
        stand(before, 40.0f, 200.0f);
        stand(behind, -100.0f, 0.0f);
        cast(sim::kNoEntity);
        CHECK(reached(before));
        CHECK_FALSE(reached(behind));
        // Beyond the MaxRadius: not reached, though aimed at.
        stand(before, radius + 40.0f, 0.0f);
        cast(before);
        CHECK_FALSE(reached(before));
        // The way the eyes look counts up and down too: looking straight up,
        // one on the ground before them is not in it, and one over them is.
        look(-85.0f);
        stand(before, 60.0f, 0.0f);
        stand(behind, 60.0f, 0.0f, 150.0f);
        cast(sim::kNoEntity);
        CHECK_FALSE(reached(before));
        CHECK(reached(behind));
        look(0.0f);
    }
}

TEST_CASE("Discipline targets: nested tables, a Mapping's Count within one cast, and a Mapping's Chance of 100 "
          "when it names none") {
    // A table of two nested ones: the first by a 50% Chance filter (passing
    // at or under the roll), its Mapping taking one target a cast; the
    // second for the rest of the roll.
    formats::DisciplineTarget power;
    formats::DisciplineTarget::Table outer;
    formats::DisciplineTarget::Table first;
    first.filters = {{"Chance", "50%"}};
    first.chances = {{100, "Dead"}};
    first.counts = {1};
    first.default_hit = "Alive";
    formats::DisciplineTarget::Table second;
    second.chances = {{100, "Dead2"}};
    second.counts = {0};
    outer.nested = {first, second};
    power.tables = {outer};
    sim::TargetKind human;
    human.critter = true;
    sim::HitPicks picks; // No dice: the nested tables roll the roll again.
    picks.stamp = 1;
    CHECK(sim::pick_hit(power, human, 30, false, false, true, &picks) == "Dead");
    CHECK(sim::pick_hit(power, human, 30, false, false, true, &picks) == "Alive"); // Its Count spent.
    CHECK(sim::pick_hit(power, human, 50, false, false, true, &picks) == "Alive");
    CHECK(sim::pick_hit(power, human, 80, false, false, true, &picks) == "Dead2");
    picks.stamp = 2; // The next cast.
    CHECK(sim::pick_hit(power, human, 30, false, false, true, &picks) == "Dead");
    // Without picks no Count is kept.
    CHECK(sim::pick_hit(power, human, 30) == "Dead");
    CHECK(sim::pick_hit(power, human, 30) == "Dead");

    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const std::vector<formats::DisciplineTarget> all = sim::Rules::load(fs).discipline_targets;
    const auto by_internal = [&](std::string_view name) -> const formats::DisciplineTarget* {
        for (const formats::DisciplineTarget& t : all) {
            if (t.internal_name == name) {
                return &t;
            }
        }
        return nullptr;
    };
    // The Ravens' Mapping for supernaturals has its Chance commented out:
    // 100, so they take the hit (OpenBL read 0 until 2026-12-22 and gave
    // them Hit_Supernatural_NoEffect).
    const formats::DisciplineTarget* ravens = by_internal("Animalism_Nightwisp_Ravens");
    REQUIRE(ravens);
    sim::TargetKind vampire = human;
    vampire.supernatural = true;
    vampire.strata = 9;
    CHECK(sim::pick_hit(*ravens, vampire, 99) == "Hit_Supernatural");
    // Pestilence: each stratum's table holds five nested ones by chance;
    // a stratum-0 human dies (Hit_Human_Dead) or is laid low
    // (Hit_Human_Incapacitated). Until 2026-12-22 OpenBL read no nested
    // table and gave humans no hit at all.
    const formats::DisciplineTarget* pestilence = by_internal("Animalism_Pestilence");
    REQUIRE(pestilence);
    std::mt19937 rng{11};
    sim::HitPicks cast;
    cast.stamp = 1;
    cast.rng = &rng;
    int dead = 0, low = 0;
    for (int i = 0; i < 12; ++i) {
        const std::string hit = sim::pick_hit(*pestilence, human, 50, false, false, true, &cast);
        dead += hit == "Hit_Human_Dead";
        low += hit == "Hit_Human_Incapacitated";
    }
    CHECK(dead + low == 12);
    CHECK(dead >= 1);
    CHECK(low >= 1); // Twelve in one cast: the Counts (1 to 4, or 99999 one time in twenty) leave some alive.
}

TEST_CASE("Discipline targets integration: a projectile stopped by the world lands nothing; the blood shot's return "
          "breaks when its target casts again") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    sim::Character& me = *player.character();
    const auto folk = w.find("pedestrian_male");
    REQUIRE(folk.size() >= 2);
    const sim::EntityId victim = folk.front(), other = folk[1];
    const formats::Vec3 at = player.feet();
    const formats::DisciplineTarget* strike = power(w.rules()->discipline_targets, "Blood Strike");
    const formats::DisciplineTarget* trance = power(w.rules()->discipline_targets, "Trance");
    REQUIRE(strike);
    REQUIRE(trance);
    sim::DisciplineHits& hits = w.discipline_hits();
    std::mt19937 rng{5};
    me.set("BloodPool", 10);

    // The return flies back; a Trance cast meanwhile breaks it: no blood
    // comes back, and it is reported broken where it was.
    const formats::Vec3 far_off = clear_spot(w, at, 300.0f);
    w.entity(victim)->place(w, far_off, 0.0f);
    w.entity(other)->place(w, clear_spot(w, at, 100.0f), 0.0f);
    w.advance(0.1);
    REQUIRE(hits.use(w, player, *strike, victim, rng) == sim::UseOutcome::Used);
    for (int k = 0; k < 40 && (hits.flights().empty() || hits.flights()[0].power != "Thaumaturgy_BloodShot_Return");
         ++k) {
        w.advance(0.1);
    }
    REQUIRE(hits.flights().size() == 1);
    REQUIRE(hits.flights()[0].power == "Thaumaturgy_BloodShot_Return");
    CHECK(hits.flights()[0].sync == hits.cast_count(player.id()));
    hits.take_broken();
    const int blood = me.current("BloodPool");
    REQUIRE(hits.use(w, player, *trance, other, rng) == sim::UseOutcome::Used);
    w.advance(0.05);
    CHECK(hits.flights().empty());
    const auto broken = hits.take_broken();
    REQUIRE(broken.size() == 1);
    CHECK(broken[0].broken == sim::DisciplineFlight::Broken::Interrupted);
    w.advance(2.0);
    CHECK(me.current("BloodPool") == blood - 1); // Trance's one; the return's two never came.

    // A bolt whose target drops under the street as it flies follows it
    // into the ground and lands nothing.
    w.advance(5.0);
    me.set("BloodPool", 10);
    hits.take_broken();
    w.entity(other)->place(w, far_off, 0.0f);
    w.advance(0.1);
    const int health = sim::hit_points(*w.character(other));
    REQUIRE(hits.use(w, player, *strike, other, rng) == sim::UseOutcome::Used);
    REQUIRE(hits.flights().size() == 1);
    w.entity(other)->place(w, {far_off[0], far_off[1], far_off[2] - 400.0f}, 0.0f);
    for (int k = 0; k < 20 && !hits.flights().empty(); ++k) {
        w.advance(0.05);
    }
    const auto stopped = hits.take_broken();
    REQUIRE(stopped.size() == 1);
    CHECK(stopped[0].broken == sim::DisciplineFlight::Broken::Blocked);
    CHECK(stopped[0].at[2] < at[2] + 64.0f);
    CHECK(sim::hit_points(*w.character(other)) == health);
}

// Knockback (0x10344f80) and Flinch (0x101dec21) of a hit; the two schedules
// that are a knockback (TASK_SET_KNOCKBACK_ACTIVITY ACT_KNOCKBACK_SMALLLOW).
TEST_CASE("Discipline targets integration: a hit's Flinch jerks its victim, its Knockback knocks it back a step") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_warehouse_1");
    sim::World& w = session.world();
    w.advance(0.5);
    sim::Player& player = *w.player();
    sim::DisciplineHit hit;
    for (const sim::EntityId id : w.find_by_class("npc_VHumanCombatant")) {
        const sim::Entity* e = w.entity(id);
        if (e && !e->hidden() && !e->removed()) {
            hit.target = id;
            break;
        }
    }
    REQUIRE(hit.target != sim::kNoEntity);
    hit.caster = player.id();
    hit.name = "Mass Hysteria";
    hit.schedule = "SCHED_TROIKA_D_MESMERIZE";
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    const auto activity = [&] {
        const auto* p = actions.playing(hit.target);
        return p ? (p->activity.empty() ? p->sequence : p->activity) : std::string();
    };
    // Neither: its schedule alone.
    {
        game::DisciplineVictims victims;
        CHECK_FALSE(victims.begin(w, actions, combat, reactions, hit, 0.0f));
        CHECK(w.flinches(hit.target).empty());
        CHECK(activity().find("KNOCKBACK") == std::string::npos);
        CHECK(activity().find("knockback") == std::string::npos);
    }
    // A jerk; still no step back.
    hit.flinch = true;
    {
        game::DisciplineVictims victims;
        CHECK_FALSE(victims.begin(w, actions, combat, reactions, hit, 1.0f));
        CHECK(w.flinches(hit.target).size() == 1);
    }
    // The step back, then the trance (OpenBL's order).
    hit.knockback = true;
    {
        game::DisciplineVictims victims;
        REQUIRE(victims.begin(w, actions, combat, reactions, hit, 2.0f));
        const std::string back = activity();
        CAPTURE(back);
        CHECK((back.find("KNOCKBACK") != std::string::npos || back.find("knockback") != std::string::npos));
        CHECK(victims.held(hit.target));
        actions.stop(w, hit.target); // It is over.
        victims.update(w, actions, combat, 2.8f);
        victims.update(w, actions, combat, 2.9f);
        REQUIRE(actions.playing(hit.target));
        CAPTURE(activity());
        CHECK(activity().find("KNOCKBACK") == std::string::npos);
        CHECK(activity().find("knockback") == std::string::npos);
        CHECK(victims.held(hit.target));
        actions.stop(w, hit.target);
    }
    // A template with Disallow_Knockbacks stands, but the schedules that are
    // a knockback ask nobody.
    w.character(hit.target)->knockbacks = false;
    {
        game::DisciplineVictims victims;
        CHECK_FALSE(victims.begin(w, actions, combat, reactions, hit, 5.0f));
        actions.stop(w, hit.target);
        hit.flinch = hit.knockback = false;
        hit.name = "Blood Strike";
        hit.schedule = "SCHED_TROIKA_D_BLOODSHOT_KNOCKBACK";
        CHECK(victims.begin(w, actions, combat, reactions, hit, 6.0f));
        CAPTURE(activity());
        CHECK((activity().find("KNOCKBACK") != std::string::npos || activity().find("knockback") != std::string::npos));
    }
}

TEST_CASE("Discipline targets: the hits that knock back, and those that make their victim jerk") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const auto number = [](const formats::DisciplineBlock& hit, const char* key) {
        return std::atoi(std::string(hit.field(key)).c_str());
    };
    std::map<std::string, int> back, jerk;
    for (const formats::DisciplineTarget& t : rules.discipline_targets) {
        for (const auto& [name, hit] : t.hits) {
            back[t.internal_name] += number(hit, "Knockback") != 0;
            jerk[t.internal_name] += number(hit, "Flinch") != 0;
        }
    }
    std::erase_if(back, [](const auto& p) { return p.second == 0; });
    std::erase_if(jerk, [](const auto& p) { return p.second == 0; });
    std::string backs, jerks;
    for (const auto& [name, n] : back) {
        backs += name + " " + std::to_string(n) + ", ";
    }
    for (const auto& [name, n] : jerk) {
        jerks += name + " " + std::to_string(n) + ", ";
    }
    CHECK(backs == "Animalism_Burrowing_Beetle 4, Dominate_BrainWipe 4, Presence_Level2 1, Presence_Level3 1, "
                   "Presence_Level4 2, Presence_Level5 2, Thaumaturgy_BloodShot 5, ");
    CHECK(jerks == "Presence_Level1 9, Presence_Level2 10, Presence_Level3 11, Presence_Level4 13, "
                   "Presence_Level5 13, ");
}

TEST_CASE("Discipline targets integration: a hit's own Trigger_Casting is cast back as it lands") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // No shipped power has one there; a mod's Trance casts the blood shot's return.
    test::TempDir tmp;
    test::write_raw(tmp.path() / "patches" / "vdata" / "system" / "disciplinetgt_002.txt",
                    test::bytes("\"DisciplineTgtList\" { \"DisciplineTgt[InternalName=Dominate_Trance]\" { \"Hit_Human\" {"
                                " \"+Trigger_Casting\" { \"DisciplineFX\" \"Thaumaturgy_BloodShot_Return\""
                                " \"Source\" \"Target\" \"Affects\" \"Self\" } } } }"));
    vfs::GameFileSystem gfs(*dir, {tmp.path().string()});
    REQUIRE(gfs.patch_problems().empty());
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const formats::Vec3 at = player.feet();
    w.entity(folk.front())->place(w, {at[0] + 300.0f, at[1], at[2]}, 180.0f);
    w.advance(0.1);
    const formats::DisciplineTarget* trance = power(w.rules()->discipline_targets, "Trance");
    REQUIRE(trance);
    player.character()->set("BloodPool", 5);
    std::mt19937 rng{3};
    sim::DisciplineHits& hits = w.discipline_hits();
    REQUIRE(hits.use(w, player, *trance, folk.front(), rng) == sim::UseOutcome::Used);
    CHECK(hits.on(folk.front())); // The hit itself holds as ever.
    REQUIRE(hits.flights().size() == 1);
    CHECK(hits.flights()[0].power == "Thaumaturgy_BloodShot_Return");
}

TEST_CASE("The example mod's disciplines in a map: scripts, outputs, a hex on someone, a save") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const std::filesystem::path mod = std::filesystem::path(OPENBL_EXAMPLES_DIR) / "example_discipline";
    vfs::GameFileSystem gfs(*dir, {mod.string()});
    std::string text;
    // What is queued runs in the step after.
    const auto settle = [](sim::World& w) {
        w.advance(0.1);
        w.advance(0.1);
    };
    const auto level = [](game::Session& s) { return s.scripts().eval("G.Example_Warding").value_or("<none>"); };
    {
        game::Session session(gfs, {});
        session.start("sp_tutorial_1");
        sim::World& w = session.world();
        sim::Player& player = *w.player();
        sim::Character& c = *player.character();
        c.set("Example_Warding", 2);
        c.set("Example_Hexes", 2);
        c.set("BloodPool", 10);
        w.advance(0.1);
        REQUIRE(sim::activate_discipline(c, "Example_Warding", 1) == sim::Activation::Activated);
        settle(w);
        CHECK(level(session) == "1");
        sim::end_discipline(c, "Example_Warding");
        settle(w);
        CHECK(level(session) == "0");

        if (w.find("blueblood").empty()) {
            w.fire_input(w.find("blueblood_maker").front(), "Spawn", "", sim::kNoEntity, sim::kNoEntity);
            w.advance(0.1);
        }
        REQUIRE_FALSE(w.find("blueblood").empty());
        const sim::EntityId victim = w.find("blueblood").front();
        const formats::Vec3 at = player.feet();
        w.entity(victim)->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
        w.advance(0.1);
        const formats::DisciplineTarget* wither = w.rules()->discipline_power("Example_Hexes", 2);
        REQUIRE(wither);
        const int blood = c.current("BloodPool");
        std::mt19937 rng{3};
        const sim::Character& them = *w.character(victim);
        const int full = sim::hit_points(them);
        CHECK(w.discipline_hits().use(w, player, *wither, victim, rng) == sim::UseOutcome::Used);
        CHECK(full - sim::hit_points(them) == static_cast<int>(std::round(them.current("Max_Health") * 0.33f)));
        w.advance(0.1);
        CHECK(c.current("BloodPool") == blood - 2);

        REQUIRE(sim::activate_discipline(c, "Example_Warding", 2) == sim::Activation::Activated);
        settle(w);
        CHECK(level(session) == "2");
        text = session.save_game({0.0f, 0.0f}, "Warded");
    }
    // Loaded while it lasts: it goes on, and its end is still told.
    game::Session session(gfs, {});
    session.load_game(text);
    sim::World& w = session.world();
    CHECK(w.player()->character()->current("Active_Example_Warding") == 2);
    settle(w);
    CHECK(level(session) == "2");
    sim::end_discipline(*w.player()->character(), "Example_Warding");
    settle(w);
    CHECK(level(session) == "0");
}

TEST_CASE("Discipline targets integration: Python's DialogDiscipline lands a power on a character; React is taken") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("sm_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    const auto folk = w.find("pedestrian_male");
    REQUIRE_FALSE(folk.empty());
    const sim::EntityId victim = folk.front();
    w.entity(victim)->set_value("targetname", "dd_victim");
    sim::DisciplineHits& hits = w.discipline_hits();
    const int blood = player.character()->current("BloodPool");
    // The caster on itself: the shield's hit, no blood paid.
    REQUIRE(session.scripts().exec("pc = FindPlayer()"));
    REQUIRE(session.scripts().exec("pc.DialogDiscipline(pc, 'Thaumaturgy_Bloodshield')"));
    const sim::DisciplineHit* own = hits.on(player.id());
    REQUIRE(own);
    CHECK(own->power == "Thaumaturgy_Bloodshield");
    CHECK(player.character()->current("BloodPool") == blood);
    // On another, by the internal name whatever its case; the cast is the
    // one the manager makes for an NPC's SetBloodShieldDiscipline.
    REQUIRE(session.scripts().exec("npc = FindEntityByName('dd_victim')"));
    REQUIRE(session.scripts().exec("pc.DialogDiscipline(npc, 'thaumaturgy_bloodshield')"));
    const sim::DisciplineHit* theirs = hits.on(victim);
    REQUIRE(theirs);
    CHECK(theirs->caster == player.id());
    // A name no power has does nothing; the arguments are asked for.
    const std::size_t count = hits.hits().size();
    REQUIRE(session.scripts().exec("pc.DialogDiscipline(npc, 'No_Such_Power')"));
    CHECK(hits.hits().size() == count);
    CHECK_FALSE(session.scripts().exec("pc.DialogDiscipline(npc)"));
    CHECK_FALSE(session.scripts().exec("pc.DialogDiscipline('npc', 'Dominate_Trance')"));
    // React: an NPC's, to the player, with or without a reason; to no effect.
    REQUIRE(session.scripts().exec("npc.React(pc, 5)"));
    REQUIRE(session.scripts().exec("npc.React(pc, -5, 'rude')"));
    CHECK_FALSE(session.scripts().exec("pc.React(npc, 5)"));
    CHECK_FALSE(session.scripts().exec("npc.React(npc, 5)"));
    CHECK_FALSE(session.scripts().exec("npc.React(pc)"));
}
