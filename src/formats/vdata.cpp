#include "openbl/formats/vdata.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <set>

namespace openbl::formats {
namespace {

std::string text(const KvNode& block, std::string_view key) {
    const KvNode* n = block.find(key);
    return n && !n->is_block ? n->value : std::string();
}

// Integer value; tolerates surrounding spaces and a fractional part ("3.0").
int number(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    return ec == std::errc() ? v : 0;
}

int number(const KvNode& block, std::string_view key) {
    return number(text(block, key));
}

bool flag(const KvNode& block, std::string_view key) {
    return number(block, key) != 0;
}

VdataFields fields(const KvNode* block) {
    VdataFields out;
    if (block) {
        for (const KvNode& n : block->children) {
            if (!n.is_block) {
                out.emplace_back(n.key, n.value);
            }
        }
    }
    return out;
}

// Direct child blocks named `key`.
template <typename Fn> void each_block(const KvNode& parent, std::string_view key, Fn&& fn) {
    for (const KvNode& n : parent.children) {
        if (n.is_block && iequals(n.key, key)) {
            fn(n);
        }
    }
}

template <typename Fn> void each_root(const KvDocument& doc, std::string_view key, Fn&& fn) {
    for (const KvNode& n : doc.roots) {
        if (n.is_block && iequals(n.key, key)) {
            fn(n);
        }
    }
}

// Numbered keys Base0, Base1, ... in order.
std::vector<std::string> numbered(const KvNode& block, std::string_view prefix) {
    std::vector<std::string> out;
    for (int i = 0;; ++i) {
        const std::string v = text(block, std::string(prefix) + std::to_string(i));
        if (v.empty()) {
            return out;
        }
        out.push_back(v);
    }
}

void merge(VdataFields& base, const VdataFields& over) {
    for (const auto& [k, v] : over) {
        bool replaced = false;
        for (auto& [bk, bv] : base) {
            if (iequals(bk, k)) {
                bv = v;
                replaced = true;
            }
        }
        if (!replaced) {
            base.emplace_back(k, v);
        }
    }
}

} // namespace

std::string_view vdata_field(const VdataFields& f, std::string_view key) {
    for (const auto& [k, v] : f) {
        if (iequals(k, key)) {
            return v;
        }
    }
    return {};
}

std::vector<StatCategory> parse_stats(const KvDocument& doc) {
    std::vector<StatCategory> out;
    each_root(doc, "StatData", [&](const KvNode& root) {
        for (const KvNode& cat : root.children) {
            if (!cat.is_block || iequals(cat.key, "General")) {
                continue;
            }
            StatCategory c;
            c.key = cat.key;
            c.name = text(cat, "Name");
            c.internal_name = text(cat, "InternalName");
            if (const KvNode* costs = cat.find("Costs")) {
                c.new_cost = text(*costs, "New");
                c.raise_cost = text(*costs, "Raise");
            }
            each_block(cat, "Stat", [&](const KvNode& s) {
                StatDef d;
                d.name = text(s, "Name");
                d.internal_name = text(s, "InternalName");
                d.help_text = text(s, "HelpText");
                d.name_mapping = text(s, "NameMapping");
                d.min = number(s, "Min");
                d.max = number(s, "Max");
                if (const std::string max = text(s, "Max"); !max.empty() && !std::isdigit(static_cast<unsigned char>(max[0])) &&
                                                            max[0] != '-') {
                    d.max_stat = max;
                }
                if (const std::string min = text(s, "Min"); !min.empty() && !std::isdigit(static_cast<unsigned char>(min[0])) &&
                                                            min[0] != '-') {
                    d.min_stat = min;
                }
                for (const KvNode& f : s.children) {
                    if (!f.is_block) {
                        d.fields.emplace_back(f.key, f.value);
                        if (iequals(f.key, "IncPredependency")) {
                            d.inc_predependencies.push_back(f.value);
                        }
                    }
                }
                if (const KvNode* durations = s.find("Durations")) {
                    for (int level = 1; level <= 5; ++level) {
                        const KvNode* initial = durations->find("Initial_" + std::to_string(level));
                        const KvNode* add = durations->find("Add_" + std::to_string(level));
                        if (!initial) {
                            break;
                        }
                        d.initial_durations.push_back(std::strtof(initial->value.c_str(), nullptr));
                        d.add_durations.push_back(add ? std::strtof(add->value.c_str(), nullptr) : 0.0f);
                    }
                }
                each_block(s, "Action", [&](const KvNode& a) {
                    StatAction action{text(a, "Triggers"), text(a, "Value"), text(a, "Stat"), text(a, "Effect"),
                                      text(a, "Function"), {}};
                    each_block(a, "Particle", [&](const KvNode& p) {
                        action.particles.push_back({text(p, "Definition"), text(p, "Bone"), text(p, "AttachType")});
                    });
                    for (const KvNode& k : a.children) {
                        if (iequals(k.key, "Predependency") && !k.value.empty()) {
                            action.predependencies.push_back(k.value);
                        }
                    }
                    d.actions.push_back(std::move(action));
                });
                d.default_value = number(s, "Default");
                d.disabled = flag(s, "Disabled");
                for (int level = 1;; ++level) {
                    const KvNode* h = s.find("HelpTextH" + std::to_string(level));
                    if (!h) {
                        break;
                    }
                    d.level_help.push_back(h->value);
                    d.level_text.push_back(text(s, "HelpTextL" + std::to_string(level)));
                }
                if (const KvNode* costs = s.find("Costs")) {
                    d.raise_cost = text(*costs, "Raise");
                }
                each_block(s, "Table", [&](const KvNode& t) {
                    std::vector<int>& values = d.tables[text(t, "InternalName")];
                    for (const KvNode& v : t.children) {
                        if (v.is_block || v.key.empty() || !std::isdigit(static_cast<unsigned char>(v.key[0]))) {
                            continue;
                        }
                        const auto index = static_cast<std::size_t>(std::atoi(v.key.c_str()));
                        if (values.size() <= index) {
                            values.resize(index + 1);
                        }
                        values[index] = std::atoi(v.value.c_str());
                        if (index == 0) {
                            d.table_first[text(t, "InternalName")] = static_cast<float>(std::atof(v.value.c_str()));
                        }
                    }
                });
                c.stats.push_back(std::move(d));
            });
            out.push_back(std::move(c));
        }
    });
    return out;
}

// A block's SoundData blocks (some items give several): each sound's
// "soundN" files.
static ItemDef::SoundLists sound_lists(const KvNode& block) {
    ItemDef::SoundLists out;
    for (const KvNode& data : block.children) {
        if (!data.is_block || !iequals(data.key, "SoundData")) {
            continue;
        }
        for (const KvNode& sound : data.children) {
            if (!sound.is_block) {
                continue;
            }
            std::string name = sound.key;
            std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::vector<std::string>& files = out[name];
            files.clear(); // A later block's replaces an earlier one's.
            for (const KvNode& file : sound.children) {
                if (!file.is_block && !file.value.empty()) {
                    files.push_back(file.value);
                }
            }
        }
    }
    return out;
}

std::size_t ItemDef::activation_index(std::string_view tag) const {
    for (std::size_t i = 0; i < activations.size(); ++i) {
        if (iequals(vdata_field(activations[i], "Tag"), tag)) {
            return i;
        }
    }
    return std::string_view::npos;
}

std::size_t ItemDef::primary(int mode) const {
    if (const std::size_t i = activation_index(mode == 1 ? "PrimaryMode2" : "Primary"); i != std::string_view::npos) {
        return i;
    }
    return 0;
}

const std::vector<std::string>* ItemDef::sound(std::string_view name, std::size_t activation) const {
    for (const SoundLists* lists : {activation < activation_sounds.size() ? &activation_sounds[activation] : nullptr,
                                    &magazine_sounds, &sounds}) {
        if (!lists) {
            continue;
        }
        if (const auto it = lists->find(name); it != lists->end() && !it->second.empty()) {
            return &it->second;
        }
    }
    return nullptr;
}

std::uint32_t equip_flag(std::string_view name) {
    static constexpr std::string_view kNames[] = {"never",       "blueblood",  "no_blueblood",  "wolfform", "no_wolfform",
                                                  "clawedform", "no_clawedform", "npc",      "no_npc"};
    if (iequals(name, "normal")) {
        return equip::kNoWolfForm | equip::kNoClawedForm;
    }
    for (std::size_t i = 0; i < std::size(kNames); ++i) {
        if (iequals(name, kNames[i])) {
            return 1u << i;
        }
    }
    return 0;
}

std::uint32_t add_equip_flags(std::uint32_t mask, std::string_view text) {
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find(' ', at), text.size());
        if (const std::uint32_t flag = end > at ? equip_flag(text.substr(at, end - at)) : 0; flag != 0) {
            if (flag != equip::kNever) {
                mask &= ~equip::kNever;
            }
            mask |= flag;
        }
        at = end + 1;
    }
    return mask;
}

std::uint32_t equip_mask(std::string_view item_name, std::string_view text) {
    const auto starts = [&](std::string_view prefix) {
        return item_name.size() >= prefix.size() && iequals(item_name.substr(0, prefix.size()), prefix);
    };
    const std::uint32_t mask =
        starts("item_w_") || starts("item_a_") ? equip::kNoWolfForm | equip::kNoClawedForm : equip::kNever;
    return add_equip_flags(mask, text);
}

ItemDef parse_item_def(const KvDocument& doc) {
    ItemDef d;
    each_root(doc, "WeaponData", [&](const KvNode& root) {
        d.print_name = text(root, "printname");
        d.equip_mask_text = text(root, "equip_mask");
        d.weight = static_cast<int>(number(root, "weight"));
        d.visible_in_hud = !root.find("is_visible_in_hud") || number(root, "is_visible_in_hud") != 0;
        d.description = text(root, "description");
        d.type = text(root, "item_type");
        d.droppable = !root.find("is_droppable") || number(root, "is_droppable") != 0;
        d.stackable = number(root, "is_stackable") != 0;
        if (root.find("stack_limit")) {
            d.stack_limit = static_cast<int>(number(root, "stack_limit"));
        }
        d.blood_points = static_cast<int>(number(root, "bloodpoints_restored"));
        d.info_model = text(root, "infomodel");
        d.bucket = static_cast<int>(number(root, "bucket"));
        d.bucket_position = static_cast<int>(number(root, "bucket_position"));
        d.world_model = text(root, "playermodel");
        d.view_model = text(root, "viewmodel");
        d.camera_class = text(root, "camera_class");
        d.hides_hands = number(root, "hides_hands_model") != 0;
        d.wield_model_m = text(root, "wieldmodel_m");
        d.wield_model_f = text(root, "wieldmodel_f");
        d.worth = number(root, "item_worth");
        d.player_sell = root.find("player_sell") ? static_cast<int>(number(root, "player_sell")) : d.worth;
        if (const KvNode* s = root.find("DmgSpecialInfo"); s && s->is_block) {
            d.special_damage = {text(*s, "CritterClass"),
                                s->find("DmgModifier") ? static_cast<int>(number(*s, "DmgModifier")) : 50,
                                text(*s, "SoundFX")};
        }
        d.restrict_flags = number(root, "restrict_flags");
        d.anim_prefix = text(root, "anim_prefix");
        d.like = text(root, "Like");
        d.criminal_level = number(root, "CriminalLevel");
        d.muzzle_flash = text(root, "muzzleflash_particle");
        d.no_muzzle_flash = root.find("muzzleflash_particle") && d.muzzle_flash.empty();
        d.muzzle_smoke = text(root, "muzzlesmoke_particle");
        d.view_muzzle_flash = text(root, "viewmuzzleflash_particle");
        d.view_muzzle_smoke = text(root, "viewmuzzlesmoke_particle");
        if (const KvNode* m = root.find("Magazine"); m && m->is_block) {
            d.magazine = static_cast<int>(number(*m, "Size"));
            d.magazine_default = static_cast<int>(number(*m, "Default_Size"));
            d.dropped_ammo = static_cast<int>(number(*m, "Dropped_Ammo"));
            d.has_magazine = true;
            if (const KvNode* r = m->find("ReloadTime"); r && !r->is_block) {
                d.reload_time = static_cast<float>(std::atof(r->value.c_str()));
            }
            const KvNode* worth = m->find("ammo_worth");
            d.ammo_worth = worth && !worth->is_block ? std::atoi(worth->value.c_str()) : 123;
            if (const std::string type = text(*m, "Type"); !type.empty() && !iequals(type, "None")) {
                d.ammo_print_name = text(*m, "ammoprintname");
                d.ammo_description = text(*m, "ammodescription");
                d.ammo_info_model = text(*m, "ammoinfomodel");
            }
        }
        if (const KvNode* k = root.find("knockback_chance"); k && !k->is_block) {
            d.knockback_chance = static_cast<float>(std::atof(k->value.c_str()));
        }
        if (const KvNode* k = root.find("can_stakedmg"); k && !k->is_block) {
            d.can_stake = std::atoi(k->value.c_str()) != 0;
        }
        if (const KvNode* k = root.find("fires_projectile"); k && !k->is_block) {
            d.fires_projectile = std::atoi(k->value.c_str()) != 0;
        }
        if (const KvNode* k = root.find("Scope_Ranges"); k && !k->is_block) {
            std::string_view rest = k->value;
            while (!rest.empty() && d.scope_ranges.size() < 5) {
                const std::size_t comma = rest.find(',');
                const std::string part(rest.substr(0, comma));
                d.scope_ranges.push_back(std::atoi(part.c_str()));
                rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
            }
        }
        const auto sway = [&](const char* key, float& out) {
            if (const KvNode* k = root.find(key); k && !k->is_block && !k->value.empty()) {
                out = static_cast<float>(std::atof(k->value.c_str()));
            }
        };
        sway("ZoomSwayDeltaMagnitudeMin", d.zoom_sway_speed_min);
        sway("ZoomSwayDeltaMagnitudeMax", d.zoom_sway_speed_max);
        sway("ZoomSwayTimerMin", d.zoom_sway_timer_min);
        sway("ZoomSwayTimerMax", d.zoom_sway_timer_max);
        if (const KvNode* k = root.find("projectile_velocity"); k && !k->is_block) {
            d.projectile_velocity = static_cast<float>(std::atof(k->value.c_str()));
        }
        // (KeyValues::GetString: the default only for a key not given, so
        // the crossbow's empty projectile_particles is no trail; 0x1025a4bf.)
        if (const KvNode* k = root.find("projectile_model"); k && !k->is_block) {
            d.projectile_model = k->value;
        }
        if (const KvNode* k = root.find("projectile_particles"); k && !k->is_block) {
            d.projectile_particles = k->value;
        }
        if (const KvNode* k = root.find("projectile_impact_sound"); k && !k->is_block) {
            d.projectile_impact_sound = k->value;
        }
        if (const KvNode* k = root.find("projectile_sticks"); k && !k->is_block) {
            d.projectile_sticks = std::atoi(k->value.c_str()) != 0;
        }
        each_block(root, "Activation", [&](const KvNode& a) {
            d.activations.push_back(fields(&a));
            d.activation_sounds.push_back(sound_lists(a));
        });
        if (!d.activations.empty()) {
            d.ammo_type = std::string(vdata_field(d.activations[d.primary()], "Ammo_Type"));
        }
        d.sounds = sound_lists(root);
        if (const KvNode* m = root.find("Magazine"); m && m->is_block) {
            d.magazine_sounds = sound_lists(*m);
        }
        d.sound_group = text(root, "sound_group");
        d.impact_group = text(root, "impact_snd_group");
        if (const KvNode* sprites = root.find("SpriteData")) {
            for (const char* key : {"weapon", "weapon_s"}) {
                const KvNode* s = sprites->find(key);
                const KvNode* size = s ? s->find("640") : nullptr;
                if (!size) {
                    continue;
                }
                (std::string_view(key) == "weapon" ? d.sprite : d.sprite_unselected) = text(*size, "file");
                d.sprite_width = static_cast<float>(number(*size, "width"));
                d.sprite_height = static_cast<float>(number(*size, "height"));
            }
            for (int i = 0; i < 4; ++i) {
                const std::string key = "status" + std::to_string(i);
                const KvNode* s = sprites->find(key);
                const KvNode* u = sprites->find(key + "_s");
                const KvNode* size = s ? s->find("640") : nullptr;
                const KvNode* size_s = u ? u->find("640") : nullptr;
                if (!size) {
                    break;
                }
                d.status_sprites.emplace_back(text(*size, "file"), size_s ? text(*size_s, "file") : text(*size, "file"));
                d.sprite_width = static_cast<float>(number(*size, "width"));
                d.sprite_height = static_cast<float>(number(*size, "height"));
            }
            for (const char* key : {"ammo", "ammo2"}) {
                const KvNode* s = sprites->find(key);
                const KvNode* size = s ? s->find("640") : nullptr;
                if (size) {
                    (std::string_view(key) == "ammo" ? d.sprite_ammo : d.sprite_ammo_unselected) = text(*size, "file");
                }
            }
            for (const char* key : {"crosshair", "crosshair2"}) {
                const KvNode* s = sprites->find(key);
                const KvNode* size = s && s->is_block ? s->find("640") : nullptr;
                if (size) {
                    (std::string_view(key) == "crosshair" ? d.sprite_crosshair : d.sprite_crosshair_lit) =
                        text(*size, "file");
                }
            }
            const auto name = [&](const char* key, std::string& out) {
                if (const KvNode* k = sprites->find(key); k && !k->is_block && !k->value.empty()) {
                    out = k->value;
                }
            };
            name("Interactive_Crosshair", d.crosshair_interactive);
            name("Crosshair_UP", d.crosshair_up);
            name("Crosshair_X", d.crosshair_x);
            name("Crosshair_Zero", d.crosshair_zero);
        }
        d.uses_accuracy_cursors = number(root, "uses_accuracycursors") != 0;
        d.reload_single = number(root, "reload_single") != 0;
        if (const KvNode* k = root.find("item_flags"); k && !k->is_block) {
            d.item_flags = std::atoi(k->value.c_str());
        }
        d.wield_effect = text(root, "wield_effect");
        d.equip_effect = text(root, "equip_effect");
        d.occult_power = text(root, "occult_power");
        d.upgrade_ability = text(root, "upgrade_ability");
        d.grade = text(root, "grade");
        d.knowledge_min = static_cast<int>(number(root, "knowledge_min"));
        if (d.type == "armor" || d.type.starts_with("armor ")) {
            // "hud/Inventory_Images/Armors/BrujahF/Brujah_F_A2": 2.
            const std::string& file = d.sprite;
            const std::size_t a = file.find_last_of("aA");
            if (a != std::string::npos && a + 1 < file.size() && a > 0 && file[a - 1] == '_' &&
                std::isdigit(static_cast<unsigned char>(file[a + 1]))) {
                d.armor_index = file[a + 1] - '0';
            } else {
                d.armor_index = 0;
            }
        }
    });
    return d;
}

std::vector<FeatDef> parse_feats(const KvDocument& doc) {
    std::vector<FeatDef> out;
    each_root(doc, "FeatData", [&](const KvNode& root) {
        each_block(root, "Feats", [&](const KvNode& feats) {
            each_block(feats, "Feat", [&](const KvNode& f) {
                FeatDef d;
                d.name = text(f, "Name");
                d.internal_name = text(f, "InternalName");
                d.help_text = text(f, "HelpText");
                d.bases = numbered(f, "Base");
                d.second = numbered(f, "Display2nd");
                d.pc_weighting = text(f, "PCWeighting");
                d.npc_weighting = text(f, "NPCWeighting");
                d.max_value = number(f, "MaxValue");
                d.disabled = flag(f, "Disabled");
                d.sheet_group = text(f, "SheetGroup");
                each_block(f, "Table", [&](const KvNode& t) {
                    d.tables.push_back({text(t, "Name"), text(t, "InternalName"), flag(t, "Clamping"), vdata_series(t)});
                });
                out.push_back(std::move(d));
            });
        });
    });
    return out;
}

std::vector<CharTemplate> parse_char_templates(const KvDocument& doc) {
    std::vector<CharTemplate> out;
    each_root(doc, "ClanDataTables", [&](const KvNode& root) {
        each_block(root, "ClanData", [&](const KvNode& c) {
            CharTemplate t;
            if (const KvNode* tx = c.find("Text")) {
                t.template_name = text(*tx, "TemplateName");
                t.parent = text(*tx, "ParentTemplateName");
                t.name = text(*tx, "Name");
                t.description = text(*tx, "Description");
                t.short_description = text(*tx, "ShortDescription");
                t.short_penalty = text(*tx, "ShortPenaltyDescription");
            }
            t.general = fields(c.find("General"));
            t.attributes = fields(c.find("Attributes"));
            t.abilities = fields(c.find("Abilities"));
            t.disciplines = fields(c.find("Disciplines"));
            t.disciplines_block = c.find("Disciplines") != nullptr;
            t.numina = fields(c.find("Numina"));
            t.resistances = fields(c.find("Resistances"));
            t.loiter_activities = fields(c.find("LoiterActivities"));
            if (const KvNode* r = c.find("Reactions")) {
                t.reactions_to = fields(r->find("To"));
            }
            out.push_back(std::move(t));
        });
    });
    return out;
}

CharTemplate resolve_char_template(const std::vector<CharTemplate>& templates, std::string_view name) {
    auto find = [&](std::string_view n) -> const CharTemplate* {
        for (const CharTemplate& t : templates) {
            if (iequals(t.template_name, n)) {
                return &t;
            }
        }
        return nullptr;
    };
    // Collect the chain from the template up to its root.
    std::vector<const CharTemplate*> chain;
    std::set<std::string> seen;
    for (const CharTemplate* t = find(name); t && seen.insert(t->template_name).second;
         t = t->parent.empty() ? nullptr : find(t->parent)) {
        chain.push_back(t);
    }
    if (chain.empty()) {
        return {};
    }
    CharTemplate out;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const CharTemplate& t = **it;
        if (!t.name.empty()) {
            out.name = t.name;
        }
        if (!t.description.empty()) {
            out.description = t.description;
        }
        if (!t.short_description.empty()) {
            out.short_description = t.short_description;
        }
        if (!t.short_penalty.empty()) {
            out.short_penalty = t.short_penalty;
        }
        merge(out.general, t.general);
        merge(out.attributes, t.attributes);
        merge(out.abilities, t.abilities);
        // The hunters' disciplines are in a Numina block, which the original
        // reads for a template without a Disciplines one (vampire.dll
        // 0x101d4671 to 0x101d469f).
        merge(out.disciplines, t.disciplines_block || !t.disciplines.empty() ? t.disciplines : t.numina);
        merge(out.numina, t.numina);
        merge(out.resistances, t.resistances);
        merge(out.reactions_to, t.reactions_to);
        merge(out.loiter_activities, t.loiter_activities);
    }
    out.template_name = chain.front()->template_name;
    out.parent = chain.front()->parent;
    return out;
}

std::vector<Quest> parse_quests(const KvDocument& doc) {
    std::vector<Quest> out;
    each_root(doc, "QuestTable", [&](const KvNode& root) {
        each_block(root, "Quest", [&](const KvNode& q) {
            Quest quest;
            quest.title = text(q, "Title");
            quest.display_name = text(q, "DisplayName");
            each_block(q, "CompletionState", [&](const KvNode& s) {
                quest.states.push_back({number(s, "ID"), text(s, "Description"), text(s, "Type"),
                                        text(s, "AwardXP"), number(s, "AwardMoney"), text(s, "Event")});
            });
            out.push_back(std::move(quest));
        });
    });
    return out;
}

std::vector<Vendor> parse_vendors(const KvDocument& doc) {
    std::vector<Vendor> out;
    each_root(doc, "VendorData", [&](const KvNode& root) {
        each_block(root, "Vendor", [&](const KvNode& v) {
            Vendor vendor;
            vendor.name = text(v, "Name");
            vendor.internal_name = text(v, "InternalName");
            vendor.image = text(v, "VendorImage");
            each_block(v, "VendorItem", [&](const KvNode& i) {
                vendor.items.push_back({text(i, "Name"), text(i, "InternalName"), flag(i, "AmmoOnly"),
                                        number(i, "MinStage"), number(i, "MinVendorState")});
            });
            out.push_back(std::move(vendor));
        });
    });
    return out;
}

std::vector<DisciplinePower> parse_discipline_powers(const KvDocument& doc) {
    std::vector<DisciplinePower> out;
    auto read = [&](const KvNode& p) {
        DisciplinePower d;
        d.name = text(p, "Name");
        d.internal_name = text(p, "InternalName");
        d.discipline = text(p, "Discipline");
        d.level = number(p, "Level");
        d.blood_cost = text(p, "BloodCost");
        d.recovery_time = text(p, "RecoveryTime");
        d.overt = flag(p, "Overt");
        d.block = p;
        out.push_back(std::move(d));
    };
    each_root(doc, "DisciplineTgtList", [&](const KvNode& root) { each_block(root, "DisciplineTgt", read); });
    return out;
}

std::vector<LevelingTemplate> parse_leveling_templates(const KvDocument& doc) {
    std::vector<LevelingTemplate> out;
    each_root(doc, "LevelingTemplateList", [&](const KvNode& root) {
        each_block(root, "LevelingTemplate", [&](const KvNode& t) {
            LevelingTemplate lt;
            lt.name = text(t, "Name");
            lt.internal_name = text(t, "InternalName");
            lt.clan_dependency = text(t, "ClanDependency");
            each_block(t, "Level", [&](const KvNode& l) { lt.levels.push_back(fields(&l)); });
            each_block(t, "LevelGroup", [&](const KvNode& g) {
                LevelingTemplate::Group group;
                group.dependency = text(g, "Dependency");
                each_block(g, "Level", [&](const KvNode& l) { group.levels.push_back(fields(&l)); });
                lt.level_groups.push_back(std::move(group));
            });
            for (const KvNode& c : t.children) {
                if (c.is_block && iequals(c.key, "Level")) {
                    lt.steps.push_back({{}, fields(&c)});
                } else if (c.is_block && iequals(c.key, "LevelGroup")) {
                    const std::string dependency = text(c, "Dependency");
                    each_block(c, "Level", [&](const KvNode& l) { lt.steps.push_back({dependency, fields(&l)}); });
                }
            }
            out.push_back(std::move(lt));
        });
    });
    return out;
}

std::vector<HistoryDef> parse_histories(const KvDocument& doc) {
    std::vector<HistoryDef> out;
    each_root(doc, "HistoryDataTables", [&](const KvNode& root) {
        each_block(root, "HistoryData", [&](const KvNode& h) {
            HistoryDef d;
            if (const KvNode* g = h.find("General")) {
                d.internal_name = text(*g, "InternalName");
                d.effect = text(*g, "Effect");
                d.critter_scope = text(*g, "CritterScope");
                d.genders_disallowed = text(*g, "Genders_Disallowed");
            }
            if (const KvNode* tx = h.find("Text")) {
                d.name = text(*tx, "Name");
                d.description = text(*tx, "Description");
                d.short_description = text(*tx, "ShortDescription");
                d.short_penalty_description = text(*tx, "ShortPenaltyDescription");
            }
            out.push_back(std::move(d));
        });
    });
    return out;
}

ItemTables parse_item_tables(const KvDocument& doc) {
    ItemTables out;
    each_root(doc, "ItemTypeData", [&](const KvNode& root) {
        each_block(root, "InventorySections", [&](const KvNode& list) {
            each_block(list, "InventorySection", [&](const KvNode& s) {
                const KvNode* displayed = s.find("IsDisplayed");
                out.inventory_sections.emplace_back(text(s, "InternalName"), !displayed || flag(s, "IsDisplayed"));
            });
        });
        each_block(root, "ItemTypes", [&](const KvNode& list) {
            each_block(list, "ItemType", [&](const KvNode& t) {
                out.item_types.push_back({text(t, "Name"), text(t, "InternalName"), text(t, "InventorySection"),
                                          flag(t, "IsWeapon"), flag(t, "IsWielded"), flag(t, "IsWorn")});
            });
        });
        each_block(root, "StartingEquipTables", [&](const KvNode& list) {
            each_block(list, "StartingEquip", [&](const KvNode& e) {
                StartingEquipment s{text(e, "Name"), text(e, "InternalName"), number(e, "Money"), {}};
                if (const KvNode* items = e.find("Items")) {
                    for (const KvNode& i : items->children) {
                        if (!i.is_block && iequals(i.key, "Item")) {
                            s.items.push_back(i.value);
                        }
                    }
                }
                out.starting_equipment.push_back(std::move(s));
            });
        });
        each_block(root, "ExcludedEquipTables", [&](const KvNode& list) {
            each_block(list, "ExcludedEquip", [&](const KvNode& e) {
                ExcludedEquipment x{text(e, "Name"), text(e, "InternalName"), 0, 0};
                for (const KvNode& k : e.children) {
                    if (k.is_block) {
                        continue;
                    }
                    if (iequals(k.key, "ExcludedFlag")) {
                        x.excluded = add_equip_flags(x.excluded, k.value);
                    } else if (iequals(k.key, "RequiredFlag")) {
                        x.required = add_equip_flags(x.required, k.value);
                    }
                }
                out.excluded_equipment.push_back(std::move(x));
            });
        });
        each_block(root, "BotchTypes", [&](const KvNode& list) {
            each_block(list, "BotchType", [&](const KvNode& b) { out.botch_types.push_back(fields(&b)); });
        });
        each_block(root, "ActivationTypes", [&](const KvNode& list) {
            each_block(list, "ActivationType", [&](const KvNode& a) { out.activation_types.push_back(fields(&a)); });
        });
    });
    return out;
}

std::string_view vdata_lookup(const KvDocument& doc, std::string_view path) {
    const KvNode* node = nullptr;
    const std::vector<KvNode>* level = &doc.roots;
    while (!path.empty()) {
        const std::size_t slash = path.find('/');
        const std::string_view part = path.substr(0, slash);
        node = nullptr;
        for (const KvNode& n : *level) {
            if (iequals(n.key, part)) {
                node = &n;
                break;
            }
        }
        if (!node) {
            return {};
        }
        level = &node->children;
        path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
    }
    return node && !node->is_block ? std::string_view(node->value) : std::string_view();
}

float vdata_number(const KvDocument& doc, std::string_view path, float fallback) {
    const std::string s(vdata_lookup(doc, path));
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    return s.empty() || end == s.c_str() ? fallback : v;
}

std::vector<float> vdata_series(const KvNode& block, std::string_view prefix) {
    std::vector<float> out;
    for (int i = 0;; ++i) {
        const std::string v = text(block, std::string(prefix) + std::to_string(i));
        if (v.empty()) {
            return out;
        }
        out.push_back(std::strtof(v.c_str(), nullptr));
    }
}

std::vector<RuleTable> parse_rule_tables(const KvDocument& doc) {
    std::vector<RuleTable> out;
    each_root(doc, "RuleData", [&](const KvNode& root) {
        each_block(root, "Tables", [&](const KvNode& tables) {
            each_block(tables, "Table", [&](const KvNode& t) {
                out.push_back({text(t, "Name"), text(t, "InternalName"), flag(t, "Clamping"), vdata_series(t)});
            });
        });
    });
    return out;
}

std::vector<TraitEffectGroup> parse_trait_effects(const KvDocument& doc) {
    std::vector<TraitEffectGroup> out;
    each_root(doc, "TraitEffectsData", [&](const KvNode& root) {
        each_block(root, "TraitEffectCategory", [&](const KvNode& cat) {
            each_block(cat, "TraitEffectGroup", [&](const KvNode& g) {
                TraitEffectGroup group{text(cat, "InternalName"), text(g, "InternalName"), {}};
                each_block(g, "TraitEffect", [&](const KvNode& e) {
                    TraitEffect effect{text(e, "Trait"), text(e, "Modifier"), text(e, "DisplayOverride"), {}, {}};
                    if (const KvNode* costs = e.find("Costs")) {
                        effect.new_cost = text(*costs, "New");
                        effect.raise_cost = text(*costs, "Raise");
                    }
                    group.effects.push_back(std::move(effect));
                });
                out.push_back(std::move(group));
            });
        });
    });
    return out;
}

std::vector<ReactionGroup> parse_reactions(const KvDocument& doc) {
    std::vector<ReactionGroup> out;
    each_root(doc, "ReactionsData", [&](const KvNode& root) {
        each_block(root, "ReactionCategory", [&](const KvNode& cat) {
            each_block(cat, "ReactionGroup", [&](const KvNode& g) {
                ReactionGroup group{text(cat, "InternalName"), text(g, "InternalName"), {}};
                each_block(g, "Reaction", [&](const KvNode& r) {
                    group.reactions.push_back({text(r, "Targets"), text(r, "WhoModifies"), text(r, "Modifier")});
                });
                out.push_back(std::move(group));
            });
        });
    });
    return out;
}

StealthTables parse_stealth_tables(const KvDocument& doc) {
    StealthTables out;
    each_root(doc, "StealthData", [&](const KvNode& root) {
        auto grid = [&](std::string_view key, std::vector<std::vector<float>>& rows) {
            if (const KvNode* table = root.find(key)) {
                for (int light = 0;; ++light) {
                    const KvNode* row = table->find("Light" + std::to_string(light));
                    if (!row) {
                        break;
                    }
                    rows.push_back(vdata_series(*row, "Stealth"));
                }
            }
        };
        grid("StealthVisionScalarTable", out.vision_scalar);
        grid("StealthVisionConeScalarTable", out.vision_cone_scalar);
        if (const KvNode* t = root.find("StealthHearingDistTable")) {
            out.hearing_distance = vdata_series(*t, "Stealth");
        }
        if (const KvNode* t = root.find("StealthLightRangeTable")) {
            out.light_range = vdata_series(*t, "Light");
        }
    });
    return out;
}

StealthKillRules parse_stealth_kill_rules(const KvDocument& doc) {
    StealthKillRules out;
    each_root(doc, "StealthKillRules", [&](const KvNode& root) {
        if (const KvNode* arc = root.find("DeafZoneArc")) {
            std::vector<float> degrees;
            for (int feat = 1;; ++feat) {
                const std::string v = text(*arc, std::to_string(feat));
                if (v.empty()) {
                    break;
                }
                degrees.push_back(std::strtof(v.c_str(), nullptr));
            }
            if (!degrees.empty()) {
                out.deaf_arc = std::move(degrees);
            }
        }
        if (const KvNode* info = root.find("StatInfo")) {
            const auto fnum = [&](std::string_view key, float fallback) {
                const std::string v = text(*info, key);
                return v.empty() ? fallback : std::strtof(v.c_str(), nullptr);
            };
            out.feat_min = fnum("StealthFeatMin", out.feat_min);
            out.feat_max = fnum("StealthFeatMax", out.feat_max);
            out.hearing_min = fnum("HearingScalarMin", out.hearing_min);
            out.hearing_max = fnum("HearingScalarMax", out.hearing_max);
            out.dist_max = fnum("StealthKillDistMax", out.dist_max);
        }
    });
    return out;
}

SoundVolumeTable parse_sound_volume_table(const KvDocument& doc) {
    SoundVolumeTable out;
    each_root(doc, "SoundVolumeTable", [&](const KvNode& root) {
        if (const KvNode* t = root.find("VolumeLevels")) {
            out.volumes = vdata_series(*t);
        }
        if (const KvNode* t = root.find("OccludedVolumeLevels")) {
            for (const float v : vdata_series(*t)) {
                out.occludable.push_back(v != 0);
            }
        }
        if (const KvNode* t = root.find("SoundTypes")) {
            for (const KvNode& kv : t->children) {
                if (!kv.is_block) {
                    out.types[kv.key] = std::atoi(kv.value.c_str());
                }
            }
        }
        if (const KvNode* t = root.find("MiscData")) {
            if (const std::string v = text(*t, "PLAYER_RUN_SPEED"); !v.empty()) {
                out.player_run_speed = std::strtof(v.c_str(), nullptr);
            }
        }
    });
    return out;
}

DiceRollTables parse_dice_rolls(const KvDocument& doc) {
    DiceRollTables out;
    each_root(doc, "DiceRollData", [&](const KvNode& root) {
        if (const KvNode* rules = root.find("Rules")) {
            if (const KvNode* h = rules->find("HealthModifiers")) {
                out.health_modifiers = vdata_series(*h);
            }
            if (const KvNode* w = rules->find("TableWeightings")) {
                for (const KvNode& t : w->children) {
                    if (t.is_block) {
                        out.weightings.emplace_back(t.key, vdata_series(t));
                    }
                }
            }
        }
        if (const KvNode* tx = root.find("Text")) {
            auto names = [&](std::string_view key, std::vector<std::string>& v) {
                if (const KvNode* b = tx->find(key)) {
                    v = numbered(*b, "Name");
                }
            };
            names("Difficulty", out.difficulty_names);
            names("Success", out.success_names);
            names("RollResult", out.roll_result_names);
        }
    });
    return out;
}

std::vector<Disposition> parse_dispositions(const KvDocument& doc) {
    std::vector<Disposition> out;
    each_root(doc, "DispositionTable", [&](const KvNode& root) {
        for (const KvNode& d : root.children) {
            if (!d.is_block) {
                continue;
            }
            out.push_back({d.key, fields(&d), fields(d.find("DefaultExpression")), fields(d.find("EyeTarget")),
                           fields(d.find("LoudExpressions"))});
        }
    });
    return out;
}

std::vector<InfobarType> parse_infobar_types(const KvDocument& doc) {
    std::vector<InfobarType> out;
    each_root(doc, "InfoBarMessages", [&](const KvNode& root) {
        for (const KvNode& m : root.children) {
            if (!m.is_block) {
                continue;
            }
            const VdataFields f = fields(&m);
            const auto flag = [&](std::string_view key) { return vdata_field(f, key) == "1"; };
            const auto number = [&](std::string_view key, int fallback) {
                const std::string_view v = vdata_field(f, key);
                return v.empty() ? fallback : std::atoi(std::string(v).c_str());
            };
            InfobarType t;
            t.internal_name = vdata_field(f, "InternalName");
            t.needs_gender = flag("NeedsGender");
            t.hud_msg = flag("HudMsg");
            t.filter_multiple = flag("FilterMultiple");
            t.reset_timer = flag("ResetTimer");
            t.disabled = flag("Disabled");
            t.print_type = vdata_field(f, "PrintType");
            t.r = number("R", t.r);
            t.g = number("G", t.g);
            t.b = number("B", t.b);
            out.push_back(std::move(t));
        }
    });
    return out;
}

const DisciplineBlock* DisciplineBlock::block(std::string_view name) const {
    for (const auto& [key, child] : blocks) {
        if (iequals(key, name)) {
            return &child;
        }
    }
    return nullptr;
}

const DisciplineBlock* DisciplineTarget::hit(std::string_view wanted) const {
    for (const auto& [key, table] : hits) {
        if (iequals(key, wanted)) {
            return &table;
        }
    }
    return nullptr;
}

namespace {

bool has_field(const VdataFields& fields, std::string_view key) {
    for (const auto& [k, v] : fields) {
        if (iequals(k, key)) {
            return true;
        }
    }
    return false;
}

float number_or(std::string_view text, float fallback) {
    return text.empty() ? fallback : static_cast<float>(std::atof(std::string(text).c_str()));
}

DisciplineTargetParticle discipline_particle(const KvNode& node, bool first_person) {
    const VdataFields f = fields(&node);
    DisciplineTargetParticle p;
    p.name = vdata_field(f, "ParticleName");
    p.entity = vdata_field(f, "Entity");
    p.attach_type = vdata_field(f, "AttachType");
    p.attach_name = vdata_field(f, "AttachName");
    p.first_person = first_person;
    p.detach = vdata_field(f, "Detach") == "1";
    p.rate = number_or(vdata_field(f, "RateMin"), 1.0f);
    p.opacity = number_or(vdata_field(f, "OpacityMin"), 1.0f);
    p.size = number_or(vdata_field(f, "SizeMin"), 1.0f);
    return p;
}

DisciplineBlock discipline_block(const KvNode& node) {
    DisciplineBlock b;
    for (const KvNode& child : node.children) {
        if (!child.is_block) {
            b.fields.emplace_back(child.key, child.value);
        } else if (iequals(child.key, "Particle_ThirdPerson")) {
            b.particles.push_back(discipline_particle(child, false));
        } else if (iequals(child.key, "Particle_FirstPerson")) {
            b.particles.push_back(discipline_particle(child, true));
        } else if (iequals(child.key, "SoundFX")) {
            for (const KvNode& s : child.children) {
                if (!s.is_block && iequals(s.key, "Sound") && !s.value.empty()) {
                    b.sounds.push_back(s.value);
                }
            }
        } else if (child.key.starts_with("FREEME_") || child.key.starts_with("Old_")) {
            continue; // Commented out in the files' way.
        } else {
            b.blocks.emplace_back(child.key, discipline_block(child));
        }
    }
    return b;
}

// What `parent` gives `child`: the fields it does not set, its particles
// and sounds when it has none, its blocks it lacks.
void inherit_block(DisciplineBlock& child, const DisciplineBlock& parent) {
    for (const auto& f : parent.fields) {
        if (!iequals(f.first, "InheritFrom") && !has_field(child.fields, f.first)) {
            child.fields.push_back(f);
        }
    }
    if (child.particles.empty()) {
        child.particles = parent.particles;
    }
    if (child.sounds.empty()) {
        child.sounds = parent.sounds;
    }
    for (const auto& b : parent.blocks) {
        if (!child.block(b.first)) {
            child.blocks.push_back(b);
        }
    }
}

void resolve_hit(DisciplineTarget& t, std::size_t index, int depth) {
    DisciplineBlock& hit = t.hits[index].second;
    const std::string parent(hit.field("InheritFrom"));
    if (parent.empty() || depth > 8) {
        return;
    }
    for (std::size_t i = 0; i < t.hits.size(); ++i) {
        if (i != index && iequals(t.hits[i].first, parent)) {
            resolve_hit(t, i, depth + 1);
            inherit_block(t.hits[index].second, t.hits[i].second);
            return;
        }
    }
}

} // namespace

namespace {

// An Affects_Table block, its nested ones too.
DisciplineTarget::Table affects_table(const KvNode& a) {
    DisciplineTarget::Table table;
    for (const KvNode& m : a.children) {
        if (!m.is_block) {
            continue;
        }
        if (iequals(m.key, "Affects_Filters")) {
            table.filters = fields(&m);
        } else if (iequals(m.key, "Mapping")) {
            const VdataFields f = fields(&m);
            const std::string_view chance = vdata_field(f, "Chance");
            table.chances.emplace_back(chance.empty() ? 100 : std::atoi(std::string(chance).c_str()),
                                       std::string(vdata_field(f, "HitTable")));
            table.counts.push_back(std::atoi(std::string(vdata_field(f, "Count")).c_str()));
        } else if (iequals(m.key, "Default_Mapping")) {
            table.default_hit = vdata_field(fields(&m), "HitTable");
        } else if (iequals(m.key, "Affects_Table")) {
            table.nested.push_back(affects_table(m));
        }
    }
    return table;
}

} // namespace

std::vector<DisciplineTarget> parse_discipline_targets(const KvDocument& doc) {
    std::vector<DisciplineTarget> out;
    each_root(doc, "DisciplineTgtList", [&](const KvNode& root) {
        for (const KvNode& p : root.children) {
            if (!p.is_block || !iequals(p.key, "DisciplineTgt")) {
                continue;
            }
            DisciplineTarget t;
            for (const KvNode& child : p.children) {
                if (!child.is_block) {
                    t.fields.emplace_back(child.key, child.value);
                } else if (iequals(child.key, "AoE")) {
                    for (const KvNode& a : child.children) {
                        if (!a.is_block) {
                            t.aoe.emplace_back(a.key, a.value);
                        } else if (iequals(a.key, "Affects_Filters")) {
                            t.filters = fields(&a);
                        } else if (iequals(a.key, "Affects_Table")) {
                            t.tables.push_back(affects_table(a));
                        }
                    }
                } else if (iequals(child.key, "Effect_Src_Instant")) {
                    t.source_instant = discipline_block(child);
                } else if (iequals(child.key, "Effect_Src_Hit")) {
                    t.source_hit = discipline_block(child);
                } else if (iequals(child.key, "Projectile")) {
                    t.projectile = discipline_block(child);
                } else if (child.key.starts_with("Hit_")) {
                    t.hits.emplace_back(child.key, discipline_block(child));
                } else if (child.key.starts_with("FREEME_") || child.key.starts_with("Old_")) {
                    continue;
                } else {
                    t.blocks.emplace_back(child.key, discipline_block(child));
                }
            }
            for (std::size_t i = 0; i < t.hits.size(); ++i) {
                resolve_hit(t, i, 0);
            }
            const auto flag = [&](std::string_view key) { return vdata_field(t.fields, key) == "1"; };
            t.name = vdata_field(t.fields, "Name");
            t.internal_name = vdata_field(t.fields, "InternalName");
            t.discipline = vdata_field(t.fields, "Discipline");
            t.level = static_cast<int>(number_or(vdata_field(t.fields, "Level"), 0.0f));
            t.highlight_particle = vdata_field(t.fields, "TgtHightlightParticle");
            t.blood_cost = static_cast<int>(number_or(vdata_field(t.fields, "BloodCost"), 0.0f));
            t.overt = flag("Overt");
            t.supernatural_level = static_cast<int>(number_or(vdata_field(t.fields, "SupernaturalLvl"), 0.0f));
            t.recovery_time = number_or(vdata_field(t.fields, "RecoveryTime"), 0.0f);
            t.remove_on_damage = flag("ShouldRemove_OnTakeDamage");
            t.remove_on_bump = flag("ShouldRemove_OnWasBumped");
            t.trigger_ai_sound = flag("TriggerAISound");
            t.range = number_or(vdata_field(t.aoe, "Range"), 0.0f);
            t.source = vdata_field(t.aoe, "Source");
            t.affects = vdata_field(t.aoe, "Affects");
            out.push_back(std::move(t));
        }
    });
    return out;
}

} // namespace openbl::formats
