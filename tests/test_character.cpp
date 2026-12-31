#include "character_rules.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/advancement.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/creation.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_art.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/game/barter.hpp"
#include "openbl/game/item_figures.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <iostream>

using namespace openbl;
using namespace openbl::sim;

TEST_CASE("Characters: a new character from a clan template") {
    const Rules rules = test::character_rules();
    const Character c = Character::from_template(rules, "Player_Malkavian", 0);
    CHECK(c.current("Clan") == 4); // The original's number for Malkavian.
    CHECK(c.current("Attrib_Order") == 4); // Mental_Social_Physical, through its name table.
    CHECK(c.current("Strength") == 2);
    CHECK(c.current("BloodPool") == 8);
    CHECK(c.current("Humanity") == 7);  // Not in the template: the stat's default.
    CHECK(c.current("Auspex") == 1);
    CHECK(c.current("Obfuscate") == -1); // Disciplines the clan lacks are unavailable.
    CHECK(c.current("Starting_Equipment") == 1);
    CHECK(c.money == 5);
    CHECK(c.items.at("item_w_fists") == 1);
    CHECK_FALSE(c.male());
    CHECK(Character::from_template(rules, "Player_Malkavian", 1).male());
    CHECK_THROWS_AS(Character::from_template(rules, "Player_Nobody", 1), std::invalid_argument);

    CHECK(clan_number("ventrue") == 8);
    CHECK(clan_name(2) == "Brujah");
    CHECK_FALSE(clan_number("Caitiff"));
}

TEST_CASE("Characters: fields by the original's keyvalue names, and limits") {
    const Rules rules = test::character_rules();
    Character c = Character::from_template(rules, "Player_Malkavian", 1);
    CHECK(c.field("clan") == 4);
    CHECK(c.field("auspex") == 1);
    CHECK(c.field("base_auspex") == 1);
    CHECK(c.field("computers") == 0); // Not "computer".
    CHECK(c.field("vhealth") == 0);   // The damage taken; "health" is what is left of it.
    CHECK_FALSE(c.field("times_talked"));
    CHECK(c.set_field("stealth", 3));
    CHECK(c.field("stealth") == 3);
    CHECK(c.field("base_stealth") == 0);
    CHECK(c.set_field("base_stealth", 2));
    CHECK(c.field("base_stealth") == 2);

    CHECK(c.add("Humanity", 5) == 10);   // The stat's maximum.
    CHECK(c.add("Masquerade", -1) == 0); // Its minimum.
    CHECK(c.add("BloodPool", 5) == 13);  // Past BloodPool_Max (10): it caps nothing,
    CHECK(c.add("BloodPool", 5) == 15);  // the stat's own Max does.
    CHECK(c.add("Experience", 250) == 250); // A range of 0..0 means unbounded.
}

TEST_CASE("Characters: the player's inputs, quests and experience awards") {
    const Rules rules = test::character_rules();
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"({ "classname" "worldspawn" })");
    RecordingScriptHost scripts;
    World world(bsp, &scripts);
    world.set_rules(&rules);
    world.set_player_character(Character::from_template(rules, "Player_Malkavian", 1));
    world.start();
    Player& player = world.spawn_player();
    Character& c = *player.character();
    CHECK(c.current("Clan") == 4);

    auto send = [&](std::string_view input, std::string_view parameter) {
        world.queue_input("!player", input, parameter, 0, kNoEntity, kNoEntity);
        world.advance(0);
    };
    send("MoneyAdd", "250");
    send("MoneyRemove", "5");
    CHECK(c.money == 250);
    send("MoneyRemove", "1000");
    CHECK(c.money == 0);
    send("ChangeMasqueradeLevel", "2");
    send("ChangeMasqueradeLevel", "-1");
    CHECK(c.current("Masquerade") == 1);
    send("HumanityAdd", "-1");
    CHECK(c.current("Humanity") == 6);
    send("Bloodloss", "3");
    send("Bloodgain", "1");
    CHECK(c.current("BloodPool") == 6);
    send("AwardExperience", "Museum04");
    send("AwardExperience", "Museum04"); // Each award pays once.
    send("AwardExperience", "NoSuchAward");
    CHECK(c.current("Experience") == 2);
    CHECK(world.stats().unhandled == 0);

    // Quests: a state reached the first time pays its experience (an award's
    // name, or a number) and money, and runs its event.
    CHECK(player.quest_state("knox") == 0);
    CHECK(player.set_quest(world, "Knox", 1));
    CHECK(player.quest_state("KNOX") == 1);
    CHECK(c.current("Experience") == 5);
    CHECK(c.quests_new.contains("Knox")); // Green in the journal, until seen.
    c.quests_new.clear();
    CHECK(player.set_quest(world, "Knox", 2));
    CHECK(c.quests_new.contains("Knox")); // A new state: new again.
    c.quests_new.clear();
    world.take_infobars();
    CHECK(player.set_quest(world, "Knox", 2));
    CHECK_FALSE(c.quests_new.contains("Knox")); // The same state: not,
    CHECK(world.take_infobars().empty());       // and nothing is said of it.
    CHECK(player.set_quest(world, "Knox", 6));  // A state it has not: let be.
    CHECK(player.quest_state("Knox") == 2);
    CHECK(world.take_infobars().empty());
    CHECK(c.current("Experience") == 45);
    CHECK(c.experience_hundredths == 3); // The 1 over each award, kept.
    CHECK(c.money == 100);
    world.advance(0);
    REQUIRE(scripts.calls.size() == 1);
    CHECK(scripts.calls[0].statement == "G.KnoxDone = 1");
    CHECK_FALSE(player.set_quest(world, "Nobody", 1));
    // Carson01 was paid through the quest, so awarding it again pays nothing.
    CHECK_FALSE(player.award_experience("Carson01"));
}

TEST_CASE("Characters: the game's rules, and a new Malkavian as the original saves one") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    CHECK(rules.stats.size() == 4);
    CHECK(rules.quests.size() == 62);
    CHECK(rules.experience.rows.size() == 167);
    CHECK(rules.item_names.size() == 216);
    CHECK(rules.item_names.contains("item_g_wallet"));
    CHECK(rules.name_tables.at("Gender") == std::vector<std::string>{"Female", "Male"});

    // Every quest state's experience award exists.
    std::size_t awards = 0, unknown = 0;
    for (const auto& q : rules.quests) {
        for (const auto& s : q.states) {
            if (!s.award_xp.empty()) {
                ++awards;
                unknown += std::atoi(s.award_xp.c_str()) <= 0 && !rules.experience_award(s.award_xp);
            }
        }
    }
    CHECK(awards == 139);
    CHECK(unknown == 0);

    // A female Malkavian fresh from character creation, as a tutorial save
    // holds her (before any points are spent): the clan's numbers, orders,
    // blood, generation, humanity, disciplines and starting kit.
    const Character malk = Character::from_template(rules, "Player_Malkavian", 0);
    CHECK(malk.current("Clan") == 4);
    CHECK(malk.current("Attrib_Order") == 4);
    CHECK(malk.current("Ability_Order") == 5);
    CHECK(malk.current("BloodPool") == 8);
    CHECK(malk.current("BloodPool_Max") == 10);
    CHECK(malk.current("Generation") == 10);
    CHECK(malk.current("Humanity") == 7);
    CHECK(malk.current("Max_Health") == 100);
    CHECK(malk.current("Level") == 1);
    CHECK(malk.current("Starting_Equipment") == 1);
    CHECK(malk.current("AutoLevel_Template") == -1);
    for (const char* d : {"Auspex", "Corpus_Vampirus", "Dementation", "Obfuscate"}) {
        CHECK(malk.current(d) == 1);
    }
    for (const char* d : {"Animalism", "Celerity", "Dominate", "Fortitude", "Potence", "Presence", "Protean",
                          "Thaumaturgy", "Blood_Healing"}) {
        CHECK(malk.current(d) == -1);
    }
    CHECK_FALSE(malk.male());
    std::cout << "characters: Malkavian starts with " << malk.money << " money and";
    for (const auto& [item, n] : malk.items) {
        std::cout << " " << item;
    }
    std::cout << "\n";

    // Every playable clan's template builds, with the original's clan number.
    int number = 2;
    for (const char* clan : {"Brujah", "Gangrel", "Malkavian", "Nosferatu", "Toreador", "Tremere", "Ventrue"}) {
        CHECK(Character::from_template(rules, std::string("Player_") + clan, 1).current("Clan") == number++);
    }
}

TEST_CASE("Character: the discipline the HUD shows, and its power's name") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // Footage of the original: a new Gangrel shows Animalism, "Nightwisp Ravens".
    const auto gangrel = sim::Character::from_template(rules, "Player_Gangrel", 1).shown_discipline();
    REQUIRE(gangrel);
    CHECK(gangrel->discipline == "Animalism");
    CHECK(gangrel->level == 1);
    CHECK(gangrel->name == "Nightwisp Ravens");
    // The power's own name (disciplinetgt_*.txt's Name) where the powers
    // are chosen, not strings.txt's "Bloodshot"; else the discipline's.
    const auto c = sim::Character::from_template(rules, "Player_Tremere", 1);
    CHECK(c.power_name("Thaumaturgy", 1) == "Blood Strike");
    CHECK(c.power_name("Thaumaturgy", 2) == "Purge");
    CHECK(c.power_name("Dominate", 2) == "BrainWipe");
    CHECK(c.power_name("Animalism", 5) == "Pestilence");
    CHECK(c.power_name("Dementation", 4) == "Berserk");
    CHECK(c.power_name("Protean", 1) == "Protean");
    CHECK(c.power_name("Celerity", 1) == "Celerity");
    CHECK(c.power_name("Corpus_Vampirus", 1) == "Blood Buff");
    // The five the player casts, then no more (the ones cast back are not
    // offered).
    CHECK(rules.discipline_power("Thaumaturgy", 5)->internal_name == "Thaumaturgy_Blood_Boil");
    CHECK(rules.discipline_power("Dominate", 6) == nullptr);
    CHECK(rules.discipline_power("Dominate", 0) == nullptr);
    // What the sheet tells of a discipline's dot: the level's heading and
    // text (HelpTextH<N>, HelpTextL<N>).
    const formats::StatDef* thaumaturgy = rules.stat("Thaumaturgy");
    REQUIRE(thaumaturgy);
    REQUIRE(thaumaturgy->level_help.size() == 5);
    REQUIRE(thaumaturgy->level_text.size() == 5);
    CHECK(thaumaturgy->level_help[1] == "Level 2: Purge");
    CHECK(thaumaturgy->level_text[1].starts_with("Activation Cost: 2 Blood. Enemies near your character"));
    CHECK(rules.stat("Strength")->level_text.empty());
    // Every clan shows one of its disciplines; Fortitude never.
    for (const char* clan : {"Brujah", "Gangrel", "Malkavian", "Nosferatu", "Toreador", "Tremere", "Ventrue"}) {
        CAPTURE(clan);
        const auto shown = sim::Character::from_template(rules, std::string("Player_") + clan, 1).shown_discipline();
        REQUIRE(shown);
        CHECK(shown->discipline != "Fortitude");
        CHECK_FALSE(shown->name.empty());
    }
}

TEST_CASE("Character screen data: quest regions and the clans' short texts") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    REQUIRE(rules.quest("Romero"));
    CHECK(rules.quest("Romero")->region == "hollywood");
    CHECK(rules.quest("Romero")->display_name == "You Only Die Once A Night");
    for (const auto& q : rules.quests) {
        CAPTURE(q.title);
        CHECK((q.region == "santamonica" || q.region == "downtown" || q.region == "hollywood" ||
               q.region == "chinatown"));
    }
    // clandoc000.txt names each player template twice: its stats, then a
    // text-only entry with the descriptions.
    const formats::CharTemplate* gangrel = nullptr;
    for (const auto& t : rules.templates) {
        if (t.template_name == "Player_Gangrel" && !t.short_description.empty()) {
            gangrel = &t;
        }
    }
    REQUIRE(gangrel);
    CHECK(gangrel->short_description == "+5 to Strength, Wits, and Stamina during Frenzy.");
    CHECK(gangrel->short_penalty == "-1 on all Frenzy checks.");
}

TEST_CASE("Item definitions: what the inventory shows of an item") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    CHECK(rules.item_defs.size() == rules.item_names.size());
    const auto& fists = rules.item_defs.at("item_w_fists");
    CHECK(fists.print_name == "Unarmed");
    CHECK(fists.description == "No weapon readied.");
    CHECK(fists.type == "weapon_melee hidden");
    CHECK_FALSE(fists.droppable);
    CHECK(fists.sprite == "hud/Inventory_Images/Weapons_Melee/Fists_sel");
    CHECK(fists.sprite_unselected == "hud/Inventory_Images/Weapons_Melee/Fists");
    CHECK(fists.sprite_width == 100.0f);
    CHECK(fists.sprite_height == 64.0f);
    const auto& cloth = rules.item_defs.at("item_a_lt_cloth");
    CHECK(cloth.print_name == "Light Clothing");
    CHECK(cloth.type == "armor");
    CHECK(cloth.sprite == "hud/Inventory_Images/Armors/BrujahF/Brujah_F_A0");
    // The wallet's pictures by the money carried: status0..3 (selected) and
    // their _s, from Wallet_Scale's 0, 1, 250, 750 (client.dll 0x1016ead0).
    const auto& wallet = rules.item_defs.at("item_g_wallet");
    CHECK(wallet.sprite.empty());
    REQUIRE(wallet.status_sprites.size() == 4);
    CHECK(wallet.status_sprites[0].first == "hud/Inventory_Images/General_Items/Money_0_SEL");
    CHECK(wallet.status_sprites[3].second == "hud/Inventory_Images/General_Items/Money_3");
    CHECK(rules.table("Wallet_Scale", 2) == 250.0f);
    CHECK(rules.table("Wallet_Scale", 3) == 750.0f);
    CHECK(rules.name_tables.at("UI_Wallet_Strings").at(2) == "Your wallet is empty, baby.");
}

TEST_CASE("Armour: worn, its Armor_Rating and Dexterity, its body; kept in saves") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // The index from the sprite's name; the effect from wield_effect.
    CHECK(rules.item_defs.at("item_a_lt_cloth").armor_index == 0);
    CHECK(rules.item_defs.at("item_a_hvy_cloth").armor_index == 1);
    CHECK(rules.item_defs.at("item_a_lt_leather").armor_index == 2);
    CHECK(rules.item_defs.at("item_a_hvy_leather").armor_index == 3);
    CHECK(rules.item_defs.at("item_a_body_armor").armor_index == 4);
    CHECK(rules.item_defs.at("item_w_fists").armor_index == -1);
    CHECK(rules.item_defs.at("item_a_lt_leather").wield_effect == "Item (Light Leather)");
    CHECK(rules.item_defs.at("item_a_lt_cloth").wield_effect.empty());
    // The kit's light clothing is worn from the start: nothing more.
    auto c = sim::Character::from_template(rules, "Player_Brujah", 1);
    CHECK(c.armor() == "item_a_lt_cloth");
    CHECK(c.armor_index() == 0);
    c.set("Dexterity", 3);
    const int dexterity = c.current("Dexterity");
    const std::size_t groups = c.effects().size();
    CHECK(c.current("Armor_Rating") == 0);
    const int lethal = c.trait("Soak_vs_Lethal_Kindred").value_or(-1);
    // Not carried: not worn.
    CHECK_FALSE(c.wear("item_a_lt_leather"));
    CHECK_FALSE(c.wear("item_w_fists"));
    // Light leather: Armor_Rating 2, Dexterity 1 less; the soak feats rise with it.
    ++c.items["item_a_lt_leather"];
    ++c.items["item_a_body_armor"];
    REQUIRE(c.wear("item_a_lt_leather"));
    CHECK(c.armor_index() == 2);
    CHECK(c.current("Armor_Rating") == 2);
    CHECK(c.current("Dexterity") == dexterity - 1);
    CHECK(c.trait("Soak_vs_Lethal_Kindred").value_or(-1) == lethal + 2);
    // Body armour in its place: 4 and 2 less; the body is the fifth.
    REQUIRE(c.wear("item_a_body_armor"));
    CHECK(c.current("Armor_Rating") == 4);
    CHECK(c.current("Dexterity") == dexterity - 2);
    CHECK(c.armor_index() == 4);
    CHECK(sim::template_field(rules, "Player_Brujah", "M_Body4") ==
          "models/character/pc/male/brujah/armor3/brujah_male_armor_3.mdl");
    // Saved and loaded: worn still, its effect in force once.
    formats::KvNode saved;
    c.save_state(saved);
    auto d = sim::Character::from_template(rules, "Player_Brujah", 1);
    d.load_state(saved);
    CHECK(d.armor() == "item_a_body_armor");
    CHECK(d.current("Armor_Rating") == 4);
    CHECK(std::count(d.effects().begin(), d.effects().end(), std::string("Item (Body Armor)")) == 1);
    // Back to the clothes: nothing.
    REQUIRE(d.wear("item_a_lt_cloth"));
    CHECK(d.current("Armor_Rating") == 0);
    CHECK(d.current("Dexterity") == dexterity);
    CHECK(d.effects().size() == groups);
}

TEST_CASE("Trait effect modifiers: the last one on a trait decides, with or without its percent sign") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(c.effect_value("BloodCost", "Thaumaturgy", 0) == 0);
    CHECK(c.damage_mod("BloodPool") == 0);
    // The test history: Thaumaturgy's BloodCost 2 and Damage 200%,
    // Fortitude's Duration 200 (no sign: still 200%), BloodPool's Damage -2.
    c.add_effect("History (TEST Discipline Mods)");
    CHECK(c.effect_value("BloodCost", "Thaumaturgy", 0) == 2);
    CHECK(c.effect_percent("Damage", "Thaumaturgy") == 200);
    CHECK(c.effect_percent("Duration", "Fortitude") == 200);
    CHECK(c.damage_mod("BloodPool") == -2);
    // Lowborn's Damage 2 after it: the last replaces, none adds (0x101f6e70).
    c.add_effect("History (Lowborn)");
    CHECK(c.damage_mod("BloodPool") == 2);
    c.remove_effect("History (Lowborn)");
    CHECK(c.damage_mod("BloodPool") == -2);
}

TEST_CASE("Occult items: each carried puts its equip effect in force; disciplines' and healing's percents") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    CHECK(rules.item_defs.at("item_p_occult_obfuscate").equip_effect == "Item (Occult Obfuscate)");
    CHECK(rules.item_defs.at("item_p_gargoyle_talisman").equip_effect.empty());
    CHECK(rules.equip_effects.contains("Item (Occult Long Durations)"));
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    const std::size_t groups = c.effects().size();
    const int dexterity = c.current("Dexterity");
    CHECK(c.effect_percent("Duration", "Celerity") == 100);
    // Carried: in force, once however often it is looked at.
    ++c.items["item_p_occult_dexterity"];
    ++c.items["item_p_occult_passive_durations"];
    c.sync_equip_effects();
    c.sync_equip_effects();
    CHECK(c.effects().size() == groups + 2);
    CHECK(c.current("Dexterity") == dexterity + 1);
    CHECK(c.effect_percent("Duration", "Celerity") == 125);
    CHECK(c.effect_percent("Damage", "Celerity") == 100);
    // Celerity 1's 14 seconds made 17.5; renewed, Add_1's 14 made 17.5 too.
    REQUIRE(activate_discipline(c, "Celerity") == Activation::Activated);
    CHECK(c.discipline_time.at("Active_Celerity").remaining == doctest::Approx(17.5));
    REQUIRE(activate_discipline(c, "Celerity") == Activation::Renewed);
    CHECK(c.discipline_time.at("Active_Celerity").remaining == doctest::Approx(35));
    end_discipline(c, "Celerity");
    // The last effect on a trait decides: Long Durations' Obfuscate 125%,
    // then Zharalketh's 140%; without Long Durations, Zharalketh's alone.
    CHECK(c.effect_percent("Duration", "Obfuscate") == 125);
    ++c.items["item_p_occult_obfuscate"];
    c.sync_equip_effects();
    CHECK(c.effect_percent("Duration", "Obfuscate") == 140);
    // The Heal Rate item: the slow healing 80% as long.
    c.set("Health", 10);
    const double delay = heal_delay(c);
    ++c.items["item_p_occult_heal_rate"];
    c.sync_equip_effects();
    CHECK(heal_delay(c) == doctest::Approx(delay * 0.8));
    // Given up: gone with it.
    c.items.erase("item_p_occult_dexterity");
    c.items.erase("item_p_occult_heal_rate");
    c.items.erase("item_p_occult_passive_durations");
    c.sync_equip_effects();
    CHECK(c.current("Dexterity") == dexterity);
    CHECK(heal_delay(c) == doctest::Approx(delay));
    CHECK(c.effect_percent("Duration", "Celerity") == 100);
    CHECK(c.effect_percent("Duration", "Obfuscate") == 140);
    // Kept in saves, not doubled when loaded and looked at again.
    formats::KvNode saved;
    c.save_state(saved);
    Character d = Character::from_template(rules, "Player_Brujah", 1);
    d.load_state(saved);
    d.sync_equip_effects();
    CHECK(std::count(d.effects().begin(), d.effects().end(), std::string("Item (Occult Obfuscate)")) == 1);
    d.items.erase("item_p_occult_obfuscate");
    d.sync_equip_effects();
    CHECK(d.effects().size() == groups);
}

TEST_CASE("Research books: read by Research and the skill's rating for the grade; the skill a dot up, the book used") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::ItemDef& low = rules.item_defs.at("item_p_research_lg_dodge");
    const formats::ItemDef& mid = rules.item_defs.at("item_p_research_mg_melee");
    const formats::ItemDef& high = rules.item_defs.at("item_p_research_hg_dodge");
    CHECK(low.upgrade_ability == "dodge");
    CHECK(low.grade == "low");
    CHECK(low.knowledge_min == 2);
    CHECK(high.knowledge_min == 8);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    // Research is Academics + Intelligence.
    c.set("Academics", 0);
    c.set("Intelligence", 1);
    c.set("Dodge", 0);
    c.set("Melee", 2);
    CHECK_FALSE(can_read_book(c, low)); // Research 1 of 2.
    c.set("Intelligence", 2);
    CHECK(can_read_book(c, low));
    CHECK_FALSE(can_read_book(c, mid)); // Research 2 of 5.
    // Read: Dodge 1, the book gone.
    c.items["item_p_research_lg_dodge"] = 1;
    std::string raised;
    REQUIRE(read_book(c, "item_p_research_lg_dodge", &raised));
    CHECK(raised == "Dodge");
    CHECK(c.current("Dodge") == 1);
    CHECK(c.stat("Dodge")->base == 1);
    CHECK_FALSE(c.items.contains("item_p_research_lg_dodge"));
    CHECK_FALSE(read_book(c, "item_p_research_lg_dodge"));
    // Low books below 2 only; mid at 2 or 3; high at 4.
    c.set("Dodge", 2);
    CHECK_FALSE(can_read_book(c, low));
    c.set("Academics", 5);
    c.set("Intelligence", 5);
    CHECK(can_read_book(c, mid));
    c.set("Melee", 3);
    CHECK(can_read_book(c, mid));
    c.set("Melee", 4);
    CHECK_FALSE(can_read_book(c, mid));
    c.set("Dodge", 3);
    CHECK_FALSE(can_read_book(c, high));
    c.set("Dodge", 4);
    CHECK(can_read_book(c, high));
    // Not a book: no.
    CHECK_FALSE(can_read_book(c, rules.item_defs.at("item_w_knife")));
}

TEST_CASE("Keyring: keys go on it, once each, and its window names them") {
    CHECK(sim::goes_on_keyring("item_k_murietta_key"));
    CHECK(sim::goes_on_keyring("item_k_a_mods_key"));
    CHECK_FALSE(sim::goes_on_keyring("item_k_sarcophagus_key")); // A class of its own.
    CHECK_FALSE(sim::goes_on_keyring("item_g_warrens4_passkey"));
    CHECK_FALSE(sim::goes_on_keyring("item_g_keyring"));
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    auto c = sim::Character::from_template(rules, "Player_Gangrel", 1);
    REQUIRE(c.items.contains("item_g_keyring")); // The starting kit's.
    CHECK(game::keyring_text(c).heading == "Your keyring contains these keys:");
    CHECK(game::keyring_text(c).none == "No keys");
    CHECK(game::keyring_text(c).keys.empty());
    c.add_item("item_k_tawni_apartment_key");
    c.add_item("item_k_fu_cell_key");
    c.add_item("item_k_fu_cell_key"); // Had already.
    c.add_item("item_k_sarcophagus_key");
    c.add_item("item_g_ring_silver", 2);
    CHECK(c.items.at("item_k_fu_cell_key") == 1);
    CHECK(c.items.at("item_g_ring_silver") == 2);
    CHECK(c.keys_on_ring() == std::vector<std::string>{"item_k_fu_cell_key", "item_k_tawni_apartment_key"});
    CHECK(game::keyring_text(c).keys == std::vector<std::string>{"Barrabus' Cell Key", "Tawni's Apartment Key"});
    // Without a ring there is nothing on it, and the next key makes one.
    c.items.erase("item_g_keyring");
    CHECK(c.keys_on_ring().empty());
    c.add_item("item_k_murietta_key");
    CHECK(c.items.at("item_g_keyring") == 1);
    CHECK(c.keys_on_ring().size() == 3);
}

TEST_CASE("Barter: what a vendor sells, and at what price") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    // Footage of the original: the Red Spot's Slater at the story's start
    // sells these four, the Anaconda at $450 to a character with Haggle 1.
    const formats::Vendor* slater = rules.vendor("Slater");
    REQUIRE(slater);
    CHECK(game::stock(*slater, 0, 0) ==
          std::vector<std::string>{"item_w_colt_anaconda", "item_w_mac_10", "item_w_sledgehammer", "item_a_lt_leather"});
    const auto gangrel = sim::Character::from_template(rules, "Player_Gangrel", 1);
    CHECK(gangrel.trait("Haggle") == 1);
    CHECK(game::buy_price(gangrel, rules.item_defs.at("item_w_colt_anaconda")) == 450);
    CHECK(game::sell_price(gangrel, rules.item_defs.at("item_w_colt_anaconda")) == 125);
    // Six weapons name what they sell for (player_sell, 0x10257280), below
    // their worth; the rest sell from it.
    const auto sells = [&](const char* item) { return game::sell_price(gangrel, rules.item_defs.at(item)); };
    CHECK(rules.item_defs.at("item_w_colt_anaconda").player_sell == rules.item_defs.at("item_w_colt_anaconda").worth);
    CHECK(rules.item_defs.at("item_w_katana").player_sell == 20);
    CHECK(rules.item_defs.at("item_w_katana").worth > 20);
    CHECK(sells("item_w_katana") == 10);
    CHECK(sells("item_w_knife") == 5);
    for (const char* item : {"item_w_thirtyeight", "item_w_mac_10", "item_w_ithaca_m_37", "item_w_crossbow"}) {
        CAPTURE(item);
        CHECK(rules.item_defs.at(item).player_sell == 15);
        CHECK(sells(item) == 7); // 15 x 0.5, cut short.
    }
    // Later in the story, more.
    CHECK(game::stock(*slater, 65, 0).size() == 7);

    // A gun the player carries: the vendor's AmmoOnly entries join its
    // stock (SyncVendorInventory, vampire.dll 0x10323cc0), and buying one
    // buys a magazine of rounds at its ammo_worth (0x100da355, 0x102573a0).
    const formats::Vendor* trip = rules.vendor("Trip");
    REQUIRE(trip);
    const auto stock_trip = game::stock(*trip, 10, 0);
    CHECK(std::find(stock_trip.begin(), stock_trip.end(), "item_w_glock_17c") == stock_trip.end());
    auto buyer = sim::Character::from_template(rules, "Player_Gangrel", 1);
    buyer.items["item_w_glock_17c"] = 1;
    const auto carried = [&](const std::string& item) { return buyer.items.contains(item); };
    const auto with_glock = game::stock(*trip, 10, 0, carried);
    CHECK(std::count(with_glock.begin(), with_glock.end(), "item_w_glock_17c") == 1);
    const formats::ItemDef& glock = rules.item_defs.at("item_w_glock_17c");
    CHECK(glock.ammo_worth == 7);
    CHECK(glock.magazine == 18);
    CHECK(glock.ammo_print_name == "9mm Magazine");
    CHECK(game::buys_ammo(buyer, "item_w_glock_17c"));
    CHECK_FALSE(game::buys_ammo(buyer, "item_w_thirtyeight"));
    CHECK(game::buy_price(buyer, glock, true) == 12); // 7 x 1.8, cut short (_ftol, 0x10431320).
    const int cap = rules.ammo_cap("item_w_glock_17c");
    REQUIRE(cap > 18);
    CHECK(buyer.give_ammo("item_w_glock_17c", 18) == 18);
    buyer.ammo["item_w_glock_17c"] = cap - 5;
    CHECK(buyer.give_ammo("item_w_glock_17c", 18) == 5);
    CHECK(buyer.give_ammo("item_w_glock_17c", 18) == 0);
}

TEST_CASE("Barter: what the player sells joins the vendor's goods, kept in the save") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    const formats::Vendor* slater = rules.vendor("Slater");
    REQUIRE(slater);
    // Listed by name, at any stage (vampire.dll 0x10324190).
    CHECK(game::listed(*slater, "item_w_colt_anaconda"));
    CHECK_FALSE(game::listed(*slater, "item_w_knife"));
    const formats::ItemDef& pack = rules.item_defs.at("item_g_bluebloodpack");
    REQUIRE(pack.stackable);
    REQUIRE_FALSE(game::listed(*slater, "item_g_bluebloodpack"));

    // A stack sold to it runs out as it is bought back; a single item
    // stays, as does all that is listed (0x100da3d1).
    std::vector<std::string> sold{"item_g_bluebloodpack", "item_w_knife", "item_g_bluebloodpack"};
    game::bought_from(*slater, rules, sold, "item_w_knife");
    game::bought_from(*slater, rules, sold, "item_w_colt_anaconda");
    CHECK(sold.size() == 3);
    game::bought_from(*slater, rules, sold, "item_g_bluebloodpack");
    CHECK(sold == std::vector<std::string>{"item_w_knife", "item_g_bluebloodpack"});
    game::bought_from(*slater, rules, sold, "item_g_bluebloodpack");
    CHECK(sold == std::vector<std::string>{"item_w_knife"});
    // It takes a stack only up to its limit (Inventory_Can_Insert, 0x100da736).
    CHECK(game::sell_to(rules, sold, "item_g_bluebloodpack"));
    sold.insert(sold.end(), static_cast<std::size_t>(pack.stack_limit), "item_g_bluebloodpack");
    CHECK_FALSE(game::sell_to(rules, sold, "item_g_bluebloodpack"));
    CHECK(game::sell_to(rules, sold, "item_w_knife"));

    // The vendor keeps them in the save.
    formats::BspFile bsp;
    bsp.entity_pairs = formats::parse_bsp_entity_pairs(R"(
{ "classname" "worldspawn" }
{ "classname" "info_player_start" "origin" "0 0 0" }
{ "classname" "npc_VHuman" "targetname" "Slater" "origin" "100 0 0" }
)");
    sim::RecordingScriptHost scripts;
    sim::World world(bsp, &scripts);
    world.set_files(&fs);
    world.set_rules(&rules);
    world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    world.start();
    const auto ids = world.find_by_name("Slater");
    REQUIRE(ids.size() == 1);
    auto* vendor = dynamic_cast<sim::Npc*>(world.entity(ids[0]));
    REQUIRE(vendor);
    vendor->sold_goods() = {"item_w_knife", "item_g_bluebloodpack"};
    formats::KvNode saved;
    saved.is_block = true;
    world.save_state(saved);
    sim::World again(bsp, &scripts);
    again.set_files(&fs);
    again.set_rules(&rules);
    again.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
    again.start();
    again.load_state(saved);
    auto* loaded = dynamic_cast<sim::Npc*>(again.entity(ids[0]));
    REQUIRE(loaded);
    CHECK(loaded->sold_goods() == std::vector<std::string>{"item_w_knife", "item_g_bluebloodpack"});
}

TEST_CASE("Item window: a weapon's figures, and what a vendor buys") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    auto c = sim::Character::from_template(rules, "Player_Gangrel", 1);
    const int ranged = c.trait("Ranged_Combat").value_or(0);
    const int melee = c.trait("Close_Combat_Melee").value_or(0);

    // The Glock: SkillRequirement 5, BaseLethality 9, Dmg 2, Attack_Rate
    // 0.4 (High), Range 20 (Medium: the mapping's entries are 0, 20, 100),
    // ReloadTime 3.5 (Fast: 0, 3.0, 4.0).
    const auto glock = game::weapon_figures(c, "item_w_glock_17c", rules.item_defs.at("item_w_glock_17c"));
    REQUIRE(glock.size() == 9);
    CHECK(glock[0] == "Damage ~  2");
    CHECK(glock[1] == "Ranged Combat Requirement ~ 5");
    CHECK(glock[2] == "Damage Potential ~ " + std::to_string((9 + ranged - 5) * 2));
    CHECK(glock[3] == "Lethality ~ 9");
    CHECK(glock[4] == "Feat Adjustment ~ " + std::to_string(ranged - 5));
    CHECK(glock[5] == "Base Damage ~ 2");
    CHECK(glock[6] == "Fire Rate ~ High");
    CHECK(glock[7] == "Range ~ Medium");
    CHECK(glock[8] == "Reload Speed ~ Fast");
    // The Ithaca loads a shell at a time: the first word.
    const auto ithaca = game::weapon_figures(c, "item_w_ithaca_m_37", rules.item_defs.at("item_w_ithaca_m_37"));
    REQUIRE(ithaca.size() == 9);
    CHECK(ithaca[8] == "Reload Speed ~ Slow");

    // A melee weapon: by Close_Combat_Melee, no gun lines.
    const formats::ItemDef& knife = rules.item_defs.at("item_w_knife");
    const auto k = game::weapon_figures(c, "item_w_knife", knife);
    REQUIRE(k.size() == 5);
    CHECK(k[0].starts_with("Melee Combat Requirement ~ "));
    const int req = std::atoi(k[0].substr(k[0].find('~') + 2).c_str());
    CHECK(k[3] == "Feat Adjustment ~ " + std::to_string(melee - req));
    // The fists: Brawl.
    const auto fists = game::weapon_figures(c, "item_w_fists", rules.item_defs.at("item_w_fists"));
    REQUIRE(fists.size() == 5);
    CHECK(fists[0].starts_with("Brawl Combat Requirement ~ "));
    // Not a weapon: none.
    CHECK(game::weapon_figures(c, "item_g_bluebloodpack", rules.item_defs.at("item_g_bluebloodpack")).empty());

    // The mappings: how many entries come below the value.
    formats::RuleTable t;
    t.values = {0.0f, 0.5f, 0.8f, 1.5f};
    CHECK(game::figure_index(t, 0.0f) == 0);
    CHECK(game::figure_index(t, 0.4f) == 1);
    CHECK(game::figure_index(t, 0.5f) == 1);
    CHECK(game::figure_index(t, 2.0f) == 4);
    t.values = {0.0f, 20.0f, 100.0f};
    CHECK(game::figure_index(t, 20.0f, true) == 1);
    CHECK(game::figure_index(t, 21.0f, true) == 2);

    // A vendor buys what is droppable whose restrict_flags meet its own.
    formats::ItemDef item;
    CHECK(game::buys(item, 0));
    item.restrict_flags = 2;
    CHECK_FALSE(game::buys(item, 1));
    CHECK(game::buys(item, 3));
    item.droppable = false;
    CHECK_FALSE(game::buys(item, 3));
}

TEST_CASE("Creation: what the wizard leaves goes, and Reset Stats is offered") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Creation c(rules, "Player_Brujah", 1);
    CHECK_FALSE(c.offers_reset()); // Auto-Spend Points.
    CHECK(c.raise("Strength"));
    CHECK(c.offers_reset());
    CHECK(c.lower("Strength"));
    CHECK_FALSE(c.offers_reset());
    // The wizard's end, or Auto-Spend Points: the pools are emptied and what
    // was in them counts as spent (client.dll 0x1017dbc0).
    CHECK(c.raise("Strength"));
    c.spend_rest();
    CHECK(c.points_left() == 0);
    CHECK(c.spent() == 10);
    CHECK(c.offers_reset());
    CHECK(c.lower("Strength")); // A point sold comes back to its pool.
    CHECK(c.points(Pool::Physical) == 1);
    CHECK(c.spent() == 9);
    c.reset();
    CHECK(c.points_left() == 10);
    CHECK_FALSE(c.offers_reset());

    // A template with no points at all (Prelude II's blank sheet for an
    // import): Reset Stats all the same, until the stats are reset.
    const Rules small = test::character_rules();
    Creation blank(small, "Player_Malkavian", 1);
    CHECK(blank.points_left() == 0);
    CHECK_FALSE(blank.offers_reset());
    blank.spend_rest();
    CHECK(blank.spent() == 0);
    CHECK(blank.offers_reset());
    blank.reset();
    CHECK_FALSE(blank.offers_reset());
}

TEST_CASE("Feats: an attribute at nothing counts as 1") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // The original's stat numbers below 10: Attrib_Order and the nine attributes.
    CHECK(rules.among_first_stats("Strength", 10));
    CHECK(rules.among_first_stats("Wits", 10));
    CHECK_FALSE(rules.among_first_stats("Brawl", 10));
    CHECK_FALSE(rules.among_first_stats("Armor_Rating", 10));
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    c.set("Strength", 1);
    c.set("Brawl", 0);
    const int one = c.shown_trait("Close_Combat_Brawl").value_or(-1);
    c.set("Strength", 0);
    CHECK(c.shown_trait("Close_Combat_Brawl").value_or(-1) == one); // Feats::FeatValue, vampire.dll 0x101e5601.
    c.set("Strength", 2);
    CHECK(c.shown_trait("Close_Combat_Brawl").value_or(-1) == one + 1);
    // An ability at nothing is nothing: Sneaking is Stealth and Dexterity.
    c.set("Dexterity", 0);
    c.set("Stealth", 0);
    const int sneak = c.shown_trait("Sneaking").value_or(-1);
    c.set("Stealth", 1);
    CHECK(c.shown_trait("Sneaking").value_or(-1) == sneak + 1);
}

TEST_CASE("Feats: what its stats' base values make, and the second stats the sheet adds") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    // The clan's Close_Combat_Brawl +1 is no part of the base: the sheet
    // writes Unarmed in blue (client.dll 0x10181e64).
    const int base = c.feat_base("Close_Combat_Brawl").value_or(-1);
    CHECK(base == c.stat("Strength")->base + c.stat("Brawl")->base);
    CHECK(c.shown_trait("Close_Combat_Brawl").value_or(-1) == base + 1);
    CHECK(c.feat_base("Close_Combat_Melee") == c.shown_trait("Close_Combat_Melee"));
    CHECK_FALSE(c.feat_base("Strength").has_value()); // No feat.
    // At most the feat's MaxValue.
    c.set("Dexterity", 5);
    c.set("Security", 5);
    CHECK(c.feat_base("Intrusion").value_or(-1) == 10);
    // Display2nd: the automatic successes, "Unarmed ~ 3 (+2)".
    CHECK(c.feat_second("Close_Combat_Brawl") == 0);
    c.set("Automatic_Str_Successes", 2);
    CHECK(c.feat_second("Close_Combat_Brawl") == 2);
    CHECK(c.feat_second("Close_Combat_Melee") == 2);
    CHECK(c.feat_second("Ranged_Combat") == 0);
    c.set("Automatic_Soak_Successes", 1);
    CHECK(c.feat_second("Soak_vs_Bashing") == 1);
}

TEST_CASE("Stat actions: a plain stat's effect groups come and go with its value") {
    // As Bloodlines Prelude II has them on the Presence discipline: a group
    // from each level up, Triggers "Inc".
    Rules rules = test::character_rules();
    const auto action = [](std::string triggers, std::string value, std::string effect) {
        formats::StatAction a;
        a.triggers = std::move(triggers);
        a.value = std::move(value);
        a.effect = std::move(effect);
        return a;
    };
    for (auto& category : rules.stats) {
        for (auto& s : category.stats) {
            if (s.internal_name == "Auspex") {
                s.actions = {action("Inc", ">0", "Passive_1"), action("Inc", ">1", "Passive_2")};
            } else if (s.internal_name == "Obfuscate") {
                s.actions = {action("Inc", "1", "Only_Up"), action("Dec", "3", "Only_Down"),
                             action("Inc | Enter", "4", "Stays"), action("Exit", "5", "Never")};
            }
        }
    }
    const auto group = [](std::string name, std::string trait, std::string modifier) {
        formats::TraitEffectGroup g;
        g.internal_name = std::move(name);
        formats::TraitEffect e;
        e.trait = std::move(trait);
        e.modifier = std::move(modifier);
        g.effects = {e};
        return g;
    };
    rules.trait_effects = {group("Passive_1", "Stealth", "+1"), group("Passive_2", "Computer", "+1"),
                           group("Only_Up", "Stealth", "+0"),   group("Only_Down", "Stealth", "+0"),
                           group("Stays", "Stealth", "+0"),     group("Never", "Stealth", "+0")};
    const auto in_force = [](const Character& c, std::string_view name) {
        return std::count(c.effects().begin(), c.effects().end(), name);
    };
    // The template's Auspex 1 puts the first group on (vampire.dll 0x1022ec20).
    Character c = Character::from_template(rules, "Player_Malkavian", 0);
    CHECK(in_force(c, "Passive_1") == 1);
    CHECK(in_force(c, "Passive_2") == 0);
    CHECK(c.current("Stealth") == 1);
    CHECK(c.stat("Stealth")->base == 0);
    // A level more: the second with it, the first not again.
    c.set("Auspex", 2);
    CHECK(in_force(c, "Passive_1") == 1);
    CHECK(in_force(c, "Passive_2") == 1);
    CHECK(c.current("Computer") == 1);
    c.add("Auspex", 1);
    CHECK(in_force(c, "Passive_2") == 1);
    // Down again: a group whose Value no longer holds comes off.
    c.set("Auspex", 1);
    CHECK(in_force(c, "Passive_2") == 0);
    CHECK(c.current("Computer") == 0);
    c.set("Auspex", 0);
    CHECK(c.effects().empty());
    CHECK(c.current("Stealth") == 0);
    // Inc: not as the stat falls into the Value; Dec: not as it rises.
    c.set("Obfuscate", 1);
    CHECK(in_force(c, "Only_Up") == 1);
    c.set("Obfuscate", 3);
    CHECK(in_force(c, "Only_Up") == 0);
    CHECK(in_force(c, "Only_Down") == 0);
    c.set("Obfuscate", 1);
    CHECK(in_force(c, "Only_Up") == 0);
    c.set("Obfuscate", 5);
    CHECK(in_force(c, "Never") == 0); // Exit: never on entering.
    c.set("Obfuscate", 3);
    CHECK(in_force(c, "Only_Down") == 1);
    // Enter: put on, and left on as the Value is left.
    c.set("Obfuscate", 4);
    CHECK(in_force(c, "Only_Down") == 0);
    CHECK(in_force(c, "Stays") == 1);
    c.set("Obfuscate", 2);
    CHECK(in_force(c, "Stays") == 1);
}

TEST_CASE("Creation: a new character's points, spent as the wizard spends them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Creation c(rules, "Player_Brujah", 1);
    // Physical_Mental_Social and Talents_Skills_Knowledges: 2, 1 and 0
    // attribute points, 3, 2 and 1 ability points, and one discipline point.
    CHECK(c.points(Pool::Physical) == 2);
    CHECK(c.points(Pool::Social) == 0);
    CHECK(c.points(Pool::Mental) == 1);
    CHECK(c.points(Pool::Talents) == 3);
    CHECK(c.points(Pool::Skills) == 2);
    CHECK(c.points(Pool::Knowledges) == 1);
    CHECK(c.points(Pool::Disciplines) == 1);
    CHECK(c.points_left() == 10);
    CHECK(c.spent() == 0); // The sheet offers Auto-Spend Points, not Reset Stats.
    // Raising and lowering, not below the template.
    CHECK_FALSE(c.lower("Strength"));
    CHECK(c.raise("Strength"));
    CHECK(c.points(Pool::Physical) == 1);
    CHECK(c.spent() == 1);
    CHECK(c.lower("Strength"));
    CHECK(c.spent() == 0);
    CHECK_FALSE(c.raise("Charisma")); // No social points.
    CHECK_FALSE(c.raise("Corpus_Vampirus"));
    // The sheet leaves out what stats.txt gives a Force_Ordering.
    CHECK(hidden_on_sheet(*rules.stat("Corpus_Vampirus")));
    CHECK(hidden_on_sheet(*rules.stat("Blood_Healing")));
    CHECK_FALSE(hidden_on_sheet(*rules.stat("Celerity")));
    // The wizard: Brujah_CharGen. Footage of the original's sheet after it,
    // a male Brujah, every point spent.
    const formats::LevelingTemplate* chargen = c.chargen_template();
    REQUIRE(chargen);
    CHECK(chargen->internal_name == "Brujah_CharGen");
    c.auto_level(*chargen);
    const Character& p = c.character();
    const std::pair<const char*, int> expected[] = {
        {"Strength", 2}, {"Dexterity", 1}, {"Stamina", 2}, {"Charisma", 1}, {"Manipulation", 1}, {"Appearance", 1},
        {"Perception", 1}, {"Intelligence", 1}, {"Wits", 2}, {"Brawl", 1}, {"Dodge", 1}, {"Intimidation", 1},
        {"Subterfuge", 0}, {"Firearms", 1}, {"Melee", 1}, {"Security", 0}, {"Stealth", 0}, {"Computer", 0},
        {"Finance", 1}, {"Investigation", 0}, {"Academics", 0}, {"Celerity", 1}, {"Potence", 2}, {"Presence", 1}};
    for (const auto& [stat, value] : expected) {
        CAPTURE(stat);
        CHECK(p.current(stat) == value);
    }
    for (std::size_t pool = 0; pool < kPoolCount; ++pool) {
        CHECK(c.points(static_cast<Pool>(pool)) == 0);
    }
    CHECK(c.points_left() == 0); // Turn AutoLevel On shows.
    CHECK(c.spent() == 10);
    // Turn AutoLevel On: only noted; Accept gives the new character the
    // clan's Default_AutoLevel_Template. Off again: nothing changes.
    CHECK_FALSE(c.autolevel());
    c.set_autolevel(true);
    CHECK(c.autolevel());
    CHECK(c.character().current("AutoLevel_Template") == -1);
    Character made = c.character();
    c.accept_autolevel(made);
    REQUIRE(made.current("AutoLevel_Template") >= 0);
    CHECK(rules.leveling.at(static_cast<std::size_t>(made.current("AutoLevel_Template"))).internal_name ==
          "Brujah_Default");
    c.set_autolevel(false);
    Character plain = c.character();
    c.accept_autolevel(plain);
    CHECK(plain.current("AutoLevel_Template") == -1);
    c.reset();
    CHECK(c.spent() == 0);
    CHECK(c.character().current("Strength") == 1);
    CHECK(c.points(Pool::Physical) == 2);
}

TEST_CASE("Experience: what raising a stat costs, and raises undone") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    // A male Brujah as the template makes him: Strength 1, Brawl 0, Potence 1.
    Character pc = Character::from_template(rules, "Player_Brujah", 1);
    REQUIRE(pc.current("Strength") == 1);
    REQUIRE(pc.current("Brawl") == 0);
    REQUIRE(pc.current("Potence") == 1);
    // stats.txt: attributes "Current_Rating * 4"; abilities New 3 and
    // "Current_Rating * 3"; disciplines New 10 and "Current_Rating * 5".
    CHECK(experience_cost(pc, "Strength") == 4);
    CHECK(experience_cost(pc, "Brawl") == 3);
    CHECK(experience_cost(pc, "Potence") == 5);
    CHECK(experience_cost(pc, "Clan") == std::nullopt);       // 10000.
    CHECK(experience_cost(pc, "Animalism") == std::nullopt);  // Not his.
    pc.set("Stealth", 4);
    CHECK(experience_cost(pc, "Stealth") == 12);
    pc.set("Stealth", 5);
    CHECK(experience_cost(pc, "Stealth") == std::nullopt);    // At the top.
    pc.set("Stealth", 0);

    pc.set("Experience", 10);
    Advancement a(pc);
    CHECK_FALSE(a.lower("Strength")); // Nothing bought yet.
    CHECK(a.raise("Strength"));       // 4.
    CHECK(pc.current("Strength") == 2);
    CHECK(pc.stat("Strength")->base == 2);
    CHECK(pc.current("Experience") == 6);
    CHECK_FALSE(a.raise("Strength")); // 8, with 6 left.
    CHECK(a.raise("Brawl"));          // 3.
    CHECK(pc.current("Experience") == 3);
    CHECK_FALSE(a.raise("Humanity")); // Not on the sheet.
    CHECK(a.lower("Brawl"));
    CHECK(pc.current("Experience") == 6);
    CHECK_FALSE(a.lower("Brawl"));
    pc.add("Experience", 100); // Awarded meanwhile: kept.
    a.cancel();
    CHECK(pc.current("Strength") == 1);
    CHECK(pc.current("Experience") == 110);
}

TEST_CASE("AutoLevel: experience spent as the clan's default template lists it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character pc = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(pc.current("AutoLevel_Template") == -1);
    const auto index = default_autolevel_template(pc);
    REQUIRE(index);
    CHECK(rules.leveling[static_cast<std::size_t>(*index)].internal_name == "Brujah_Default");

    // The switch spends at once (vautolvl <template> -1): Strength 2 (4),
    // Potence 2 (5), Intimidation 1 (3), Brawl 1 (3), Dexterity 1 (has it),
    // Melee 1 (3); Firearms 1 (3) waits with 2 left. The template is set
    // only on Accept.
    pc.set("Experience", 20);
    Advancement a(pc);
    CHECK_FALSE(a.autolevel);
    a.set_autolevel(true);
    CHECK(pc.current("AutoLevel_Template") == -1);
    CHECK(pc.current("Strength") == 2);
    a.accept();
    CHECK(pc.current("AutoLevel_Template") == *index);
    CHECK(pc.current("Strength") == 2);
    CHECK(pc.current("Potence") == 2);
    CHECK(pc.current("Melee") == 1);
    CHECK(pc.current("Firearms") == 0);
    CHECK(pc.current("Experience") == 2);
    // Later (the player spawning in the next map): Firearms 1, Brawl 2,
    // Dodge 1 at 3 each; Presence 2 (5) waits.
    pc.add("Experience", 10);
    CHECK(auto_level(pc) == 3);
    CHECK(pc.current("Brawl") == 2);
    CHECK(pc.current("Dodge") == 1);
    CHECK(pc.current("Presence") == 1);
    CHECK(pc.current("Experience") == 3);
    // Off again: at once, even if the sheet is cancelled; nothing is spent.
    Advancement off(pc);
    CHECK(off.autolevel);
    off.set_autolevel(false);
    CHECK(pc.current("AutoLevel_Template") == -1);
    off.cancel();
    CHECK(pc.current("AutoLevel_Template") == -1);
    pc.add("Experience", 50);
    CHECK(auto_level(pc) == 0);
    // On and cancelled: what it spent stays, the template stays off.
    pc.set("Experience", 3);
    Advancement once(pc);
    once.set_autolevel(true);
    once.cancel();
    CHECK(pc.current("Firearms") == 1);
    CHECK(pc.current("AutoLevel_Template") == -1);
}

TEST_CASE("Disciplines: activating, renewing, effects and running out") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character brujah = Character::from_template(rules, "Player_Brujah", 1);
    REQUIRE(brujah.current("BloodPool") == 8);
    // The wheel's order: Blood Buff last (its Force_Ordering 13).
    CHECK(usable_disciplines(brujah) == std::vector<std::string>{"Celerity", "Potence", "Presence", "Corpus_Vampirus"});

    // Celerity 1: a blood point, 14 seconds, the motion trail.
    CHECK(activate_discipline(brujah, "Celerity") == Activation::Activated);
    CHECK(brujah.current("Active_Celerity") == 1);
    CHECK(brujah.current("BloodPool") == 7);
    CHECK(brujah.fx("Fx_Motion_Trail") == 1);
    REQUIRE(active_disciplines(brujah).size() == 1);
    CHECK(active_disciplines(brujah)[0].remaining == doctest::Approx(14));
    CHECK(brujah.discipline_activations == std::vector<std::string>{"Active_Celerity"});
    CHECK(discipline_feedback(brujah, "Active_Celerity", 1, false) == "Celerity ( 1 )");
    CHECK(discipline_feedback(brujah, "Corpus_Vampirus", 0, true) == "-Blood Buff ( 0 )");
    brujah.discipline_activations.clear();
    // Again: renewed (Add_1, 14 more), another blood point, the bar full
    // again; no sound, message or output.
    run_disciplines(brujah, 4.0);
    CHECK(activate_discipline(brujah, "Celerity") == Activation::Renewed);
    CHECK(brujah.current("BloodPool") == 6);
    CHECK(active_disciplines(brujah)[0].remaining == doctest::Approx(24));
    CHECK(active_disciplines(brujah)[0].duration == doctest::Approx(24));
    CHECK(brujah.discipline_activations.empty());
    // Renewing needs no IncPredependency (Health < Max_Health here), only
    // the blood.
    run_disciplines(brujah, 4.0);
    brujah.set("BloodPool", 0);
    CHECK(activate_discipline(brujah, "Celerity") == Activation::Silent);
    CHECK(active_disciplines(brujah)[0].remaining == doctest::Approx(20));
    brujah.set("BloodPool", 6);
    CHECK(activate_discipline(brujah, "Celerity", 2) == Activation::NotHad);
    CHECK(activate_discipline(brujah, "Auspex") == Activation::NotHad);
    run_disciplines(brujah, 19.5);
    CHECK(brujah.current("Active_Celerity") == 1);
    run_disciplines(brujah, 1.0);
    CHECK(brujah.current("Active_Celerity") == 0);
    CHECK(brujah.fx("Fx_Motion_Trail") == 0);
    CHECK(active_disciplines(brujah).empty());

    // Blood Buff: three blood points, Strength, Dexterity and Stamina at
    // least 5 while it lasts; the base values stay.
    CHECK(activate_discipline(brujah, "Corpus_Vampirus") == Activation::Activated);
    CHECK(brujah.current("BloodPool") == 3);
    CHECK(brujah.current("Strength") == 5);
    CHECK(brujah.stat("Strength")->base == 1);
    CHECK(brujah.trait("Strength") == 5); // What dialogue tests read.
    end_all_disciplines(brujah);
    CHECK(brujah.current("Strength") == 1);
    // Needs more than 2 blood: "Need More Blood".
    brujah.set("BloodPool", 2);
    CHECK(activate_discipline(brujah, "Corpus_Vampirus") == Activation::Conditions);
    CHECK(activation_message(Activation::Conditions) == "Need More Blood");
    // Renewing it costs three.
    brujah.set("BloodPool", 8);
    REQUIRE(activate_discipline(brujah, "Corpus_Vampirus") == Activation::Activated);
    CHECK(brujah.current("BloodPool") == 5);
    CHECK(activate_discipline(brujah, "Corpus_Vampirus") == Activation::Renewed);
    CHECK(brujah.current("BloodPool") == 2);
    CHECK(activate_discipline(brujah, "Corpus_Vampirus") == Activation::Silent);
    CHECK(brujah.current("BloodPool") == 2);
    end_all_disciplines(brujah);

    // Auto Renew (vdiscipline_allow_renewables): used while on, a renewable
    // one turns off; run out, it restarts for a blood point with
    // Initial_N at twice its level, OnActivate<X> again.
    brujah.set("BloodPool", 8);
    brujah.set("Potence", 1);
    REQUIRE(activate_discipline(brujah, "Potence", 0, true) == Activation::Activated);
    CHECK(activate_discipline(brujah, "Potence", 0, true) == Activation::TurnedOff);
    CHECK(brujah.current("Active_Potence") == 0);
    CHECK(brujah.current("BloodPool") == 7);
    REQUIRE(activate_discipline(brujah, "Potence", 0, true) == Activation::Activated);
    CHECK(brujah.current("BloodPool") == 6);
    run_disciplines(brujah, 25.5, true);
    CHECK(brujah.current("Active_Potence") == 1);
    CHECK(brujah.current("BloodPool") == 5);
    CHECK(brujah.discipline_restarts == std::vector<std::string>{"Active_Potence"});
    // Without it the same runs out.
    run_disciplines(brujah, 25.5, false);
    CHECK(brujah.current("Active_Potence") == 0);
    // Nor without the blood.
    REQUIRE(activate_discipline(brujah, "Potence", 0, true) == Activation::Activated);
    brujah.set("BloodPool", 0);
    run_disciplines(brujah, 25.5, true);
    CHECK(brujah.current("Active_Potence") == 0);

    // Auspex 1 on a Malkavian: Wits +1.
    Character malk = Character::from_template(rules, "Player_Malkavian", 0);
    const int wits = malk.current("Wits");
    CHECK(activate_discipline(malk, "Auspex") == Activation::Activated);
    CHECK(malk.current("Wits") == wits + 1);
    run_disciplines(malk, 21);
    CHECK(malk.current("Wits") == wits);
    // Without blood: "Need More Blood".
    malk.set("BloodPool", 0);
    CHECK(activate_discipline(malk, "Auspex") == Activation::Conditions);

    // Aimed at others: not yet.
    Character ventrue = Character::from_template(rules, "Player_Ventrue", 1);
    CHECK(activate_discipline(ventrue, "Dominate") == Activation::Targeted);
    CHECK(discipline_aimed(ventrue.rules(), "Dominate"));
    CHECK_FALSE(discipline_aimed(ventrue.rules(), "Fortitude"));

    // The wheel (vlastdiscipline_next and _prev): each power of a
    // discipline whose powers are chosen, then the next discipline; what is
    // shown is what the right button uses.
    ventrue.set("Dominate", 3);
    const auto usable = usable_disciplines(ventrue);
    REQUIRE(usable.size() >= 3);
    CHECK(usable.front() == "Dominate");
    CHECK(usable.back() == "Corpus_Vampirus");
    CHECK(ventrue.has_powers("Dominate"));
    CHECK_FALSE(ventrue.has_powers("Fortitude"));
    CHECK(ventrue.power_count("Dominate") == 3);
    CHECK(ventrue.power_count("Fortitude") == 0);
    const auto shown = [&] {
        const auto s = ventrue.shown_discipline();
        return s ? s->discipline + " " + std::to_string(s->level) + " " + s->name : std::string();
    };
    CHECK(shown() == "Dominate 1 Trance"); // Not its highest.
    CHECK(select_next_discipline(ventrue) == "Dominate");
    CHECK(shown() == "Dominate 2 BrainWipe");
    CHECK(select_next_discipline(ventrue) == "Dominate");
    CHECK(shown() == "Dominate 3 Suicide");
    CHECK(activate_selected_discipline(ventrue) == Activation::Targeted);
    // Past its last power: the next discipline, used at its dots.
    CHECK(select_next_discipline(ventrue) == usable[1]);
    CHECK(ventrue.shown_discipline()->level == ventrue.current(usable[1]));
    CHECK(ventrue.shown_discipline()->name == rules.stat(usable[1])->name);
    // Back into Dominate: at its last power, and down to the first.
    CHECK(select_next_discipline(ventrue, true) == "Dominate");
    CHECK(shown() == "Dominate 3 Suicide");
    CHECK(select_next_discipline(ventrue, true) == "Dominate");
    CHECK(select_next_discipline(ventrue, true) == "Dominate");
    CHECK(shown() == "Dominate 1 Trance");
    // Before the first: around to the last discipline, and on to the first.
    CHECK(select_next_discipline(ventrue, true) == "Corpus_Vampirus");
    CHECK(shown() == "Corpus_Vampirus 1 Blood Buff");
    CHECK(select_next_discipline(ventrue) == "Dominate");
    CHECK(shown() == "Dominate 1 Trance");
    // A power lost (the dots lowered): the one shown is held to those left.
    ventrue.selected_level = 3;
    ventrue.set("Dominate", 2);
    CHECK(shown() == "Dominate 2 BrainWipe");
    // With no other discipline the powers do not go around.
    for (const std::string& other : usable) {
        if (other != "Dominate") {
            ventrue.set(other, 0);
        }
    }
    REQUIRE(usable_disciplines(ventrue).size() == 1);
    CHECK(select_next_discipline(ventrue) == "Dominate");
    CHECK(shown() == "Dominate 2 BrainWipe");
    CHECK(select_next_discipline(ventrue, true) == "Dominate");
    CHECK(select_next_discipline(ventrue, true) == "Dominate");
    CHECK(shown() == "Dominate 1 Trance");
}

TEST_CASE("Disciplines: Potence's strength, its glow and its blows") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character brujah = Character::from_template(rules, "Player_Brujah", 1);
    brujah.set("Potence", 3);
    const int strength = brujah.current("Strength");
    const int blood = brujah.current("BloodPool");
    CHECK(potence_hit(brujah, 10, false) == 0); // Not active: nothing.
    CHECK(discipline_particles(brujah).empty());

    // Level 2: a blood point, 25 seconds, Strength +1 a level ("Discipline
    // (Potence)" in force once for each level's Action).
    REQUIRE(activate_discipline(brujah, "Potence", 2) == Activation::Activated);
    CHECK(brujah.current("BloodPool") == blood - 1);
    CHECK(brujah.current("Strength") == strength + 2);
    REQUIRE(active_disciplines(brujah).size() == 1);
    CHECK(active_disciplines(brujah)[0].remaining == doctest::Approx(25));

    // Its glow: the body's from the pelvis down every bone, a flash, both hands.
    const auto glow = discipline_particles(brujah);
    REQUIRE(glow.size() == 4);
    CHECK(glow[0].discipline == "Potence");
    CHECK(glow[0].particle.definition == "D_Potence_1BP_Emitter");
    CHECK(glow[0].particle.bone == "Bip01 pelvis");
    CHECK(glow[0].particle.attach_type == "Tree");
    CHECK(glow[1].particle.definition == "D_Potence_1BP_Emitter_FlashStart");
    CHECK(glow[2].particle.definition == "D_Potence_1BP_Emitter_Hand");
    CHECK(glow[2].particle.bone == "Bip01 r Hand");
    CHECK(glow[2].particle.attach_type == "Bone");
    CHECK(glow[3].particle.bone == "Bip01 l Hand");

    // A blow's effect by its damage; a killing blow's the fourth.
    CHECK(potence_hit(brujah, 0.5f, false) == 1);
    CHECK(potence_hit(brujah, 1, false) == 1);
    CHECK(potence_hit(brujah, 3, false) == 2);
    CHECK(potence_hit(brujah, 5, false) == 2);
    CHECK(potence_hit(brujah, 6, false) == 3);
    CHECK(potence_hit(brujah, 1, true) == 4);

    // rules.txt's shake for its killing blows.
    CHECK(rules.health.potence_shake_amplitude == doctest::Approx(10));
    CHECK(rules.health.potence_shake_frequency == doctest::Approx(200));
    CHECK(rules.health.potence_shake_duration == doctest::Approx(0.5f));
    CHECK(rules.health.potence_shake_radius == doctest::Approx(750));

    end_all_disciplines(brujah);
    CHECK(brujah.current("Strength") == strength);
    CHECK(discipline_particles(brujah).empty());
}

// SetScriptedDiscipline (0x102c2c50, then the vtable's 0x934): a level in
// force straight off, its effects and glow with it, without blood, rating
// or end; the alley fight's Jack takes "potence 5" for his blow, then 0.
TEST_CASE("Disciplines: a scripted discipline, in force until set again") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character npc = Character::from_template(rules, "TutorialShovelhead", 1);
    const int strength = npc.current("Strength");
    const int blood = npc.current("BloodPool");
    REQUIRE(set_scripted_discipline(npc, "potence", 5));
    CHECK(npc.current("Active_Potence") == 5);
    CHECK(npc.current("Strength") == strength + 5);
    CHECK(npc.current("BloodPool") == blood);
    CHECK(discipline_particles(npc).size() == 4);
    run_disciplines(npc, 100.0);
    CHECK(npc.current("Active_Potence") == 5); // No end of its own.
    REQUIRE(set_scripted_discipline(npc, "potence", 2));
    CHECK(npc.current("Strength") == strength + 2);
    REQUIRE(set_scripted_discipline(npc, "potence", 0));
    CHECK(npc.current("Active_Potence") == 0);
    CHECK(npc.current("Strength") == strength);
    CHECK(discipline_particles(npc).empty());
    // Names and levels the input does not take.
    CHECK_FALSE(set_scripted_discipline(npc, "dominate", 3));
    CHECK_FALSE(set_scripted_discipline(npc, "potence", 6));
    CHECK(npc.current("Active_Potence") == 0);
}

TEST_CASE("Disciplines: Celerity, the player's time against the world's") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character brujah = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(celerity_rate(brujah) == 1.0f);
    brujah.set("Celerity", 5);
    // vampire.dll's world speeds by level (0x1053e3a0); the player acts at
    // their inverse.
    const float world[] = {0.84f, 0.73f, 0.62f, 0.51f, 0.40f};
    for (int level = 1; level <= 5; ++level) {
        REQUIRE(activate_discipline(brujah, "Celerity", level) == Activation::Activated);
        CHECK(celerity_rate(brujah) == doctest::Approx(1.0f / world[level - 1]));
    }
    CHECK(celerity_rate(brujah) == doctest::Approx(2.5f));
    end_all_disciplines(brujah);
    CHECK(celerity_rate(brujah) == 1.0f);
}

TEST_CASE("Disciplines: a stat whose Min is another stat, as Bloodlines Prelude's hunters have them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    Rules rules = Rules::load(fs);
    CHECK(rules.stat_layout()->floors.empty()); // Vanilla's are all numbers.
    for (auto& category : rules.stats) {
        for (auto& s : category.stats) {
            if (s.internal_name == "Active_Shield_of_Faith") {
                s.min_stat = "Active_Fortitude"; // Prelude I's stats.txt.
            }
        }
    }
    CHECK(rules.stat_layout(true)->floors.size() == 1);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(c.current("Active_Shield_of_Faith") == 0);
    c.set("Fortitude", 3);
    REQUIRE(activate_discipline(c, "Fortitude") == Activation::Activated);
    CHECK(c.current("Active_Shield_of_Faith") == 3);
    CHECK(c.own("Active_Shield_of_Faith") == 0);
    // The one used is on, not both.
    const auto active = active_disciplines(c);
    REQUIRE(active.size() == 1);
    CHECK(active[0].discipline == "Fortitude");
    REQUIRE(set_scripted_discipline(c, "shield_of_faith", 5));
    CHECK(c.current("Active_Shield_of_Faith") == 5);
    end_discipline(c, "Shield_of_Faith");
    CHECK(c.current("Active_Shield_of_Faith") == 3);
    end_all_disciplines(c);
    CHECK(c.current("Active_Shield_of_Faith") == 0);
}

TEST_CASE("Disciplines: the copies a character trails, by Celerity and by a script's pace") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character c = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(motion_trail(c, 1.0f, true).count == 0);
    CHECK(motion_trail(c, 0.5f, false).count == 0);
    // SetMovementMultiplier above 1: a trail of level 3, five copies.
    const MotionTrail paced = motion_trail(c, 2.0f, false);
    CHECK(paced.count == 5);
    CHECK(paced.interval == doctest::Approx((0.36f * 0.06f + 0.015f) / 5.0f * 4.0f));
    REQUIRE(set_scripted_discipline(c, "celerity", 2));
    CHECK(motion_trail(c, 1.0f, true).count == 4);
    CHECK(motion_trail(c, 1.0f, false).interval == doctest::Approx(4.0f * motion_trail(c, 1.0f, true).interval));
    CHECK(motion_trail(c, 2.0f, false).count == 7); // Kept within 5.
    REQUIRE(set_scripted_discipline(c, "celerity", 0));
    CHECK(motion_trail(c, 1.0f, true).count == 0);
}

TEST_CASE("Disciplines: Auspex's auras, how far, and Protean's heat above it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    Character malk = Character::from_template(rules, "Player_Malkavian", 1);
    CHECK(aura_sight(malk).kind == AuraSight::Kind::None);
    malk.set("Auspex", 5);
    const float radius[] = {200, 324, 578, 872, 1200}; // stats.txt's Auspex_Radius.
    for (int level = 1; level <= 5; ++level) {
        REQUIRE(activate_discipline(malk, "Auspex", level) == Activation::Activated);
        const AuraSight s = aura_sight(malk);
        CHECK(s.kind == AuraSight::Kind::Aura);
        CHECK(s.level == level);
        CHECK(s.radius == radius[level - 1]);
        malk.set("BloodPool", 10);
    }
    end_all_disciplines(malk);
    // Protean above Auspex: heat.
    Character gangrel = Character::from_template(rules, "Player_Gangrel", 1);
    gangrel.set("Protean", 2);
    REQUIRE(activate_discipline(gangrel, "Protean", 2) == Activation::Activated);
    CHECK(aura_sight(gangrel).kind == AuraSight::Kind::Heat);
    CHECK(aura_sight(gangrel).radius == 324);
    // Its claws: one of the two groups, by the action's Predependency
    // ("Clan != Toreador" here), not both.
    const auto in_force = [&](const char* group) {
        return std::count(gangrel.effects().begin(), gangrel.effects().end(), std::string(group));
    };
    CHECK(in_force("Discipline (Protean-Feral_Claws)") == 1);
    CHECK(in_force("Discipline (Protean-Feral_Claws-Toreador)") == 0);
    // The clawed form (Excluded_Equipment's "Value Clawed_Form"): the fists
    // taken, the claws given, and nothing else to be wielded, not even the
    // empty hands; the claws are what comes to hand.
    CHECK(gangrel.current("Excluded_Equipment") ==
          *rules.value_of_name(*rules.stat("Excluded_Equipment"), "Clawed_Form"));
    CHECK(gangrel.current("Excluded_Equipment") == 2);
    CHECK_FALSE(gangrel.items.contains("item_w_fists"));
    CHECK(gangrel.items.at("item_w_claws") == 1);
    CHECK(gangrel.can_wield("item_w_claws"));
    CHECK_FALSE(gangrel.can_wield("item_w_fists"));
    CHECK_FALSE(gangrel.can_wield("item_w_unarmed"));
    CHECK_FALSE(gangrel.can_wield("item_w_thirtyeight"));
    gangrel.items["item_w_thirtyeight"] = 1;
    CHECK(gangrel.next_best_weapon() == "item_w_claws");
    end_all_disciplines(gangrel);
    CHECK(in_force("Discipline (Protean-Feral_Claws)") == 0);
    // Over: the Default table again, the fists back, the claws gone; the
    // heaviest weapon carried is then the gun (3; the fists 1).
    CHECK(gangrel.current("Excluded_Equipment") == 0);
    CHECK(gangrel.items.at("item_w_fists") == 1);
    CHECK_FALSE(gangrel.items.contains("item_w_claws"));
    CHECK(gangrel.can_wield("item_w_fists"));
    CHECK(gangrel.can_wield("item_w_unarmed"));
    CHECK(gangrel.can_wield("item_w_thirtyeight"));
    CHECK(gangrel.can_wield("item_g_lockpick")); // "Normal No_Npc".
    CHECK_FALSE(gangrel.can_wield("item_w_claws"));
    CHECK_FALSE(gangrel.can_wield("item_g_wallet"));    // "Never".
    CHECK_FALSE(gangrel.can_wield("item_g_astrolite")); // Nothing said, and no weapon.
    CHECK_FALSE(gangrel.can_wield("no_such_item"));
    CHECK(gangrel.next_best_weapon() == "item_w_thirtyeight");
    // A gun without rounds is as good as any (HasAnyAmmo is always true);
    // it goes before the lighter melee weapon.
    gangrel.items["item_w_katana"] = 1;
    gangrel.magazines["item_w_thirtyeight"] = 0;
    gangrel.ammo["item_w_thirtyeight"] = 0;
    CHECK(gangrel.next_best_weapon() == "item_w_thirtyeight");
    gangrel.items.erase("item_w_katana");
    // Protean 4's claws are stronger ones (a lethality of 12; 5's 16).
    gangrel.set("Protean", 5);
    gangrel.set("BloodPool", 10);
    REQUIRE(activate_discipline(gangrel, "Protean", 4) == Activation::Activated);
    CHECK(gangrel.next_best_weapon() == "item_w_claws_protean4");
    CHECK_FALSE(gangrel.items.contains("item_w_claws"));
    const auto lethality = [&](const char* item) {
        return formats::vdata_field(rules.item_defs.at(item).activations.at(0), "BaseLethality");
    };
    CHECK(lethality("item_w_claws") == "8");
    CHECK(lethality("item_w_claws_protean4") == "12");
    CHECK(lethality("item_w_claws_protean5") == "16");
    end_all_disciplines(gangrel);
    gangrel.set("BloodPool", 10);
    REQUIRE(activate_discipline(gangrel, "Protean", 5) == Activation::Activated);
    CHECK(gangrel.next_best_weapon() == "item_w_claws_protean5");
    end_all_disciplines(gangrel);
    CHECK(gangrel.items.at("item_w_fists") == 1);
    CHECK(gangrel.current("Excluded_Equipment") == 0);
    CHECK(aura_effect("Calm", false) == "D_AuspexAura_Calm_Emitter");
    CHECK(aura_effect("Angry", true) == "D_AuspexAura_Angry_Kindred_Emitter");
    CHECK(aura_effect("Afraid", true, true) == "D_AuspexAura_Afraid_Diablerist_Emitter");
}

// The hotkeys (docs/UI.md#hotkeys): init_hotkeys as creation's Accept sends
// it (vampire.dll 0x1016cf30), an original save's numbers read back, and
// OpenBL's saves keeping them.
TEST_CASE("Character: hotkeys, as init_hotkeys sets them and saves keep them") {
    Rules rules = test::character_rules();
    rules.item_names.insert("item_w_fists");
    rules.item_names.insert("item_w_thirtyeight");
    Character c = Character::from_template(rules, "Player_Malkavian", 1);
    c.init_hotkeys();
    using T = Character::HotkeyType;
    CHECK(c.hotkeys[0].type == T::Melee);
    CHECK(c.hotkeys[0].name == "item_w_fists");
    CHECK(c.hotkeys[1].type == T::Ranged);
    CHECK(c.hotkeys[1].name == "item_w_thirtyeight");
    // The disciplines it may have, in stats order: Auspex at one dot (power
    // 1, then 1 again); Obfuscate is not the template's (-1), so the second
    // and third pairs stay empty.
    CHECK(c.hotkeys[2].name == "Auspex");
    CHECK(c.hotkeys[2].level == 1);
    CHECK(c.hotkeys[3].level == 1);
    CHECK(c.hotkeys[4].name.empty());
    CHECK(c.hotkeys[6].type == T::Discipline);
    CHECK(c.hotkeys[6].name.empty());
    CHECK(c.hotkeys[8].type == T::Bloodpack);
    CHECK(c.hotkeys[9].type == T::BlueBloodpack);

    // An original save's: CRC32 of the classname, index | level << 16.
    std::array<std::int32_t, 10> types{2, 3, 1, 0, 0, 0, 0, 0, 6, 0}, data{};
    data[0] = static_cast<std::int32_t>(0xC692DDB4u); // crc32("item_w_fists")
    data[1] = static_cast<std::int32_t>(0x6CECF4B5u); // crc32("item_w_thirtyeight")
    data[2] = 1 | (2 << 16);                          // Obfuscate (index 1), power 2.
    c.set_saved_hotkeys(types, data);
    CHECK(c.hotkeys[0].name == "item_w_fists");
    CHECK(c.hotkeys[1].name == "item_w_thirtyeight");
    CHECK(c.hotkeys[2].name == "Obfuscate");
    CHECK(c.hotkeys[2].level == 2);
    CHECK(c.hotkeys[8].type == T::ElderVitae);

    formats::KvNode saved;
    c.save_state(saved);
    Character back = Character::from_template(rules, "Player_Malkavian", 1);
    back.load_state(saved);
    for (std::size_t i = 0; i < 10; ++i) {
        CHECK(back.hotkeys[i].type == c.hotkeys[i].type);
        CHECK(back.hotkeys[i].name == c.hotkeys[i].name);
        CHECK(back.hotkeys[i].level == c.hotkeys[i].level);
    }
}

TEST_CASE("Disciplines: Celerity on the move and Protean are supernatural acts") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules rules = Rules::load(fs);
    const formats::BspFile bsp;
    World world(bsp);
    Player& player = world.spawn_player();
    player.set_character(Character::from_template(rules, "Player_Brujah", 1));
    Character& c = *player.character();
    // Celerity 1 is never seen; Celerity 3 is, while the player moves:
    // a supernatural act of 2 for half a second (vampire.dll 0x1017e760).
    c.set("Active_Celerity", 1);
    player.set_velocity({100, 0, 0});
    discipline_acts(world, player);
    CHECK(world.acts().supernatural == 0);
    c.set("Active_Celerity", 3);
    player.set_velocity({0, 0, 0});
    discipline_acts(world, player);
    CHECK(world.acts().supernatural == 0);
    player.set_velocity({3, 2, 0}); // Speed squared 13, over 12.
    discipline_acts(world, player);
    CHECK(world.acts().supernatural == 2);
    CHECK(world.acts().supernatural_until == doctest::Approx(world.time() + 0.5));
    CHECK(world.acts().last_supernatural == "Celerity 3");
    // Protean 4 is an act of 4 (0x1017e840: 1, 2, 2, 4, 5).
    c.set("Active_Celerity", 0);
    c.set("Active_Protean", 4);
    discipline_acts(world, player);
    CHECK(world.acts().supernatural == 4);
    CHECK(world.acts().last_supernatural == "Protean 4");
}

TEST_CASE("Disciplines: Auspex reads a mood off the NPC's state, as vampire.dll's 0x1029e750") {
    using S = sim::NpcState;
    CHECK(sim::aura_mood(S::Combat, false) == "Angry");
    CHECK(sim::aura_mood(S::Hunting, false) == "Angry");
    CHECK(sim::aura_mood(S::Alert, false) == "Suspicious");
    CHECK(sim::aura_mood(S::CriminalSuspicion, true) == "Suspicious");
    for (const S s : {S::Playdead, S::Prone, S::Fleeing, S::Retreating, S::Cowering, S::Oblivious}) {
        CHECK(sim::aura_mood(s, false) == "Afraid");
    }
    CHECK(sim::aura_mood(S::Dead, false).empty());
    // The rest by how it feels about the player: a hater keeps calm.
    CHECK(sim::aura_mood(S::Idle, true) == "Calm");
    CHECK(sim::aura_mood(S::Idle, false) == "Innocent");
    CHECK(sim::aura_mood(S::Dialog, false) == "Innocent");
    CHECK(sim::aura_mood(S::Script, true) == "Calm");
    // A frenzy and D_MILDLY_CRAZY come before the state.
    CHECK(sim::aura_mood(S::Combat, false, true) == "Frenzied");
    CHECK(sim::aura_mood(S::Combat, false, false, true) == "Confused");
    CHECK(sim::aura_effect(sim::aura_mood(S::Idle, false), true) == "D_AuspexAura_Innocent_Kindred_Emitter");
}

TEST_CASE("Characters integration: a template's own ClanEffect, and the shield's look an effect alone gives") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    sim::Rules rules = sim::Rules::load(fs);
    const auto guardian = [&] { return sim::Character::from_template(rules, "BloodGuardian", 0); };
    // The shipped guardian has none: shielded only while its buffer or its
    // hit's flag says so.
    sim::Character c = guardian();
    CHECK_FALSE(sim::blood_shield_look(c));
    CHECK_FALSE(sim::impact_blood_shield(c));
    // Bloodlines Prelude I names one in the template itself.
    const auto t = std::find_if(rules.templates.begin(), rules.templates.end(), [](const formats::CharTemplate& x) {
        return x.template_name == "BloodGuardian";
    });
    REQUIRE(t != rules.templates.end());
    t->general.emplace_back("ClanEffect", "Discipline (Thaumaturgy-Bloodshield)");
    c = guardian();
    CHECK(c.fx("Fx_Bloodshield") > 0);
    CHECK(sim::blood_shield_look(c));
    CHECK_FALSE(sim::impact_blood_shield(c)); // (Its look alone: it takes its damage whole.)
}

TEST_CASE("Clans: numbered by their template's place, a mod's past the original's nine, kept by name in saves") {
    Rules rules = test::character_rules();
    rules.added_clans = {{"Hunter", "Mercenary", "", false}, {"Player_Caitiff", "Caitiff", "", true}};
    formats::CharTemplate caitiff = *std::find_if(rules.templates.begin(), rules.templates.end(), [](const auto& t) {
        return t.template_name == "Player_Malkavian";
    });
    caitiff.template_name = "Player_Caitiff";
    for (auto& [key, value] : caitiff.general) {
        if (formats::iequals(key, "Clan")) {
            value = "Caitiff";
        }
    }
    rules.templates.push_back(caitiff);
    CHECK(rules.clan_number("Ventrue") == 8);
    CHECK(rules.clan_number("caitiff") == 10);
    CHECK(rules.clan_template(9) == "Hunter");
    CHECK(rules.clan_template(2) == "Player_Brujah");
    CHECK(rules.clan_of_template("player_caitiff") == 10);
    CHECK(rules.clan_of_template("Player_Gangrel") == 3);
    CHECK(rules.playable_clans() == std::vector<int>{2, 3, 4, 5, 6, 7, 8, 10});

    const Character c = Character::from_template(rules, "Player_Caitiff", 1);
    CHECK(c.current("Clan") == 10);
    CHECK(c.clan() == "Caitiff");
    CHECK(c.clan_template() == "Player_Caitiff");
    // Loaded with other mods played: the same clan, by its number there.
    formats::KvNode saved;
    c.save_state(saved);
    Rules others = rules;
    others.added_clans.insert(others.added_clans.begin(), {"Player_Other", "Other", "", true});
    Character back = Character::from_template(others, "Player_Malkavian", 1);
    back.load_state(saved);
    CHECK(back.current("Clan") == 11);
    others.added_clans.clear();
    Character without = Character::from_template(others, "Player_Malkavian", 1);
    without.load_state(saved);
    CHECK(without.current("Clan") == 0);
}

TEST_CASE("Quests: the journal's four files, and no other quests_*.txt") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // As Prelude II has it: its table, and an old copy left beside it.
    const auto table = [](std::string_view title, std::string_view text) {
        return test::bytes("QuestTable { Quest { \"Title\" \"" + std::string(title) +
                           "\" CompletionState { \"ID\" \"1\" \"Type\" \"incomplete\" \"Description\" \"" +
                           std::string(text) + "\" } } }");
    };
    test::TempDir tmp;
    const auto system = tmp.path() / "vdata" / "system";
    test::write_raw(system / "quests_downtown.txt", table("Chase", "new"));
    test::write_raw(system / "quests_downtown - Kopie.txt", table("Chase", "old"));
    test::write_raw(system / "quests_main.txt", table("Main", "main"));
    // A title in two of the files: the first's in the original's order.
    test::write_raw(system / "quests_chinatown.txt", table("Twice", "chinatown"));
    test::write_raw(system / "quests_santamonica.txt", table("Twice", "santamonica"));
    const vfs::GameFileSystem fs(*dir, {tmp.path().string()});
    const Rules rules = Rules::load(fs);
    REQUIRE(rules.quest("Chase"));
    CHECK(rules.quest("Chase")->region == "downtown");
    CHECK(rules.quest("Chase")->states.at(0).description == "new");
    CHECK_FALSE(rules.quest("Main"));
    REQUIRE(rules.quest("Twice"));
    CHECK(rules.quest("Twice")->region == "santamonica");
    CHECK(rules.quest("Romero")); // The game's own, where the mod has none.
}

TEST_CASE("The example mod's clan, over the game's own tables") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const std::filesystem::path mod = std::filesystem::path(OPENBL_EXAMPLES_DIR) / "example_clan";
    const vfs::GameFileSystem fs(*dir, {mod.string()});
    CHECK(fs.patch_problems().empty());
    CHECK(fs.patched_files().size() == 4);
    const Rules rules = Rules::load(fs);
    const auto clan = rules.clan_number("Wanderer");
    REQUIRE(clan);
    CHECK(*clan >= Rules::kFirstAddedClan);
    CHECK(rules.playable_clans() == std::vector<int>{2, 3, 4, 5, 6, 7, 8, *clan});
    CHECK(rules.clan_number("Brujah") == 2);

    // The clan's bonus counts, and Autolevel buys from its own list.
    const Character c = Character::from_template(rules, "Player_Example_Wanderer", 1);
    const Character other = Character::from_template(rules, "Player_Brujah", 1);
    CHECK(c.current("Clan") == *clan);
    CHECK(c.current("Obfuscate") == 1);
    REQUIRE(c.trait("Sneaking"));
    CHECK(*c.trait("Sneaking") == *other.trait("Sneaking") + 1);
    Creation creation(rules, "Player_Example_Wanderer", 0);
    REQUIRE(creation.chargen_template());
    creation.auto_level(*creation.chargen_template());
    CHECK(creation.character().current("Dexterity") == 2);
    CHECK(creation.character().current("Stealth") == 2);
}

TEST_CASE("The disciplines' pictures go by their number in stats.txt, as the HUD's script has them") {
    // As Bloodlines Antitribu: other disciplines under the original's names,
    // their pictures given by number.
    Rules rules;
    rules.stats = formats::parse_stats(formats::parse_keyvalues(R"(StatData {
        Disciplines {
            Costs { }
            Stat { Name Dominate InternalName Animalism Max 5 }
            Stat { Name "Blood Buff" InternalName Shield_of_Faith Max 5 }
            Stat { Name Other InternalName Corpus_Vampirus Max 5 }
            Stat { Name Own InternalName My_Own Max 5 Gfx_Orb "hud/My_Orb" }
        } })"));
    const DisciplineArt art(formats::parse_keyvalues(R"("640_hud" { SpriteData {
        "discipline_0"  // Dominate
        { "640" { "file" "hud/Disciplines/Dominate_Base" "x" "0" "y" "0" "width" "128" "height" "128" } }
        "discipline_unsel_0" { "640" { "file" "hud/Disciplines/Dominate" } }
        "discipline_sel_0" { "640" { "file" "hud/Disciplines/Dominate_Sel" } }
        "discipline_1" { "640" { "file" "hud/Disciplines/blood_strength_base" } }
        "discipline_3" { "640" { "file" "hud/other" } }
        } })"));
    CHECK(art.orb(rules, "Animalism") == "hud/disciplines/dominate_base");
    CHECK(art.tile(rules, "animalism", false) == "hud/disciplines/dominate");
    CHECK(art.tile(rules, "Animalism", true) == "hud/disciplines/dominate_sel");
    CHECK(art.orb(rules, "Shield_of_Faith") == "hud/disciplines/blood_strength_base");
    // None in the script: by the name.
    CHECK(art.tile(rules, "Shield_of_Faith", true) == "hud/disciplines/shieldoffaith_sel");
    CHECK(art.orb(rules, "Corpus_Vampirus") == "hud/disciplines/blood_strength_hud");
    CHECK(art.tile(rules, "Corpus_Vampirus", false) == "hud/disciplines/bloodstregth");
    CHECK(DisciplineArt().orb(rules, "Animalism") == "hud/disciplines/animalism_hud");
    // A mod's own word comes first.
    CHECK(art.orb(rules, "My_Own") == "hud/my_orb");

    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const Rules game = Rules::load(fs);
    const DisciplineArt own = DisciplineArt::load(fs);
    CHECK(own.orb(game, "Animalism") == "hud/disciplines/animalism_base");
    CHECK(own.orb(game, "Corpus_Vampirus") == "hud/disciplines/blood_strength_base");
    CHECK(own.orb(game, "Mind_Shield") == "hud/disciplines/mindshield_base");
    for (const formats::StatCategory& category : game.stats) {
        if (!formats::iequals(category.key, "Disciplines")) {
            continue;
        }
        CHECK(category.stats.size() == 17);
        for (const formats::StatDef& d : category.stats) {
            CAPTURE(d.internal_name);
            CHECK(fs.exists("materials/" + own.orb(game, d.internal_name) + ".vmt"));
            // The tiles are those OpenBL named them by before.
            CHECK(own.tile(game, d.internal_name, false) == DisciplineArt().tile(game, d.internal_name, false));
            CHECK(own.tile(game, d.internal_name, true) == DisciplineArt().tile(game, d.internal_name, true));
        }
    }
}

TEST_CASE("The example mod's disciplines and feat, over the game's own tables") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const std::filesystem::path mod = std::filesystem::path(OPENBL_EXAMPLES_DIR) / "example_discipline";
    const vfs::GameFileSystem fs(*dir, {mod.string()});
    CHECK(fs.patch_problems().empty());
    CHECK(fs.patched_files().size() == 5);
    const Rules rules = Rules::load(fs);
    const vfs::GameFileSystem vanilla(*dir);
    const Rules before = Rules::load(vanilla);
    CHECK(original_discipline("celerity"));
    CHECK_FALSE(original_discipline("Example_Warding"));

    Character c = Character::from_template(rules, "Player_Brujah", 1);
    const Character plain = Character::from_template(before, "Player_Brujah", 1);
    CHECK(c.current("Example_Warding") == 1);
    CHECK(c.current("Example_Hexes") == 1);
    CHECK(c.current("Celerity") == plain.current("Celerity"));
    CHECK(Character::from_template(rules, "Player_Toreador", 1).current("Example_Warding") == -1);

    // On oneself: its cost, its effect while it lasts, its end.
    c.set("Example_Warding", 2);
    c.set("BloodPool", 5);
    REQUIRE(c.trait("Automatic_Soak_Successes"));
    const int soak = *c.trait("Automatic_Soak_Successes");
    REQUIRE(activate_discipline(c, "Example_Warding") == Activation::Activated);
    CHECK(c.current("Active_Example_Warding") == 2);
    CHECK(c.current("BloodPool") == 4);
    CHECK(*c.trait("Automatic_Soak_Successes") == soak + 2);
    CHECK_FALSE(discipline_particles(c).empty());
    run_disciplines(c, 19.0);
    CHECK(c.current("Active_Example_Warding") == 2);
    run_disciplines(c, 2.0);
    CHECK(c.current("Active_Example_Warding") == 0);
    CHECK(*c.trait("Automatic_Soak_Successes") == soak);
    // Scripts' own way, and an aimed one is not for it.
    CHECK(set_scripted_discipline(c, "example_warding", 3));
    CHECK(*c.trait("Automatic_Soak_Successes") == soak + 3);
    CHECK_FALSE(set_scripted_discipline(c, "example_hexes", 1));
    CHECK(activate_discipline(c, "Example_Hexes") == Activation::Targeted);

    // Aimed at others: its powers from the mod's own file, the game's as before.
    CHECK(rules.discipline_targets.size() == before.discipline_targets.size() + 2);
    const auto* falter = rules.discipline_power("Example_Hexes", 1);
    const auto* wither = rules.discipline_power("Example_Hexes", 2);
    REQUIRE(falter);
    REQUIRE(wither);
    CHECK(falter->internal_name == "Example_Hexes_Falter");
    CHECK(wither->internal_name == "Example_Hexes_Wither");
    const auto usable = usable_disciplines(c);
    CHECK(std::find(usable.begin(), usable.end(), "Example_Warding") != usable.end());
    CHECK(std::find(usable.begin(), usable.end(), "Example_Hexes") != usable.end());

    // The feat: both its stats, and its place on the sheet.
    REQUIRE(c.trait("Example_Athletics"));
    CHECK(*c.trait("Example_Athletics") == *c.trait("Dexterity") + *c.trait("Stamina"));
    CHECK_FALSE(plain.trait("Example_Athletics"));
    const auto feat = std::find_if(rules.feats.begin(), rules.feats.end(),
                                   [](const auto& f) { return f.internal_name == "Example_Athletics"; });
    REQUIRE(feat != rules.feats.end());
    CHECK(feat->sheet_group == "Covert");

    // Saved, loaded with the mod, and without it.
    formats::KvNode saved;
    c.save_state(saved);
    Character with = Character::from_template(rules, "Player_Brujah", 1);
    with.load_state(saved);
    CHECK(with.current("Example_Warding") == 2);
    CHECK(with.current("Active_Example_Warding") == 3);
    Character without = Character::from_template(before, "Player_Brujah", 1);
    without.load_state(saved);
    CHECK(without.current("Celerity") == c.current("Celerity"));
    run_disciplines(without, 1.0);
}
