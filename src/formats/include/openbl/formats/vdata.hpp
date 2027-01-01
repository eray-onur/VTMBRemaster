#pragma once

// Typed views of the vdata/system rule tables: stats, feats, clan and NPC
// templates, quests, vendors, discipline powers, leveling templates, histories
// and item tables. See docs/formats/text_data.md.
//
// Each parse_* function takes the file's KeyValues document (parsed with
// KvOptions::escaped_quotes) and never throws. Values the game evaluates are
// kept as strings (e.g. the cost formula "Current_Rating * 4"); fields that
// are always numbers are converted, with 0 for anything unparseable.

#include "openbl/formats/keyvalues.hpp"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::formats {

// The leaf key/value pairs of one block, in file order.
using VdataFields = std::vector<std::pair<std::string, std::string>>;

// First value for `key` (case-insensitive), or empty.
std::string_view vdata_field(const VdataFields& fields, std::string_view key);

// --- stats.txt ---------------------------------------------------------------

// A stat's Action block: what it does at some of its values. With "Triggers"
// "Inc", once each time it is raised to such a value (a stat change, "Stat"
// "BloodPool -1"); without, for as long as it holds such a value (a trait
// effect group, "Effect" "Discipline (Auspex1)"). "Function" names engine code
// ("BloodHealFunc").
// A particle effect a stat's action shows on its character: Potence's
// "D_Potence_1BP_Emitter" at "Bip01 pelvis", "Tree" (the original also has
// "Bone" attachments).
struct StatParticle {
    std::string definition;
    std::string bone;
    std::string attach_type;
};

struct StatAction {
    std::string triggers;  // "Inc", or empty.
    std::string value;     // The values it applies at: ">0", "1", "<3".
    std::string stat;      // "BloodPool -1".
    std::string effect;    // A trait effect group's InternalName.
    std::string function;
    std::vector<StatParticle> particles;
    // Its Predependency keys ("Clan != Toreador"): it applies only while
    // each holds (CVStatAction_t's list at +0x10, tested as it is applied,
    // vampire.dll 0x1022eec8). Two in vanilla, Protean's two claw groups.
    std::vector<std::string> predependencies;
};

struct StatDef {
    std::string name, internal_name, help_text;
    std::string name_mapping; // String table used to display values, if any.
    std::string raise_cost;   // Formula; empty to use the category's.
    std::vector<std::string> level_help; // HelpTextH1..: "Level 1: Nightwisp Ravens".
    // HelpTextL1..: what each level does ("Activation Cost: 1 Blood. ..."),
    // one for each of level_help's, empty where the file has none.
    std::vector<std::string> level_text;
    int min = 0, max = 0, default_value = 0;
    bool disabled = false;
    // Its Table blocks by InternalName, values by index ("Attribute_Order_Lookups":
    // which attribute group each order puts first, second and third).
    std::map<std::string, std::vector<int>> tables;
    // The first value of each of those tables as written ("Presence_Jitter_Scalar" "1.25").
    std::map<std::string, float> table_first;
    // "Max" naming another stat ("Max" "Celerity": an active discipline's
    // level goes up to the discipline's); empty if a number.
    std::string max_stat;
    // "Min" naming another stat (Bloodlines Prelude's hunters: Shield of
    // Faith's is "Active_Fortitude"): it is never read below that one.
    std::string min_stat;
    // Durations: "Initial_N" seconds at level N, "Add_N" more when renewed
    // (index N-1); empty without the block.
    std::vector<float> initial_durations, add_durations;
    // "IncPredependency" lines: what must hold to raise it ("BloodPool > 0").
    std::vector<std::string> inc_predependencies;
    std::vector<StatAction> actions;
    // Every leaf field as written (Gfx_Hud, Is_Instant, Snd_ActivateUI, ...).
    VdataFields fields;
};

struct StatCategory {
    std::string key; // Block name: Attributes, Abilities, Disciplines, ActiveDisciplines, ...
    std::string name, internal_name;
    std::string new_cost, raise_cost; // Formulas.
    std::vector<StatDef> stats;
};
std::vector<StatCategory> parse_stats(const KvDocument& doc);

// --- feats.txt ---------------------------------------------------------------

// A lookup table indexed by a trait value (rules_tables.txt's, feats.txt's).
struct RuleTable {
    std::string name, internal_name;
    bool clamping = false; // Indices past the end use the last entry.
    std::vector<float> values;
};

struct FeatDef {
    std::string name, internal_name, help_text;
    std::vector<std::string> bases; // Stats the feat is derived from (Base0, Base1, ...).
    // Display2nd0, ...: stats the sheet adds after the feat's value, "(+2)":
    // the automatic successes of Potence and Fortitude.
    std::vector<std::string> second;
    std::string pc_weighting, npc_weighting; // Dice-roll tables.
    int max_value = 0;
    bool disabled = false;
    // *OpenBL's* "SheetGroup": the group of the character sheet's feats a
    // mod's own feat is listed in (Combat, Covert, Mental or Soak); empty
    // for the game's, which the sheet lists by itself.
    std::string sheet_group;
    // Its Table blocks (Inspection's Inspection_Vision_Distances, ...), as
    // rules_tables.txt's.
    std::vector<RuleTable> tables;
};
std::vector<FeatDef> parse_feats(const KvDocument& doc);

// --- clandoc000.txt, npctemplate*.txt ----------------------------------------

// A clan or NPC stat template ("ClanData").
struct CharTemplate {
    std::string template_name, parent; // parent: ParentTemplateName, or empty.
    std::string name, description;
    // The character screen's Info tab: the clan's advantage and penalty.
    std::string short_description, short_penalty;
    VdataFields general, attributes, abilities, disciplines, numina, resistances;
    bool disciplines_block = false; // It has one, if empty: its Numina are then not read.
    VdataFields reactions_to;     // Reactions/To: clan -> reaction.
    VdataFields loiter_activities; // Activity -> weight.
};
std::vector<CharTemplate> parse_char_templates(const KvDocument& doc);

// The template merged over its ParentTemplateName chain: a child's fields
// replace its parent's with the same key. Unknown parents end the chain; a
// cycle is cut where it repeats. Returns an empty template if `name` is unknown.
CharTemplate resolve_char_template(const std::vector<CharTemplate>& templates, std::string_view name);

// --- quests_*.txt ------------------------------------------------------------

struct QuestState {
    int id = 0;
    std::string description;
    std::string type; // success, failure or incomplete.
    // Experience: an award's title in experience_table.txt ("Carson01"), as
    // all but one state gives it, or a number.
    std::string award_xp;
    int award_money = 0;
    std::string event; // Script run on reaching the state, if any.
};

struct Quest {
    std::string title;        // Used by dialogue and scripts.
    std::string region; // The journal's region tab, one of kQuestRegions.
    std::string display_name; // Journal heading.
    std::vector<QuestState> states;
};
std::vector<Quest> parse_quests(const KvDocument& doc);
// The journal's regions, each with its quests in vdata/system/quests_<region>.txt:
// the four files the original names in its code, in its order (vampire.dll
// 0x105b1080, client.dll 0x102ccf58). It reads no other quests_*.txt.
inline constexpr std::array<std::string_view, 4> kQuestRegions{"santamonica", "downtown", "hollywood", "chinatown"};

// --- vendors.txt -------------------------------------------------------------

struct VendorItem {
    std::string name, internal_name; // An item class, e.g. item_w_knife.
    bool ammo_only = false;
    int min_stage = 0;        // Plot stage from which the item is sold.
    int min_vendor_state = 0;
};

struct Vendor {
    std::string name, internal_name, image;
    std::vector<VendorItem> items;
};
std::vector<Vendor> parse_vendors(const KvDocument& doc);

// --- disciplinetgt_*.txt -----------------------------------------------------

// A targeted discipline power. Its effect blocks (Hit_Human, Hit_Strata_N,
// AoE, Effect_Src_Instant, ...) are kept as KeyValues in `block`.
struct DisciplinePower {
    std::string name, internal_name, discipline;
    int level = 0;
    std::string blood_cost, recovery_time; // Numbers as written.
    bool overt = false;
    KvNode block;
};
std::vector<DisciplinePower> parse_discipline_powers(const KvDocument& doc);

// --- levelingtemplate_000.txt ------------------------------------------------

struct LevelingTemplate {
    std::string name, internal_name, clan_dependency;
    std::vector<VdataFields> levels; // Stat -> value at each level.
    struct Group {
        std::string dependency;
        std::vector<VdataFields> levels;
    };
    std::vector<Group> level_groups;
    // Both in file order, as the original processes them: each Level with the
    // dependency of its LevelGroup (empty outside one).
    struct Step {
        std::string dependency;
        VdataFields level;
    };
    std::vector<Step> steps;
};
std::vector<LevelingTemplate> parse_leveling_templates(const KvDocument& doc);

// --- histories000.txt --------------------------------------------------------

struct HistoryDef {
    std::string internal_name, name, description, short_description, short_penalty_description;
    std::string effect;             // Trait effect applied.
    std::string critter_scope, genders_disallowed;
};
// HistoryData blocks only; UNUSED_HistoryData is skipped.
std::vector<HistoryDef> parse_histories(const KvDocument& doc);

// --- vdata/items/<class>.txt ---------------------------------------------------

// An item's own file ("WeaponData"): what the inventory shows of it.
// An item's equip_mask and an excluded-equipment table's flags
// (vampire.dll's names at 0x105c7638, a bit each in that order).
namespace equip {
inline constexpr std::uint32_t kNever = 1, kBlueBlood = 2, kNoBlueBlood = 4, kWolfForm = 8, kNoWolfForm = 0x10,
                               kClawedForm = 0x20, kNoClawedForm = 0x40, kNpc = 0x80, kNoNpc = 0x100;
} // namespace equip
// One name's flag (0x1025b740): "normal" is no_wolfform and no_clawedform;
// 0 for a name that is none.
std::uint32_t equip_flag(std::string_view name);
// `mask` with the names in `text` (space-separated) added, as the original
// adds each (a flag other than "never" takes "never" off).
std::uint32_t add_equip_flags(std::uint32_t mask, std::string_view text);
// An item's flags (0x1025b630): a weapon's or an armour's (item_w_, item_a_)
// start as "normal", any other item's as "never"; then its equip_mask's names.
std::uint32_t equip_mask(std::string_view item_name, std::string_view text);

struct ItemDef {
    std::string print_name, description;
    std::string type; // item_type: "weapon_melee", "weapon_firearm", "weapon_thrown", "armor", "generic", "hidden", ...
    bool droppable = true;
    bool stackable = false; // is_stackable: carried as a count (blood packs), not one by one.
    // stack_limit: the most one stack holds (10 if not given). (The
    // "stacklimit" some items give, 100, is read by neither DLL.)
    int stack_limit = 10;
    int blood_points = 0;   // bloodpoints_restored: a blood pack's points of blood.
    int worth = 0;          // item_worth: barter prices start from it.
    // player_sell: what the price a vendor gives for it starts from; its
    // worth when the file does not say (vampire.dll 0x1025a914).
    int player_sell = 0;
    // DmgSpecialInfo (0x1025a997): carried, it takes the damage a critter of
    // class `critter` does its carrier down to `percent` of it, with a sound
    // (the Rune of the Third Eye against gargoyles; sim::special_damage).
    // `percent` 0: the item has no such block.
    struct SpecialDamage {
        std::string critter; // CritterClass, an entity's classname.
        int percent = 0;     // DmgModifier ("50%" when the block has none).
        std::string sound;   // SoundFX.
    };
    SpecialDamage special_damage;
    // restrict_flags: a vendor buys it only if its StartBarter restrict
    // flags share a bit with these (0: any vendor; client.dll 0x1007d790).
    // No vanilla item sets them.
    int restrict_flags = 0;
    int bucket = 0, bucket_position = 0; // Its weapon menu, and its place there.
    int magazine = 0; // Guns: the Magazine block's Size (rounds); 0: none.
    // Guns: the Magazine block's Default_Size (what an NPC's gun is loaded
    // with as it is given one: at least 1) and Dropped_Ammo (an NPC's gun it
    // drops holds 1 to this many rounds).
    int magazine_default = 0, dropped_ammo = 0;
    // Guns: the Magazine block's ammo_worth (123 if not given), what a
    // magazine of rounds bought from a vendor is worth, and, for a Type
    // other than None, its ammoprintname, ammodescription and ammoinfomodel
    // (the vendor's tile of a gun the player carries shows them:
    // client.dll 0x10184c2b).
    int ammo_worth = 0;
    // Guns: whether it has a Magazine block (the item window's gun figures,
    // client.dll 0x10184e62), and the block's ReloadTime (seconds).
    bool has_magazine = false;
    float reload_time = 0;
    std::string ammo_print_name, ammo_description, ammo_info_model;
    // Guns: reload_single, a round at a time (the Ithaca's shells:
    // m_bReloadsSingly); and item_flags (vampire.dll's default 8), whose 2
    // keeps an empty gun from reloading by itself.
    bool reload_single = false;
    int item_flags = 8;
    // The first activation's Ammo_Type ("ThirtyeightRound"): the ammunition
    // it takes, whose most carried skill1.cfg sets (sim::Rules::ammo_caps).
    std::string ammo_type;
    std::string info_model; // The model the inventory turns in its window.
    std::string world_model; // playermodel: drawn lying in the world (w_null.mdl: none).
    std::string view_model;  // viewmodel: in first person (w_null.mdl: none).
    std::string camera_class; // Whether readying it changes the view (game::parse_camera_class).
    bool hides_hands = false; // hides_hands_model: that model has its own.
    // wieldmodel_m, wieldmodel_f: in a man's or a woman's hands, bone-merged.
    std::string wield_model_m, wield_model_f;
    // SpriteData: the inventory tile when selected ("weapon") and not
    // ("weapon_s"), with their size in a 640x480 layout.
    std::string sprite, sprite_unselected;
    // SpriteData's status0..status3 and their _s (the wallet's, Money_0 to
    // Money_3): chosen by the money carried (client.dll 0x1016ead0).
    std::vector<std::pair<std::string, std::string>> status_sprites;
    // "ammo" and "ammo2": shown, selected and not, in a container's or a
    // vendor's column for a class the player carries already (guns, blood packs).
    std::string sprite_ammo, sprite_ammo_unselected;
    float sprite_width = 100, sprite_height = 64;
    // The crosshair (docs/UI.md#crosshair). "crosshair" and "crosshair2":
    // a sprite one, its file (item_w_unarmed's ring; the guns and melee
    // weapons have theirs commented out). uses_accuracycursors: the guns'
    // accuracy crosshair instead, from these SpriteData names, with
    // client.dll's defaults (its reader, 0x101a4a6a): Interactive_Crosshair,
    // Crosshair_UP (the four pieces), Crosshair_X (the middle), Crosshair_Zero
    // (the middle alone, Crosshair_09 by default). (Its Acc_Crosshair00..09
    // are read too but drawn by nothing.)
    std::string sprite_crosshair, sprite_crosshair_lit;
    bool uses_accuracy_cursors = false;
    std::string crosshair_interactive = "hud/Crosshairs/Crosshair_Interactive";
    std::string crosshair_up = "hud/Crosshairs/Crosshair_UP";
    std::string crosshair_x = "hud/Crosshairs/Crosshair_X";
    std::string crosshair_zero = "hud/Crosshairs/Crosshair_09";
    // Armour: wield_effect, the trait effect group in force while it is worn
    // ("Item (Light Leather)": Armor_Rating +2, Dexterity -1); and its index,
    // the digit its sprite's name ends in ("..._A2": "these need to be here
    // to be 'correct' armor indexes for the code"), which picks the clan
    // template's body (M_Body2, F_Body2) and the clan's inventory picture.
    // -1 for what is no armour.
    std::string wield_effect;
    // An occult item's equip_effect: the group in force while it is carried
    // ("Item (Occult Obfuscate)": Obfuscate's Duration 140%).
    std::string equip_effect;
    // occult_power: the power it gives ("regen": the Odious Chalice's
    // blood from kills, used from the inventory); empty for none.
    std::string occult_power;
    // A research book's: the skill it raises (upgrade_ability: "dodge",
    // "computer" ...), the Research it asks (knowledge_min) and its grade
    // ("low", "mid", "high"), which says at what ratings it can be read.
    std::string upgrade_ability, grade;
    int knowledge_min = 0;
    int armor_index = -1;
    // A weapon's Activation blocks, as their leaf fields ("Tag" "Primary",
    // "BaseLethality" "8", "Dmg" "2 Bashing Close_Combat_Brawl DMG_FIST").
    std::vector<VdataFields> activations;
    // The index of the activation tagged `tag` ("Primary", "PrimaryMode2",
    // "Secondary": vampire.dll looks its blocks up by Tag, 0x102517e0), or
    // npos. primary(mode): the attack in fire mode `mode` (0 Primary, 1
    // PrimaryMode2, the Toggle_Primary_Mode guns' other); the first
    // activation when none is tagged so (*OpenBL's*: item_w_unarmed has no
    // tags), 0 when there is none.
    std::size_t activation_index(std::string_view tag) const;
    std::size_t primary(int mode = 0) const;
    float knockback_chance = 0; // Melee weapons: knockback_chance.
    // can_stakedmg: it can go through a vampire's heart. In the shipped files
    // the crossbows and four blades have it; the original never asks it
    // (OpenBL does: docs/scripting/melee.md#staking).
    bool can_stake = false;
    // Its shots as projectiles (fires_projectile; and others' bullets while
    // the player's Celerity is 3 or more): projectile_velocity (units a
    // second), projectile_model and projectile_particles, with vampire.dll's
    // defaults (CWeaponRanged's data reader, 0x10259f80).
    bool fires_projectile = false;
    float projectile_velocity = 1000;
    std::string projectile_model = "models/weapons/projectile/bullet01.mdl";
    std::string projectile_particles = "BulletTrail_Emitter"; // Empty when the item says "" (the crossbow).
    // projectile_impact_sound (+0x50070): played by each projectile where it
    // hits (its touch, 0x101eec30: volume 1, attenuation 0.8). In the game's
    // files Ming Xiao's spit alone has one; the Unofficial Patch's crossbows too.
    std::string projectile_impact_sound;
    // projectile_sticks (0x1025a42b): its projectile stays where it hits
    // (the throwing star, Ming Xiao's spit; not the crossbows).
    bool projectile_sticks = false;
    // A scoped gun's Scope_Ranges ("0, 5": the fovs its Zoom_Out_Loop
    // cycles through, 0 the view's own; at most 5, vampire.dll 0x1025ab68)
    // and its ZoomSway keys, with vampire.dll's defaults (0x1025a157): the
    // sway's speed in radians a second, picked from DeltaMagnitudeMin to Max
    // for each stretch of TimerMin to TimerMax seconds.
    std::vector<int> scope_ranges;
    float zoom_sway_speed_min = 0.6f, zoom_sway_speed_max = 3.0f;
    float zoom_sway_timer_min = 0.5f, zoom_sway_timer_max = 2.0f;
    // anim_prefix: what wielding it is called in activities (ACT_BLOCK_BASEBALLBAT).
    std::string anim_prefix;
    // Like (*OpenBL's*, for a mod's weapon): the class of the game's whose
    // stances, layers and impacts it has, which the original's code keeps by
    // class name; empty: its own (docs/MODS.md#a-new-item).
    std::string like;
    // equip_mask ("ClawedForm", "Normal No_Npc", "Never"): who may wield it,
    // as written; and its flags (equip_mask(): sim::Rules::load sets them,
    // the item's name deciding what an item that says nothing gets). An
    // ItemDef made by hand is a normal weapon's.
    std::string equip_mask_text;
    std::uint32_t equip_mask = equip::kNoWolfForm | equip::kNoClawedForm;
    // weight: which weapon is taken when the one in hand goes (the
    // heaviest that may be wielded: GetNextBestWeapon, vampire.dll
    // 0x101413e0): fists and unarmed 1, melee weapons 2, guns 3, claws 10.
    int weight = 0;
    // is_visible_in_hud: listed in the weapon menus (the claws are not).
    bool visible_in_hud = true;
    // CriminalLevel: what attacking with it is to onlookers (docs/scripting/reactions.md).
    int criminal_level = 0;
    // Guns: the particle emitters of a shot's muzzle flash and smoke on the
    // world model (muzzleflash_particle, muzzlesmoke_particle) and the view
    // model (viewmuzzleflash_particle, viewmuzzlesmoke_particle); empty: the
    // default MuzzleFlash_Emitter, no smoke (docs/formats/models.md#animation).
    std::string muzzle_flash, muzzle_smoke, view_muzzle_flash, view_muzzle_smoke;
    // muzzleflash_particle given and empty (the crossbows', the throwing
    // star's): its shots make no muzzle flash light (vampire.dll 0x10238890;
    // the original's default, MuzzleFlash_Emitter, is for one not given).
    bool no_muzzle_flash = false;
    // SoundData blocks: by lowercase name ("pickup", "swish", "attack",
    // "attack_npc", "empty", "deploy", "reload", ...), the files under
    // sound/ ("sound1", "sound2", ...: one is picked). The item's own, each
    // activation's (parallel to `activations`), and its magazine's.
    using SoundLists = std::map<std::string, std::vector<std::string>, std::less<>>;
    SoundLists sounds;
    std::vector<SoundLists> activation_sounds;
    SoundLists magazine_sounds;
    std::string sound_group; // "sound_group": its Weapons scheme folder ("Katana").
    std::string impact_group; // "impact_snd_group": its blows' impact sounds (fist, blade, metal, wood, bullet).
    // A sound's files: the activation's, else the magazine's, else the item's.
    const std::vector<std::string>* sound(std::string_view name, std::size_t activation = 0) const;
};
ItemDef parse_item_def(const KvDocument& doc);

// --- items.txt ---------------------------------------------------------------

struct ItemTypeDef {
    std::string name, internal_name, inventory_section;
    bool is_weapon = false, is_wielded = false, is_worn = false;
};

struct StartingEquipment {
    std::string name, internal_name;
    int money = 0;
    std::vector<std::string> items;
};

// An ExcludedEquip table ("equipment that is *not* wieldable by a
// particular critter"): an item whose equip_mask has any of `excluded`, or
// none of `required` when there are any, cannot be wielded (the check,
// vampire.dll 0x10220460). A character's Excluded_Equipment stat is its
// table's place in the list: Default (no claws, no wolf's), Clawed_Form
// (only the claws: Protean 2 and up, a frenzy), ...
struct ExcludedEquipment {
    std::string name, internal_name;
    std::uint32_t excluded = 0, required = 0;
    bool allows(std::uint32_t item_mask) const {
        return !(item_mask & equip::kNever) && !(item_mask & excluded) && (required == 0 || (item_mask & required));
    }
};

struct ItemTables {
    std::vector<std::pair<std::string, bool>> inventory_sections; // Internal name, displayed.
    std::vector<ItemTypeDef> item_types;
    std::vector<StartingEquipment> starting_equipment;
    std::vector<ExcludedEquipment> excluded_equipment;
    std::vector<VdataFields> botch_types;
    std::vector<VdataFields> activation_types;
};
ItemTables parse_item_tables(const KvDocument& doc);

// --- Flat parameter tables ---------------------------------------------------

// Value at a '/'-separated block path, e.g. "RuleData/VampFrenzy_Info/Dmg_Amount"
// in rules.txt (case-insensitive, first match). Empty if absent.
std::string_view vdata_lookup(const KvDocument& doc, std::string_view path);
// The same as a number, or `fallback` if absent or not numeric.
float vdata_number(const KvDocument& doc, std::string_view path, float fallback = 0.0f);
// Values of keys prefix0, prefix1, ... in order, stopping at the first gap.
std::vector<float> vdata_series(const KvNode& block, std::string_view prefix = "");

// rules_tables.txt: lookup tables indexed by a trait value (RuleTable, above).
std::vector<RuleTable> parse_rule_tables(const KvDocument& doc);

// traiteffects000.txt: what clans, histories, disciplines, numina and items
// do to stats. Modifiers are as written ("+1", "*2", "Max", a formula, ...).
struct TraitEffect {
    std::string trait, modifier, display_override;
    std::string new_cost, raise_cost; // Only with a "Cost" modifier.
};
struct TraitEffectGroup {
    std::string category, internal_name;
    std::vector<TraitEffect> effects;
};
std::vector<TraitEffectGroup> parse_trait_effects(const KvDocument& doc); // UNUSED_ entries skipped.

// reactions000.txt: how traits change other characters' reactions.
struct ReactionRule {
    std::string targets;      // e.g. "Kindred(!Gangrel)", "ALL".
    std::string who_modifies; // e.g. "Others".
    std::string modifier;     // e.g. "-5", "*2", "Reaction + ((Reaction - 50)*2)".
};
struct ReactionGroup {
    std::string category, internal_name;
    std::vector<ReactionRule> reactions;
};
std::vector<ReactionGroup> parse_reactions(const KvDocument& doc);

// stealth.txt: detection scalars by light level (rows) and stealth (columns).
struct StealthTables {
    std::vector<std::vector<float>> vision_scalar, vision_cone_scalar; // [light][stealth]
    std::vector<float> hearing_distance; // By stealth.
    std::vector<float> light_range;      // By light level.
};
StealthTables parse_stealth_tables(const KvDocument& doc);

// stealthkillrules.txt: the deaf zone behind an NPC where it neither hears
// the player sneaking up nor stops a stealth kill (docs/scripting/stealth_kills.md).
struct StealthKillRules {
    // DeafZoneArc: the zone's whole angle in degrees by the Sneaking feat
    // (entry 0 is feat 1); a short table's last value serves the rest.
    std::vector<float> deaf_arc{25, 36, 46, 57, 67, 78, 88, 99, 109, 120};
    float feat_min = 1, feat_max = 10;
    float hearing_min = 0, hearing_max = 3; // StatInfo's HearingScalarMin/Max.
    float dist_max = 70;                    // StealthKillDistMax: how far a kill reaches.
};
StealthKillRules parse_stealth_kill_rules(const KvDocument& doc);

// sound_volume_table.txt: how far NPCs hear noises (docs/scripting/perception.md).
struct SoundVolumeTable {
    std::vector<float> volumes;       // VolumeLevels: units an average human hears each level at.
    std::vector<bool> occludable;     // OccludedVolumeLevels: whether the world stops it.
    std::map<std::string, int> types; // SoundTypes: a kind of noise ("PLAYER_FOOTSTEP_WALK") -> its level.
    float player_run_speed = 128;     // MiscData: faster than this is running.
};
SoundVolumeTable parse_sound_volume_table(const KvDocument& doc);

// dicerolls.txt: dice-roll weighting tables and result names.
struct DiceRollTables {
    std::vector<float> health_modifiers;
    std::vector<std::pair<std::string, std::vector<float>>> weightings; // Normal, Light, Heavy.
    std::vector<std::string> difficulty_names, success_names, roll_result_names;
};
DiceRollTables parse_dice_rolls(const KvDocument& doc);

// dispositiontable.txt: NPC moods. A disposition may appear several times
// (variants); CopyDataFrom names another to inherit from.
struct Disposition {
    std::string name;
    VdataFields fields, default_expression, eye_target, loud_expressions;
};
std::vector<Disposition> parse_dispositions(const KvDocument& doc);

// infobartypes.txt: the HUD's messages by type (InfoBarMessages/InfoBarMsg,
// in file order, which is the type's number and its Infobar_Strings index).
struct InfobarType {
    std::string internal_name;
    bool needs_gender = false;    // Its sound comes in a male and a female form.
    bool hud_msg = false;         // A line of the feedback window at the top left; else the centred message.
    bool filter_multiple = false; // Not shown again while one of its type shows.
    bool reset_timer = false;     // Repeated, it starts the one showing over instead.
    bool disabled = false;
    std::string print_type;       // Default, Data, Passed_Str, Compound_Passed_Str.
    int r = 230, g = 230, b = 255;
};
std::vector<InfobarType> parse_infobar_types(const KvDocument& doc);

// disciplinetgt_NNN.txt: the powers aimed at others (Animalism, Dementation,
// Dominate, Presence, Thaumaturgy), one file a discipline, a DisciplineTgt
// block a power (docs/scripting/disciplines.md#powers-aimed-at-others).
struct DisciplineTargetParticle {
    std::string name;        // ParticleName.
    std::string entity;      // disc_particle (ends with the effect), env_particle.
    std::string attach_type; // BoneSinglePoint, BoneTree, BoneTreeWithColors, ScreenCenter, ...
    std::string attach_name; // The bone (Bip01 Head, Bip01 Spine); empty for the tree or the screen.
    bool first_person = false; // Particle_FirstPerson: on the caster's screen.
    bool detach = false;       // Left where it was made.
    float rate = 1, opacity = 1, size = 1; // RateMin, OpacityMin, SizeMin.
};
// A block of a power's definition: its own key-values, the particles and
// sounds it plays (Particle_ThirdPerson, Particle_FirstPerson and SoundFX
// children), and its other child blocks by name (Effect_Tgt_Hit, OnEnd,
// OnInterrupt, Trigger_Casting, OnCallback, TraitEffect, ...). FREEME_ and
// Old_ blocks, the files' commented-out ones, are left out.
struct DisciplineBlock {
    VdataFields fields;
    std::vector<DisciplineTargetParticle> particles;
    std::vector<std::string> sounds;
    std::vector<std::pair<std::string, DisciplineBlock>> blocks;
    std::string_view field(std::string_view key) const { return vdata_field(fields, key); }
    const DisciplineBlock* block(std::string_view name) const;
};
struct DisciplineTarget {
    std::string name, internal_name, discipline;
    int level = 0;
    std::string highlight_particle; // TgtHightlightParticle: on what the player aims at.
    int blood_cost = 0;
    bool overt = false;             // Seen as the discipline's use by onlookers.
    int supernatural_level = 0;     // SupernaturalLvl: the act it is to them.
    float recovery_time = 0;        // Seconds before the next use.
    bool remove_on_damage = false;  // ShouldRemove_OnTakeDamage: the hit ends when the target is hurt...
    bool remove_on_bump = false;    // ...or bumped.
    bool trigger_ai_sound = false;
    // AoE: how far (Range), from the caster or the target (Source), and
    // what is affected (Affects: Target, Self, Radius, Cone), with the
    // block's other fields (MaxRadius, ...).
    float range = 0;
    std::string source, affects;
    VdataFields aoe;
    VdataFields filters; // Affects_Filters: who may be affected at all (Critter 1, No_Self 1).
    // Affects_Table, in order: the first whose filters the target meets
    // decides its hit table, by chance (Mapping: Chance%, HitTable) and
    // else its nested tables' or the Default_Mapping's.
    struct Table {
        VdataFields filters;
        // Percent (100 without a Chance: the original's GetInt default,
        // vampire.dll 0x101daf06), hit table.
        std::vector<std::pair<int, std::string>> chances;
        // Each Mapping's Count: how many in one cast may get its table (0:
        // any; Pestilence's deaths, 0x101daf19).
        std::vector<int> counts;
        std::string default_hit;
        // Its own Affects_Tables (Pestilence's, by chance within a stratum):
        // looked at when no Mapping took the target (0x101db4a0).
        std::vector<Table> nested;
    };
    std::vector<Table> tables;
    DisciplineBlock source_instant; // Effect_Src_Instant: on the caster as it is used.
    DisciplineBlock source_hit;     // Effect_Src_Hit: on the caster as it lands.
    std::optional<DisciplineBlock> projectile; // Projectile: Speed, Model, Particle, ParticleDiesOnHit, SoundFX.
    // The Hit_* tables, each with what it InheritFrom folded in: the
    // parent's fields it does not set, its particles and sounds when it has
    // none, its blocks it lacks.
    std::vector<std::pair<std::string, DisciplineBlock>> hits;
    VdataFields fields; // The block's other key-values.
    std::vector<std::pair<std::string, DisciplineBlock>> blocks; // Its other blocks.
    const DisciplineBlock* hit(std::string_view name) const;
};
std::vector<DisciplineTarget> parse_discipline_targets(const KvDocument& doc);

} // namespace openbl::formats
