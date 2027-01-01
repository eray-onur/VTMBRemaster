#include "openbl/modding/mod_check.hpp"

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/dlg.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/image_read.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/static_props.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/game/dialogue.hpp"
#include "openbl/game/mod_events.hpp"
#include "openbl/game/mod_interface.hpp"
#include "openbl/game/options.hpp"
#include "openbl/game/travel_maps.hpp"
#include "openbl/modding/dialogue.hpp"
#include "openbl/modding/mod_patches.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/discipline_art.hpp"
#include "openbl/sim/group_rules.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/mods.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

namespace openbl::modding {

namespace {

using Kind = Finding::Kind;
using formats::iequals;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return out;
}

std::string game_path(std::string_view s) {
    std::string out = lower(s);
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

std::optional<std::string> text_of(const vfs::GameFileSystem& files, const std::string& path) {
    const auto data = files.read(path);
    return data ? std::optional(std::string(reinterpret_cast<const char*>(data->data()), data->size())) : std::nullopt;
}

// What is wrong between the tables: names one uses that no other has.
class Tables {
public:
    Tables(const sim::Rules& rules, const vfs::GameFileSystem& files) : rules_(rules), files_(files) {
        for (const auto& category : rules.stats) {
            for (const auto& s : category.stats) {
                stats_.insert(lower(s.internal_name));
            }
        }
        for (const auto& f : rules.feats) {
            stats_.insert(lower(f.internal_name));
        }
        for (const auto& e : rules.trait_effects) {
            effects_.insert(lower(e.internal_name));
        }
        disciplines();
        clans();
        rest();
    }

    std::vector<Finding> found;

private:
    void say(Kind kind, const std::string& path, std::string message) {
        if (said_.emplace(path, message).second) {
            found.push_back({kind, path, 0, std::move(message)});
        }
    }
    void effect(const std::string& path, const std::string& who, const std::string& name) {
        if (!name.empty() && !effects_.contains(lower(name))) {
            say(Kind::Error, path, who + ": there is no trait effect group \"" + name + "\"");
        }
    }
    void file(const std::string& path, const std::string& who, const std::string& what, const std::string& wanted) {
        if (!files_.exists(game_path(wanted))) {
            say(Kind::Warning, path, who + ": there is no " + what + " " + game_path(wanted));
        }
    }

    void disciplines() {
        const std::string stats = "vdata/system/stats.txt", powers = "vdata/system/disciplinetgt_*.txt";
        const sim::DisciplineArt art = sim::DisciplineArt::load(files_);
        for (const auto& category : rules_.stats) {
            std::set<std::string> names;
            for (const auto& s : category.stats) {
                if (!s.internal_name.empty() && !names.insert(lower(s.internal_name)).second) {
                    say(Kind::Error, stats, "two stats called " + s.internal_name + " in " + category.key);
                }
                for (const auto& a : s.actions) {
                    effect(stats, s.internal_name, a.effect);
                    if (const auto space = a.stat.find(' '); !a.stat.empty() && !stats_.contains(lower(a.stat.substr(0, space)))) {
                        say(Kind::Error, stats, s.internal_name + ": there is no stat " + a.stat.substr(0, space));
                    }
                }
            }
            if (!iequals(category.key, "Disciplines")) {
                continue;
            }
            for (const auto& s : category.stats) {
                const bool aimed = formats::vdata_field(s.fields, "Is_Instant") == "0";
                if (!aimed && !rules_.stat("Active_" + s.internal_name)) {
                    say(Kind::Error, stats, s.internal_name + " is used on oneself, but there is no Active_" + s.internal_name +
                                                " in ActiveDisciplines, so it cannot be used");
                }
                for (int level = 1; aimed && level <= s.max; ++level) {
                    const auto* power = rules_.discipline_power(s.internal_name, level);
                    if (!power) {
                        say(Kind::Error, powers, s.internal_name + " has no power for level " + std::to_string(level) +
                                                     " (its Max is " + std::to_string(s.max) + ")");
                        break;
                    }
                    if (power->level != level) {
                        say(Kind::Error, powers, s.internal_name + "'s power " + std::to_string(level) + " in the list is " +
                                                     power->internal_name + ", of level " + std::to_string(power->level) +
                                                     ": they must stand in order, from 1");
                        break;
                    }
                }
                for (const char* key : {"Snd_ActivateUI", "Snd_MaintainUI", "Snd_DeactivateUI"}) {
                    if (const auto sound = formats::vdata_field(s.fields, key); !sound.empty()) {
                        file(stats, s.internal_name, key, "sound/" + std::string(sound));
                    }
                }
                file(stats, s.internal_name, "picture for the HUD's orb,",
                     "materials/" + art.orb(rules_, s.internal_name) + ".vmt");
            }
        }
        std::set<std::string> names;
        for (const auto& p : rules_.discipline_targets) {
            if (!stats_.contains(lower(p.discipline))) {
                say(Kind::Error, powers, p.internal_name + ": there is no discipline " + p.discipline);
            }
            if (!names.insert(lower(p.internal_name)).second) {
                say(Kind::Warning, powers, "two powers called " + p.internal_name);
            }
        }
        for (const auto& f : rules_.feats) {
            for (const auto& base : f.bases) {
                if (!base.empty() && !stats_.contains(lower(base))) {
                    say(Kind::Error, "vdata/system/feats.txt", f.internal_name + ": there is no stat " + base);
                }
            }
            if (!f.sheet_group.empty() && !iequals(f.sheet_group, "Combat") && !iequals(f.sheet_group, "Covert") &&
                !iequals(f.sheet_group, "Mental") && !iequals(f.sheet_group, "Soak")) {
                say(Kind::Error, "vdata/system/feats.txt", f.internal_name + ": the sheet has no group " + f.sheet_group +
                                                               " (Combat, Covert, Mental or Soak)");
            }
        }
        std::set<std::string> groups;
        for (const auto& group : rules_.trait_effects) {
            if (!groups.insert(lower(group.internal_name)).second) {
                say(Kind::Warning, "vdata/system/traiteffects000.txt", "two trait effect groups called " + group.internal_name);
            }
        }
    }

    void clans() {
        const std::string path = "vdata/system/clandoc*.txt";
        std::set<std::string> templates;
        for (const auto& t : rules_.templates) {
            if (!templates.insert(lower(t.template_name)).second) {
                say(Kind::Error, path, "two templates called " + t.template_name);
            }
        }
        std::set<std::string> leveling;
        for (const auto& l : rules_.leveling) {
            leveling.insert(lower(l.internal_name));
        }
        for (const auto& t : rules_.templates) {
            if (!t.parent.empty() && !templates.contains(lower(t.parent))) {
                say(Kind::Error, path, t.template_name + ": there is no template " + t.parent);
            }
            effect(path, t.template_name, std::string(formats::vdata_field(t.general, "ClanEffect")));
            for (const auto* fields : {&t.attributes, &t.abilities, &t.disciplines, &t.numina}) {
                for (const auto& [name, value] : *fields) {
                    if (lower(name).ends_with("_autolevel_template")) {
                        if (!value.empty() && !leveling.contains(lower(value))) {
                            say(Kind::Error, path, t.template_name + ": there is no leveling template " + value);
                        }
                    } else if (!stats_.contains(lower(name))) {
                        say(Kind::Error, path, t.template_name + ": there is no stat " + name);
                    }
                }
            }
        }
        for (const auto& l : rules_.leveling) {
            const auto levels = [&](const std::vector<formats::VdataFields>& all) {
                for (const auto& level : all) {
                    for (const auto& [name, value] : level) {
                        if (!stats_.contains(lower(name))) {
                            say(Kind::Warning, "vdata/system/levelingtemplate_000.txt", l.internal_name + ": there is no stat " + name);
                        }
                    }
                }
            };
            levels(l.levels);
            for (const auto& g : l.level_groups) {
                levels(g.levels);
            }
        }
        std::set<std::string> histories;
        for (const auto& h : rules_.histories) {
            const std::string file = "vdata/system/histories000.txt";
            effect(file, h.internal_name, h.effect);
            if (!histories.insert(lower(h.internal_name)).second) {
                say(Kind::Error, file, "two histories called " + h.internal_name);
            }
        }
    }

    void rest() {
        std::set<std::string> titles;
        for (const auto& q : rules_.quests) {
            const std::string path = "vdata/system/quests_*.txt";
            if (!titles.insert(lower(q.title)).second) {
                say(Kind::Warning, path, "two quests called " + q.title);
            }
            std::set<int> ids;
            for (const auto& s : q.states) {
                if (!ids.insert(s.id).second) {
                    say(Kind::Error, path, "quest " + q.title + " has two states " + std::to_string(s.id));
                }
            }
        }
        for (const auto& v : rules_.vendors) {
            for (const auto& i : v.items) {
                if (!rules_.item_names.contains(i.internal_name)) {
                    say(Kind::Error, "vdata/system/vendors.txt", v.internal_name + " sells " + i.internal_name + ", which there is not");
                }
            }
        }
        for (const auto& [name, item] : rules_.item_defs) {
            const std::string path = "vdata/items/" + lower(name) + ".txt";
            effect(path, "equip_effect", item.equip_effect);
            effect(path, "wield_effect", item.wield_effect);
            if (!item.like.empty() && !rules_.item_names.contains(item.like)) {
                say(Kind::Error, path, "Like: there is no item " + item.like);
            }
            for (const auto& [key, model] : {std::pair("info_model", &item.info_model), std::pair("playermodel", &item.world_model),
                                             std::pair("viewmodel", &item.view_model)}) {
                if (!model->empty()) {
                    file(path, key, "model", *model);
                }
            }
            for (const auto& [key, sprite] : {std::pair("sprite", &item.sprite), std::pair("unselected sprite", &item.sprite_unselected)}) {
                if (!sprite->empty()) {
                    file(path, key, "material", "materials/" + *sprite + ".vmt");
                }
            }
        }
    }

    const sim::Rules& rules_;
    const vfs::GameFileSystem& files_;
    std::set<std::string> stats_, effects_;
    std::set<std::pair<std::string, std::string>> said_;
};

// `found` without what `before` has too.
void leave_out(std::vector<Finding>& found, const std::vector<Finding>& before) {
    std::set<std::pair<std::string, std::string>> known;
    for (const Finding& f : before) {
        known.emplace(f.path, f.message);
    }
    std::erase_if(found, [&](const Finding& f) { return known.contains({f.path, f.message}); });
}

using Syntax = script::PythonHost::Syntax;

// A cell's mistake as said: Python's own words and the cell.
std::string said(const script::PythonHost::SyntaxMistake& m) { return "SyntaxError: " + m.message; }

std::vector<Finding> check_dialogue(const std::string& path, const std::string& text, const sim::Rules& rules, script::PythonHost& python) {
    std::vector<Finding> found;
    const formats::DlgFile file = formats::parse_dlg(text);
    for (const auto& d : file.diagnostics) {
        if (!d.message.starts_with("index '")) { // Numbers need not be places.
            found.push_back({Kind::Warning, path, d.line, d.message});
        }
    }
    std::set<int> npc, rows;
    for (const auto& l : file.lines) {
        if (l.male_text.empty() || !l.number()) {
            continue;
        }
        if (!rows.insert(*l.number()).second) {
            found.push_back({Kind::Error, path, l.source_line, "two lines numbered " + l.index, number_of(l)});
        }
        if (l.is_npc()) {
            npc.insert(*l.number());
        }
    }
    const auto script = [&](const formats::DlgLine& l, const char* what, const std::string& cell, Syntax mode) {
        if (const auto m = python.syntax(cell, mode)) {
            found.push_back({Kind::Error, path, l.source_line, "line " + l.index + "'s " + what + ": " + said(*m) + ": " + cell, number_of(l)});
        }
    };
    const auto statements = [&](const formats::DlgLine& l, const char* what, const std::string& cell) {
        for (const std::string& piece : game::Dialogue::statements(cell)) {
            script(l, what, piece, Syntax::Statement);
        }
    };
    for (const auto& l : file.lines) {
        if (l.male_text.empty()) {
            continue; // No line at all.
        }
        statements(l, "action", l.action);
        if (l.is_npc()) {
            statements(l, "statements", l.condition);
            continue;
        }
        if (const std::string trap = game::Dialogue::condition_trap(rules, l.condition); !trap.empty()) {
            found.push_back({Kind::Warning, path, l.source_line, "line " + l.index + "'s condition: " + trap + ": " + l.condition, number_of(l)});
        }
        for (const std::string& side : game::Dialogue::python_sides(rules, l.condition)) {
            script(l, "condition", side, Syntax::Expression);
        }
        if (const auto to = l.next_number()) {
            if (*to != 0 && !npc.contains(*to)) {
                found.push_back({Kind::Error, path, l.source_line,
                                 "line " + l.index + " leads to " + std::to_string(*to) +
                                     (rows.contains(*to) ? ", which is not a line of the NPC's" : ", which there is not"),
                                 number_of(l)});
            }
        } else if (!l.next.empty()) {
            found.push_back({Kind::Warning, path, l.source_line,
                             "line " + l.index + " leads to \"" + l.next + "\", which is no number and so ends the conversation", number_of(l)});
        }
    }
    for (const DialogueTree tree = tree_of(file.lines); const auto& n : tree.npc) {
        if (n.from.empty() && n.number != 1) {
            found.push_back({Kind::Warning, path, file.lines[n.line].source_line,
                             "nothing in the dialogue leads to line " + std::to_string(n.number), n.number});
        }
    }
    return found;
}

// The NPC's lines a mod adds or changes that no recording says as they are now.
std::vector<Finding> check_voices(const std::string& path, const std::string& text, const std::string& old,
                                  const vfs::GameFileSystem& files, const vfs::GameFileSystem& without) {
    const auto now = formats::parse_dlg(text).lines, before = formats::parse_dlg(old).lines;
    std::string silent, other;
    for (const DialogueTree tree = tree_of(now), was = tree_of(before); const auto& n : tree.npc) {
        const std::string says = game::Dialogue::field(now[n.line].male_text);
        const auto* o = was.find(n.number);
        if (o && game::Dialogue::field(before[o->line].male_text) == says) {
            continue;
        }
        const std::string voice = voice_path(path, n.number, 'e');
        const auto source = files.source_of(voice), game = without.source_of(voice);
        if (!source) {
            silent += (silent.empty() ? "" : ", ") + std::to_string(n.number);
        } else if (o && game && source->file == game->file) {
            other += (other.empty() ? "" : ", ") + std::to_string(n.number);
        }
    }
    std::vector<Finding> found;
    if (!silent.empty()) {
        found.push_back({Kind::Note, path, 0, "no recording, so shown without a voice: " + silent});
    }
    if (!other.empty()) {
        found.push_back({Kind::Note, path, 0, "the text was changed, but not its recording: " + other});
    }
    return found;
}

std::vector<Finding> check_table(const std::string& path, const std::string& text) {
    std::vector<Finding> found;
    for (const auto& d : formats::parse_keyvalues(text, {.escaped_quotes = true}).diagnostics) {
        // A key without a value is read as an empty one; the rest shifts what follows.
        found.push_back({d.message.find("has no value") != std::string::npos ? Kind::Warning : Kind::Error, path, d.line, d.message});
    }
    return found;
}

std::vector<Finding> check_material(const std::string& path, const std::string& text, const vfs::GameFileSystem& files) {
    std::vector<Finding> found;
    try {
        const formats::Material m = formats::parse_vmt(text);
        for (const auto& d : m.diagnostics) {
            found.push_back({Kind::Warning, path, d.line, d.message});
        }
        for (const char* key : {"$basetexture", "$bumpmap"}) {
            const auto texture = m.texture_path(key);
            if (texture && !files.exists(*texture + ".tth") && !files.exists(*texture + ".vtf")) {
                found.push_back({Kind::Warning, path, 0, std::string(key) + ": there is no texture " + *texture});
            }
        }
    } catch (const std::exception& e) {
        found.push_back({Kind::Error, path, 0, e.what()});
    }
    return found;
}

// What is wrong with a picture that a mod's file names; empty: nothing.
std::string picture_problem(game::InterfaceAssets& assets, const vfs::GameFileSystem& files, std::size_t mod, const std::string& name) {
    if (!lower(name).ends_with(".png")) {
        return assets.picture(mod, name) ? "" : "there is no picture " + name;
    }
    const auto data = files.read_own(mod, std::string(game::kModPictures) + lower(name));
    if (!data) {
        return "there is no picture " + name + " in " + std::string(game::kModPictures);
    }
    try {
        (void)formats::decode_png(*data);
    } catch (const std::exception& e) {
        return name + " cannot be read: " + e.what();
    }
    return {};
}

// Pictures and fonts an element names that there are not, values nobody can
// know before its script gives them, and what does not fit some screen.
std::vector<Finding> check_interface(game::ModInterface own, std::size_t mod, const vfs::ModSettings& settings,
                                     const vfs::GameFileSystem& files) {
    std::vector<Finding> found;
    const std::string path(game::kModInterface);
    game::InterfaceAssets assets(files);
    const auto keys = game::KeyTable::load(files);
    auto bindings = game::Bindings::defaults(files);
    bindings.add_own();
    own.set_settings(settings);
    std::vector<std::size_t> all;
    std::set<std::string> said;
    const auto say = [&](Kind kind, std::size_t line, std::string text) {
        if (said.insert(text).second) {
            found.push_back({kind, path, line, std::move(text)});
        }
    };
    for (std::size_t i = 0; i < own.elements().size(); ++i) {
        const game::ModInterface::Element& e = own.elements()[i];
        if (e.mod != mod) {
            continue;
        }
        all.push_back(i);
        const auto names = [&](const auto& self, const game::ModInterface::Box& b, bool in_list) -> void {
            in_list = in_list || !b.items.empty();
            for (const std::string* text : {&b.text, &b.background, &b.border, &b.colour, &b.frame, &b.picture, &b.empty, &b.needle, &b.value, &b.of, &b.press,
                                            &b.hover, &b.hover_frame, &b.mark, &b.from, &b.to, &b.step}) {
                for (std::size_t at = 0; (at = text->find('{', at)) != text->npos; ++at) {
                    const std::string name = lower(text->substr(at + 1, text->find('}', at) - at - 1));
                    if (name.starts_with('$')) {
                        if (!settings.find(e.mod_id, name.substr(1))) {
                            say(Kind::Error, b.line, e.id + ": there is no setting " + name.substr(1));
                        }
                    } else if (!in_list && !e.values.contains(name)) {
                        say(Kind::Note, b.line, e.id + ": {" + name + "} is empty until the script gives it; with one in \"Values\" it is checked as it will look");
                    }
                }
            }
            for (const std::string* picture : {&b.frame, &b.picture, &b.empty, &b.needle, &b.hover_frame}) {
                if (!picture->empty() && picture->find('{') == picture->npos) {
                    if (const std::string wrong = picture_problem(assets, files, mod, *picture); !wrong.empty()) {
                        say(Kind::Error, b.line, e.id + ": " + wrong);
                    }
                }
            }
            if (b.kind == game::ModInterface::Box::Kind::Text && !assets.font(b.font, b.size)) {
                say(Kind::Error, b.line, e.id + ": there is no font " + b.font);
            }
            for (const auto& child : b.children) {
                self(self, child, in_list);
            }
        };
        names(names, e.box, false);
        if (e.window) {
            // Its key: one there is, that the game does not use.
            std::string key = e.key;
            if (key.starts_with("{$") && key.ends_with('}')) {
                const vfs::ModSetting* s = settings.find(e.mod_id, lower(key.substr(2, key.size() - 3)));
                if (!s) {
                    say(Kind::Error, e.box.line, e.id + ": there is no setting " + key.substr(2, key.size() - 3));
                }
                key = s ? s->standard : "";
            }
            if (const auto& known = keys.numbers; !key.empty()) {
                if (!known.empty() && std::none_of(known.begin(), known.end(), [&](const auto& k) { return k.first == lower(key); })) {
                    say(Kind::Error, e.box.line, e.id + ": there is no key " + key + " (scripts/kb_keys.lst has their names)");
                } else if (const std::string command = bindings.command(key); !command.empty()) {
                    say(Kind::Warning, e.box.line, e.id + ": the key " + key + " is the game's for " + command + ", which the window takes from it");
                }
            }
        }
    }
    // What it makes of the game's HUD.
    for (const auto& c : own.hud_changes()) {
        if (c.mod != mod) {
            continue;
        }
        for (const std::string* text : {&c.condition, &c.hide, &c.scale, &c.move, &c.colour}) {
            for (std::size_t at = 0; (at = text->find("{$", at)) != text->npos; ++at) {
                const std::string name = lower(text->substr(at + 2, text->find('}', at) - at - 2));
                if (!settings.find(c.mod_id, name)) {
                    say(Kind::Error, c.line, c.part + ": there is no setting " + name);
                }
            }
        }
    }
    for (const auto& s : own.swaps()) {
        if (s.mod != mod) {
            continue;
        }
        if (const std::string wrong = picture_problem(assets, files, mod, s.picture); !wrong.empty()) {
            say(Kind::Error, s.line, wrong);
        }
        const std::string material = "materials/" + s.material;
        if (!files.exists(material + ".vmt") && !files.exists(material + ".tth") && !files.exists(material + ".vtf")) {
            say(Kind::Warning, s.line, "the game has no picture " + s.material + " to put another in the place of");
        }
    }
    static constexpr std::pair<int, int> kScreens[] = {{640, 480},   {1024, 768},  {1280, 720},  {1280, 800}, {1920, 1080},
                                                       {2560, 1080}, {3840, 2160}, {5120, 1440}};
    const auto lay = [&](std::span<const std::size_t> which) {
        for (const auto& [w, h] : kScreens) {
            const auto frame = own.try_out(assets, static_cast<float>(w), static_cast<float>(h), which);
            for (const auto& c : frame.complaints) {
                const auto& e = own.elements()[c.element];
                if (said.insert(e.id + c.message).second) {
                    say(Kind::Warning, e.box.line,
                        e.id + ": at " + std::to_string(w) + " by " + std::to_string(h) + ", " + c.message);
                }
            }
        }
    };
    for (const std::size_t& i : all) {
        lay({&i, 1});
    }
    for (const auto& [w, h] : kScreens) {
        for (const auto& [part, look] : own.hud(static_cast<float>(w), static_cast<float>(h))) {
            const auto c = std::find_if(own.hud_changes().begin(), own.hud_changes().end(),
                                        [&](const auto& o) { return o.mod == mod && o.part == part; });
            const game::InterfaceRect& at = look.at;
            const bool out = at.x < -2 || at.y < -2 || at.x + at.w > static_cast<float>(w) + 2 || at.y + at.h > static_cast<float>(h) + 2;
            if (c != own.hud_changes().end() && !look.hidden && out && said.insert(part + " is off").second) {
                say(Kind::Warning, c->line, part + ": at " + std::to_string(w) + " by " + std::to_string(h) + ", part of it is off the screen");
            }
        }
    }
    if (all.size() > 1) {
        lay(all);
    }
    return found;
}

// What a mod adds to the travel maps (docs/MODS.md#travel): pictures, maps and
// landmarks there are not, and places off the map or over one another.
std::vector<Finding> check_travel(const game::TravelMaps& travel, std::size_t mod, const vfs::GameFileSystem& files) {
    std::vector<Finding> found;
    game::InterfaceAssets assets(files);
    const auto say = [&](Kind kind, std::size_t line, std::string text) {
        found.push_back({kind, std::string(game::kModTravel), line, std::move(text)});
    };
    const auto short_id = [&](const std::string& id) { return id.substr(id.find('/') + 1); };
    const auto picture = [&](const game::TravelMaps::Picture& p, const std::string& of, std::size_t line, bool own) {
        if (!p.name.empty() && (p.mod ? *p.mod == mod : own)) {
            if (const std::string wrong = picture_problem(assets, files, mod, p.name); !wrong.empty()) {
                say(Kind::Error, line, of + ": " + wrong);
            }
        }
    };
    for (const auto& m : travel.maps()) {
        const bool own = m.mod == mod;
        picture(m.background, short_id(m.id), m.line, own);
        picture(m.sewer_background, short_id(m.id), m.line, own);
        if (own && m.background.name.empty() && m.sewer_background.name.empty()) {
            say(Kind::Warning, m.line, short_id(m.id) + ": it has no \"background\"; its places are shown on black");
        }
        if (own && std::none_of(travel.places().begin(), travel.places().end(), [&](const auto& p) { return p.map == m.id; })) {
            say(Kind::Warning, m.line, short_id(m.id) + ": nothing is \"on\" it, so it is never shown");
        }
    }
    for (const auto& p : travel.places()) {
        const bool own = p.mod == mod;
        for (const auto* of : {&p.picture, &p.lit, &p.sewer_picture, &p.sewer_lit}) {
            picture(*of, short_id(p.id), p.line, own);
        }
        if (!own) {
            continue;
        }
        vfs::GameFileSystem::MapPatchNotes notes;
        const auto bsp = files.read_map("maps/" + p.level + ".bsp", notes);
        if (!bsp) {
            say(Kind::Error, p.line, short_id(p.id) + ": there is no map " + p.level);
        } else {
            const auto there = [&, all = formats::parse_bsp_entities(formats::bsp_entity_text(*bsp))](std::string_view name) {
                return std::any_of(all.begin(), all.end(), [&](const formats::BspEntity& e) {
                    const auto value = [&](const char* key) {
                        const auto it = e.find(key);
                        return it == e.end() ? std::string() : it->second;
                    };
                    return iequals(value("classname"), "info_landmark") && iequals(value("targetname"), name);
                });
            };
            if (!p.arrive.empty() && !there(p.arrive)) {
                say(Kind::Error, p.line, short_id(p.id) + ": " + p.level + " has no info_landmark " + p.arrive + "; the player arrives at the map's start");
            } else if (p.arrive.empty() && ((p.cab && !there("taxi_landmark")) || (p.sewers && !there("sewer_map_landmark")))) {
                say(Kind::Note, p.line, short_id(p.id) + ": " + p.level + " has no info_landmark " +
                                            (p.cab && !there("taxi_landmark") ? "taxi_landmark" : "sewer_map_landmark") +
                                            ", and \"arrive\" names none; the player arrives at the map's start");
            }
        }
        for (const bool sewer : {false, true}) {
            if (p.hidden || !(sewer ? p.sewers : p.cab)) {
                continue;
            }
            const std::string where = sewer ? " on the sewers' map" : "";
            const game::InterfaceRect a = game::TravelScreen::place_of(p, sewer, assets);
            if (a.x < 0 || a.y < 0 || a.x + a.w > 1024 || a.y + a.h > 768) {
                say(Kind::Warning, p.line, short_id(p.id) + ": part of it is off the 1024 by 768 of the map" + where);
            }
            for (const auto& o : travel.places()) {
                // Of two of its own, the later; half of the smaller of them covered.
                if (o.hidden || o.map != p.map || !(sewer ? o.sewers : o.cab) || (own && o.mod == mod && o.line >= p.line)) {
                    continue;
                }
                const game::InterfaceRect b = game::TravelScreen::place_of(o, sewer, assets);
                const float w = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x), h = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
                if (w > 0 && h > 0 && w * h > 0.5f * std::min(a.w * a.h, b.w * b.h)) {
                    say(Kind::Warning, p.line, short_id(p.id) + ": it and " + (o.mod == mod ? short_id(o.id) : o.id) + " cover one another" + where);
                }
            }
        }
    }
    return found;
}

// What a mod's changes to a map's entities leave amiss (docs/MODS.md#maps):
// `before` the map's entities without the mod, `now` with it. Only what the
// mod itself brings is looked at: the game's own maps name things that are
// not there too.
std::vector<Finding> check_map_entities(const std::string& patch, const std::string& before, const std::string& now,
                                        const vfs::GameFileSystem& files, const std::string& what = "entity") {
    std::vector<Finding> found;
    const auto was = formats::parse_bsp_entity_pairs(before), is = formats::parse_bsp_entity_pairs(now);
    const auto value = [](const formats::BspEntityPairs& pairs, std::string_view key) -> std::string {
        for (const auto& [k, v] : pairs) {
            if (formats::iequals(k, key)) {
                return v;
            }
        }
        return {};
    };
    std::set<std::string> names;
    for (const auto& e : is) {
        names.insert(lower(value(e, "targetname")));
        names.insert(lower(value(e, "classname"))); // An input's target may be a class.
    }
    const auto named = [&](std::string_view target) {
        // The engine's own names (!player, !activator, ...) and patterns are not looked up.
        return target.empty() || target.front() == '!' || target.find('*') != std::string_view::npos ||
               names.contains(lower(target));
    };
    const auto note = [&](Finding::Kind kind, std::string message) {
        found.push_back({kind, patch, 0, std::move(message)});
    };
    for (std::size_t i = 0; i < is.size(); ++i) {
        const formats::BspEntityPairs& e = is[i];
        const formats::BspEntityPairs* old = i < was.size() ? &was[i] : nullptr;
        if (e.empty() || (old && *old == e)) {
            continue;
        }
        const std::string id = value(e, formats::kEntityIdKey);
        const std::string name = value(e, "targetname");
        const std::string who = (id.empty() ? what + " " + std::to_string(i) : "the new " + what + " \"" + id + "\"") + " (" +
                                value(e, "classname") + (name.empty() ? "" : " \"" + name + "\"") + ")";
        for (const auto& [key, v] : e) {
            if (old && std::find(old->begin(), old->end(), std::pair(key, v)) != old->end()) {
                continue; // The game's own.
            }
            const std::string k = lower(key);
            if (i == 0 && k == "skyname") {
                // The sky's six sides (render::SkyRenderer).
                std::string missing;
                for (const char* side : {"rt", "lf", "bk", "ft", "up", "dn"}) {
                    if (!files.exists("materials/skybox/" + v + side + ".vmt")) {
                        missing += (missing.empty() ? "" : ", ") + v + side + ".vmt";
                    }
                }
                if (!missing.empty()) {
                    note(Finding::Kind::Error, "the sky \"" + v + "\" lacks its materials in materials/skybox: " + missing);
                }
            } else if (k == "model" && lower(v).ends_with(".mdl") && !files.exists(game_path(v))) {
                note(Finding::Kind::Error, who + ": there is no model " + v);
            } else if ((k == "target" || k == "parentname") && !named(v)) {
                note(Finding::Kind::Warning, who + ": its " + key + " \"" + v + "\" names nothing in the map");
            } else if (k.starts_with("on") && std::count(v.begin(), v.end(), ',') >= 3 && !named(v.substr(0, v.find(',')))) {
                note(Finding::Kind::Warning, who + ": " + key + " is for \"" + v.substr(0, v.find(',')) +
                                                 "\", which names nothing in the map");
            }
        }
    }
    return found;
}

// A rule for a group of NPCs (openbl/rules.txt): stats, weapons and maps the
// game has, and somebody it fits.
std::vector<Finding> check_rule(const sim::GroupRule& rule, const sim::GroupRules& groups, const sim::Rules& rules,
                                const vfs::GameFileSystem& files) {
    std::vector<Finding> found;
    const auto note = [&](Kind kind, const std::string& message) {
        found.push_back({kind, "openbl/rules.txt", rule.line, rule.name + ": " + message});
    };
    for (const auto& c : rule.changes) {
        if (!rules.stat(c.stat)) {
            note(Kind::Error, "there is no stat \"" + c.stat + "\"");
        }
    }
    for (const auto& [stat, least] : rule.has) {
        if (!rules.stat(stat)) {
            note(Kind::Error, "there is no stat \"" + stat + "\"");
        }
    }
    for (const std::string& weapon : {rule.weapon, rule.second_weapon}) {
        if (!weapon.empty() && !rules.item_names.contains(weapon)) {
            note(Kind::Error, "there is no weapon \"" + weapon + "\"");
        }
    }
    for (const std::string& map : rule.maps) {
        if (map.find('*') == std::string::npos && !files.exists("maps/" + lower(map) + ".bsp")) {
            note(Kind::Warning, "there is no map \"" + map + "\"");
        }
    }
    if (found.empty() && groups.about(rule, rules).empty()) {
        note(Kind::Warning, "it fits nobody: no NPC template is all it says");
    }
    return found;
}

bool within(const std::filesystem::path& file, const std::filesystem::path& dir) {
    const auto rel = file.lexically_relative(dir);
    return !rel.empty() && *rel.begin() != "..";
}

} // namespace

std::vector<Finding> check_mod(const std::filesystem::path& game_dir, const std::filesystem::path& user_mods,
                               const std::string& mod) {
    std::vector<Finding> found;
    const auto add = [&](std::vector<Finding> more) {
        found.insert(found.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    };
    try {
        const vfs::ModOrder order = vfs::resolve_mods(game_dir, user_mods, {mod});
        for (const auto& note : order.notes) {
            found.push_back({Kind::Note, {}, 0, note});
        }
        std::vector<std::string> folders;
        for (const auto& m : order.mods) {
            folders.push_back(m.dir.string());
        }
        const vfs::ModInfo& it = order.mods.back(); // What it needs comes before it.
        const std::size_t index = order.mods.size() - 1;
        const vfs::GameFileSystem files(game_dir, folders);
        folders.pop_back();
        const vfs::GameFileSystem without(game_dir, folders);

        if (!it.manifest) {
            found.push_back({Kind::Note, {}, 0,
                             std::string("no ") + std::string(vfs::kModManifest) +
                                 ": it is taken for one made for the original, goes by its folder's name, and has no version, author or description"});
        }
        if (std::error_code ec; it.legacy() && std::filesystem::is_directory(it.dir / "patches", ec)) {
            found.push_back({Kind::Warning, {}, 0,
                             "it has patches/, which only OpenBL reads, but is taken for a mod made for the original: " +
                                 std::string(it.manifest ? "\"made_for\" says so" : "it needs an " + std::string(vfs::kModManifest))});
        }
        for (const auto& file : it.native_code) {
            // Of an older mod only to be known; a mod for OpenBL has no use for any.
            found.push_back({it.legacy() ? Kind::Note : Kind::Error, file.lexically_relative(it.dir).generic_string(), 0,
                             "32-bit code for the original's program, which OpenBL does not run"});
        }
        for (const auto& p : files.patch_problems()) {
            if (p.mod == index) {
                found.push_back({Kind::Error, "patches/" + p.path, 0, p.message});
            }
        }

        // What it says is there to set, and its rules for groups of NPCs.
        const sim::Rules rules = sim::Rules::load(files), before = sim::Rules::load(without);
        std::vector<vfs::ModFileProblem> own_files;
        const vfs::ModSettings settings(files, &own_files);
        const sim::GroupRules groups(files, &own_files);
        for (const auto& p : own_files) {
            if (p.mod == index) {
                found.push_back({Kind::Error, p.path, p.line, p.message});
            }
        }
        for (const sim::GroupRule& rule : groups.rules()) {
            if (rule.mod == index) {
                add(check_rule(rule, groups, rules, files));
            }
        }

        // Its elements for the interface, laid out as the game would on screens
        // of every shape: each alone, then all of them together.
        const game::ModInterface interface_file(files, &own_files);
        for (const auto& p : own_files) {
            if (p.mod == index && p.path == game::kModInterface) {
                found.push_back({Kind::Error, p.path, p.line, p.message});
            }
        }
        add(check_interface(interface_file, index, settings, files));

        // What it adds to the travel maps.
        std::vector<vfs::ModFileProblem> in_travel;
        const game::TravelMaps travel(files, &in_travel);
        for (const auto& p : in_travel) {
            if (p.mod == index) {
                found.push_back({Kind::Error, p.path, p.line, p.message});
            }
        }
        add(check_travel(travel, index, files));

        // Its changes to maps' entities and static props.
        for (const std::string& map : files.patched_maps()) {
            const std::string patch = patch_path(map), props = props_patch_path(map);
            const bool has_patch = std::filesystem::exists(it.dir / patch), has_props = std::filesystem::exists(it.dir / props);
            if (!has_patch && !has_props) {
                continue;
            }
            vfs::GameFileSystem::MapPatchNotes notes;
            const auto now = files.read_map(map, notes);
            for (const auto& p : notes.problems) {
                if (p.mod == index) {
                    found.push_back({Kind::Error, p.patch.empty() ? patch : p.patch, 0, p.message});
                }
            }
            const auto then = without.read(map);
            if (now && then && has_patch) {
                add(check_map_entities(patch, std::string(formats::bsp_entity_text(*then)), std::string(formats::bsp_entity_text(*now)), files));
            }
            if (now && then && has_props) {
                try {
                    add(check_map_entities(props, formats::bsp_static_prop_text(*then), formats::bsp_static_prop_text(*now), files, "static prop"));
                } catch (const formats::FormatError& e) {
                    found.push_back({Kind::Error, props, 0, e.what()});
                }
            }
        }

        // Tables, all together and each by itself.
        {
            Tables now(rules, files);
            const Tables then(before, without);
            leave_out(now.found, then.found);
            add(std::move(now.found));
        }

        std::string printed; // What scripts printed, tracebacks too.
        script::PythonHost python(script::read_from(files), [&](std::string_view text) { printed += text; });
        // Its own script (docs/MODS.md#events), read as the game reads it.
        if (const auto main = files.read_own(index, game::kModScript)) {
            const std::string path(game::kModScript);
            const std::string text(reinterpret_cast<const char*>(main->data()), main->size());
            std::vector<std::pair<std::string, std::string>> values;
            for (const auto& group : settings.groups()) {
                if (group.mod == it.id) {
                    for (const auto& s : group.settings) {
                        values.emplace_back(s.key, s.standard);
                    }
                }
            }
            printed.clear();
            python.set_mod_elements(it.id, interface_file.names(it.id));
            if (const auto m = python.syntax(text, Syntax::File)) {
                found.push_back({Kind::Error, path, m->line, said(*m)});
            } else if (!python.load_mod(it.id, text, path, values)) {
                while (!printed.empty() && std::isspace(static_cast<unsigned char>(printed.back()))) {
                    printed.pop_back();
                }
                found.push_back({Kind::Error, path, 0, "fails as it is read: " + printed.substr(printed.rfind('\n') + 1)});
            } else {
                for (const auto& f : python.mod_functions(it.id)) {
                    if (const game::ModEvent* event = game::mod_event(f.name); !event) {
                        if (f.name.starts_with("on_")) {
                            found.push_back({Kind::Warning, path, 0, "there is no event " + f.name + ": the function is never called"});
                        }
                    } else if (f.least > event->count) {
                        found.push_back({Kind::Error, path, 0,
                                         f.name + " is told (" + std::string(event->parameters) + "), not " +
                                             std::to_string(f.least) + " values"});
                    }
                }
            }
        }
        std::set<std::string> patched;
        for (const auto& p : files.patched_files()) {
            patched.insert(p);
        }
        for (const std::string& path : files.list_files()) {
            const auto source = files.source_of(path);
            const bool own = source && within(source->file, it.dir);
            if (!own && !patched.contains(path)) {
                continue;
            }
            const bool table = path.starts_with("vdata/") && path.ends_with(".txt") && patchable(path);
            const bool dialogue = path.starts_with("dlg/") && path.ends_with(".dlg");
            const bool material = own && path.starts_with("materials/") && path.ends_with(".vmt");
            const bool script = own && path.starts_with("python/") && path.ends_with(".py");
            if (!table && !dialogue && !material && !script) {
                continue;
            }
            const auto text = text_of(files, path), old = text_of(without, path);
            if (!text || text == old) {
                continue;
            }
            const auto check = [&](const std::string& t, const vfs::GameFileSystem& in, const sim::Rules& r) {
                std::vector<Finding> f;
                if (table) {
                    f = check_table(path, t);
                } else if (dialogue) {
                    f = check_dialogue(path, t, r, python);
                } else if (material) {
                    f = check_material(path, t, in);
                } else if (const auto m = python.syntax(t, Syntax::File)) {
                    f.push_back({Kind::Error, path, m->line, said(*m)});
                }
                return f;
            };
            auto now = check(*text, files, rules);
            if (old && !now.empty()) {
                leave_out(now, check(*old, without, before));
            }
            if (dialogue) {
                add(check_voices(path, *text, old.value_or(""), files, without));
            }
            add(std::move(now));
        }
        // Scripts' patches run after the script, so their syntax is their own.
        const std::filesystem::path scripts = it.dir / "patches" / "python";
        if (std::filesystem::is_directory(scripts)) {
            for (const auto& e : std::filesystem::recursive_directory_iterator(scripts)) {
                if (!e.is_regular_file() || lower(e.path().extension().string()) != ".py") {
                    continue;
                }
                std::ifstream in(e.path(), std::ios::binary);
                const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (const auto m = python.syntax(text, Syntax::File)) {
                    found.push_back({Kind::Error, e.path().lexically_relative(it.dir).generic_string(), m->line, said(*m)});
                }
            }
        }
        for (const FilePatch& p : patches_for_whole_files(without, files)) {
            const auto source = files.source_of(p.path);
            if (!source || !within(source->file, it.dir) || patched.contains(p.path)) {
                continue;
            }
            if (p.problem.empty()) {
                found.push_back({Kind::Note, p.path, 0,
                                 p.patch.empty() ? "says the same as the file it takes the place of: it can go"
                                                 : "the whole file (" + std::to_string(p.whole) + " bytes) could be a patch of " +
                                                       std::to_string(p.patch.size()) +
                                                       ", so that other mods' changes to it work too (mods patch)"});
            }
        }
    } catch (const std::exception& e) {
        found.push_back({Kind::Error, {}, 0, e.what()});
    }
    std::stable_sort(found.begin(), found.end(), [](const Finding& a, const Finding& b) {
        return a.kind != b.kind ? a.kind < b.kind : a.path < b.path;
    });
    return found;
}

} // namespace openbl::modding
