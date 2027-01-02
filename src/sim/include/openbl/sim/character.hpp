#pragma once

// Characters' sheets and the rules behind them (docs/scripting/characters.md).
//
// The rules come from the game data (vdata/system): the stats every character
// has (stats.txt), clan templates (clandoc000.txt), quests, experience awards,
// starting kits and the items that exist. A Character holds one character's
// values: every stat with a base and a current value, as the original keeps
// them, plus money, quests, inventory and ammunition.

#include "openbl/formats/script_text.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/formats/vdata.hpp"
#include "openbl/sim/physics.hpp"
#include "openbl/sim/follower.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::sim {

// Case-insensitive ordering, for names the game compares without case.
struct ILess {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const;
};

// The same names hashed and compared, for a table read many times a frame.
struct IHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const;
};
struct IEqual {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const;
};

// rules.txt's numbers for damage and healing (openbl/sim/damage.hpp); the
// defaults are vampire.dll's, for a file without them.
struct HealthRules {
    // Jumping: falls up to SafeFallDist cause nothing; past it, a die per
    // FallDistPerDmg.
    float safe_fall_dist = 240, fall_dist_per_dmg = 120;
    // VampHeal_Info: every `heal_rate` seconds, `heal_percent` percent of
    // Max_Health heals (VampHeal_Type 0; 1 and 2 take it of the damage and of
    // what is left); slower by Aggravated_Heal_Delay_Percent while aggravated
    // damage is left.
    float heal_rate = 1.5f;
    int heal_percent = 5;
    int aggravated_heal_delay_percent = 100;
    int blood_to_health = 10; // VampFeedingHeal_Info: health a blood point heals.
    // Occult_Info: the Odious Chalice fills a blood point every this many
    // kills, holding at most this many.
    int occult_regen_kill_count = 5, occult_regen_max_blood = 10;
    // Damage_Info: the difficulty of the soak roll and of melee's defence
    // roll, for the player and for NPCs.
    int soak_difficulty_pc = 3, soak_difficulty_npc = 7;
    int defense_difficulty_pc = 3, defense_difficulty_npc = 7;
    // MakePlayerUnkillable: damage stops here (vampire.dll's constant).
    int unkillable_cap = 75;
    // Melee_Reactions: how a melee blow's margin (openbl/sim/damage.hpp)
    // turns out, each "this or less". For the attacker: blocked hard, else
    // blocked, else it hits. For the defender: a dodge with a counter, a
    // dodge, a block, a staggering block, else hit (knocked back). (The
    // shipped rules.txt: -3, -1; -3, -1, 1, 4.)
    float attacker_blocked_major = -3, attacker_blocked = 0;
    float defender_dodge_attack = -4, defender_dodge = -2, defender_block = 0, defender_block_stagger = 2;
    // Discipline_Info/Potence_ScreenShake: the shake of a Potence killing
    // blow (amplitude, frequency, seconds, radius; the shipped file: 10, 200,
    // 0.5, 750).
    float potence_shake_amplitude = 25, potence_shake_frequency = 150, potence_shake_duration = 1,
          potence_shake_radius = 750;
    // Obfuscate_Info/Obf_Broke_Reset_Delay: seconds after Obfuscate's cover
    // breaks before it hides the player again (the shipped file: 2.5).
    float obfuscate_reset_delay = 2.5f;
    // Obfuscate_Info/Obf_StealthAtk_Bonus_Percent1..5: a melee blow from
    // Obfuscate's cover (the swing that broke it) does this percent of its
    // damage, by the level (vampire.dll's default 200 for each, 0x10146608;
    // the shipped file: 0, 0, 150, 200, 300). sim::stealth_attack_scale.
    std::array<float, 5> obfuscate_stealth_attack_percent{200, 200, 200, 200, 200};
    // Obfuscate_Info/StealthMeter_FudgePercent: the sneak HUD's orb turns
    // orange within 100 plus this percent of a threat's (stealth-shrunk)
    // seek distance (the shipped file: 14; vampire.dll adds the 100 as it
    // reads it, 0x101e66d3; sim::threat_reading).
    float stealth_meter_fudge_percent = 14;
    // VampFrenzy_Info (openbl/sim/frenzy.hpp): the blow that calls for a
    // frenzy check (26 points, or 22 aggravated), the checks' difficulty
    // (5), the blood under which the dice shrink (5), the cooldowns after a
    // frenzy (190 s) and after one resisted (120 s), the blood under which
    // hunger checks come (3), at a difficulty (5) less the blood.
    int frenzy_dmg_amount = 26, frenzy_aggr_dmg_amount = 22, frenzy_default_difficulty = 5,
        frenzy_blood_min_penalty = 5, frenzy_blood_min_for_hunger = 3, frenzy_hunger_difficulty = 5;
    float frenzy_success_cooldown = 190, frenzy_failure_cooldown = 120;

    static HealthRules from_rules_txt(const formats::KvDocument& doc);
};

// A weapon whose rounds go with it (docs/scripting/containers.md#guns-and-their-rounds):
// a magazine to it (Size more than 0), not hidden, not carried as a count
// (the original's pickup stacks those first, 0x10173f90).
bool keeps_rounds(const formats::ItemDef& def);

struct Rules {
    // rules.txt.
    HealthRules health;
    std::vector<formats::StatCategory> stats;
    std::vector<formats::CharTemplate> templates;
    std::vector<formats::Quest> quests;
    formats::ExperienceTable experience;
    formats::ItemTables items;
    // Feats (feats.txt): skills worked out from stats, such as Persuasion
    // (Charisma + Academics).
    std::vector<formats::FeatDef> feats;
    // Classnames of the items that exist (vdata/items/<name>.txt).
    std::set<std::string, ILess> item_names;
    // Each item's own file, by classname.
    std::map<std::string, formats::ItemDef, ILess> item_defs;
    // The groups the items' equip_effect names (Character::sync_equip_effects).
    std::set<std::string, ILess> equip_effects;
    // vendors.txt: who sells what.
    std::vector<formats::Vendor> vendors;
    // levelingtemplate_000.txt: how AutoLevel and the creation wizard spend points.
    std::vector<formats::LevelingTemplate> leveling;
    // histories000.txt: the backgrounds, in order (Character::history).
    std::vector<formats::HistoryDef> histories;
    // rules.txt's Physics_Hand: what the player can lift and how.
    PhysicsHandRules hand;
    // rules.txt's Zombie_Grapple_Info: the zombies' lunge and hold.
    ZombieGrabRules zombie_grab;
    // rules.txt's Npc_Follower_Info: how near followers keep to their boss.
    FollowerRules followers;
    // rules.txt's Ming_Xiao_Info: Ming Xiao's fight (openbl/sim/ming_xiao.hpp).
    MingXiaoRules ming_xiao;
    // rules_tables.txt: number tables by name (Barter_Buy_Adjustment, ...),
    // then feats.txt's (Inspection_Vision_Distances, ...).
    std::vector<formats::RuleTable> tables;
    // stealth.txt and sound_volume_table.txt: what NPCs see and hear of the
    // player (openbl/sim/perception.hpp).
    formats::StealthTables stealth;
    formats::SoundVolumeTable sound_volumes;
    // stealthkillrules.txt: the deaf zone behind NPCs (openbl/sim/stealth_kill.hpp).
    formats::StealthKillRules stealth_kill;
    // traiteffects000.txt: what clans, histories, disciplines and items do to
    // stats ("Discipline (Auspex1)": Wits +1).
    std::vector<formats::TraitEffectGroup> trait_effects;
    const formats::TraitEffectGroup* trait_effect(std::string_view internal_name) const;
    // A table's value at `index` (clamped to its ends); `fallback` if there
    // is no such table.
    float table(std::string_view name, int index, float fallback = 0.0f) const;
    const formats::Vendor* vendor(std::string_view name) const;
    // The class a weapon goes by where the original's code knows its own by
    // name: its Like's if it names one there is, else itself.
    std::string weapon_kind(std::string_view item) const;
    // The name tables stats map their values through ("Gender", "AttributeOrder", ...).
    std::map<std::string, std::vector<std::string>, ILess> name_tables;
    // infobartypes.txt: the HUD's message types, in their order (World::infobar).
    std::vector<formats::InfobarType> infobar_types;
    // The powers aimed at others (vdata/system/disciplinetgt_NNN.txt, every
    // file in turn), in file order.
    std::vector<formats::DisciplineTarget> discipline_targets;
    // The `level`-th power of `discipline` (from 1), as the original finds
    // it (vampire.dll 0x101e1250): the discipline's first in the list and
    // the ones after it, so the five the player casts, which each file puts
    // before the ones cast back (Bloodsuckers' Return). nullptr past them.
    const formats::DisciplineTarget* discipline_power(std::string_view discipline, int level) const;
    const formats::InfobarType* infobar_type(std::string_view internal_name) const;
    // cfg/skill1.cfg's sk_max_* by Ammo_Type: the most of each ammunition a
    // character may carry (vampire.dll's ammunition table, 0x10355810, names
    // each type's cvar; the game runs `exec skill%d.cfg` at skill 1). A cvar
    // the file does not set is 0, its default.
    std::map<std::string, int, ILess> ammo_caps;
    // A gun's (its Ammo_Type's); 0 for one whose ammunition is not known.
    int ammo_cap(std::string_view gun) const;

    // The clans past the original's nine: a clan's number is its template's
    // place in the clandoc files (Clear 0, Human 1, Player_Brujah 2 ...
    // Player_Ventrue 8), so these are the templates from the tenth on:
    // vanilla's Leopold1 to 3, the Unofficial Patch's hunters in their
    // places (its scripts know 9, 10 and 11), a mod's own
    // (docs/MODS.md#a-new-clan). Saves keep them by their template's name.
    static constexpr int kFirstAddedClan = 9;
    struct AddedClan {
        std::string template_name, name, effect; // "Player_Caitiff", its Clan, its ClanEffect.
        bool playable = false; // Its General "Playable" 1 (OpenBL's): character creation lists it.
    };
    std::vector<AddedClan> added_clans;
    std::optional<int> clan_number(std::string_view clan) const;
    std::string_view clan_name(int number) const;
    // The template of a clan, and the clan whose template it is.
    std::string clan_template(int number) const;
    std::optional<int> clan_of_template(std::string_view template_name) const;
    // Its trait effects' group ("Clan (Nosferatu)").
    std::string clan_effect(int number) const;
    // Those a player can choose, in the order creation lists them.
    std::vector<int> playable_clans() const;

    // Reads the rules from the game's vdata/system files and vdata/items.
    static Rules load(const vfs::GameFileSystem& files);

    const formats::StatDef* stat(std::string_view internal_name) const;
    // Whether a stat is one of the first `count` of stats.txt, in the file's
    // order through its categories (the original's stat numbers: 0 is
    // Attrib_Order, 1 to 9 the attributes).
    bool among_first_stats(std::string_view internal_name, std::size_t count) const;

    // Where a character keeps each stat: the stats' distinct names (without
    // case, the first of a name taken) in the categories' order, each to its
    // place. Shared by the characters made from these rules, so a stat is
    // found in one small table however many characters there are; laid out
    // again if the stats change before a character is made.
    struct StatLayout {
        std::unordered_map<std::string, std::uint32_t, IHash, IEqual> slots;
        std::vector<std::string> names; // By place.
        std::size_t stat_count = 0;     // All the categories' stats, as laid out.
        // What every character is asked each frame, by place: the
        // ActiveDisciplines categories' stats, Health and Max_Health
        // (kNone if the rules lack it).
        static constexpr std::uint32_t kNone = ~0u;
        std::vector<std::uint32_t> active_disciplines;
        std::uint32_t health = kNone, max_health = kNone;
        // The stats whose "Min" is another stat, and that one (vanilla has none).
        std::vector<std::pair<std::uint32_t, std::uint32_t>> floors;
    };
    std::shared_ptr<const StatLayout> stat_layout(bool again = false) const;

    const formats::Quest* quest(std::string_view title) const;
    // Experience for a named award (experience_table.txt); nullopt if unknown.
    std::optional<int> experience_award(std::string_view title) const;
    // A value's position in a stat's name table ("Mental_Social_Physical" in
    // AttributeOrder is 4), or a starting kit's in items.txt.
    std::optional<int> value_of_name(const formats::StatDef& stat, std::string_view name) const;

private:
    mutable std::shared_ptr<const StatLayout> stat_layout_;
};

// A discipline power as the HUD names it.
struct DisciplinePower {
    std::string discipline; // Internal name: "Animalism".
    int level = 0;
    std::string name;       // "Nightwisp Ravens".
};

// The original's numbers for its clans, as scripts (vamputil.IsClan) and saves
// use them. Templates and OpenBL name clans by string. Those of mods are
// known to Rules::clan_number and clan_name alone.
std::optional<int> clan_number(std::string_view clan);
std::string_view clan_name(int number);

// The keys that go on the keyring (vampire.dll's CItemKeyGeneric: every
// item_k_ class but the Sarcophagus Key, which has a class of its own).
inline constexpr std::string_view kKeyring = "item_g_keyring";
bool goes_on_keyring(std::string_view item);

class Character {
public:
    struct Value {
        int base = 0;
        int current = 0;
    };

    // Every stat at its default.
    explicit Character(const Rules& rules);
    // A new character from a clan template ("Player_Malkavian"): its stats,
    // clan, and starting kit (money and items). Disciplines the template does
    // not give are -1, unavailable. gender: 0 female, 1 male. Throws
    // std::invalid_argument if there is no such template.
    static Character from_template(const Rules& rules, std::string_view template_name, int gender);

    // A stat by its internal name ("Strength", "Stealth", "Active_Auspex").
    std::optional<Value> stat(std::string_view internal_name) const;
    // Its value now, 0 if no such stat. One whose "Min" names another stat
    // is never less than that one's (CVStatList's reading, vampire.dll
    // 0x102012d0).
    int current(std::string_view internal_name) const;
    // The same without that minimum: what the stat itself was set to.
    int own(std::string_view internal_name) const;
    // current("Health") and current("Max_Health"), found by their places
    // (dead() asks them of every NPC, many times a frame).
    int health() const;
    int max_health() const;
    // Whether any ActiveDisciplines stat is above 0 (the discipline effects
    // ask every character each frame).
    bool any_active_discipline() const;
    // Sets both values, clamped to the stat's range.
    void set(std::string_view internal_name, int value);
    // Adds to both values, clamped to the stat's range (and bloodpool to
    // bloodpool_max); returns the new current value.
    int add(std::string_view internal_name, int amount);

    // Trait effect groups in force (docs/scripting/disciplines.md#effects),
    // as active disciplines add them: each changes stats' current values (the
    // base stays), feats, and Fx_ traits (Fx_Motion_Trail ...); an item it
    // names is given while it holds ("item_w_claws" "+1") or taken
    // ("item_w_fists" "-1"). A group added twice counts twice.
    void add_effect(std::string_view group);
    void remove_effect(std::string_view group);
    const std::vector<std::string>& effects() const { return effects_; }
    // An Fx_ trait's value from the effects in force; 0 without one.
    int fx(std::string_view name) const;
    // A modifier of kind `kind` ("Duration", "Damage", "BloodCost") on
    // `trait` from the effects in force: the last one in the order they
    // came, `start` without one (Effect_ModInfo, vampire.dll 0x101f9ff0:
    // each matching effect replaces the value, none adds; a "%" after the
    // number changes nothing).
    int effect_value(std::string_view kind, std::string_view trait, int start) const;
    // The "Damage N" on `trait`, 0 without one: on BloodPool, the feeding
    // bonus (docs/scripting/feeding.md#drinking).
    int damage_mod(std::string_view trait) const;
    // A discipline's "Duration N%" or "Damage N%", 100 without one.
    int effect_percent(std::string_view kind, std::string_view trait) const;
    // The occult items' equip_effect groups in force, one for each carried
    // (docs/scripting/characters.md#occult-items): the original applies one
    // as the item is given (CBaseCombatWeapon's Equip, vt+0x4a8, 0x10252ea0)
    // and takes it off as it goes (vt+0x4ac, 0x10252a90). Run each frame
    // (Session::advance), as items change hands in many places; a group too
    // many goes, one missing comes.
    void sync_equip_effects();

    // The character's history, its place in Rules::histories; -1: none
    // (vampire.dll +0x13a0, the scripts' `vhistory`). Setting it takes the old
    // one's trait effect off and puts the new one's on (SetVHistory,
    // 0x10337980).
    int history() const { return history_; }
    void set_history(int index);
    // Whether the character may have it (0x101e9f90): its Genders_Disallowed,
    // and its CritterScope, "ALL()" or the clans of "Kindred(...)".
    bool history_allowed(int index) const;
    // Another clan's template taken on ("Player_Ventrue"), as vclan does
    // (vampire.dll 0x100d6210, 0x10206aa0): each stat becomes what the new
    // template has (0x10206da0 sets it: the flag at 0x105a9230 that would
    // move it by the difference instead is cleared only around the player's
    // own setting up, 0x10206c70), so what was bought goes, and Humanity,
    // experience and the rest are the template's again; the clan's trait
    // effects change; the history goes; the clan it already is changes
    // nothing. OpenBL's: what is in force over a stat stays over it, the sex
    // is kept, and the active powers are left alone. Throws
    // std::invalid_argument if there is no such template.
    void change_clan(std::string_view template_name);
    // What the clan's template says of the character beyond its stats
    // (kindred, burning_death, the soak's and the knockback's flags...), for
    // the player's sheet read from a save, which holds the stats alone.
    // Nothing changes for a clan without a template.
    void take_clan_flags();

    // Fields by the original's keyvalue names, as scripts read and write
    // them: "stealth" is the current value, "base_stealth" the base one; a
    // few differ from the stat's name ("computers", "intimidate", "vhealth").
    std::optional<int> field(std::string_view name) const;
    bool set_field(std::string_view name, int value);

    bool male() const { return current("Gender") == 1; }
    // The template's General "Kindred": vampires soak with the Kindred soak
    // feats (openbl/sim/damage.hpp).
    bool kindred = true;
    // The template's General "Supernatural" (CBaseCombatCharacter::
    // IsSupernatural, vampire.dll 0x10337ff0: a kindred, or this), and
    // whether its "Disallow_FirearmsToBashing" leaves a gun's lethal damage
    // lethal on it (the template's bytes +0x8f, +0x9f; sim::ranged_damage).
    bool supernatural = false;
    bool firearms_to_bashing = true;
    bool boss = false; // The template's Boss.
    // Knocked back at all (not the template's "Disallow_Knockbacks",
    // CanBeKnockedBack, 0x103482e0), and whether its blows knock back the
    // player with a gun in hand ("KnockbackRangedPlayer"; the player's
    // CanBeKnockedBack, 0x1016eb20). The template's bytes +0x9e, +0xa0.
    bool knockbacks = true;
    bool knockback_ranged_player = false;
    // Burns to ash as it dies (docs/scripting/damage.md#burning-death): the
    // template's General "Has_Burning_Death", or a kindred without
    // "Disallow_Kindred_Death" (vampire.dll 0x10207df0, which CreateCorpse
    // asks; the template's bytes +0x98, +0x8c and +0x9d).
    bool burning_death = false;
    // Not the player: NPCs roll their soak and defence at Damage_Info's NPC
    // difficulties.
    bool npc = false;
    // What Obfuscate's cover makes of the player now (perception.hpp's
    // ObfuscateAction bits), and whether a broken cover is still within its
    // reset delay: Obfuscate's ObfuscateCanInc is the cover's own test at
    // the level asked for (vampire.dll 0x101467b0). Refused, the level is
    // left here for Perception to say why.
    std::uint32_t obfuscate_actions = 0;
    bool obfuscate_recovering = false;
    std::optional<int> obfuscate_refused;
    // Obfuscate's timer paused: the player keeping still under it
    // (perception.hpp's kObfuscateTimerRuns); run_disciplines leaves its
    // time alone.
    bool lurking = false;
    // In a paired act with another (the pair state at vampire.dll's
    // character +0x1538, +0x153c): here, feeding. Active_Protean's time
    // does not run out meanwhile (run_disciplines). The game keeps it.
    bool paired = false;
    // The template's DamageFilterBashing, ...Lethal, ...Aggravated and
    // ...Flame: what part of each kind of damage it takes (1: all).
    std::array<float, 4> damage_filter{1.0f, 1.0f, 1.0f, 1.0f};
    // The discipline selected for use (the original's m_iLastDiscipline:
    // what the right mouse button activates); empty: none chosen yet. And,
    // for one whose powers are chosen (Animalism, Dementation, Dominate,
    // Thaumaturgy), which power, from 1 (m_iLastDiscTgtMode + 1; 0: the
    // first). The others are used at their dots, whatever this holds.
    std::string selected_discipline;
    int selected_level = 0;
    // Whether the discipline's powers are chosen one by one (stats.txt's
    // Is_Instant 0), and how many the wheel offers (NumPowers, vampire.dll
    // 0x101e1650: its powers that cost blood, up to its dots; 0 for the
    // disciplines used whole).
    bool has_powers(std::string_view discipline) const;
    int power_count(std::string_view discipline) const;
    // The discipline the HUD shows in the blood ring and the right button
    // uses: the selected one at its selected power, else the first the
    // character has in the wheel's order (usable_disciplines; 0x10207483),
    // at its first power. nullopt: none.
    std::optional<DisciplinePower> shown_discipline() const;
    // What the blood ring calls a discipline at `level` (client.dll
    // 0x1004c21d): its power's own name (disciplinetgt_*.txt's Name:
    // "Trance", "Blood Strike") for one whose powers are chosen, else the
    // discipline's name.
    std::string power_name(std::string_view discipline, int level) const;
    // A trait as dialogue tests it ("Persuasion 2", "Humanity -5"): a feat's
    // value (the sum of its base stats' current values) or a stat's current
    // value, by name without case; nullopt if neither exists.
    std::optional<int> trait(std::string_view name) const;
    // A feat as the character sheet shows it (the client's Feats::FeatValue):
    // as trait, less the stealth volumes' bonus on Sneaking.
    std::optional<int> shown_trait(std::string_view name) const;
    // A feat from its stats' base values alone, no effect counted, at most
    // its MaxValue (client.dll 0x1014b200): the sheet writes a feat that
    // differs from it in blue. nullopt for what is no feat.
    std::optional<int> feat_base(std::string_view name) const;
    // The sum of a feat's Display2nd stats (0x1014b590), the sheet's "(+N)".
    int feat_second(std::string_view name) const;

    // The hotkeys, keys 1 to 9 and 0 (docs/UI.md#hotkeys; the player's
    // m_iHotkeyTypes and m_iHotkeyData, vampire.dll): what each runs. The
    // original keeps a weapon as its classname's CRC32 and a discipline as
    // its index with the level index + 1 above it; OpenBL keeps the names.
    enum class HotkeyType { None = 0, Discipline = 1, Melee = 2, Ranged = 3, Bloodpack = 4, BlueBloodpack = 5,
                            ElderVitae = 6 };
    struct Hotkey {
        HotkeyType type = HotkeyType::None;
        std::string name; // The weapon's classname, or the discipline's internal name.
        int level = 0;    // A discipline's power, from 1; 0: none chosen (a passive one).
    };
    std::array<Hotkey, 10> hotkeys{};
    // init_hotkeys (vampire.dll 0x1016cf30), as creation's Accept sends it:
    // key 1 the fists, 2 the .38, 3 to 8 the character's first three
    // disciplines, each at its first power then its second (the first again
    // with one dot; no power for a passive one), 9 a blood pack, 0 a blue one.
    void init_hotkeys();
    // A discipline's index in stats.txt's Disciplines (the original's id), or
    // -1; and the discipline at an index, or empty.
    int discipline_index(std::string_view name) const;
    std::string discipline_at(int index) const;
    // The hotkeys as the original stores them (an original save's
    // m_Local.m_iHotkeyTypes and m_iHotkeyData): a weapon by its
    // classname's CRC32 (matched against the items there are), a discipline
    // by its index | (level << 16).
    void set_saved_hotkeys(const std::array<std::int32_t, 10>& types, const std::array<std::int32_t, 10>& data);

    // What the player's hands hold (docs/scripting/melee.md#holstering), kept
    // here so level changes and saves carry it: the original's saves have it
    // in m_hActiveWeapon, m_hLastWeapon and m_hLastMeleeWeapon. A kind: 0
    // the empty hands, 1 the fists or a melee weapon, 2 a gun or a thrown one.
    struct InHand {
        int kind = 0;
        std::string item;
    };
    struct Hands {
        InHand now;
        InHand last;                        // What lastinv and holster take back.
        std::string melee = "item_w_fists"; // The melee weapon chosen, in hand or not.
        // While the claws are out: what they took the place of, with the
        // melee weapon chosen then.
        std::optional<InHand> before;
        std::string melee_before;
    };
    Hands hands;

    // The name given at character creation (the player's netname in an
    // original save).
    std::string player_name;
    int money = 0;
    // The Odious Chalice (item_p_occult_regen; sim::chalice_kill,
    // drink_chalice): kills left before its next blood point
    // (m_iRechargeKillCounter) and the blood it holds (m_iStolenBloodCount).
    int chalice_kills = 0, chalice_blood = 0;
    // What the mods' group rules gave an NPC (sim::GroupRules; OpenBL's), by
    // stat: so that a rule changed or gone later is known from what has
    // happened to the NPC since.
    std::map<std::string, int, ILess> by_rules;
    // Quest states by quest title.
    std::map<std::string, int, ILess> quests;
    // The quests the journal shows as new, in green, until the log is
    // closed on their region (an entry's new byte, +0x3c, cleared by
    // quest_log_close: vampire.dll 0x1017ce70). OpenBL sets it on every
    // state given.
    std::set<std::string, ILess> quests_new;
    // The region the journal opens on (m_iCurrQuestLogArea): that of the
    // quest whose state changed last (0x10182260), or the one it was closed
    // on since (0x1017ce7a).
    std::string quest_region{formats::kQuestRegions.front()};
    void see_quests(std::string_view region); // The log closed on it.
    // The journal's order (ASSIGNED_QUEST's iOrder): given when a quest is
    // first assigned, one more than the highest yet (vampire.dll 0x1017cc65),
    // kept through its later states. The journal lists each box highest
    // first, the newest quest at the top (client.dll's sort, 0x10189890).
    std::map<std::string, int, ILess> quest_order;
    void order_quest(const std::string& title) {
        if (quest_order.contains(title)) {
            return;
        }
        int highest = 0;
        for (const auto& [t, order] : quest_order) {
            highest = std::max(highest, order);
        }
        quest_order[title] = highest + 1;
    }
    // Whether one more of `item` may be carried (Inventory_Can_Insert,
    // vampire.dll 0x10334c20): a stackable one only while its stack is under
    // its stack_limit; at the limit it is refused, silently (no second
    // stack). (Inventory slots are not modelled: the rest always fits.)
    bool can_carry_one_more(std::string_view item) const;
    // `count` more of an item. A key goes on the keyring, once however often
    // it is had, and makes a keyring for who has none (vampire.dll
    // 0x10334f3c, 0x10407c40; docs/UI.md#the-keyring). It stays in `items`
    // under its own name, where locks and scripts look for it.
    void add_item(std::string_view item, int count = 1);
    // The keys on the keyring; none without one.
    std::vector<std::string> keys_on_ring() const;
    // Items carried, by classname, with how many.
    std::map<std::string, int, ILess> items;
    // Presence about it (CBaseCombatCharacter::UpdatePresenceEffect,
    // vampire.dll 0x10322b40; docs/scripting/disciplines.md#presence):
    // `presence_penalty`, the highest level of Presence at work on someone
    // not its friend whose effect radius it stands in (its "shaky hands",
    // 0x103232b0), and `presence_benefit`, what a friend's gives it by how
    // near it stands (0x10323210). Close_Combat_Brawl, Close_Combat_Melee
    // and Ranged_Combat take the benefit less the penalty (0x101e589d).
    // DisciplineHits::update_presence keeps them.
    int presence_penalty = 0, presence_benefit = 0;
    // *OpenBL's:* how much longer it takes between its attacks under the
    // player's Presence: 1.1 at level 1 to 1.5 at 5 (DisciplineHits::presence_beyond).
    float presence_pace = 1.0f;
    // What the trigger_stealth_mod volumes it stands in give its sneaking
    // (CBaseCombatCharacter's m_nStealthBonus, +0x1084: each one's
    // "stealth_modifier" added as it comes in, 0x1032f930, and taken as it
    // leaves, 0x1032f9f0). The Sneaking feat adds it, held within -10 and
    // 10 (GetStealthModifier, 0x1032fab0; 0x101e5892), so the stealth
    // tables read it; the character sheet, worked out on the client, does
    // not (docs/scripting/perception.md#stealth).
    int stealth_bonus = 0;
    // Whether it may wield `item` (Inventory_Can_Wield, vampire.dll
    // 0x10335a70): its Excluded_Equipment stat names a table of items.txt
    // (ExcludedEquipTables), which the item's equip_mask must pass. With
    // the Default table everything but the claws and the wolf's; with
    // Clawed_Form (Protean 2 and up, a frenzy) only the claws, not even the
    // empty hands (item_w_unarmed). True without a table; false for what
    // is no item.
    bool can_wield(std::string_view item) const;
    // The weapon taken when the one in hand may no longer be held
    // (GetNextBestWeapon, 0x101413e0): the heaviest (its item's `weight`) it
    // carries and may wield, an empty gun too (docs/scripting/melee.md#out-of-ammunition).
    // The first by name among equals (the original's: by its inventory's
    // slots). Empty with none.
    std::string next_best_weapon() const;
    // The armour worn (docs/scripting/characters.md#armour): an item_type
    // "armor" carried, empty for none (the light clothing of the starting
    // kit, item_a_lt_cloth, is worn as none is: no effect, the first body).
    // wear: its wield_effect's group in force in place of the last one's
    // (CBaseCombatCharacter's m_hActiveIArmor); false if it is no armour or
    // not carried. armor_index: its index (0 to 4), 0 for none.
    bool wear(std::string_view item);
    const std::string& armor() const { return armor_; }
    int armor_index() const;
    std::map<std::string, int, ILess> ammo; // Rounds carried, by weapon classname.
    // Rounds in each gun's magazine, by classname; a gun not in it is full.
    std::map<std::string, int, ILess> magazines;
    // Each Toggle_Primary_Mode gun's fire mode (formats::ItemDef::primary),
    // by classname; a gun not in it is in mode 0.
    std::map<std::string, int, ILess> fire_modes;
    // Takes a gun holding `rounds` (picked up, or from a loot screen;
    // docs/scripting/containers.md#guns-and-their-rounds). One the character
    // has already gives its rounds to their ammunition for it instead
    // (vampire.dll's Weapon_EquipAmmoOnly, 0x1032d6e0, from the pickup at
    // 0x10173f90), up to the most they may carry (GiveAmmo, 0x10334180:
    // Rules::ammo_cap); else it joins their items with those rounds in its
    // magazine.
    struct GunTaken {
        bool kept = false; // It joined their items.
        int ammo = 0;      // Rounds that joined their ammunition.
        int left = 0;      // Rounds that did not fit: still in it.
    };
    GunTaken take_gun(std::string_view gun, int rounds);
    // Gives up to `rounds` rounds to their ammunition for `gun`, as many as
    // fit under the most they may carry (GiveAmmo, vampire.dll 0x10334180:
    // Rules::ammo_cap); returns how many it gave.
    int give_ammo(std::string_view gun, int rounds);
    // Blood Shield's Health_Buffer_Block_Percent: the part of each damage
    // its HealthBuffer takes while it lasts (docs/scripting/damage.md#taking-damage).
    int health_buffer_block_percent = 0;
    // The character's MiscFlags (vampire.dll's names, 0x10619ec8: bit 0
    // Unconscious ... bit 17 Forced_BloodShield), as a discipline hit's
    // "MiscFlag" sets them (0x101de6b5); OpenBL keeps only those it reads.
    std::uint32_t misc_flags = 0;
    static constexpr std::uint32_t kForcedBloodShield = 1u << 17;
    // Has_Special_Hit_Mod (0x400): something carried softened the damage
    // last taken (World::special_damage), until the next.
    static constexpr std::uint32_t kSpecialHit = 1u << 10;
    // Experience awards and quest states already paid out ("Museum04",
    // "Quest/State"), so each pays once.
    std::set<std::string, ILess> awarded;
    // The shared email of the computers with "global_email", by the
    // computer's name ("haven_pc"): each email's flags (TerminalState),
    // as the original's player keeps them (m_GlobalEmailFlags).
    std::map<std::string, std::vector<int>, ILess> global_email;
    // Awards are in hundredths of a point (experience_table.txt's "201" is
    // 2): the whole points go to Experience, the rest waits here for the
    // next award, as vampire.dll keeps them.
    int experience_hundredths = 0;
    // Pays an award in hundredths; returns the whole points it added.
    int award_experience(int hundredths);
    // Each active discipline's time, by its Active stat ("Active_Celerity";
    // docs/scripting/disciplines.md): seconds left (negative: no end), and
    // what it started with, renewals included.
    struct DisciplineTime {
        double remaining = 0, duration = 0;
        int order = 0; // When it was turned on, against the others (renewing keeps it).
    };
    std::map<std::string, DisciplineTime, ILess> discipline_time;
    // OpenBL's: how far the world is behind the pace the player's Celerity
    // gives it (sim::ease_celerity), as the logarithm of a factor on
    // celerity_rate, and how fast it makes it up, a second of the player's.
    // The level it was last seen at (-1: not yet). Not saved.
    float celerity_lag = 0, celerity_lag_speed = 0;
    int celerity_seen = -1;
    // Powers turned on since the player last took them (their active stat
    // names), for their sounds, the message line and events_player's
    // OnActivate<X>; renewing adds none.
    std::vector<std::string> discipline_activations;
    // Blood healed (BloodHealBegin, vampire.dll 0x1033bb60), until the
    // program takes it for D_BloodHealing_Emitter.
    bool blood_heal_began = false;
    // Healing with blood hurries the slow healing (Blood Healing in the
    // Unofficial Patch and the Preludes): its first point is due now, until
    // the player takes it (docs/scripting/disciplines.md#blood-healing).
    bool heal_at_once = false;
    // Powers that restarted themselves (Auto Renew), for OnActivate<X> alone.
    std::vector<std::string> discipline_restarts;
    // The "Function"s of stat actions run since the player last took them:
    // a "Dec" action's as its stat is lowered to its "Value" (CVStatAction_t,
    // its Triggers read at vampire.dll 0x101fca58: Dec 1, Inc 2, Set 4).
    // The one in vanilla is BloodPool's BloodPoolEmptyFunc, at 0.
    std::vector<std::string> stat_functions;

    const Rules& rules() const { return *rules_; }
    // Its clan's name ("Brujah"; "None"), a mod's as well, and the player
    // template of that clan ("Player_Brujah").
    std::string clan() const { return std::string(rules_->clan_name(current("Clan"))); }
    std::string clan_template() const { return rules_->clan_template(current("Clan")); }

    // OpenBL's own saves: every stat's base and current value, money,
    // quests, items, ammunition, the awards paid and the experience waiting.
    void save_state(formats::KvNode& out) const;
    // Replaces all of it (stats the block lacks keep their values).
    void load_state(const formats::KvNode& in);

private:
    void take_flags(const formats::CharTemplate& t); // Its General block's.
    // Stats' current values, feats and Fx_ traits from the effects in force
    // (items are given and taken as groups come and go).
    void apply_effects();
    // trait and shown_trait: `stealth_volumes`, whether Sneaking takes
    // stealth_bonus.
    std::optional<int> feat_or_stat(std::string_view name, bool stealth_volumes) const;
    // A stat went from `was` to `now`: its actions' effect groups come off
    // and go on (docs/scripting/characters.md, stat actions).
    void stat_actions(std::string_view internal_name, int was, int now);

    // The stat of that name, nullptr if none.
    Value* find_stat(std::string_view internal_name);
    const Value* find_stat(std::string_view internal_name) const;
    // The stat of that name, made at 0 if the rules lack it.
    Value& stat_entry(std::string_view internal_name);

    const Rules* rules_;
    // Stats by the rules' layout (dead() and the discipline effects read
    // every character's each frame), and any the rules lack; saves write
    // them all in ILess's order.
    std::shared_ptr<const Rules::StatLayout> layout_;
    std::vector<Value> values_;
    std::unordered_map<std::string, Value, IHash, IEqual> extra_stats_;
    std::vector<std::string> effects_;
    int history_ = -1;
    std::string armor_;
    std::set<std::string, ILess> effect_stats_; // Stats effects have changed.
    std::map<std::string, int, ILess> feat_mods_, fx_;
};

} // namespace openbl::sim
