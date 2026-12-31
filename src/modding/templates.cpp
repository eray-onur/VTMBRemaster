#include "openbl/modding/templates.hpp"

#include "openbl/formats/kv_patch.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/formats/vdata.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace openbl::modding {

using formats::iequals;
using formats::KvNode;

namespace {

constexpr const char* kStats = "vdata/system/stats.txt";
constexpr const char* kEffects = "vdata/system/traiteffects000.txt";
constexpr const char* kFeats = "vdata/system/feats.txt";
constexpr const char* kHistories = "vdata/system/histories000.txt";
constexpr const char* kLeveling = "vdata/system/levelingtemplate_000.txt";
constexpr const char* kWizard = "vdata/system/charcreatewizard.txt";
constexpr const char* kVendors = "vdata/system/vendors.txt";
constexpr const char* kPowers = "vdata/system/disciplinetgt_";
constexpr const char* kClans = "vdata/system/clandoc";
constexpr const char* kQuests = "vdata/system/quests_";
constexpr const char* kItems = "vdata/items/";

[[noreturn]] void fail(const std::string& why) { throw std::runtime_error(why); }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string shown(std::string_view s) { return formats::cp1252_to_utf8(std::string(s)); }
std::string number(int n) { return std::to_string(n); }
std::string change(int by) { return (by >= 0 ? "+" : "") + number(by); }

KvNode leaf(std::string key, std::string_view value) {
    KvNode n;
    n.key = std::move(key);
    n.value = formats::utf8_to_cp1252(value);
    return n;
}
KvNode block(std::string key, std::vector<KvNode> children = {}) {
    KvNode n;
    n.key = std::move(key);
    n.children = std::move(children);
    n.is_block = true;
    return n;
}

KvNode* child(KvNode& in, std::string_view key) { return const_cast<KvNode*>(in.find(key)); }
void set(KvNode& in, const std::string& key, std::string_view value) {
    if (KvNode* n = child(in, key)) {
        n->value = formats::utf8_to_cp1252(value);
    } else {
        in.children.push_back(leaf(key, value));
    }
}
void drop(KvNode& in, std::string_view key) {
    std::erase_if(in.children, [&](const KvNode& n) { return iequals(n.key, key); });
}
std::string value_of(const KvNode& in, std::string_view key) {
    const KvNode* n = in.find(key);
    return n && !n->is_block ? n->value : std::string();
}

// The tables a thing goes into: read as the mod has them, changed here, and
// written together once all of it is known to fit.
class Tables {
public:
    explicit Tables(ModProject& project) : project_(project) {
        if (!project.editable()) {
            fail("this mod was made for the original or is in the game's own folder, and is not written to: make a mod that needs it");
        }
    }
    std::vector<KvNode>& of(const std::string& path) {
        const auto it = tables_.find(path);
        if (it != tables_.end()) {
            return it->second;
        }
        order_.push_back(path);
        return tables_.emplace(path, formats::parse_keyvalues(project_.text(path).value_or(""), {.escaped_quotes = true}).roots)
            .first->second;
    }
    // A block by the keys down to it; made if it is missing in a file of the mod's own.
    KvNode& at(const std::string& path, std::initializer_list<const char*> keys) {
        std::vector<KvNode>* in = &of(path);
        KvNode* found = nullptr;
        for (const char* key : keys) {
            const auto it = std::find_if(in->begin(), in->end(), [&](const KvNode& n) { return n.is_block && iequals(n.key, key); });
            if (it == in->end()) {
                if (project_.base_text(path)) {
                    fail(path + " has no " + key);
                }
                in->push_back(block(key));
                found = &in->back();
            } else {
                found = &*it;
            }
            in = &found->children;
        }
        return *found;
    }
    Made write(std::string name, const std::string& format) {
        project_.need_format(format);
        for (const std::string& path : order_) {
            project_.save_table(path, tables_.at(path));
        }
        return {std::move(name), order_};
    }

private:
    ModProject& project_;
    std::map<std::string, std::vector<KvNode>> tables_;
    std::vector<std::string> order_;
};

// Every table whose path starts so.
std::vector<std::string> tables_of(const ModProject& project, std::string_view start) {
    std::vector<std::string> out;
    for (const auto& f : project.files()) {
        if (f.kind == ModProject::Kind::Table && f.path.starts_with(start) && f.path.ends_with(".txt")) {
            out.push_back(f.path);
        }
    }
    return out;
}

formats::KvDocument read(const ModProject& project, const std::string& path) {
    return formats::parse_keyvalues(project.text(path).value_or(""), {.escaped_quotes = true});
}

// Calls `f` with every block of that key right under the tables' roots.
void each(const ModProject& project, const std::vector<std::string>& paths, std::string_view key,
          const std::function<void(const std::string& path, const KvNode&)>& f) {
    for (const std::string& path : paths) {
        for (const KvNode& root : read(project, path).roots) {
            for (const KvNode& n : root.children) {
                if (n.is_block && iequals(n.key, key)) {
                    f(path, n);
                }
            }
        }
    }
}

void need_id(const std::string& id) {
    if (id.empty() || !std::isalpha(static_cast<unsigned char>(id.front())) ||
        !std::all_of(id.begin(), id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; })) {
        fail("an id is of letters, digits and _, and starts with a letter");
    }
}
void need_name(const std::string& name) {
    if (name.find_first_not_of(" \t\r\n") == std::string::npos) {
        fail("it needs a name");
    }
}

// The mod's id as part of a file's name: my.mod is my_mod. A name of digits
// only would be taken for one of the game's numbered files.
std::string file_part(const ModProject& project) {
    std::string out = project.info().id;
    std::replace_if(out.begin(), out.end(), [](char c) { return !std::isalnum(static_cast<unsigned char>(c)); }, '_');
    return std::all_of(out.begin(), out.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }) ? "mod_" + out : out;
}

// How a trait is called, from the choices.
std::string trait_name(const TemplateChoices& choices, const std::string& id) {
    for (const Choice& c : choices.traits) {
        if (iequals(c.id, id)) {
            const auto feat = c.name.rfind(" (feat)"); // For the editor's lists only.
            return c.name.substr(0, feat);
        }
    }
    fail("there is no trait " + id);
}

// "+1 to Strength and -1 to Wits".
std::string in_words(const TemplateChoices& choices, const std::vector<TraitChange>& changes, int times = 1) {
    std::string out;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        out += i == 0 ? "" : i + 1 == changes.size() ? " and " : ", ";
        out += change(changes[i].by * times) + " to " + trait_name(choices, changes[i].trait);
    }
    return out;
}

// A group of effects in one of traiteffects000.txt's categories.
void add_effect(Tables& tables, const std::string& category, const std::string& name, const std::vector<TraitChange>& changes, int times = 1) {
    KvNode& root = tables.at(kEffects, {"TraitEffectsData"});
    KvNode* in = nullptr;
    for (KvNode& c : root.children) {
        if (c.is_block && iequals(c.key, "TraitEffectCategory") && iequals(value_of(c, "InternalName"), category)) {
            in = &c;
        }
    }
    if (!in) {
        fail(std::string(kEffects) + " has no category " + category);
    }
    KvNode group = block("TraitEffectGroup", {leaf("InternalName", name)});
    for (const TraitChange& c : changes) {
        group.children.push_back(block("TraitEffect", {leaf("Trait", c.trait), leaf("Modifier", change(c.by * times))}));
    }
    in->children.push_back(std::move(group));
}

std::vector<TraitChange> worth_saying(const std::vector<TraitChange>& changes) {
    std::vector<TraitChange> out;
    std::copy_if(changes.begin(), changes.end(), std::back_inserter(out), [](const TraitChange& c) { return c.by != 0 && !c.trait.empty(); });
    return out;
}

bool has(const std::vector<Choice>& choices, std::string_view id) {
    return std::any_of(choices.begin(), choices.end(), [&](const Choice& c) { return iequals(c.id, id); });
}
std::string name_among(const std::vector<Choice>& choices, std::string_view id) {
    const auto it = std::find_if(choices.begin(), choices.end(), [&](const Choice& c) { return iequals(c.id, id); });
    return it == choices.end() ? std::string(id) : it->name;
}

const formats::StatDef* stat(const std::vector<formats::StatCategory>& stats, std::string_view name) {
    for (const auto& c : stats) {
        for (const auto& s : c.stats) {
            if (iequals(s.internal_name, name)) {
                return &s;
            }
        }
    }
    return nullptr;
}

// "Auspex, Celerity and Obfuscate".
std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i) {
        out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    }
    return out;
}

} // namespace

std::string suggested_id(const ModProject& project, std::string_view name) {
    std::string out;
    bool start = true;
    for (const std::string& part : {project.info().id, std::string(name)}) {
        for (const char c : part) {
            if (std::isalnum(static_cast<unsigned char>(c))) {
                out += start ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
                start = false;
            } else {
                if (!start) {
                    out += '_';
                }
                start = true;
            }
        }
        if (!start) {
            out += '_';
        }
        start = true;
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    return !out.empty() && std::isdigit(static_cast<unsigned char>(out.front())) ? "Mod_" + out : out;
}

TemplateChoices template_choices(const ModProject& project) {
    TemplateChoices out;
    const auto add = [](std::vector<Choice>& to, const std::string& id, const std::string& name) {
        if (!id.empty() && !has(to, id)) {
            to.push_back({id, shown(name.empty() ? id : name), 0});
        }
    };
    std::set<std::string> sheet; // The attributes and abilities clans have.
    for (const std::string& path : tables_of(project, kClans)) {
        for (const auto& t : formats::parse_char_templates(read(project, path))) {
            for (const auto* fields : {&t.attributes, &t.abilities}) {
                for (const auto& [name, _] : *fields) {
                    sheet.insert(lower(name));
                }
            }
            // Those who can be played: with a name, and bodies for both the armour and the genders.
            if (!t.name.empty() && !formats::vdata_field(t.general, "M_Body0").empty() && !formats::vdata_field(t.general, "Clan").empty()) {
                add(out.clans, t.template_name, t.name);
            }
        }
    }
    const auto stats = formats::parse_stats(read(project, kStats));
    const auto picture = [&](const formats::StatDef& s) {
        const std::string orb(formats::vdata_field(s.fields, "Gfx_Orb"));
        return project.base().exists(formats::normalize_game_path(
            "materials/" + (orb.empty() ? "hud/disciplines/" + s.internal_name + "_hud" : orb) + ".vmt"));
    };
    for (const auto& category : stats) {
        const bool attributes = iequals(category.key, "Attributes"), abilities = iequals(category.key, "Abilities");
        for (const auto& s : category.stats) {
            if (s.name.empty()) {
                continue;
            }
            if (attributes || abilities) {
                // (Charisma and others the game has are marked Disabled, so that says nothing.)
                if (!s.help_text.empty() && sheet.contains(lower(s.internal_name))) {
                    add(out.traits, s.internal_name, s.name);
                    add(out.stats, s.internal_name, s.name);
                }
            } else if (iequals(category.key, "Disciplines") && formats::vdata_field(s.fields, "Force_Ordering").empty() && s.min < 0) {
                add(out.disciplines, s.internal_name, s.name);
                if (formats::vdata_field(s.fields, "Is_Instant") != "0" && picture(s) && stat(stats, "Active_" + s.internal_name)) {
                    add(out.looks, s.internal_name, s.name);
                }
            }
        }
    }
    for (const auto& f : formats::parse_feats(read(project, kFeats))) {
        if (!f.disabled && !f.help_text.empty() && !f.bases.empty()) {
            // The soaks are called by what they soak alone, and some feats as an ability is.
            std::string name = f.internal_name.starts_with("Soak_vs_") ? f.internal_name : f.name;
            std::replace(name.begin(), name.end(), '_', ' ');
            add(out.traits, f.internal_name, name + " (feat)");
        }
    }
    // Those with no help of their own, which the game's effects change too.
    for (const auto& [id, name] : {std::pair("Automatic_Soak_Successes", "Soak successes"), std::pair("Automatic_Str_Successes", "Strength successes"),
                                   std::pair("Frenzy_Check_Mod", "Frenzy checks"), std::pair("Armor_Rating", "Armor rating"), std::pair("Humanity", "Humanity")}) {
        if (stat(stats, id)) {
            add(out.traits, id, name);
        }
    }
    // A level's first power in the list is the one used; those behind it
    // are what others lead to.
    std::set<std::pair<std::string, std::string>> levels;
    each(project, tables_of(project, kPowers), "DisciplineTgt", [&](const std::string&, const KvNode& n) {
        const auto* s = stat(stats, value_of(n, "Discipline"));
        // (Presence's go off around the one who has it.)
        if ((!s || formats::vdata_field(s->fields, "Is_Instant") == "0") &&
            levels.emplace(lower(value_of(n, "Discipline")), value_of(n, "Level")).second) {
            add(out.powers, value_of(n, "InternalName"), (s ? s->name : value_of(n, "Discipline")) + " " + value_of(n, "Level") + ": " + value_of(n, "Name"));
        }
    });
    for (const std::string& path : tables_of(project, kItems)) {
        const std::string id = path.substr(12, path.size() - 16);
        const auto item = formats::parse_item_def(read(project, path));
        if (id.starts_with("item_") && !item.print_name.empty() && !iequals(item.type, "hidden")) {
            out.items.push_back({id, shown(item.print_name), item.worth});
        }
    }
    for (const auto& v : formats::parse_vendors(read(project, kVendors))) {
        add(out.vendors, v.internal_name, v.name);
    }
    for (const KvNode& root : read(project, kWizard).roots) {
        for (const KvNode& n : root.children) {
            if (n.is_block && iequals(n.key, "Clan_Tables")) {
                for (const KvNode& c : n.children) {
                    for (const char* rank : {"Primary", "Secondary", "Tertiary"}) {
                        for (const KvNode& r : c.children) {
                            if (iequals(r.key, rank)) {
                                add(out.questions, r.value, r.value);
                            }
                        }
                    }
                }
            }
        }
    }
    const auto by_name = [](const Choice& a, const Choice& b) { return lower(a.name) < lower(b.name); };
    std::stable_sort(out.items.begin(), out.items.end(), by_name);
    std::stable_sort(out.vendors.begin(), out.vendors.end(), by_name);
    return out;
}

Made add_discipline(ModProject& project, const NewDiscipline& what) {
    need_id(what.id);
    need_name(what.name);
    const auto choices = template_choices(project);
    const auto stats = formats::parse_stats(read(project, kStats));
    if (stat(stats, what.id) || stat(stats, "Active_" + what.id)) {
        fail("there is a stat " + what.id + " already");
    }
    const auto changes = worth_saying(what.changes);
    const int levels = what.aimed ? static_cast<int>(what.powers.size()) : what.levels;
    if (levels < 1 || levels > 5) {
        fail("a discipline has 1 to 5 levels");
    }
    if (!what.aimed && changes.empty()) {
        fail("choose what it changes");
    }
    if (!what.aimed && !has(choices.looks, what.like)) {
        fail("there is no discipline " + what.like + " to look like");
    }

    Tables tables(project);
    KvNode s = block("Stat", {leaf("Name", what.name), leaf("InternalName", what.id), leaf("HelpText", what.help)});
    std::vector<std::string> heads, texts;
    KvNode power_list = block("DisciplineTgtList");
    std::string orb, activate, maintain, deactivate;
    if (what.aimed) {
        std::set<std::string> taken;
        std::map<std::string, KvNode> powers;
        each(project, tables_of(project, kPowers), "DisciplineTgt", [&](const std::string&, const KvNode& n) {
            taken.insert(lower(value_of(n, "InternalName")));
            powers.emplace(lower(value_of(n, "InternalName")), n);
        });
        for (int level = 1; level <= levels; ++level) {
            const auto from = powers.find(lower(what.powers[static_cast<std::size_t>(level - 1)]));
            if (from == powers.end()) {
                fail("choose the power of level " + number(level));
            }
            KvNode p = from->second;
            const auto* of = stat(stats, value_of(p, "Discipline"));
            const auto was = static_cast<std::size_t>(std::max(std::atoi(value_of(p, "Level").c_str()), 1));
            heads.push_back("Level " + number(level) + ": " + shown(value_of(p, "Name")));
            texts.push_back(of && was <= of->level_text.size() ? shown(of->level_text[was - 1]) : "");
            if (level == 1 && of) {
                const std::string own(formats::vdata_field(of->fields, "Gfx_Orb"));
                orb = own.empty() ? "hud/disciplines/" + lower(of->internal_name) + "_hud" : own;
                activate = formats::vdata_field(of->fields, "Snd_ActivateUI");
            }
            const std::string id = what.id + "_" + number(level);
            if (taken.contains(lower(id))) {
                fail("there is a power " + id + " already");
            }
            set(p, "InternalName", id);
            set(p, "Discipline", what.id);
            set(p, "Level", number(level));
            power_list.children.push_back(std::move(p));
        }
    } else {
        const auto* like = stat(stats, what.like);
        const std::string own(formats::vdata_field(like->fields, "Gfx_Orb"));
        orb = own.empty() ? "hud/disciplines/" + lower(like->internal_name) + "_hud" : own;
        activate = formats::vdata_field(like->fields, "Snd_ActivateUI");
        maintain = formats::vdata_field(like->fields, "Snd_MaintainUI");
        deactivate = formats::vdata_field(like->fields, "Snd_DeactivateUI");
        for (int level = 1; level <= levels; ++level) {
            heads.push_back("Level " + number(level) + ":");
            texts.push_back(in_words(choices, changes, level) + " for " + number(what.seconds) + " seconds. Costs " + number(what.blood) + " blood.");
        }
    }
    for (int i = 0; i < levels; ++i) {
        s.children.push_back(leaf("HelpTextH" + number(i + 1), heads[static_cast<std::size_t>(i)]));
    }
    for (int i = 0; i < levels; ++i) {
        s.children.push_back(leaf("HelpTextL" + number(i + 1), texts[static_cast<std::size_t>(i)]));
    }
    for (KvNode& n : std::vector<KvNode>{leaf("ShownInFeedback", "1"), leaf("Min", "-1"), leaf("Max", number(levels)), leaf("Default", "-1"),
                                         leaf("NameMapping", "DisciplineLevel")}) {
        s.children.push_back(std::move(n));
    }
    for (const auto& [key, sound] : {std::pair("Snd_ActivateUI", &activate), std::pair("Snd_MaintainUI", &maintain), std::pair("Snd_DeactivateUI", &deactivate)}) {
        // (Dominate's own is one the game does not have.)
        if (!sound->empty() && project.base().exists(formats::normalize_game_path("sound/" + *sound))) {
            s.children.push_back(leaf(key, *sound));
        }
    }
    s.children.push_back(leaf("Is_Instant", what.aimed ? "0" : "1"));
    if (what.aimed) {
        s.children.push_back(leaf("Is_Aggressive", "1"));
    } else {
        s.children.push_back(leaf("Is_Passive", "1"));
        s.children.push_back(leaf("Is_Renewable", "1"));
    }
    s.children.push_back(leaf("Gfx_Orb", orb));
    KvNode& all = tables.at(kStats, {"StatData"});
    KvNode* disciplines = child(all, "Disciplines");
    KvNode* active = child(all, "ActiveDisciplines");
    if (!disciplines || !active) {
        fail(std::string(kStats) + " has no Disciplines");
    }
    disciplines->children.push_back(std::move(s));

    if (what.aimed) {
        KvNode& list = tables.at(kPowers + file_part(project) + ".txt", {"DisciplineTgtList"});
        std::move(power_list.children.begin(), power_list.children.end(), std::back_inserter(list.children));
    } else {
        KvNode a = block("Stat", {leaf("Name", "Active " + what.name), leaf("InternalName", "Active_" + what.id), leaf("Min", "0"),
                                  leaf("Max", what.id), leaf("Default", "0"), leaf("NameMapping", "DisciplineLevel")});
        KvNode durations = block("Durations");
        for (int level = 1; level <= levels; ++level) {
            durations.children.push_back(leaf("Initial_" + number(level), number(std::max(what.seconds, 1))));
            durations.children.push_back(leaf("Add_" + number(level), number(std::max(what.seconds, 1))));
        }
        a.children.push_back(std::move(durations));
        if (what.blood > 0) {
            a.children.push_back(leaf("IncPredependency", "BloodPool > " + number(what.blood - 1)));
            a.children.push_back(block("Action", {leaf("Triggers", "Inc"), leaf("Value", ">0"), leaf("Stat", "BloodPool -" + number(what.blood))}));
        }
        for (int level = 1; level <= levels; ++level) {
            const std::string group = "Discipline (" + what.id + number(level) + ")";
            a.children.push_back(block("Action", {leaf("Value", number(level)), leaf("Effect", group)}));
            add_effect(tables, "Discipline", group, changes, level);
        }
        // The other's particles.
        for (const KvNode& n : active->children) {
            if (!n.is_block || !iequals(value_of(n, "InternalName"), "Active_" + what.like)) {
                continue;
            }
            for (const KvNode& action : n.children) {
                if (action.is_block && iequals(action.key, "Action") && action.find("Particle")) {
                    KvNode only = block("Action");
                    std::copy_if(action.children.begin(), action.children.end(), std::back_inserter(only.children), [](const KvNode& c) {
                        return iequals(c.key, "Value") || iequals(c.key, "Particle");
                    });
                    a.children.push_back(std::move(only));
                }
            }
        }
        active->children.push_back(std::move(a));
    }

    for (const std::string& clan : what.clans) {
        bool given = false;
        for (const std::string& path : tables_of(project, kClans)) {
            for (KvNode& root : tables.of(path)) {
                for (KvNode& c : root.children) {
                    const KvNode* text = c.find("Text");
                    KvNode* list = child(c, "Disciplines");
                    if (text && iequals(value_of(*text, "TemplateName"), clan)) {
                        if (!list) {
                            c.children.push_back(block("Disciplines"));
                            list = &c.children.back();
                        }
                        set(*list, what.id, "1");
                        given = true;
                    }
                }
            }
        }
        if (!given) {
            fail("there is no clan " + clan);
        }
    }
    return tables.write(what.id, "1.1");
}

Made add_clan(ModProject& project, const NewClan& what) {
    need_id(what.id);
    need_name(what.name);
    const auto choices = template_choices(project);
    const auto stats = formats::parse_stats(read(project, kStats));
    const std::string template_name = "Player_" + what.id;
    std::optional<KvNode> from;
    each(project, tables_of(project, kClans), "ClanData", [&](const std::string&, const KvNode& n) {
        const KvNode* text = n.find("Text");
        const KvNode* general = n.find("General");
        if (text && iequals(value_of(*text, "TemplateName"), template_name)) {
            fail("there is a clan " + template_name + " already");
        }
        if (general && iequals(value_of(*general, "Clan"), what.id)) {
            fail("there is a clan " + what.id + " already");
        }
        if (text && !from && iequals(value_of(*text, "TemplateName"), what.like)) {
            from = n;
        }
    });
    if (!from || !from->find("Text") || !from->find("General") || !from->find("Attributes") || !from->find("Abilities")) {
        fail("choose the clan it starts from");
    }
    for (const std::string& d : what.disciplines) {
        if (!has(choices.disciplines, d)) {
            fail("there is no discipline " + d);
        }
    }
    const auto changes = worth_saying(what.changes);
    std::vector<TraitChange> good, bad;
    for (const TraitChange& c : changes) {
        (c.by > 0 ? good : bad).push_back(c);
    }

    Tables tables(project);
    KvNode& own = tables.at(kClans + ("_" + file_part(project)) + ".txt", {"ClanDataTables"});
    KvNode clan = *from;
    KvNode& text = *child(clan, "Text");
    set(text, "TemplateName", template_name);
    set(text, "Name", what.name);
    set(text, "Description", what.description);
    set(text, "ShortDescription", good.empty() ? "" : in_words(choices, good) + ".");
    set(text, "ShortPenaltyDescription", bad.empty() ? "" : in_words(choices, bad) + ".");
    KvNode& general = *child(clan, "General");
    const std::string effect = "Clan (" + what.id + ")";
    set(general, "Clan", what.id);
    set(general, "Playable", "1");
    set(general, "ClanEffect", effect);
    drop(general, "Multiplayer");
    drop(general, "MPEquipPkg");
    KvNode& attributes = *child(clan, "Attributes");
    KvNode& abilities = *child(clan, "Abilities");
    if (!what.attributes.empty()) {
        set(attributes, "Attrib_Order", what.attributes);
    }
    if (!what.abilities.empty()) {
        set(abilities, "Ability_Order", what.abilities);
    }
    // Its disciplines, in the other's places.
    std::vector<std::string> before;
    if (!clan.find("Disciplines")) {
        clan.children.push_back(block("Disciplines"));
    }
    KvNode& disciplines = *child(clan, "Disciplines");
    std::erase_if(disciplines.children, [&](const KvNode& n) {
        const bool chosen = has(choices.disciplines, n.key);
        if (chosen) {
            before.push_back(n.key);
        }
        return chosen;
    });
    for (const std::string& d : what.disciplines) {
        set(disciplines, d, "1");
    }

    // What Autolevel buys: as the other clan's, with its disciplines in the
    // places of the other's.
    const std::function<void(KvNode&)> swap = [&](KvNode& n) {
        std::erase_if(n.children, [&](KvNode& c) {
            if (c.is_block) {
                const bool level = iequals(c.key, "Level");
                swap(c);
                return level && c.children.empty();
            }
            const auto it = std::find_if(before.begin(), before.end(), [&](const std::string& b) { return iequals(b, c.key); });
            if (it == before.end() || !iequals(n.key, "Level")) {
                return false;
            }
            const auto place = static_cast<std::size_t>(it - before.begin());
            if (place >= what.disciplines.size()) {
                return true;
            }
            const auto* s = stat(stats, what.disciplines[place]);
            c.key = what.disciplines[place];
            return s && std::atoi(c.value.c_str()) > s->max;
        });
    };
    KvNode& leveling = tables.at(kLeveling, {"LevelingTemplateList"});
    for (const auto& [key, end] : {std::pair("CharGen_AutoLevel_Template", "_CharGen"), std::pair("Default_AutoLevel_Template", "_Default")}) {
        const std::string wanted = value_of(attributes, key);
        std::optional<KvNode> copy;
        for (const KvNode& t : leveling.children) {
            if (t.is_block && !wanted.empty() && iequals(value_of(t, "InternalName"), wanted)) {
                copy = t;
            }
        }
        if (copy) {
            set(*copy, "Name", what.name + (std::string_view(end) == "_Default" ? " Default" : " CharGen"));
            set(*copy, "InternalName", what.id + end);
            if (copy->find("ClanDependency")) {
                set(*copy, "ClanDependency", template_name);
            }
            swap(*copy);
            leveling.children.push_back(std::move(*copy));
            set(attributes, key, what.id + end);
        }
    }
    add_effect(tables, "Clan", effect, changes);

    // Character creation: its questions lead to it, and its help knows it.
    KvNode& wizard = tables.at(kWizard, {"CharCreateWizard"});
    if (KvNode* nodes = child(wizard, "Clan_Tables"); nodes && !what.questions.empty()) {
        KvNode node = block("ClanNode", {leaf("CharTemplate", template_name)});
        static constexpr const char* kRanks[] = {"Primary", "Secondary", "Tertiary"};
        for (std::size_t i = 0; i < what.questions.size() && i < 3; ++i) {
            node.children.push_back(leaf(kRanks[i], what.questions[i]));
        }
        nodes->children.push_back(std::move(node));
    }
    const auto words = [](const std::string& order) {
        std::vector<std::string> out{""};
        for (const char c : order) {
            if (c == '_') {
                out.emplace_back();
            } else {
                out.back() += c;
            }
        }
        out.resize(3);
        return out;
    };
    const auto a = words(value_of(attributes, "Attrib_Order")), b = words(value_of(abilities, "Ability_Order"));
    std::vector<std::string> names;
    for (const std::string& d : what.disciplines) {
        names.push_back(name_among(choices.disciplines, d));
    }
    // As much of the description as the box holds, to the end of a sentence.
    std::string welcome = "You have been embraced by the " + what.name + " clan. " + what.description;
    if (welcome.size() > 420) {
        const auto end = welcome.rfind(". ", 420);
        welcome.resize(end == std::string::npos ? 420 : end + 1);
    }
    const std::string help[] = {
        welcome,
        "Your strongest Attribute is " + a[0] + ", in which you have 3 points you can spend. You also have 2 points to spend in " + a[1] +
            " and 1 point in " + a[2] + ", your weakest. As for abilities, you have 4 points to spend in " + b[0] + ", 3 in " + b[1] + " and 2 in " + b[2] + ".",
        "You are a member of the " + what.name + " clan. " +
            (names.empty() ? std::string("It has no disciplines of its own.") : "Its disciplines are " + joined(names) + ".")};
    std::size_t at = 0;
    for (KvNode& group : wizard.children) {
        if (!group.is_block || iequals(group.key, "Clan_Tables")) {
            continue;
        }
        std::vector<KvNode> fresh;
        for (const KvNode& p : group.children) {
            if (p.is_block && iequals(p.key, "Popup") && iequals(value_of(p, "CharTemplate"), what.like) && at < std::size(help)) {
                fresh.push_back(p);
                set(fresh.back(), "CharTemplate", template_name);
                set(fresh.back(), "Text", help[at++]);
            }
        }
        std::move(fresh.begin(), fresh.end(), std::back_inserter(group.children));
    }
    own.children.push_back(std::move(clan));
    return tables.write(template_name, "1.0");
}

Made add_history(ModProject& project, const NewHistory& what) {
    need_id(what.id);
    need_name(what.name);
    if (!what.male && !what.female) {
        fail("choose who can have it");
    }
    const auto choices = template_choices(project);
    const auto changes = worth_saying(what.changes);
    if (changes.empty()) {
        fail("choose what it changes");
    }
    for (const auto& h : formats::parse_histories(read(project, kHistories))) {
        if (iequals(h.internal_name, what.id)) {
            fail("there is a history " + what.id + " already");
        }
    }
    // Clans by the name in their General block.
    std::vector<std::string> clans;
    for (const std::string& wanted : what.clans) {
        std::string found;
        each(project, tables_of(project, kClans), "ClanData", [&](const std::string&, const KvNode& n) {
            const KvNode* text = n.find("Text");
            const KvNode* general = n.find("General");
            if (text && general && iequals(value_of(*text, "TemplateName"), wanted)) {
                found = value_of(*general, "Clan");
            }
        });
        if (found.empty()) {
            fail("there is no clan " + wanted);
        }
        clans.push_back(found);
    }
    std::string scope;
    for (const std::string& c : clans) {
        scope += (scope.empty() ? "" : ", ") + c;
    }
    std::vector<TraitChange> good, bad;
    for (const TraitChange& c : changes) {
        (c.by > 0 ? good : bad).push_back(c);
    }

    Tables tables(project);
    KvNode& list = tables.at(kHistories, {"HistoryDataTables"});
    const std::string effect = "History (" + what.id + ")";
    KvNode general = block("General", {leaf("InternalName", what.id), leaf("CritterScope", clans.empty() ? "ALL()" : "Kindred (" + scope + ")")});
    if (what.male != what.female) {
        general.children.push_back(leaf("Genders_Disallowed", what.male ? "Female" : "Male"));
    }
    general.children.push_back(leaf("Effect", effect));
    // Character creation shows the Description only, so it says what it does.
    list.children.push_back(block("HistoryData", {block("Text", {leaf("Name", what.name),
                                                                 leaf("Description", what.description + (what.description.empty() ? "" : " ") +
                                                                                         in_words(choices, changes) + "."),
                                                                 leaf("ShortDescription", good.empty() ? "" : in_words(choices, good) + "."),
                                                                 leaf("ShortPenaltyDescription", bad.empty() ? "" : in_words(choices, bad) + ".")}),
                                                  std::move(general)}));
    add_effect(tables, "History", effect, changes);
    Made made = tables.write(what.id, "1.0");
    if (what.offer) {
        // The mod's cfg takes the place of one below it, so it has what that says.
        const std::string cfg = "cfg/autoexec.cfg";
        std::string text = project.text(cfg).value_or("");
        if (lower(text).find("vchar_edit_histories \"1\"") == std::string::npos) {
            text += (text.empty() || text.back() == '\n' ? "" : "\r\n") + std::string("vchar_edit_histories \"1\"\r\n");
            project.save_text(cfg, text);
        }
    }
    return made;
}

Made add_feat(ModProject& project, const NewFeat& what) {
    need_id(what.id);
    need_name(what.name);
    if (what.stats.empty()) {
        fail("choose what it is worked out from");
    }
    const auto choices = template_choices(project);
    for (const std::string& s : what.stats) {
        if (!has(choices.stats, s)) {
            fail("there is no stat " + s);
        }
    }
    for (const auto& f : formats::parse_feats(read(project, kFeats))) {
        if (iequals(f.internal_name, what.id)) {
            fail("there is a feat " + what.id + " already");
        }
    }
    Tables tables(project);
    KvNode& feats = tables.at(kFeats, {"FeatData", "Feats"});
    KvNode f = block("Feat", {leaf("Name", what.name), leaf("InternalName", what.id), leaf("HelpText", what.help),
                              leaf("MaxValue", number(static_cast<int>(what.stats.size()) * 5))});
    for (std::size_t i = 0; i < what.stats.size(); ++i) {
        f.children.push_back(leaf("Base" + number(static_cast<int>(i)), what.stats[i]));
    }
    f.children.push_back(leaf("PCWeighting", "Normal"));
    f.children.push_back(leaf("NPCWeighting", "Normal"));
    if (!what.group.empty()) {
        f.children.push_back(leaf("SheetGroup", what.group));
    }
    feats.children.push_back(std::move(f));
    return tables.write(what.id, "1.1");
}

Made add_item(ModProject& project, const NewItem& what) {
    need_id(what.id);
    need_name(what.name);
    // item_w_ and the like: its kind, which the game goes by.
    const std::string like = lower(what.like);
    const auto kind = like.find('_', 5);
    if (!like.starts_with("item_") || kind == std::string::npos || !project.text(kItems + like + ".txt")) {
        fail("choose the item it starts from");
    }
    const std::string id = like.substr(0, kind + 1) + lower(what.id);
    const std::string path = kItems + id + ".txt";
    if (project.text(path)) {
        fail("there is an item " + id + " already");
    }
    Tables tables(project);
    std::vector<KvNode>& entries = tables.of(path);
    entries = read(project, kItems + like + ".txt").roots;
    if (entries.empty() || !entries.front().is_block) {
        fail(like + " cannot be read");
    }
    KvNode& item = entries.front();
    set(item, "printname", what.name);
    set(item, "description", what.description);
    // What a vendor gives for it (player_sell, on six weapons far under
    // their worth) keeps its share of the worth.
    if (item.find("player_sell")) {
        const int worth = std::atoi(value_of(item, "item_worth").c_str());
        const int sells = std::atoi(value_of(item, "player_sell").c_str());
        set(item, "player_sell", number(worth > 0 ? sells * what.worth / worth : what.worth));
    }
    set(item, "item_worth", number(what.worth));
    if (like.starts_with("item_w_") && !item.find("Like")) {
        item.children.push_back(leaf("Like", like));
    }
    if (!what.vendor.empty()) {
        KvNode& vendors = tables.at(kVendors, {"VendorData"});
        const auto v = std::find_if(vendors.children.begin(), vendors.children.end(),
                                    [&](const KvNode& n) { return n.is_block && iequals(value_of(n, "InternalName"), what.vendor); });
        if (v == vendors.children.end()) {
            fail("there is no vendor " + what.vendor);
        }
        v->children.push_back(block("VendorItem", {leaf("Name", id), leaf("InternalName", id), leaf("AmmoOnly", "0"), leaf("MinStage", "1")}));
    }
    return tables.write(id, like.starts_with("item_w_") ? "1.2" : "1.0");
}

Made add_quest(ModProject& project, const NewQuest& what) {
    need_id(what.id);
    need_name(what.name);
    if (what.states.empty()) {
        fail("a quest has at least one step");
    }
    const std::string path = kQuests + lower(what.region) + ".txt";
    if (std::ranges::find(formats::kQuestRegions, lower(what.region)) == formats::kQuestRegions.end() ||
        !project.text(path)) {
        fail("there is no region " + what.region);
    }
    each(project, tables_of(project, kQuests), "Quest", [&](const std::string&, const KvNode& n) {
        if (iequals(value_of(n, "Title"), what.id)) {
            fail("there is a quest " + what.id + " already");
        }
    });
    Tables tables(project);
    KvNode& all = tables.at(path, {"QuestTable"});
    KvNode q = block("Quest", {leaf("Title", what.id), leaf("DisplayName", what.name)});
    int id = 0;
    for (const NewQuest::State& s : what.states) {
        KvNode state = block("CompletionState", {leaf("ID", number(++id)), leaf("Description", s.description), leaf("Type", s.type)});
        if (s.experience > 0) {
            state.children.push_back(leaf("AwardXP", number(s.experience * 100 + 1))); // In hundredths, as the table's.
        }
        if (s.money > 0) {
            state.children.push_back(leaf("AwardMoney", number(s.money)));
        }
        q.children.push_back(std::move(state));
    }
    all.children.push_back(std::move(q));
    return tables.write(what.id, "1.0");
}

} // namespace openbl::modding
