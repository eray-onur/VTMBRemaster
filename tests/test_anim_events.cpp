#include "openbl/anim/animation.hpp"
#include "openbl/game/anim_events.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl;

TEST_CASE("Animation events: those crossed as the cycle moves, wrapping when it loops") {
    formats::MdlSequence seq;
    seq.events = {{0.0f, 1, 0, "start"}, {0.25f, 2, 0, "quarter"}, {0.5f, 3, 0, "half"}, {1.0f, 4, 0, "end"}};
    std::vector<int> ids;
    const auto take = [&](const formats::MdlEvent& ev) { ids.push_back(ev.id); };
    anim::events_between(seq, 0.0f, 0.3f, false, take);
    CHECK(ids == std::vector<int>{2}); // (0, 0.3]: not the one at 0.
    ids.clear();
    anim::events_between(seq, 0.3f, 1.0f, false, take);
    CHECK(ids == std::vector<int>{3, 4});
    ids.clear();
    anim::events_between(seq, 0.4f, 0.4f, false, take);
    CHECK(ids.empty());
    // A loop wrapping from 0.9 to 0.1: the end, then the start.
    ids.clear();
    anim::events_between(seq, 0.9f, 0.1f, true, take);
    CHECK(ids == std::vector<int>{4, 1});
    // Not looping and going backwards (restarted): nothing.
    ids.clear();
    anim::events_between(seq, 0.9f, 0.1f, false, take);
    CHECK(ids.empty());
}

TEST_CASE("Animation events: what each asks of the game") {
    using Kind = game::AnimEventAction::Kind;
    const auto none = [](const std::string&) { return false; };
    const auto sexed = [](const std::string& path) { return path.find("/male/") != std::string::npos; };
    formats::MdlFile model;
    model.bones = {{"Bip01", -1}, {"Bip01 Head", 0}};
    formats::MdlAttachment mouth;
    mouth.name = "mouth";
    mouth.bone = 1;
    model.attachments = {mouth};

    auto a = game::anim_event_action(5118, "Bip01 Neck;stealth_knife_emitter", &model, false, none);
    CHECK(a.kind == Kind::Particles);
    CHECK(a.name == "stealth_knife_emitter");
    CHECK(a.bone == "Bip01 Neck");
    a = game::anim_event_action(5116, "CigSmoke_CIGINHALE_Emitter", &model, false, none);
    CHECK(a.kind == Kind::Particles);
    CHECK(a.name == "CigSmoke_CIGINHALE_Emitter");
    CHECK(a.bone == "Bip01 Head"); // The mouth's bone.
    a = game::anim_event_action(5116, "x", nullptr, false, none);
    CHECK(a.bone.empty());
    a = game::anim_event_action(5120, "Sledgehammer_Pound_emitter", &model, false, none);
    CHECK(a.kind == Kind::WeaponPound); // At the weapon's slampoint, never the body's place.
    CHECK(a.name == "Sledgehammer_Pound_emitter");

    a = game::anim_event_action(4100, "models/items/cards/cards_left_hold", &model, false, none);
    CHECK(a.kind == Kind::OrnamentOn);
    CHECK(a.path == "models/items/cards/cards_left_hold.mdl");
    a = game::anim_event_action(4102, "models/items/Cigarette/Cigarette", &model, true, none);
    CHECK(a.path == "models/items/Cigarette/Cigarette_female.mdl");
    a = game::anim_event_action(4102, "models/scenery/misc/wineglass/wineglass.mdl", &model, false, none);
    CHECK(a.path == "models/scenery/misc/wineglass/wineglass_male.mdl");
    a = game::anim_event_action(4101, "", &model, false, none);
    CHECK(a.kind == Kind::OrnamentOff);

    a = game::anim_event_action(4150, "Cough", &model, false, sexed);
    CHECK(a.kind == Kind::Sound);
    CHECK(a.path == "Interesting_places/male/Cough.wav");
    a = game::anim_event_action(4150, "Cough", &model, true, sexed);
    CHECK(a.path == "Interesting_places/Cough.wav"); // No female one: the common file.
    a = game::anim_event_action(5005, "Animalism/x.wav", &model, false, none);
    CHECK(a.kind == Kind::Sound);
    CHECK(a.path == "Animalism/x.wav");

    // Guns: the flash's attachment by the id's tens, the first the muzzle;
    // smoke with those ending in 1.
    a = game::anim_event_action(5001, "4", &model, false, none);
    CHECK(a.kind == Kind::MuzzleFlash);
    CHECK(a.attachment == 1);
    CHECK(a.smoke);
    a = game::anim_event_action(5003, "", &model, false, none);
    CHECK(a.attachment == 1);
    CHECK_FALSE(a.smoke);
    a = game::anim_event_action(5013, "", &model, false, none);
    CHECK(a.attachment == 2);
    CHECK_FALSE(a.smoke);
    a = game::anim_event_action(5021, "", &model, false, none);
    CHECK(a.attachment == 3);
    CHECK(a.smoke);
    CHECK(game::anim_event_action(5023, "", &model, false, none).attachment == 3);
    // The weapon's fire: 3030 to 3044 (submachinegun_attack's 3031).
    CHECK(game::anim_event_action(3031, "", &model, false, none).kind == Kind::WeaponFire);
    CHECK(game::anim_event_action(3030, "", &model, false, none).kind == Kind::WeaponFire);
    CHECK(game::anim_event_action(3044, "", &model, false, none).kind == Kind::WeaponFire);
    CHECK(game::anim_event_action(3029, "", &model, false, none).kind == Kind::None);
    CHECK(game::anim_event_action(3045, "", &model, false, none).kind == Kind::None);

    CHECK(game::anim_event_action(2050, "", &model, false, none).kind == Kind::None);
    CHECK(game::anim_event_action(4050, "Stealth_Kill", &model, false, none).kind == Kind::None);
}

TEST_CASE("Animation events integration: the sledgehammer pounds the ground, the fire axe with its moves does not") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::NpcActions actions(gfs);
    const auto slams = [&](const std::string& path) {
        const auto mdl = actions.model(path);
        REQUIRE(mdl);
        return std::any_of(mdl->attachments.begin(), mdl->attachments.end(),
                           [](const formats::MdlAttachment& a) { return formats::iequals(a.name, "slampoint"); });
    };
    CHECK(slams("models/weapons/sledgehammer/wield/w_m_sledgehammer.mdl"));
    CHECK(slams("models/weapons/sledgehammer/wield/w_f_sledgehammer.mdl"));
    CHECK_FALSE(slams("models/weapons/fire_axe/wield/w_m_fire_axe.mdl"));
    CHECK_FALSE(slams("models/weapons/fire_axe/wield/w_f_fire_axe.mdl"));
}

TEST_CASE("Animation events integration: the shipped models' events, by sequence") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::NpcActions actions(gfs);
    // The shared misc model: a cigarette lit, the smoke at the mouth, the
    // cellphone's ring, the drink can in a woman's hand.
    const auto misc = actions.model("models/character/shared/female/misc.mdl");
    REQUIRE(misc);
    // The attachments (mouth, eyes) are the character's own model's, not the
    // shared include's.
    const auto woman = actions.model("models/character/npc/common/citizen/female2/female_citizen_2.mdl");
    REQUIRE(woman);
    const auto find = [&](std::string_view label) -> const formats::MdlSequence* {
        for (const auto& s : misc->sequences) {
            if (formats::iequals(s.label, label)) {
                return &s;
            }
        }
        return nullptr;
    };
    const formats::MdlSequence* into = find("cigarette_Into");
    REQUIRE(into);
    std::vector<game::AnimEventAction> actions_seen;
    anim::events_between(*into, 0.0f, 1.0f, false, [&](const formats::MdlEvent& ev) {
        actions_seen.push_back(game::anim_event_action(ev.id, ev.options, woman.get(), true,
                                                       [&](const std::string& p) { return gfs.exists(p); }));
    });
    bool ornament = false, glow = false;
    for (const auto& a : actions_seen) {
        ornament = ornament || (a.kind == game::AnimEventAction::Kind::OrnamentOn &&
                                a.path == "models/items/Cigarette/Cigarette_female.mdl");
        glow = glow || (a.kind == game::AnimEventAction::Kind::Particles && a.name == "CigGlow_GlowStart_Emitter" &&
                        !a.bone.empty());
    }
    CHECK(ornament);
    CHECK(glow);
    CHECK(gfs.exists("models/items/cigarette/cigarette_female.mdl"));
    CHECK(gfs.exists("particles/CigGlow_GlowStart_Emitter.txt"));
    const formats::MdlSequence* ring = find("cellphone_into");
    REQUIRE(ring);
    bool rang = false;
    anim::events_between(*ring, 0.0f, 1.0f, false, [&](const formats::MdlEvent& ev) {
        const auto a = game::anim_event_action(ev.id, ev.options, woman.get(), true,
                                               [&](const std::string& p) { return gfs.exists(p); });
        rang = rang || (a.kind == game::AnimEventAction::Kind::Sound && a.path == "Interesting_places/cel_ring.wav");
    });
    CHECK(rang);
    // The .38's muzzle emitters, named by its item; the Brokk's unnamed (the default).
    const sim::Rules rules = sim::Rules::load(gfs);
    const auto& thirtyeight = rules.item_defs.at("item_w_thirtyeight");
    CHECK(thirtyeight.muzzle_flash == "W_ThirtyEight_Emitter");
    CHECK(thirtyeight.muzzle_smoke == "W_ThirtyEight_Emitter-Smoke");
    CHECK(thirtyeight.view_muzzle_flash == "W_ThirtyEight_Emitter");
    CHECK(rules.item_defs.at("item_w_glock_17c").muzzle_flash.empty());
    // A crossbow's given empty: its shots make no muzzle flash light; the
    // Glock's not given (the default emitter) and the .38's do.
    CHECK(rules.item_defs.at("item_w_crossbow").no_muzzle_flash);
    CHECK(rules.item_defs.at("item_w_throwing_star").no_muzzle_flash);
    CHECK_FALSE(rules.item_defs.at("item_w_glock_17c").no_muzzle_flash);
    CHECK_FALSE(thirtyeight.no_muzzle_flash);
    CHECK(gfs.exists("particles/W_ThirtyEight_Emitter.txt"));
    CHECK(gfs.exists("particles/MuzzleFlash_Emitter.txt"));
}

TEST_CASE("Animation events: shells and clips (6001-6004, 6011-6014)") {
    using openbl::game::ejection;
    // 6001-6004: "type count" at attachment id - 6000 (1 the first).
    auto e = ejection(6001, "0");
    REQUIRE(e);
    CHECK(e->attachment == 1);
    CHECK(e->type == 0);
    CHECK(e->count == 1);
    CHECK_FALSE(e->clip());
    e = ejection(6002, "2 3");
    REQUIRE(e);
    CHECK(e->attachment == 2);
    CHECK(e->type == 2);
    CHECK(e->count == 3);
    e = ejection(6003, "");
    REQUIRE(e);
    CHECK(e->type == 1); // Both 1 if not given.
    // 6011-6014: one of type `options` at attachment id - 6010.
    e = ejection(6013, "4");
    REQUIRE(e);
    CHECK(e->attachment == 3);
    CHECK(e->type == 4);
    CHECK(e->clip());
    // The Glock's clip (6) is refused, as EjectBrass refuses it; other ids are none.
    CHECK_FALSE(ejection(6013, "6"));
    CHECK_FALSE(ejection(6005, "0"));
    CHECK(openbl::game::ejection_model(3) == "models/weapons/ejection/clip_uzi.mdl");
    CHECK(openbl::game::ejection_sounds(2).front() == "weapons/ejection/drop_shotgun_shell_1.wav");
    CHECK(openbl::game::ejection_volume(2) == doctest::Approx(0.5f));
    CHECK(openbl::game::ejection_volume(4) == doctest::Approx(0.8f));
}
