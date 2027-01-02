#include "character_rules.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/visage_radar.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>

using namespace openbl;

TEST_CASE("Player acts: levels kept for their time, refreshed, raised, cleared") {
    sim::PlayerActs acts;
    acts.criminal_act(10.0, 2, -1, "fists");
    CHECK(acts.criminal == 2);
    CHECK(acts.criminal_count == 1);
    CHECK(acts.criminal_until == doctest::Approx(15.0)); // pl_min_act_timer 5
    // A lower act keeps the level; the same one refreshes it; a higher raises it.
    acts.criminal_act(12.0, 1);
    CHECK(acts.criminal == 2);
    CHECK(acts.criminal_until == doctest::Approx(15.0));
    acts.criminal_act(13.0, 2);
    CHECK(acts.criminal_until == doctest::Approx(18.0));
    acts.criminal_act(14.0, 4, 30.0, "kill");
    CHECK(acts.criminal == 4);
    CHECK(acts.criminal_until == doctest::Approx(44.0));
    CHECK(acts.criminal_count == 4);
    acts.expire(43.0);
    CHECK(acts.criminal == 4);
    acts.expire(44.0);
    CHECK(acts.criminal == 0);
    CHECK(acts.criminal_count == 4); // The count stays: what NPCs tell new acts by.
    acts.supernatural_act(1.0, 2);
    acts.supernatural_act(2.0, 0, -1, "Clear");
    CHECK(acts.supernatural == 0);
    CHECK(acts.supernatural_count == 2);

    // -1 and absent keys never react.
    const sim::Entity e(0, {{"classname", "npc_VPedestrian"}, {"pl_criminal_flee", "2"}, {"pl_criminal_attack", "-1"}});
    CHECK(sim::reaction_level(e, "pl_criminal_flee") == 2);
    CHECK(sim::reaction_level(e, "pl_criminal_attack") == sim::kNeverReacts);
    CHECK(sim::reaction_level(e, "pl_investigate") == sim::kNeverReacts);
}

namespace {

// The hub's pedestrian_male sees the player standing before it.
struct Scene {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World* w = nullptr;
    sim::Player* player = nullptr;
    sim::EntityId pedestrian = sim::kNoEntity, cop = sim::kNoEntity;
    explicit Scene(const std::filesystem::path& game) : gfs(game), session(gfs, {}) {
        session.start("sm_hub_1");
        w = &session.world();
        player = w->player();
        pedestrian = w->find("pedestrian_male").front();
        cop = w->find("patrol_cop").front();
    }
    // The player before `npc`, which is turned to face it (whichever side
    // of it has room).
    void face(sim::EntityId npc) {
        sim::Entity* e = w->entity(npc);
        const formats::Vec3 at = e->position();
        bool placed = false;
        for (const float degrees : {0.0f, 180.0f, 90.0f, -90.0f}) {
            const float yaw = (e->yaw() + degrees) * 3.14159265f / 180.0f;
            for (const float d : {80.0f, 60.0f, 48.0f}) {
                if (player->teleport(*w, {at[0] + d * std::cos(yaw), at[1] + d * std::sin(yaw), at[2]})) {
                    e->face(*w, e->yaw() + degrees);
                    placed = true;
                    break;
                }
            }
            if (placed) {
                break;
            }
        }
        REQUIRE(placed);
        w->advance(0.3); // A few perception ticks: it sees the player.
        REQUIRE(w->perception().awareness(npc));
        REQUIRE(w->perception().awareness(npc)->sees);
        w->reactions().take();
    }
};

} // namespace

TEST_CASE("Scared NPCs: a Nosferatu's face costs a violation once it has scared too many at a time") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    sim::Reactions& r = w.reactions();
    *s.player->character() = sim::Character::from_template(s.session.rules(), "Player_Nosferatu", 1);
    s.face(s.pedestrian);
    // Within 64 units, before its eyes.
    const sim::Entity* e = w.entity(s.pedestrian);
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() * 3.14159265f / 180.0f;
    const auto violations = [&] { return s.player->character()->current("Masquerade"); };
    const int before = violations();
    s.player->teleport(w, {at[0] + 50 * std::cos(yaw), at[1] + 50 * std::sin(yaw), at[2]});
    w.advance(6.0); // Past its ignore timer, had it noticed already.
    bool fled = false;
    for (const sim::Reaction& reaction : r.take()) {
        fled |= reaction.npc == s.pedestrian && reaction.supernatural && reaction.kind == sim::ReactionKind::Flee;
    }
    CHECK(fled);
    // It flees, and is on the list: no violation of itself.
    CHECK(std::any_of(r.scared().begin(), r.scared().end(), [&](const auto& x) { return x.npc == s.pedestrian; }));
    CHECK(violations() == before);

    // The same one counts once; one more than scarednpc_count is a violation.
    r.reset();
    for (sim::EntityId id = 1; id <= 3; ++id) {
        r.add_scared(id, w.time());
        r.add_scared(id, w.time());
    }
    CHECK(r.scared().size() == 3);
    s.player->teleport(w, {at[0] + 4000, at[1], at[2] + 2000}); // Out of everyone's sight.
    w.advance(0.2);
    CHECK(violations() == before);
    r.add_scared(4, w.time());
    w.advance(0.2);
    CHECK(violations() == before + 1);
    CHECK(r.scared().empty());

    // They are forgotten after scarednpc_time.
    r.scared_seconds = 1;
    r.add_scared(5, w.time());
    w.advance(0.5);
    CHECK(r.scared().size() == 1);
    w.advance(1.0);
    CHECK(r.scared().empty());
}

TEST_CASE("Monstrous visage: the Nosferatu's, and whoever a trait effect gives one") {
    sim::Rules rules = test::character_rules();
    for (const char* clan : {"Nosferatu", "Brujah"}) {
        formats::CharTemplate t = rules.templates.front();
        t.template_name = std::string("Player_") + clan;
        t.general = {{"Clan", clan}};
        rules.templates.push_back(t);
    }
    CHECK(sim::monstrous_visage(sim::Character::from_template(rules, "Player_Nosferatu", 1)));
    CHECK_FALSE(sim::monstrous_visage(sim::Character::from_template(rules, "Player_Brujah", 1)));
    rules.trait_effects.push_back({"Test", "Test (Horns)", {{"Fx_Monstrous_Visage", "+1"}}});
    rules.trait_effects.push_back({"Test", "Test (Mask)", {{"Fx_Monstrous_Visage", "-1"}}});
    sim::Character brujah = sim::Character::from_template(rules, "Player_Brujah", 1);
    brujah.add_effect("Test (Horns)");
    CHECK(sim::monstrous_visage(brujah));
    brujah.add_effect("Test (Mask)");
    CHECK_FALSE(sim::monstrous_visage(brujah));
    sim::Character nosferatu = sim::Character::from_template(rules, "Player_Nosferatu", 1);
    nosferatu.add_effect("Test (Mask)");
    CHECK_FALSE(sim::monstrous_visage(nosferatu));
}

TEST_CASE("Monstrous visage integration: one with a conversation of his own (Knox) is never frightened, nor is anyone "
          "in Elysium") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    sim::Reactions& r = w.reactions();
    const auto beside = [&](sim::EntityId npc) {
        s.face(npc);
        const sim::Entity* e = w.entity(npc);
        const formats::Vec3 at = e->position();
        const float yaw = e->yaw() * 3.14159265f / 180.0f;
        s.player->teleport(w, {at[0] + 50 * std::cos(yaw), at[1] + 50 * std::sin(yaw), at[2]});
    };
    const auto flees = [&](sim::EntityId npc, double seconds) {
        bool fled = false;
        for (double t = 0; t < seconds; t += 0.5) {
            w.advance(0.5);
            for (const sim::Reaction& x : r.take()) {
                fled |= x.npc == npc && x.supernatural;
            }
        }
        return fled;
    };
    // A Brujah frightens nobody, and has no warning.
    beside(s.pedestrian);
    CHECK_FALSE(flees(s.pedestrian, 6));
    CHECK(r.visage_threat() == sim::kNoEntity);

    *s.player->character() = sim::Character::from_template(s.session.rules(), "Player_Nosferatu", 1);
    // Knox reacts to the supernatural from level 2 on, as the face is.
    const sim::EntityId knox = w.find("Knox").front();
    REQUIRE(w.entity(knox)->value("dialogname") != "");
    REQUIRE(sim::reaction_level(*w.entity(knox), "pl_supernatural_flee") == 2);
    CHECK(sim::visage_matters(w));
    CHECK_FALSE(sim::visage_frightens(w, knox));
    beside(knox);
    CHECK_FALSE(flees(knox, 20));
    CHECK(std::none_of(r.scared().begin(), r.scared().end(), [&](const auto& x) { return x.npc == knox; }));
    CHECK(r.visage_threat() != knox);

    // The pedestrian is, and the warning says so before.
    CHECK(sim::visage_frightens(w, s.pedestrian));
    beside(s.pedestrian);
    CHECK(flees(s.pedestrian, 6));
    CHECK(r.visage_threat() == s.pedestrian);

    // In Elysium, nobody.
    sim::Entity* ws = w.entity(w.find_by_class("worldspawn").front());
    ws->set_value("safearea", "2");
    r.reset();
    CHECK_FALSE(sim::visage_matters(w));
    CHECK_FALSE(flees(s.pedestrian, 6));
    CHECK(r.visage_threat() == sim::kNoEntity);
    ws->set_value("safearea", "1");
    ws->set_value("nosferatu_tolerrant", "1");
    CHECK_FALSE(sim::visage_matters(w));
}

TEST_CASE("Monstrous visage integration: Obfuscate hides it, for as long as the cover of its level holds") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    w.perception().set_player_light(1.0f);
    // A Nosferatu before the pedestrian, 50 units off, with Obfuscate of
    // `level` (0: none) begun out of everyone's sight: whether they flee
    // within `seconds`, the player keeping still or going to and fro.
    const auto flees = [&](int level, bool walking, bool crouched, double seconds) {
        *s.player->character() = sim::Character::from_template(s.session.rules(), "Player_Nosferatu", 1);
        sim::Character& me = *s.player->character();
        me.set("Obfuscate", level);
        me.set("BloodPool", me.current("BloodPool_Max"));
        s.face(s.pedestrian);
        const formats::Vec3 at = w.entity(s.pedestrian)->position();
        const float yaw = w.entity(s.pedestrian)->yaw(), r = yaw * 3.14159265f / 180.0f;
        s.player->teleport(w, {at[0], at[1], at[2] + 4000});
        for (int i = 0; i < 70; ++i) {
            w.advance(0.1);
        }
        w.reactions().reset();
        w.reactions().take();
        if (level > 0) {
            REQUIRE(sim::activate_discipline(me, "Obfuscate", level) == sim::Activation::Activated);
            w.advance(0.1);
            CHECK(w.perception().obfuscated(w));
        }
        if (s.player->crouched() != crouched) { // The key's press changes the stance.
            sim::UserCommand press;
            press.crouch = true;
            s.player->move(w, press, 1.0f / 60.0f);
            s.player->move(w, {}, 1.0f / 60.0f);
        }
        s.player->teleport(w, {at[0] + 50 * std::cos(r), at[1] + 50 * std::sin(r), at[2]});
        for (int i = 0; i < static_cast<int>(seconds * 60); ++i) {
            sim::UserCommand cmd;
            cmd.yaw = yaw + 90;
            cmd.walk = true;
            cmd.forward = !walking ? 0.0f : i / 15 % 4 == 0 || i / 15 % 4 == 3 ? 1.0f : -1.0f;
            s.player->move(w, cmd, 1.0f / 60.0f);
            w.advance(1.0 / 60.0);
            for (const sim::Reaction& x : w.reactions().take()) {
                if (x.npc == s.pedestrian && x.supernatural) {
                    return true;
                }
            }
        }
        return false;
    };
    CHECK(flees(0, false, false, 3));
    CHECK(w.reactions().visage_threat() != sim::kNoEntity);
    for (int level = 1; level <= 5; ++level) {
        CAPTURE(level);
        CHECK_FALSE(flees(level, false, false, 8));
        // Nor does the warning speak of whom it hides the player from; it
        // does again within half a second of the cover breaking.
        CHECK(w.reactions().visage_threat() == sim::kNoEntity);
        w.perception().note_player_action(sim::kObfuscateFeeding);
        for (int i = 0; i < 30; ++i) {
            w.advance(1.0 / 60.0);
        }
        CHECK(w.reactions().visage_threat() != sim::kNoEntity);
        // Walking upright is hidden from level 4 on, crouched from 2.
        CHECK(flees(level, true, false, 3) == (level < 4));
        CHECK(flees(level, true, true, 3) == (level < 2));
    }

    // The use key may begin a conversation with one it hides the player from
    // (OpenBL's), who would not begin it themselves; not with the rule off.
    CHECK_FALSE(flees(5, false, false, 0.1));
    REQUIRE(w.perception().obfuscated(w));
    const sim::EntityId knox = w.find("Knox").front();
    CHECK(w.talk_refusal(knox) == "does not notice the player");
    CHECK(w.talk_refusal(knox, true).empty());
    w.perception().talking_breaks_cover = false;
    CHECK(w.talk_refusal(knox, true) == "does not notice the player");
}

TEST_CASE("Visage warning: it fades in with nearness, flashes close by, and its arrow turns the short way") {
    sim::VisageRadar radar;
    const auto run = [&](std::optional<sim::VisageRadar::Reading> reading, double seconds) {
        for (double t = 0; t < seconds; t += 0.01) {
            radar.update(reading, t, 0.01);
        }
    };
    run({{200, 0}}, 1);
    CHECK(radar.frame() == 0.0f);
    run({{135, 90}}, 1); // Half way from 190 to 80.
    CHECK(radar.frame() == doctest::Approx(0.5f));
    CHECK(radar.arrow() == doctest::Approx(0.5f));
    CHECK(radar.bearing() == doctest::Approx(90.0f));
    // To 190 degrees, past the back: 100 degrees at 360 a second.
    run({{135, 190}}, 0.1);
    CHECK(radar.bearing() == doctest::Approx(126.0f).epsilon(0.05));
    run({{135, 190}}, 1);
    CHECK(radar.bearing() == doctest::Approx(-170.0f));
    float low = 1, high = 0;
    for (double t = 0; t < 2; t += 0.01) {
        radar.update({{40, 0}}, t, 0.01);
        low = std::min(low, radar.arrow());
        high = std::max(high, radar.arrow());
    }
    CHECK(radar.frame() == doctest::Approx(1.0f));
    CHECK(low == doctest::Approx(121.125f / 255).epsilon(0.02));
    CHECK(high == doctest::Approx(242.25f / 255).epsilon(0.02));
    run(std::nullopt, 1);
    CHECK(radar.frame() == 0.0f);
    CHECK(radar.arrow() == 0.0f);
}

TEST_CASE("Static acts integration: a body in a pedestrian's view is fled, and the cops hear of it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    // The witness faces the player; another pedestrian, put at the player's
    // feet, dies there by no one's hand: its body is a criminal act of 3
    // the witness sees.
    s.face(s.pedestrian);
    sim::EntityId victim = sim::kNoEntity;
    for (const sim::EntityId id : w.find_by_class("npc_VPedestrian")) {
        if (id != s.pedestrian && w.character(id) && !w.entity(id)->hidden()) {
            victim = id;
            break;
        }
    }
    REQUIRE(victim != sim::kNoEntity);
    const formats::Vec3 at = s.player->feet();
    w.entity(victim)->place(w, {at[0], at[1], at[2]}, 0.0f);
    w.reactions().take();
    w.take_infobars();
    REQUIRE(w.hurt_npc(victim, 10000, 0, sim::kNoEntity));
    REQUIRE(w.reactions().static_acts().size() == 1);
    const sim::StaticAct& body = w.reactions().static_acts().front();
    CHECK_FALSE(body.supernatural);
    CHECK(body.level == 3);
    CHECK(body.owner == victim);
    CHECK(body.offender == sim::kNoEntity);
    w.advance(0.3);
    bool fled = false, attacked = false;
    for (const sim::Reaction& r : w.reactions().take()) {
        if (r.npc != s.pedestrian) {
            continue;
        }
        fled = fled || (r.kind == sim::ReactionKind::Flee && r.level == 3 && !r.supernatural);
        attacked = attacked || r.kind == sim::ReactionKind::Attack;
    }
    CHECK(fled);
    CHECK_FALSE(attacked); // No one to attack over a body.
    CHECK(w.cops().due() >= 0);
    // Taken in once: no second reaction to the same body.
    w.advance(0.5);
    for (const sim::Reaction& r : w.reactions().take()) {
        CHECK(r.npc != s.pedestrian);
    }
    CHECK(w.reactions().static_acts().size() == 1); // For good.
}

TEST_CASE("Humanity integration: an NPC of a template no table has is not NPCGeneric") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    // As in the Unofficial Patch, whose NPCGeneric is always innocent; the
    // beach house's Dennis has a stattemplate that is in no table.
    sim::Rules rules = s.session.rules();
    for (formats::CharTemplate& t : rules.templates) {
        if (formats::iequals(t.template_name, "NPCGeneric")) {
            t.general.clear();
            t.general.emplace_back("AlwaysInnocent", "1");
        }
    }
    w.set_rules(&rules);
    sim::Entity* e = w.entity(s.pedestrian);
    e->set_value("player_reaction", "D_HT 5");
    e->set_value("stattemplate", "NPCGeneric");
    CHECK(sim::innocent(w, s.pedestrian));
    e->set_value("stattemplate", "BeachhouseThugDennis");
    CHECK_FALSE(sim::innocent(w, s.pedestrian));
    CHECK(formats::iequals(sim::template_of(w, s.pedestrian).template_name, "Clear"));
    w.set_rules(&s.session.rules());
}

TEST_CASE("Humanity integration: killing an innocent in the hub, and HumanityAdd") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    sim::Character& me = *s.player->character();
    me.set("Humanity", 7);
    std::vector<sim::EntityId> folk;
    for (const sim::EntityId id : w.find_by_class("npc_VPedestrian")) {
        if (w.character(id) && !w.entity(id)->hidden()) {
            folk.push_back(id);
        }
    }
    REQUIRE(folk.size() >= 4);
    // A pedestrian of the hub (safearea 1) is an innocent: killed by the
    // player's hand, the kill is a criminal act of 4 and costs a point.
    CHECK(sim::innocent(w, folk[0]));
    w.take_infobars();
    REQUIRE(w.hurt_npc(folk[0], 10000, 0, s.player->id()));
    CHECK(me.current("Humanity") == 6);
    CHECK(w.acts().criminal == 4);
    auto said = w.take_infobars();
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().type == "Humanity_Loss");
    // One that hates the player is no innocent; nor is one killed by another.
    w.entity(folk[1])->set_value("player_reaction", "D_HT 5");
    CHECK_FALSE(sim::innocent(w, folk[1]));
    w.hurt_npc(folk[1], 10000, 0, s.player->id());
    CHECK(me.current("Humanity") == 6);
    w.hurt_npc(folk[2], 10000, 0, folk[1]);
    CHECK(me.current("Humanity") == 6);
    // The cost pulls towards 3 and no further.
    me.set("Humanity", 3);
    w.hurt_npc(folk[3], 10000, 0, s.player->id());
    CHECK(me.current("Humanity") == 3);
    // HumanityAdd: within 0 and 10, told; nothing to tell at the ends.
    w.take_infobars();
    sim::humanity_add(w, 20);
    CHECK(me.current("Humanity") == 10);
    said = w.take_infobars();
    REQUIRE_FALSE(said.empty());
    CHECK(said.back().type == "Humanity_Gain");
    sim::humanity_add(w, -20);
    CHECK(me.current("Humanity") == 0);
    CHECK(w.take_infobars().back().type == "Humanity_Loss");
    sim::humanity_add(w, -1);
    CHECK(w.take_infobars().empty());
    // A combat area: no one is innocent.
    const auto events = w.find_by_class("events_world");
    REQUIRE_FALSE(events.empty());
    REQUIRE(w.fire_input(events.front(), "SetSafeArea", "0", sim::kNoEntity, sim::kNoEntity));
    if (folk.size() >= 5) {
        CHECK_FALSE(sim::innocent(w, folk[4]));
    }
}

TEST_CASE("Reactions integration: pedestrians flee crimes and the supernatural, cops suspect and attack") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    // pedestrian_male: pl_criminal_flee 2, pl_supernatural_flee 1, attacks never.
    s.face(s.pedestrian);
    w.criminal_act(1, -1, "fists");
    w.advance(0.2);
    CHECK(w.reactions().take().empty()); // Below its flee level.
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    auto rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].npc == s.pedestrian);
    CHECK(rs[0].kind == sim::ReactionKind::Flee);
    CHECK(rs[0].level == 3);
    CHECK_FALSE(rs[0].supernatural);
    // Seen to once: the same act is not reacted to again.
    w.advance(0.2);
    CHECK(w.reactions().take().empty());
    const sim::Reactions::Witness* witness = w.reactions().witness(s.pedestrian);
    REQUIRE(witness);
    CHECK(witness->criminal_level == 3);

    // The Masquerade: a supernatural act seen in the hub (a safearea) costs a
    // violation, and the pedestrian flees; another within 300 s costs none.
    const int before = s.player->character()->current("Masquerade");
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Flee);
    CHECK(rs[0].supernatural);
    CHECK(s.player->character()->current("Masquerade") == before + 1);
    CHECK(w.masquerade_grace_until() == doctest::Approx(w.time() + 300.0).epsilon(0.01));
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(s.player->character()->current("Masquerade") == before + 1);

    // patrol_cop (npc_VCop): attacks at criminal 1 and supernatural 1; a
    // small crime is a confrontation first, a worse one the fight. (Others
    // about see the player too: only the cop's reactions are looked at.)
    const auto of = [&](sim::EntityId npc) {
        std::vector<sim::Reaction> mine;
        for (const sim::Reaction& r : w.reactions().take()) {
            if (r.npc == npc) {
                mine.push_back(r);
            }
        }
        return mine;
    };
    // The knife is still a level-3 act for its 5 seconds: cleared first.
    w.criminal_act(0, -1, "Clear");
    w.supernatural_act(0, -1, "Clear");
    s.face(s.cop);
    CHECK(w.acts().criminal == 0);
    w.criminal_act(1, -1, "fists");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Suspicion);
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Attack);
    w.supernatural_act(1, -1, "Celerity");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Attack);
    CHECK(rs[0].supernatural);

    // Busy NPCs (fighting, talking) do not react.
    w.reactions().set_busy([&](sim::EntityId id) { return id == s.cop; });
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    CHECK(of(s.cop).empty());
    w.reactions().set_busy({});

    // SetRelationship on the NPC itself.
    sim::Entity* cop = w.entity(s.cop);
    CHECK(cop->value("player_reaction") == "D_NU 0");
    w.fire_input(s.cop, "SetRelationship", "player D_HT 5", s.player->id(), s.player->id());
    CHECK(cop->value("player_reaction") == "D_HT 5");

    // The investigate level, as a trigger_player_activity_level sets it.
    w.acts().investigate = 1; // patrol_cop's pl_investigate is 1.
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE_FALSE(rs.empty());
    CHECK(rs[0].kind == sim::ReactionKind::Investigate);
}

TEST_CASE("Animals integration: a rat, a cat or a dog flees a crime and tells nobody, and none is an innocent") {
    const sim::Entity rat(0, {{"classname", "npc_VRat"}}), cat(1, {{"classname", "npc_VDog"}}),
        made(2, {{"classname", "npc_VPedestrian"}, {"model", "models/Character\\monster/rat/rat.mdl"}}),
        man(3, {{"classname", "npc_VPedestrian"}, {"model", "models/character/npc/common/bum/bum.mdl"}}),
        prop(4, {{"classname", "prop_dynamic"}, {"model", "models/character/monster/rat/rat.mdl"}});
    CHECK(sim::animal(rat));
    CHECK(sim::animal(cat));
    CHECK(sim::animal(made)); // Prelude II's rat_spawner2 makes such ones.
    CHECK_FALSE(sim::animal(man));
    CHECK_FALSE(sim::animal(prop));

    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    // The pedestrian made a rat; nobody else about takes anything in.
    s.face(s.pedestrian);
    w.reactions().set_busy([&](sim::EntityId id) { return id != s.pedestrian; });
    CHECK(sim::innocent(w, s.pedestrian));
    w.entity(s.pedestrian)->set_value("model", "models/character/monster/rat/rat.mdl");
    const auto fled = [&] {
        const auto rs = w.reactions().take();
        return rs.size() == 1 && rs[0].npc == s.pedestrian && rs[0].kind == sim::ReactionKind::Flee;
    };
    sim::Character& me = *s.player->character();
    const int before = me.current("Masquerade");
    REQUIRE(w.reactions().animals_tell_nobody); // The default.
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    CHECK(fled());
    CHECK(w.cops().due() < 0);
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    CHECK(fled());
    CHECK(me.current("Masquerade") == before);
    CHECK_FALSE(sim::visage_frightens(w, s.pedestrian));
    CHECK_FALSE(sim::innocent(w, s.pedestrian));

    // Without Alternative Balancing it reports as anybody does.
    w.reactions().animals_tell_nobody = false;
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    CHECK(fled());
    CHECK(w.cops().due() >= 0);
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    CHECK(fled());
    CHECK(me.current("Masquerade") == before + 1);
    CHECK(sim::innocent(w, s.pedestrian));

    // Killed by the player's hand, it costs no Humanity.
    w.reactions().animals_tell_nobody = true;
    me.set("Humanity", 7);
    REQUIRE(w.hurt_npc(s.pedestrian, 10000, 0, s.player->id()));
    CHECK(me.current("Humanity") == 7);
}

TEST_CASE("Reactions integration: a pedestrian runs from the player and cowers") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    const formats::Vec3 start = w.entity(s.pedestrian)->position();
    const float before = std::hypot(start[0] - s.player->feet()[0], start[1] - s.player->feet()[1]);
    // OnStateFleeing as it starts to run (vampire.dll 0x102ae140).
    int fled = 0;
    w.set_trace([&](const sim::TraceEntry& entry) {
        if (entry.target == "probe_fled") {
            ++fled;
        }
    });
    w.fire_input(s.pedestrian, "AddOutput", "OnStateFleeing probe_fled:Trigger::0:-1", sim::kNoEntity, sim::kNoEntity);
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    float t = 0;
    reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
    REQUIRE(reactions.state(s.pedestrian) == game::NpcReactions::State::Fleeing);
    const auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "pedestrian_male flees (criminal 3)");
    // It runs off (ACT_PANIC_RUN), getting further from the player.
    for (int i = 0; i < 40; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
    }
    const formats::Vec3 at = w.entity(s.pedestrian)->position();
    const float after = std::hypot(at[0] - s.player->feet()[0], at[1] - s.player->feet()[1]);
    CHECK(after > before + 100.0f);
    const game::NpcActions::Playing* playing = actions.playing(s.pedestrian);
    REQUIRE(playing);
    CHECK((playing->sequence == "panic_run" || playing->sequence.find("cower") != std::string::npos));
    // Far enough, it cowers, and gets up 20 s after the fright.
    bool cowered = false;
    for (int i = 0; i < 600 && !cowered; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
        cowered = reactions.state(s.pedestrian) == game::NpcReactions::State::Cowering;
    }
    CHECK(cowered);
    for (int i = 0; i < 500 && reactions.state(s.pedestrian) != game::NpcReactions::State::None; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
    }
    CHECK(reactions.state(s.pedestrian) == game::NpcReactions::State::None);
    CHECK(fled == 1); // Once for the whole flight, its cowering and all.
    // Struck, a pedestrian runs too.
    reactions.struck(w, actions, combat, s.pedestrian, s.player->id(), t);
    CHECK(reactions.state(s.pedestrian) == game::NpcReactions::State::Fleeing);
    CHECK(reactions.take_log().back() == "pedestrian_male flees (struck)");
    w.advance(0.1);
    CHECK(fled == 2);
}

TEST_CASE("Reactions integration: struck by one it does not hate, an NPC that is no pedestrian takes shelter, looks "
          "about and walks back") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("hw_hub_1");
    sim::World& w = session.world();
    sim::Player& player = *w.player();
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    combat.reset(game::NavGraph::load(gfs, "hw_hub_1"));
    REQUIRE(combat.graph());
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(3);
    using State = game::NpcReactions::State;
    // The sweeper: a vampire (npc_VVampire), neutral, nothing in his hands,
    // moved by no crime (pl_criminal_flee and _attack 6).
    const sim::EntityId id = w.find("Sweeper").front();
    sim::Entity* e = w.entity(id);
    REQUIRE_FALSE(combat.armed(w, id));
    const formats::Vec3 home = e->position();
    bool placed = false;
    for (const float yaw : {0.0f, 1.57f, 3.14f, -1.57f}) {
        placed = placed || player.teleport(w, {home[0] + 60 * std::cos(yaw), home[1] + 60 * std::sin(yaw), home[2] + 8});
    }
    REQUIRE(placed);
    w.advance(0.3);
    const float yaw = e->yaw();
    float t = 0;
    const auto step = [&] {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, player, t, 0.05f, rng);
        actions.update(w, t);
    };
    combat.struck(w, id, player.id());
    CHECK_FALSE(combat.fighting(id));
    reactions.struck(w, actions, combat, id, player.id(), t);
    REQUIRE(reactions.state(id) == State::Sheltering);
    auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "Sweeper takes shelter (struck)");
    // At a run, somewhere the player's middle has no sight of its eyes, and
    // struck again meanwhile it goes on as it was.
    for (int i = 0; i < 20; ++i) {
        step();
    }
    const auto* playing = actions.playing(id);
    REQUIRE(playing);
    CHECK(playing->sequence.find("run") != std::string::npos);
    reactions.struck(w, actions, combat, id, player.id(), t);
    CHECK(reactions.take_log().empty());
    // Knocked back by that blow: it plays out, then he runs on.
    const std::string knocked =
        actions.react(w, id, player.feet(), sim::DefenderReaction::Hit, nullptr, {}, false, 3.0f, t, rng);
    REQUIRE_FALSE(knocked.empty());
    REQUIRE(actions.knocked(id));
    for (int i = 0; i < 4; ++i) {
        step();
        REQUIRE(actions.playing(id));
        CHECK(actions.playing(id)->sequence == knocked);
    }
    for (int i = 0; i < 60 && actions.knocked(id); ++i) {
        step();
    }
    CHECK_FALSE(actions.knocked(id));
    step();
    CHECK(reactions.state(id) == State::Sheltering);
    REQUIRE(actions.playing(id));
    CHECK(actions.playing(id)->sequence.find("run") != std::string::npos);
    float farthest = 0;
    formats::Vec3 there = home;
    const float struck_at = t;
    while (reactions.state(id) == State::Sheltering && t < struck_at + 120.0f) {
        step();
        const formats::Vec3 at = e->position();
        if (const float d = std::hypot(at[0] - home[0], at[1] - home[1]); d > farthest + 1.0f) {
            farthest = d;
            there = at;
        }
    }
    CHECK(farthest > 32.0f);
    formats::Vec3 eyes = there;
    eyes[2] += sim::npc_eye(w, *e)[2] - e->position()[2];
    const formats::Vec3 feet = player.feet();
    CHECK(w.trace({feet[0], feet[1], feet[2] + 36.0f}, eyes, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid, id, player.id())
              .fraction < 1.0f);
    // Two looks about, two idles (5, 5, 5 and 20 s, each and up to 5 more),
    // then back where he stood, facing as he did.
    CHECK(reactions.state(id) == State::None);
    CHECK(t - struck_at > 35.0f);
    CHECK(t - struck_at < 90.0f);
    const formats::Vec3 back = e->position();
    CHECK(std::hypot(back[0] - home[0], back[1] - home[1]) < 8.0f);
    CHECK(std::abs(std::remainder(e->yaw() - yaw, 360.0f)) < 6.0f);
    CHECK_FALSE(combat.fighting(id));

    // A noise is looked into only once he has turned to where the blow came
    // from (DONT_INVESTIGATE till then), and he still goes back where he
    // first stood. (Mode 3: any noise of the player's.)
    e->set_value("investigate_mode_combat", "3");
    const formats::Vec3 stood = e->position();
    reactions.struck(w, actions, combat, id, player.id(), t);
    REQUIRE(reactions.state(id) == State::Sheltering);
    const auto shot = [&] {
        const formats::Vec3 at = player.feet();
        w.make_noise(sim::NoiseType::PlayerGunshotPistol, {at[0], at[1], at[2] + 60.0f}, player.id());
    };
    shot();
    for (int i = 0; i < 10; ++i) {
        step();
    }
    CHECK(reactions.state(id) == State::Sheltering);
    for (int i = 0; i < 400 && reactions.describe(id).find(" arrived") == std::string::npos; ++i) {
        step();
    }
    REQUIRE(reactions.describe(id).find(" arrived") != std::string::npos);
    shot();
    for (int i = 0; i < 10 && reactions.state(id) == State::Sheltering; ++i) {
        step();
    }
    CHECK(reactions.state(id) == State::Investigating);
    for (int i = 0; i < 1200 && reactions.state(id) != State::None; ++i) {
        step();
    }
    REQUIRE(reactions.state(id) == State::None);
    const formats::Vec3 again = e->position();
    CHECK(std::hypot(again[0] - stood[0], again[1] - stood[1]) < 8.0f);
    // With no_alert_state, nothing; invincible, nothing.
    e->set_value("no_alert_state", "1");
    reactions.struck(w, actions, combat, id, player.id(), t);
    CHECK(reactions.state(id) == State::None);
    e->set_value("no_alert_state", "0");
    e->set_value("invincible", "1");
    reactions.struck(w, actions, combat, id, player.id(), t);
    CHECK(reactions.state(id) == State::None);
    e->set_value("invincible", "0");
    // Turned to hate who struck him, with nothing to fight with: he runs (OpenBL's).
    reactions.struck(w, actions, combat, id, player.id(), t);
    CHECK(reactions.state(id) == State::Sheltering);
    e->set_value("player_reaction", "D_HT 5");
    step();
    CHECK(reactions.state(id) == State::Fleeing);
}

// LaCroix looked around as the scene of the walk out of the theatre took
// him, and stood through it turned away (the owner's report, 2026-12-29).
TEST_CASE("Reactions integration: a scene's actor looks around no longer, and plays on what the scene gave it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("hw_hub_1");
    sim::World& w = session.world();
    game::NpcActions actions(gfs);
    game::NpcCombat combat(gfs);
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(3);
    using State = game::NpcReactions::State;
    const sim::EntityId id = w.find("Sweeper").front();
    bool scene = false;
    reactions.set_taken([&](sim::EntityId npc, State) { return scene && npc == id; });
    reactions.look_around(w, actions, id, 0.0f, rng);
    REQUIRE(reactions.state(id) == State::LookAround);
    reactions.update(w, actions, combat, *w.player(), 0.05f, 0.05f, rng);
    CHECK(reactions.state(id) == State::LookAround);
    scene = true;
    REQUIRE(actions.loop(w, id, "ACT_WALK", 0.1f));
    const std::string given = actions.playing(id)->sequence;
    const float yaw = w.entity(id)->yaw();
    for (int i = 2; i < 200; ++i) {
        reactions.update(w, actions, combat, *w.player(), 0.05f * static_cast<float>(i), 0.05f, rng);
        REQUIRE(actions.playing(id));
        REQUIRE(actions.playing(id)->sequence == given);
    }
    CHECK(reactions.state(id) == State::None);
    CHECK(w.entity(id)->yaw() == yaw);
}

TEST_CASE("Reactions integration: a blow makes no enemy of a neutral; the map's OnDamaged does") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    // The Junkyard's killer and Hollywood's thugs: neutral, moved by no
    // crime of the kind (pl_criminal_attack -1 and 6), and both with
    // OnDamaged -> SetRelationship, "player D_HT 5".
    struct Who {
        std::string map, name;
    };
    struct Case {
        Who who;
        bool hurt;
    };
    const Who killer{"sm_junkyard_1", "Killer"}, thug{"hw_hub_1", "thug"};
    for (const Case& c : {Case{killer, false}, Case{killer, true}, Case{thug, false}, Case{thug, true}}) {
        const Who& who = c.who;
        CAPTURE(who.map);
        CAPTURE(c.hurt);
        game::Session session(gfs, {});
        session.start(who.map);
        sim::World& w = session.world();
        sim::Player& player = *w.player();
        game::NpcActions actions(gfs);
        game::NpcCombat combat(gfs);
        combat.reset(game::NavGraph::load(gfs, who.map));
        game::NpcReactions reactions;
        reactions.reset(combat.graph());
        std::mt19937 rng(3);
        using State = game::NpcReactions::State;
        const sim::EntityId id = w.find(who.name).front();
        if (w.entity(id)->hidden()) {
            w.fire_input(id, "ScriptUnhide", {}, player.id(), player.id());
        }
        REQUIRE_FALSE(w.entity(id)->hidden());
        REQUIRE(combat.armed(w, id));
        const formats::Vec3 at = w.entity(id)->position();
        bool placed = false;
        for (const float yaw : {0.0f, 1.57f, 3.14f, -1.57f}) {
            placed = placed || player.teleport(w, {at[0] + 60 * std::cos(yaw), at[1] + 60 * std::sin(yaw), at[2] + 8});
        }
        REQUIRE(placed);
        w.entity(id)->face(w, std::atan2(player.feet()[1] - at[1], player.feet()[0] - at[0]) * 57.29578f);
        w.advance(0.3);
        w.reactions().take();
        float t = 0;
        const auto step = [&] {
            t += 0.05f;
            w.advance(0.05);
            reactions.update(w, actions, combat, player, t, 0.05f, rng);
            combat.update(w, actions, player, t, rng);
            actions.update(w, t);
        };
        // The blow, as the game deals it: the damage, whose OnDamaged the
        // map fires, and with it what it makes of the one struck. Soaked to
        // nothing, none is fired.
        if (c.hurt) {
            REQUIRE_FALSE(w.hurt_npc(id, 1.0f, 0, player.id()));
        }
        combat.struck(w, id, player.id());
        reactions.struck(w, actions, combat, id, player.id(), t);
        for (int i = 0; i < (c.hurt ? 10 : 40); ++i) {
            step();
        }
        // Only the map's OnDamaged turns it to hate; facing the player, it
        // sees them and fights at once.
        CHECK(w.entity(id)->hates_player() == c.hurt);
        CHECK(combat.fighting(id) == c.hurt);
        CHECK(reactions.state(id) == (c.hurt ? State::None : State::Sheltering));
    }
}

TEST_CASE("Reactions integration: one that suspected the player fights at a blow of theirs") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    s.face(s.cop);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    float t = 0;
    w.criminal_act(2, -1, "test");
    w.advance(0.2);
    reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
    REQUIRE(reactions.state(s.cop) == game::NpcReactions::State::Suspicion);
    reactions.take_log();
    // (His baton arms him: its class strikes with the tire iron's attacks.)
    REQUIRE(w.entity(s.cop)->value("additionalequipment") == "item_w_baton");
    CHECK(combat.armed(w, s.cop));
    combat.struck(w, s.cop, s.player->id());
    CHECK_FALSE(combat.fighting(s.cop));
    reactions.struck(w, actions, combat, s.cop, s.player->id(), t);
    CHECK(combat.fighting(s.cop));
    const auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "patrol_cop attacks (struck, suspicious already)");
}

TEST_CASE("Reactions integration: FleeAndDie and ChangeSchedule: away, and gone once the player cannot see it") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    float t = 0;
    const sim::EntityId npc = s.pedestrian;
    using State = game::NpcReactions::State;
    const auto schedules = [&] {
        w.advance(0.01);
        for (const auto& c : w.take_schedules()) {
            CHECK(c.npc == npc);
            CHECK(reactions.schedule(w, actions, combat, c.npc, c.schedule, t, rng));
        }
    };
    const auto there = [&] { return w.entity(npc) && !w.entity(npc)->removed(); };
    w.fire_input(npc, "ChangeSchedule", "-", sim::kNoEntity, sim::kNoEntity); // None.
    schedules();
    CHECK(reactions.state(npc) == State::None);
    CHECK_FALSE(reactions.schedule(w, actions, combat, npc, "SCHED_TROIKA_SWAT_INSECTS", t, rng));
    w.fire_input(npc, "ChangeSchedule", "SCHED_TROIKA_FLEE_AND_COWER", sim::kNoEntity, sim::kNoEntity);
    schedules();
    CHECK(reactions.state(npc) == State::Fleeing);
    w.fire_input(npc, "ChangeSchedule", "SCHED_VCOP_WANDER_AND_VANISH", sim::kNoEntity, sim::kNoEntity);
    schedules();
    CHECK(reactions.state(npc) == State::Leaving);
    w.fire_input(npc, "FleeAndDie", "", sim::kNoEntity, sim::kNoEntity);
    schedules();
    CHECK(reactions.state(npc) == State::Fleeing);
    // In sight it only runs; at the end of a run out of sight, it goes. The
    // player steps out of its sight after 20 s.
    bool seen = true;
    for (int i = 0; i < 2400 && there(); ++i) {
        const formats::Vec3 at = w.entity(npc)->position();
        if (i == 400) {
            for (const formats::Vec3& node : combat.graph()->nodes()) {
                if (std::hypot(node[0] - at[0], node[1] - at[1]) < 2500.0f && s.player->teleport(w, node) &&
                    w.trace({at[0], at[1], at[2] + 64.0f}, s.player->eye(), {0, 0, 0}, {0, 0, 0},
                            sim::contents::Solid | sim::contents::Moveable, npc, s.player->id())
                            .fraction < 0.9f) {
                    break;
                }
            }
        }
        seen = w.trace({at[0], at[1], at[2] + 64.0f}, s.player->eye(), {0, 0, 0}, {0, 0, 0},
                       sim::contents::Solid | sim::contents::Moveable, npc, s.player->id())
                   .fraction >= 1.0f;
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
        if (there()) {
            CHECK(reactions.state(npc) == State::Fleeing);
        }
    }
    CHECK_FALSE(there());
    CHECK(t > 0.5f);
    CHECK_FALSE(seen);
}

TEST_CASE("Reactions integration: Faint knocks an NPC out: asleep for one to three minutes and then up again, "
          "and any blow meanwhile is its death") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    for (const bool struck : {false, true}) {
        Scene s(*game);
        sim::World& w = *s.w;
        game::NpcActions actions(s.gfs);
        game::NpcCombat combat(s.gfs);
        combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
        game::DisciplineVictims victims;
        const sim::EntityId npc = s.pedestrian;
        auto* n = dynamic_cast<sim::Npc*>(w.entity(npc));
        REQUIRE(n);
        CHECK_FALSE(n->one_hit_kill());
        w.fire_input(npc, "Faint", "", sim::kNoEntity, sim::kNoEntity);
        w.advance(0.01);
        const auto schedules = w.take_schedules();
        REQUIRE(schedules.size() == 1);
        CHECK(schedules[0].schedule == "SCHED_TROIKA_KNOCKOUT");
        float t = 0;
        REQUIRE(victims.schedule(w, actions, combat, npc, schedules[0].schedule, t));
        CHECK(n->one_hit_kill());
        CHECK(n->oblivious());
        CHECK(victims.held(npc));
        REQUIRE(actions.playing(npc));
        CHECK(actions.playing(npc)->activity == "ACT_SLEEP_FALL_INTO");
        const auto run = [&](float until) {
            while (t < until) {
                t += 0.1f;
                w.advance(0.1);
                victims.update(w, actions, combat, t);
                actions.update(w, t);
            }
        };
        run(30.0f);
        REQUIRE(actions.playing(npc));
        CHECK(actions.playing(npc)->activity == "ACT_SLEEP_IDLE");
        CHECK(n->one_hit_kill());
        if (struck) {
            // A blow that would not kill it (one point): it dies of it at once.
            REQUIRE_FALSE(sim::dead(*w.character(npc)));
            CHECK(w.hurt_npc(npc, 1.0f, 0, s.player->id()));
            CHECK(sim::dead(*w.character(npc)));
            continue;
        }
        // Asleep the first minute whatever the draw; up within three and a little (its getting up and its daze).
        run(59.0f);
        CHECK(actions.playing(npc)->activity == "ACT_SLEEP_IDLE");
        float woke = -1;
        while (t < 240.0f && woke < 0) {
            run(t + 0.5f);
            if (!n->one_hit_kill()) {
                woke = t;
            }
        }
        CHECK(woke > 60.0f);
        CHECK(woke < 200.0f);
        CHECK_FALSE(victims.held(npc));
        CHECK_FALSE(n->oblivious());
        CHECK_FALSE(sim::dead(*w.character(npc)));
        // And a blow is a blow again: it does not die of one point.
        CHECK_FALSE(w.hurt_npc(npc, 1.0f, 0, s.player->id()));
        CHECK_FALSE(sim::dead(*w.character(npc)));
    }
}

TEST_CASE("Doors integration: an NPC told AllowOpenDoors 0 has no door opened for it, and 1 gives it back") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    const sim::EntityId npc = s.pedestrian;
    // A door of the map that opens for it.
    sim::Entity* door = nullptr;
    for (const char* cls : {"func_door_rotating", "func_door"}) {
        for (const sim::EntityId id : w.find_by_class(cls)) {
            sim::Entity* d = w.entity(id);
            if (!door && d && !d->removed() && d->open_for(w, npc)) {
                door = d;
            }
        }
    }
    REQUIRE(door);
    w.advance(0.1);
    w.fire_input(npc, "AllowOpenDoors", "0", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.01);
    CHECK_FALSE(door->open_for(w, npc));
    CHECK(door->open_for(w, s.cop)); // Another NPC's as before.
    w.fire_input(npc, "AllowOpenDoors", "1", sim::kNoEntity, sim::kNoEntity);
    w.advance(0.01);
    CHECK(door->open_for(w, npc));
    // SetFallToGround is taken and changes nothing (as in the original).
    CHECK(w.fire_input(npc, "SetFallToGround", "0", sim::kNoEntity, sim::kNoEntity));
}

TEST_CASE("Actions integration: SetMovementMultiplier slows an NPC's walk, and 1 sets it back") {
    const auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    game::NpcActions actions(s.gfs);
    const float speed = actions.ground_speed(w, s.pedestrian, "ACT_WALK");
    REQUIRE(speed > 10.0f);
    const auto set = [&](const char* v) {
        w.fire_input(s.pedestrian, "SetMovementMultiplier", v, sim::kNoEntity, sim::kNoEntity);
        w.advance(0.01);
        return actions.ground_speed(w, s.pedestrian, "ACT_WALK");
    };
    CHECK(set("0.5") == doctest::Approx(speed * 0.5f));
    CHECK(set("-1") == doctest::Approx(speed));
    CHECK(set("2") == doctest::Approx(speed * 2));
    CHECK(set("1") == doctest::Approx(speed));
}

TEST_CASE("Actions integration: a Sabbat gunman moves three times as fast, by its own Celerity") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    vfs::GameFileSystem gfs(*dir);
    game::Session session(gfs, {});
    session.start("la_bradbury_2");
    sim::World& w = session.world();
    const auto gunmen = w.find("f1_r_celerity_2");
    REQUIRE(gunmen.size() == 1);
    const sim::EntityId id = gunmen.front();
    REQUIRE(game::sabbat_gunman_class(w.entity(id)->classname()));
    game::NpcActions actions(gfs);
    // Another NPC of its model and gun, of a common class.
    sim::EntityId plain = sim::kNoEntity;
    for (sim::EntityId i = 0; i < w.entity_count(); ++i) {
        const sim::Entity* e = w.entity(i);
        if (e && w.character(i) && e->value("model") == w.entity(id)->value("model") &&
            !game::sabbat_gunman_class(e->classname())) {
            plain = i;
            break;
        }
    }
    REQUIRE(plain != sim::kNoEntity);
    w.entity(plain)->set_value("additionalequipment", std::string(w.entity(id)->value("additionalequipment")));
    for (const char* a : {"ACT_WALK", "ACT_RUN"}) {
        const float pace = actions.ground_speed(w, plain, a);
        REQUIRE(pace > 10.0f);
        CHECK(actions.ground_speed(w, id, a) == doctest::Approx(pace * 3.0f));
    }
    // Running, its animation as much faster; standing, its own pace, and the
    // loop kept as it is meanwhile.
    REQUIRE(actions.loop(w, id, "ACT_RUN", 1.0f));
    CHECK(actions.own_pace(id) == 3.0f);
    CHECK(actions.playing(id)->rate == doctest::Approx(3.0f));
    const auto number = actions.playing(id)->number;
    REQUIRE(actions.loop(w, id, "ACT_RUN", 1.1f));
    CHECK(actions.playing(id)->number == number);
    REQUIRE(actions.loop(w, id, "ACT_IDLE", 1.2f));
    CHECK(actions.own_pace(id) == 1.0f);
    CHECK(actions.playing(id)->rate == doctest::Approx(1.0f));
    REQUIRE(actions.loop(w, plain, "ACT_RUN", 1.0f));
    CHECK(actions.own_pace(plain) == 1.0f);
    // The Lasombra's DisableCover: the moment it may seek cover again.
    const auto shadows = w.find("Lasombra_2");
    REQUIRE(shadows.size() == 1);
    const auto off = [&] { return std::atof(std::string(w.entity(shadows.front())->value("cover_off_until")).c_str()); };
    w.fire_input(shadows.front(), "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity); // (A hidden one takes no other input.)
    CHECK(w.fire_input(shadows.front(), "DisableCover", "100", sim::kNoEntity, sim::kNoEntity));
    w.advance(0.01);
    CHECK(off() == doctest::Approx(w.time() + 100.0).epsilon(0.001));
    CHECK(w.fire_input(shadows.front(), "DisableCover", "0", sim::kNoEntity, sim::kNoEntity));
    w.advance(0.01);
    CHECK(off() <= w.time() + 1e-3);
}

TEST_CASE("Noises: their classes, and whose an NPC's investigate_mode looks into") {
    using sim::Disposition;
    using sim::NoiseClass;
    using sim::NoiseType;
    CHECK(sim::noise_class(NoiseType::PlayerFootstepWalk) == NoiseClass::Player);
    CHECK(sim::noise_class(NoiseType::PlayerJump) == NoiseClass::Player);
    CHECK(sim::noise_class(NoiseType::PlayerGunshotPistol) == NoiseClass::Combat);
    CHECK(sim::noise_class(NoiseType::Explosion) == NoiseClass::Combat);
    CHECK(sim::noise_class(NoiseType::BulletImpact) == NoiseClass::BulletImpact);
    CHECK(sim::noise_class(NoiseType::MeleeImpact) == NoiseClass::BulletImpact);
    CHECK(sim::noise_class(NoiseType::PlayerAggressiveFeed) == NoiseClass::Danger);
    CHECK(sim::noise_class(NoiseType::NpcTakeDamage) == NoiseClass::Danger);
    CHECK(sim::noise_class(NoiseType::NpcFlee) == NoiseClass::Danger);
    CHECK(sim::noise_class(NoiseType::DoorNormal) == NoiseClass::World);
    CHECK(sim::noise_class(NoiseType::PhysicsLoud) == NoiseClass::World);
    // 0 never; 1 a hated player; 2 a non-neutral player; 3 any player; 4
    // anyone hated; 5 anyone non-neutral; 6 anyone.
    CHECK_FALSE(sim::investigate_mode_allows(0, true, Disposition::Hate));
    CHECK(sim::investigate_mode_allows(1, true, Disposition::Hate));
    CHECK_FALSE(sim::investigate_mode_allows(1, true, Disposition::Fear));
    CHECK_FALSE(sim::investigate_mode_allows(1, false, Disposition::Hate));
    CHECK(sim::investigate_mode_allows(2, true, Disposition::Fear));
    CHECK(sim::investigate_mode_allows(2, true, Disposition::Like));
    CHECK_FALSE(sim::investigate_mode_allows(2, true, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(3, true, Disposition::Neutral));
    CHECK_FALSE(sim::investigate_mode_allows(3, false, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(4, false, Disposition::Hate));
    CHECK_FALSE(sim::investigate_mode_allows(4, true, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(5, false, Disposition::Like));
    CHECK_FALSE(sim::investigate_mode_allows(5, false, Disposition::Neutral));
    CHECK(sim::investigate_mode_allows(6, false, Disposition::Neutral));
    CHECK_FALSE(sim::investigate_mode_allows(7, true, Disposition::Hate));
}

namespace {

// The player's footsteps where it stands, as its own noise.
void footstep(sim::World& w, const sim::Player& player) {
    const formats::Vec3 feet = player.feet();
    w.make_noise(sim::NoiseType::PlayerFootstepWalk, {feet[0], feet[1], feet[2] + 36.0f}, player.id());
}

// Runs the scene `seconds` on, the reactions with it.
void run(Scene& s, game::NpcActions& actions, game::NpcCombat& combat, game::NpcReactions& reactions, float& t,
         float seconds, std::mt19937& rng) {
    for (float end = t + seconds; t < end - 1e-4f;) {
        t += 0.05f;
        s.w->advance(0.05);
        reactions.update(*s.w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(*s.w, t);
    }
}

} // namespace

TEST_CASE("Reactions integration: noises heard, the alert level rising from a turn to a step to a walk") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    sim::Entity* ped = w.entity(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(5);
    float t = 0;
    using State = game::NpcReactions::State;
    using Errand = game::NpcReactions::Errand;
    // As shipped (investigate_mode 4, neutral to the player, no looking
    // around): its footsteps are no business of its.
    REQUIRE(ped->value("investigate_mode") == "4");
    ped->set_value("allow_alert_lookaround", "0");
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.3f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(reactions.alert_level(s.pedestrian) == 0);
    CHECK(reactions.take_log().empty());
    // Any player's (mode 3): the first noise turns it (alert 1).
    ped->set_value("investigate_mode", "3");
    const formats::Vec3 start = ped->position();
    const float start_yaw = ped->yaw();
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Alert);
    CHECK(reactions.alert_level(s.pedestrian) == 1);
    auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "pedestrian_male turns to a noise (alert 1)");
    // Its footsteps meanwhile are the same noise, looked into already.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    CHECK(reactions.alert_level(s.pedestrian) == 1);
    for (int i = 0; i < 80 && reactions.state(s.pedestrian) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
    }
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(std::hypot(ped->position()[0] - start[0], ped->position()[1] - start[1]) < 2.0f);
    // The second: two seconds' walk towards it (alert 2), a look around,
    // and back where it stood.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Investigating);
    CHECK(reactions.errand(s.pedestrian) == Errand::Step);
    CHECK(reactions.alert_level(s.pedestrian) == 2);
    CHECK(reactions.take_log().back() == "pedestrian_male steps towards a noise (alert 2)");
    const formats::Vec3 player_at = s.player->feet();
    const float before = std::hypot(start[0] - player_at[0], start[1] - player_at[1]);
    float nearest = before;
    for (int i = 0; i < 600 && reactions.state(s.pedestrian) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
        const formats::Vec3 at = ped->position();
        nearest = std::min(nearest, std::hypot(at[0] - player_at[0], at[1] - player_at[1]));
    }
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(nearest < before - 20.0f);
    CHECK(std::hypot(ped->position()[0] - start[0], ped->position()[1] - start[1]) < 8.0f);
    CHECK(std::abs(std::remainder(ped->yaw() - start_yaw, 360.0f)) < 6.0f);
    // The third: all the way (alert 3, heightened), the player having moved
    // off; it ends within 20 units of where the noise was.
    footstep(w, *s.player);
    const formats::Vec3 noise_at = s.player->feet();
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Investigating);
    CHECK(reactions.errand(s.pedestrian) == Errand::Sound);
    CHECK(reactions.alert_level(s.pedestrian) == game::NpcReactions::kHeightened);
    CHECK(reactions.take_log().back() == "pedestrian_male investigates a noise (alert 3)");
    // Neutral, it is after no one; one that hates the player is.
    CHECK_FALSE(reactions.searching(w));
    const std::string reaction(ped->value("player_reaction"));
    ped->set_value("player_reaction", "D_HT 5");
    CHECK(reactions.searching(w));
    ped->set_value("player_reaction", reaction);
    const bool moved_off = s.player->teleport(w, {noise_at[0] + 120.0f, noise_at[1], noise_at[2]}) ||
                           s.player->teleport(w, {noise_at[0] - 120.0f, noise_at[1], noise_at[2]}) ||
                           s.player->teleport(w, {noise_at[0], noise_at[1] + 120.0f, noise_at[2]});
    REQUIRE(moved_off);
    float closest = 1e9f;
    for (int i = 0; i < 800 && reactions.state(s.pedestrian) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
        const formats::Vec3 at = ped->position();
        closest = std::min(closest, std::hypot(at[0] - noise_at[0], at[1] - noise_at[1]));
    }
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(closest <= 21.0f);
    CHECK(std::hypot(ped->position()[0] - start[0], ped->position()[1] - start[1]) < 12.0f);
    // Heightened it stays: the next noise is a walk again.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    CHECK(reactions.errand(s.pedestrian) == Errand::Sound);
    CHECK(reactions.alert_level(s.pedestrian) == 3);
}

TEST_CASE("Reactions integration: a noise heard while held or talked to is not acted on once that is over") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    sim::Entity* ped = w.entity(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(5);
    float t = 0;
    using State = game::NpcReactions::State;
    ped->set_value("allow_alert_lookaround", "0");
    ped->set_value("investigate_mode", "3"); // Any player's noise.
    bool held = true;
    reactions.set_skip([&](sim::EntityId id) { return held && id == s.pedestrian; });
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.3f, rng);
    const sim::Awareness* a = w.perception().awareness(s.pedestrian);
    REQUIRE(a);
    REQUIRE(a->heard_at >= 0); // It heard it.
    CHECK(reactions.state(s.pedestrian) == State::None);
    held = false;
    run(s, actions, combat, reactions, t, 1.0f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(reactions.alert_level(s.pedestrian) == 0);
    // Free, the next one turns it.
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    CHECK(reactions.state(s.pedestrian) == State::Alert);
}

// Prelude II's security guard walked on to a footstep he had heard through
// the talk with him and the script after it (the owner's report, 2026-12-31).
TEST_CASE("Reactions integration: one that fled the player it was made to fear fights at once when roused") {
    // (The Chiropteran Marauder's minions, scared off for each of his
    // attacks: docs/scripting/sheriff.md.)
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*dir);
    sim::World& w = *s.w;
    s.face(s.cop);
    sim::Entity* cop = w.entity(s.cop);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    float t = 0;
    using State = game::NpcReactions::State;
    // Roused while it fears them still: nothing.
    cop->set_value("player_reaction", "D_FR 10");
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.cop) == State::Fleeing);
    reactions.rouse(w, actions, combat, s.cop, t);
    CHECK(reactions.state(s.cop) == State::Fleeing);
    CHECK_FALSE(combat.fighting(s.cop));
    // Hating them again.
    cop->set_value("player_reaction", "D_HT 10");
    reactions.rouse(w, actions, combat, s.cop, t);
    CHECK(reactions.state(s.cop) == State::None);
    CHECK(combat.fighting(s.cop));
    run(s, actions, combat, reactions, t, 1.0f, rng);
    CHECK(reactions.state(s.cop) == State::None);
    CHECK(combat.fighting(s.cop));
    // Scared off again in the midst of its fight: it leaves it and runs.
    reactions.scare(w, actions, combat, s.cop, t);
    CHECK(combat.fighting(s.cop)); // (Not one that hates them.)
    cop->set_value("player_reaction", "D_FR 10");
    reactions.scare(w, actions, combat, s.cop, t);
    CHECK(reactions.state(s.cop) == State::Fleeing);
    CHECK_FALSE(combat.fighting(s.cop));
    CHECK(sim::player_disposition(*cop) == sim::Disposition::Fear);
    run(s, actions, combat, reactions, t, 0.5f, rng);
    CHECK(reactions.state(s.cop) == State::Fleeing);
    cop->set_value("player_reaction", "D_HT 10");
    reactions.rouse(w, actions, combat, s.cop, t);
    CHECK(combat.fighting(s.cop));
}

TEST_CASE("Reactions integration: a talk or a script ends the way to a noise, and one that fears the player runs at "
          "their sight") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    sim::Entity* ped = w.entity(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(5);
    float t = 0;
    using State = game::NpcReactions::State;
    ped->set_value("allow_alert_lookaround", "0");
    ped->set_value("investigate_mode", "3"); // Any player's noise.
    bool taken = false;
    reactions.set_skip([&](sim::EntityId id) { return taken && id == s.pedestrian; });
    reactions.set_taken([&](sim::EntityId id, State state) {
        return taken && id == s.pedestrian && state != State::Fleeing && state != State::Cowering;
    });
    footstep(w, *s.player);
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.pedestrian) == State::Alert);
    // Taken: it is let go, not taken up again after, and its alert is over.
    taken = true;
    run(s, actions, combat, reactions, t, 0.1f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
    const formats::Vec3 stood = ped->position();
    // Made to fear the player meanwhile: that waits for the end of it.
    w.fire_input(s.pedestrian, "SetRelationship", "player D_FR 10", sim::kNoEntity, sim::kNoEntity);
    run(s, actions, combat, reactions, t, 0.5f, rng);
    REQUIRE(sim::player_disposition(*ped) == sim::Disposition::Fear);
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(std::hypot(ped->position()[0] - stood[0], ped->position()[1] - stood[1]) < 1.0f);
    reactions.take_log();
    taken = false;
    REQUIRE(w.perception().awareness(s.pedestrian)->sees);
    run(s, actions, combat, reactions, t, 0.1f, rng);
    CHECK(reactions.state(s.pedestrian) == State::Fleeing);
    CHECK(reactions.take_log().back() == "pedestrian_male flees (afraid of the player)");
    for (int i = 0; i < 40 && reactions.state(s.pedestrian) != State::Cowering; ++i) {
        run(s, actions, combat, reactions, t, 0.5f, rng);
    }
    CHECK(reactions.state(s.pedestrian) == State::Cowering);
    // Its fear over, it gets up in the end, and is not frightened anew.
    ped->set_value("player_reaction", "D_NU 0");
    run(s, actions, combat, reactions, t, 26.0f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
}

TEST_CASE("Reactions integration: a gunshot heard is heightened at once and run to; no_alert_state hears nothing") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.cop);
    sim::Entity* cop = w.entity(s.cop);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(9);
    float t = 0;
    using State = game::NpcReactions::State;
    // The patrol cop as shipped: investigate_mode 0 (never), the combat mode
    // 6 (anyone), looking around allowed.
    REQUIRE(cop->value("investigate_mode") == "0");
    REQUIRE(cop->value("investigate_mode_combat") == "6");
    const formats::Vec3 feet = s.player->feet();
    w.make_noise(sim::NoiseType::PlayerGunshotPistol, {feet[0], feet[1], feet[2] + 60.0f}, s.player->id());
    run(s, actions, combat, reactions, t, 0.2f, rng);
    REQUIRE(reactions.state(s.cop) == State::Investigating);
    CHECK(reactions.errand(s.cop) == game::NpcReactions::Errand::Sound);
    CHECK(reactions.alert_level(s.cop) == game::NpcReactions::kHeightened);
    CHECK(reactions.take_log().back() == "patrol_cop investigates a noise (alert 3, at a run)");
    // Footsteps now: a mode of 0 never looks into them. Looking around is
    // the idle schedule's roll (NpcBodies), not a noise's.
    for (int i = 0; i < 800 && reactions.state(s.cop) != State::None; ++i) {
        run(s, actions, combat, reactions, t, 0.05f, rng);
    }
    REQUIRE(reactions.state(s.cop) == State::None);
    for (int i = 0; i < 10; ++i) {
        footstep(w, *s.player);
        run(s, actions, combat, reactions, t, 1.0f, rng);
    }
    CHECK(reactions.state(s.cop) == State::None);
    reactions.look_around(w, actions, s.cop, t, rng);
    CHECK(reactions.state(s.cop) == State::LookAround);
    CHECK(reactions.take_log().back() == "patrol_cop looks around");
    CHECK(reactions.alert_level(s.cop) == game::NpcReactions::kHeightened); // Unchanged by a look.
    // no_alert_state: deaf to it all.
    sim::Entity* ped = w.entity(s.pedestrian);
    ped->set_value("investigate_mode", "6");
    ped->set_value("no_alert_state", "1");
    s.face(s.pedestrian);
    w.make_noise(sim::NoiseType::PlayerGunshotPistol, s.player->feet(), s.player->id());
    run(s, actions, combat, reactions, t, 0.3f, rng);
    CHECK(reactions.state(s.pedestrian) == State::None);
    CHECK(reactions.alert_level(s.pedestrian) == 0);
}

namespace {

// sm_warehouse_1's office thug whose OnUnknownVisionPlayer sharpens the
// others' senses (perception_office_thugs): it hates the player, looks into
// any player (investigate_mode 3), and never lets one be (full_investigate).
// Its sight shortened to 200 units to fit the room (an unknown from 140),
// the player in the light at 180, before its eyes.
struct Office {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World* w = nullptr;
    sim::Player* player = nullptr;
    sim::EntityId thug = sim::kNoEntity;
    sim::Entity* e = nullptr;
    float seek = 0;
    explicit Office(const std::filesystem::path& game) : gfs(game), session(gfs, {}) {
        session.start("sm_warehouse_1");
        w = &session.world();
        player = w->player();
        REQUIRE(player);
        const auto thugs = w->find("Office_Thugs_JDA");
        REQUIRE_FALSE(thugs.empty());
        thug = thugs.front();
        e = w->entity(thug);
        REQUIRE(e->value("investigate_mode") == "3");
        REQUIRE(e->value("full_investigate") == "1");
        w->fire_input(thug, "TweakParam", "VISION 200", sim::kNoEntity, sim::kNoEntity);
        seek = sim::npc_senses(session.rules(), *e).seek;
        REQUIRE(seek == 200.0f);
        w->perception().set_player_light(1.0f);
        const formats::Vec3 at = e->position();
        float toward = -1;
        for (const float yaw : {90.0f, 0.0f, 180.0f, 270.0f, 45.0f, 135.0f, 225.0f, 315.0f}) {
            const float r = yaw / 57.29578f;
            const formats::Vec3 to{at[0] + 0.9f * seek * std::cos(r), at[1] + 0.9f * seek * std::sin(r), at[2]};
            const sim::Trace clear = w->trace({at[0], at[1], at[2] + 56}, {to[0], to[1], to[2] + 40}, {0, 0, 0},
                                              {0, 0, 0}, sim::contents::Solid | sim::contents::Moveable, thug);
            if (clear.fraction == 1.0f && player->teleport(*w, to)) {
                toward = yaw;
                break;
            }
        }
        REQUIRE(toward >= 0);
        e->face(*w, toward);
    }
    float distance() const {
        const formats::Vec3 a = e->position(), b = player->feet();
        return std::hypot(a[0] - b[0], a[1] - b[1]);
    }
};

} // namespace

TEST_CASE("Reactions integration: the player seen far off is an unknown: OnUnknownVisionPlayer, a look, the walk "
          "over, and a sighting only from near") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Office o(*game);
    sim::World& w = *o.w;
    const sim::EntityId thug = o.thug;
    const float seek = o.seek;
    const sim::EntityId other = w.find("thug_s_office_1").front();
    CHECK(sim::npc_senses(o.session.rules(), *w.entity(other)).seek != 3000.0f);
    game::NpcActions actions(o.gfs);
    game::NpcCombat combat(o.gfs);
    combat.reset(game::NavGraph::load(o.gfs, "sm_warehouse_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    using State = game::NpcReactions::State;
    using Errand = game::NpcReactions::Errand;
    float t = 0;
    std::mt19937 rng(3);
    const auto run = [&](float seconds) {
        for (float end = t + seconds; t < end - 1e-4f;) {
            t += 0.05f;
            w.advance(0.05);
            reactions.update(w, actions, combat, *o.player, t, 0.05f, rng);
            actions.update(w, t);
        }
    };
    run(0.3f);
    // Seen beyond 70% of its sight: an unknown, no sighting.
    const sim::Awareness* a = w.perception().awareness(thug);
    REQUIRE(a);
    CHECK(a->unknown);
    CHECK_FALSE(a->sees);
    CHECK(a->seen_at < 0);
    // The output fired (the others' sight raised to 3000), and it looks
    // into it: stopped, turned to it, then on its way.
    w.advance(0.1);
    CHECK(sim::npc_senses(o.session.rules(), *w.entity(other)).seek == 3000.0f);
    REQUIRE(reactions.state(thug) == State::Investigating);
    CHECK(reactions.errand(thug) == Errand::Sight);
    auto log = reactions.take_log();
    REQUIRE_FALSE(log.empty());
    CHECK(log.back() == "Office_Thugs_JDA sees something far off and looks into it");
    const float before = o.distance();
    CHECK(before > 0.7f * seek);
    // It walks over; from within 70% it sees the player for what it is.
    bool seen = false;
    for (int i = 0; i < 200 && !seen; ++i) {
        run(0.05f);
        seen = w.perception().awareness(thug)->sees;
    }
    REQUIRE(seen);
    CHECK(o.distance() < before - 10.0f);
    CHECK(o.distance() <= 0.7f * seek + 24.0f);
    CHECK_FALSE(w.perception().awareness(thug)->unknown);
}

TEST_CASE("Reactions integration: an unknown seen is let be half the first times, until it comes nearer") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    using State = game::NpcReactions::State;
    using Errand = game::NpcReactions::Errand;
    // Without full_investigate. (A new world each time: its first sighting.)
    int let_be = 0, looked_into = 0;
    for (unsigned seed = 1; seed <= 8; ++seed) {
        Office o(*game);
        sim::World& w = *o.w;
        o.e->set_value("full_investigate", "0");
        game::NpcActions actions(o.gfs);
        game::NpcCombat combat(o.gfs);
        combat.reset(game::NavGraph::load(o.gfs, "sm_warehouse_1"));
        game::NpcReactions reactions;
        reactions.reset(combat.graph());
        std::mt19937 rng(seed);
        float t = 0;
        const auto run = [&](float seconds) {
            for (float end = t + seconds; t < end - 1e-4f;) {
                t += 0.05f;
                w.advance(0.05);
                reactions.update(w, actions, combat, *o.player, t, 0.05f, rng);
                actions.update(w, t);
            }
        };
        run(0.3f);
        if (reactions.state(o.thug) == State::Investigating) {
            ++looked_into;
            continue;
        }
        ++let_be;
        // A look and its line, and as it was.
        REQUIRE(reactions.state(o.thug) == State::Alert);
        CHECK(reactions.take_log().back() == "Office_Thugs_JDA sees something far off and lets it be");
        const formats::Vec3 stood = o.e->position();
        run(4.0f);
        CHECK(reactions.state(o.thug) == State::None);
        CHECK(std::hypot(o.e->position()[0] - stood[0], o.e->position()[1] - stood[1]) < 2.0f);
        CHECK(w.perception().awareness(o.thug)->unknown);
        CHECK_FALSE(w.perception().awareness(o.thug)->sees);
        if (let_be > 1) {
            continue;
        }
        // The player coming nearer at more than 20 units a second, once its
        // timer (5 to 10 s) is past: looked into after all.
        run(7.0f);
        CHECK(reactions.state(o.thug) == State::None);
        const formats::Vec3 feet = o.player->feet();
        const float d = std::hypot(stood[0] - feet[0], stood[1] - feet[1]);
        o.player->set_velocity({(stood[0] - feet[0]) / d * 30.0f, (stood[1] - feet[1]) / d * 30.0f, 0});
        reactions.update(w, actions, combat, *o.player, t, 0.05f, rng);
        CHECK(reactions.state(o.thug) == State::Investigating);
        CHECK(reactions.errand(o.thug) == Errand::Sight);
    }
    MESSAGE("first sightings let be: " << let_be << " of 8");
    CHECK(let_be >= 1);
    CHECK(looked_into >= 1);
}
