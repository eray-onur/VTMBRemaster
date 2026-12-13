#include "openbl/render/map_materials.hpp"

#include "model_materials.hpp"
#include "openbl/core/jobs.hpp"
#include "openbl/formats/path.hpp"

#include <functional>
#include <mutex>
#include <unordered_set>

namespace openbl::render {

std::vector<std::string> map_material_names(const AssetSource& assets, const formats::BspFile& bsp) {
    std::vector<std::string> names;
    for (const formats::BspTexData& t : bsp.texdatas) {
        names.push_back(t.material);
    }

    std::vector<std::string> models;
    std::unordered_set<std::string> seen;
    const auto add_model = [&](const std::string& path) {
        std::string p = formats::normalize_game_path(path);
        if (p.ends_with(".mdl") && seen.insert(p).second) {
            models.push_back(std::move(p));
        }
    };
    for (const std::string& path : bsp.static_prop_models) {
        add_model(path);
    }
    const auto value = [](const formats::BspEntity& e, const char* key) -> std::string {
        const auto it = e.find(key);
        return it == e.end() ? std::string() : it->second;
    };
    for (const formats::BspEntity& e : bsp.entities) {
        const std::string model = value(e, "model");
        const std::string normalized = formats::normalize_game_path(model);
        if (normalized.ends_with(".mdl")) {
            add_model(model);
        } else if (normalized.ends_with(".vmt") || normalized.ends_with(".spr")) {
            // A sprite, named as SpriteRenderer names it.
            std::string name = normalized.starts_with("materials/") ? normalized.substr(10) : normalized;
            names.push_back(name.substr(0, name.rfind('.')));
        }
        if (const std::string rope = value(e, "RopeMaterial"); !rope.empty()) {
            names.push_back(rope);
        }
        if (value(e, "classname") == "infodecal") {
            names.push_back(value(e, "texture"));
        }
    }

    // The models they take their animations from ($includemodel), a few
    // levels deep, for CharacterRenderer's sequences: each parsed by the
    // first thread to come to it.
    std::mutex claimed_mutex;
    std::unordered_set<std::string> claimed(models.begin(), models.end());
    const std::function<void(const formats::MdlFile&, int)> parse_includes = [&](const formats::MdlFile& mdl, int depth) {
        if (depth >= 3) {
            return;
        }
        for (const std::string& include : mdl.include_models) {
            std::string path = formats::normalize_game_path(include);
            {
                std::lock_guard lock(claimed_mutex);
                if (!claimed.insert(path).second) {
                    continue;
                }
            }
            if (const auto file = assets.model(path)) {
                parse_includes(*file, depth + 1);
            }
        }
    };
    // Each model's materials, every skin family's, as PropRenderer and
    // CharacterRenderer name them.
    std::vector<std::vector<std::string>> per_model(models.size());
    core::JobPool::shared().parallel_for(models.size(), [&](std::size_t i) {
        const auto mdl = assets.model(models[i]);
        if (!mdl) {
            return;
        }
        parse_includes(*mdl, 0);
        for (std::size_t f = 0; f < mdl->skin_families.size(); ++f) {
            for (std::size_t m = 0; m < mdl->skin_families[f].size(); ++m) {
                const std::int32_t t = mdl->texture_for(static_cast<std::int32_t>(m), f);
                if (t >= 0) {
                    per_model[i].push_back(detail::model_material_name(assets, *mdl, t));
                }
            }
        }
    });
    for (auto& list : per_model) {
        names.insert(names.end(), std::make_move_iterator(list.begin()), std::make_move_iterator(list.end()));
    }
    return names;
}

} // namespace openbl::render
