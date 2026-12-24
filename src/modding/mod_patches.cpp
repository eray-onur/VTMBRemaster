#include "openbl/modding/mod_patches.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/vfs/game_filesystem.hpp"

namespace openbl::modding {

bool patchable(const std::string& path) {
    return (path.starts_with("vdata/") && path.ends_with(".txt") && path != "vdata/system/experience_table.txt") ||
           (path.starts_with("dlg/") && path.ends_with(".dlg"));
}

std::vector<FilePatch> patches_for_whole_files(const vfs::GameFileSystem& without, const vfs::GameFileSystem& with) {
    std::vector<FilePatch> out;
    for (const std::string& path : with.list_files()) {
        if (!patchable(path)) {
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
