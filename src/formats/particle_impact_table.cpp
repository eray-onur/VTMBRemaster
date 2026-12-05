#include "openbl/formats/particle_impact_table.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace openbl::formats {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// engine.dll's material names and letters (0x201a8b88).
constexpr std::array<std::pair<std::string_view, char>, 23> kMaterials{{
    {"concrete", 'C'},       {"metal", 'M'},          {"dirt", 'D'},
    {"vent", 'V'},           {"grate", 'G'},          {"tile", 'T'},
    {"slosh", 'S'},          {"wood", 'W'},           {"computer", 'P'},
    {"glass", 'Y'},          {"flesh", 'F'},          {"flesh_soak", 'K'},
    {"clip", 'I'},           {"antlion", 'L'},        {"hidden", 'X'},
    {"stone", 'O'},          {"gargoyle", 'A'},       {"gargoyle_soak", 'B'},
    {"fortitude_soak", 'R'}, {"bloodshield_soak", 'Z'}, {"special_dmg_soak", 'Q'},
    {"ming_xiao", 'N'},      {"ming_xiao_tentacle", 'U'},
}};

} // namespace

char ParticleImpactTable::material_code(std::string_view name) {
    for (const auto& [n, c] : kMaterials) {
        if (iequals(n, name)) {
            return c;
        }
    }
    return 0;
}

ParticleImpactTable::ParticleImpactTable(const KvDocument& doc) {
    for (const KvNode& root : doc.roots) {
        if (!root.is_block || !iequals(root.key, "ParticleImpactTable")) {
            continue;
        }
        const KvNode* table = root.find("Table");
        if (!table) {
            continue;
        }
        for (const KvNode& m : table->children) {
            if (!m.is_block || !iequals(m.key, "Material")) {
                continue;
            }
            const KvNode* name = m.find("Name");
            const char code = name ? material_code(name->value) : 0;
            if (code == 0) {
                continue;
            }
            Row row;
            if (const KvNode* d = m.find("Default_Effect")) {
                row.fallback = d->value;
            }
            if (const KvNode* w = m.find("Weapon"); w && w->is_block) {
                for (const KvNode& kv : w->children) {
                    if (!kv.is_block) {
                        row.weapons.emplace(lower(kv.key), kv.value); // The first of a name counts.
                    }
                }
            }
            rows_[code] = std::move(row);
        }
    }
}

std::string_view ParticleImpactTable::effect(char material, std::string_view weapon) const {
    const auto row = rows_.find(material);
    if (row == rows_.end()) {
        return {};
    }
    std::string key = lower(weapon);
    if (key.starts_with("item_w_")) {
        key.erase(0, 7);
    }
    if (const auto it = row->second.weapons.find(key); it != row->second.weapons.end()) {
        return it->second;
    }
    return row->second.fallback;
}

} // namespace openbl::formats
