#include "openbl/formats/surface_properties.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace openbl::formats {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

using Values = std::map<std::string, std::vector<std::string>, std::less<>>;

// A block's own keys, repeated ones gathered in order.
Values own_values(const KvNode& block) {
    Values out;
    for (const KvNode& kv : block.children) {
        if (!kv.is_block) {
            out[lower(kv.key)].push_back(kv.value);
        }
    }
    return out;
}

} // namespace

const std::vector<std::string>& SurfaceProperty::all(std::string_view key) const {
    static const std::vector<std::string> none;
    const auto it = values.find(key);
    return it == values.end() ? none : it->second;
}

SurfaceProperties::SurfaceProperties(const KvDocument& doc) {
    std::map<std::string, const KvNode*, std::less<>> blocks;
    for (const KvNode& root : doc.roots) {
        if (root.is_block) {
            blocks.emplace(lower(root.key), &root); // The first of a name counts.
        }
    }
    // A surface's values: its base's (resolved first), then its own over them.
    std::set<std::string, std::less<>> resolving;
    auto resolve = [&](auto& self, const std::string& name) -> const SurfaceProperty* {
        if (const auto it = surfaces_.find(name); it != surfaces_.end()) {
            return &it->second;
        }
        const auto block = blocks.find(name);
        if (block == blocks.end() || !resolving.insert(name).second) {
            return nullptr;
        }
        SurfaceProperty s;
        s.name = block->second->key;
        Values own = own_values(*block->second);
        if (const auto base = own.find("base"); base != own.end()) {
            if (const SurfaceProperty* b = self(self, lower(base->second.front()))) {
                s.values = b->values;
            }
            own.erase(base);
        }
        for (auto& [key, list] : own) {
            s.values[key] = std::move(list);
        }
        return &surfaces_.emplace(name, std::move(s)).first->second;
    };
    for (const auto& [name, block] : blocks) {
        resolve(resolve, name);
    }
    // Then "default" under every one.
    if (const auto it = surfaces_.find("default"); it != surfaces_.end()) {
        default_ = it->second;
    }
    for (auto& [name, s] : surfaces_) {
        for (const auto& [key, list] : default_.values) {
            s.values.try_emplace(key, list);
        }
    }
    auto letter = [](SurfaceProperty& s) {
        const auto& g = s.all("gamematerial");
        if (!g.empty() && !g.front().empty()) {
            s.game_material = static_cast<char>(std::toupper(static_cast<unsigned char>(g.front()[0])));
        }
    };
    letter(default_);
    for (auto& [name, s] : surfaces_) {
        letter(s);
    }
}

const SurfaceProperty& SurfaceProperties::find(std::string_view name) const {
    const auto it = surfaces_.find(lower(name));
    return it == surfaces_.end() ? default_ : it->second;
}

} // namespace openbl::formats
