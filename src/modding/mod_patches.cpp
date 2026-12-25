#include "openbl/modding/mod_patches.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <cstdint>
#include <cstring>
#include <span>

namespace openbl::modding {

bool patchable(const std::string& path) {
    return (path.starts_with("vdata/") && path.ends_with(".txt") && path != "vdata/system/experience_table.txt") ||
           (path.starts_with("dlg/") && path.ends_with(".dlg"));
}

namespace {

// Whether two maps are the same but for their entities: every other lump.
bool same_walls(const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
    constexpr std::size_t kLumps = 64, kHeader = 8;
    const auto lump = [](const std::vector<std::byte>& map, std::size_t i) {
        std::uint32_t at = 0, size = 0;
        std::memcpy(&at, map.data() + kHeader + 16 * i, 4);
        std::memcpy(&size, map.data() + kHeader + 16 * i + 4, 4);
        return at <= map.size() && size <= map.size() - at ? std::span(map).subspan(at, size) : std::span<const std::byte>();
    };
    if (a.size() < kHeader + 16 * kLumps || b.size() < kHeader + 16 * kLumps) {
        return false;
    }
    for (std::size_t i = 1; i < kLumps; ++i) {
        const auto x = lump(a, i), y = lump(b, i);
        if (x.size() != y.size() || std::memcmp(x.data(), y.data(), x.size()) != 0) {
            return false;
        }
    }
    return true;
}

FilePatch map_patch(const std::string& path, const std::vector<std::byte>& before, const std::vector<std::byte>& after) {
    FilePatch p{path, {}, {}, after.size()};
    try {
        if (!same_walls(before, after)) {
            p.problem = "more than its entities differ";
            return p;
        }
        formats::EntityDiff d = formats::diff_entities(formats::bsp_entity_text(before), formats::bsp_entity_text(after));
        p.patch = std::move(d.patch);
        p.problem = std::move(d.problem);
    } catch (const formats::FormatError& e) {
        p.problem = e.what();
    }
    return p;
}

} // namespace

std::string patch_path(const std::string& path) {
    return "patches/" + (path.ends_with(".bsp") ? path.substr(0, path.size() - 4) + ".ent" : path);
}

std::string props_patch_path(const std::string& map) {
    return "patches/" + (map.ends_with(".bsp") ? map.substr(0, map.size() - 4) : map) + ".props";
}

std::vector<FilePatch> patches_for_whole_files(const vfs::GameFileSystem& without, const vfs::GameFileSystem& with) {
    std::vector<FilePatch> out;
    for (const std::string& path : with.list_files()) {
        const bool map = path.starts_with("maps/") && path.ends_with(".bsp");
        if (!patchable(path) && !map) {
            continue;
        }
        const auto to = with.source_of(path), from = without.source_of(path);
        if (!to || !from || (to->kind == from->kind && to->file == from->file)) {
            continue;
        }
        const auto after = with.read(path), before = without.read(path);
        if (!after || !before) {
            continue;
        }
        if (map) {
            out.push_back(map_patch(path, *before, *after));
            continue;
        }
        const std::string_view a(reinterpret_cast<const char*>(before->data()), before->size());
        const std::string_view b(reinterpret_cast<const char*>(after->data()), after->size());
        FilePatch p{path, {}, {}, b.size()};
        if (path.starts_with("dlg/")) {
            formats::DlgDiff d = formats::diff_dlg(a, b);
            p.patch = std::move(d.patch);
            p.problem = std::move(d.problem);
        } else {
            formats::KvDiff d = formats::diff_keyvalues(a, b);
            p.patch = std::move(d.patch);
            p.problem = std::move(d.problem);
        }
        out.push_back(std::move(p));
    }
    return out;
}

} // namespace openbl::modding
