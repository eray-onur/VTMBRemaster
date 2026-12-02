#include "openbl/formats/vdata.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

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
