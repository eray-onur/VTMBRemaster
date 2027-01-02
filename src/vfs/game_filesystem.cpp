#include "openbl/vfs/game_filesystem.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/static_props.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <future>
#include <mutex>
#include <set>

namespace openbl::vfs {

namespace {

// Parses "packNNN.vpk" (case-insensitive) and returns NNN: at least three
// digits, zero-filled, as the original spells the names it looks for
// ("pack%.3d.vpk"), so pack5.vpk and pack0005.vpk are none.
std::optional<int> pack_number(const std::filesystem::path& file) {
    const std::string name = formats::normalize_game_path(file.filename().string());
    if (!name.starts_with("pack") || !name.ends_with(".vpk") || name.size() <= 8) {
        return std::nullopt;
    }
    int number = 0;
    const char* first = name.data() + 4;
    const char* last = name.data() + name.size() - 4;
    auto [ptr, ec] = std::from_chars(first, last, number);
    if (ec != std::errc() || ptr != last || number < 0 || last - first < 3 || (last - first > 3 && *first == '0')) {
        return std::nullopt;
    }
    return number;
}

// The packs of a folder the original mounts, lowest priority first
// (FileSystem_Stdio.dll 0x10001ec0, 0x10001ee0): it counts up from 0 until a
// number is missing and puts those on its search list from the highest down,
// then does the same from 100. The list is searched from its start, so
// 000-099 come before 100 and up, and a pack past a gap is never opened.
std::vector<int> mounted_packs(const std::set<int>& present) {
    std::vector<int> order; // Highest priority first.
    std::set<int> taken;
    for (const int start : {0, 100}) {
        int end = start;
        while (present.contains(end)) {
            ++end;
        }
        for (int n = end - 1; n >= start; --n) {
            if (taken.insert(n).second) {
                order.push_back(n);
            }
        }
    }
    std::reverse(order.begin(), order.end());
    return order;
}

bool same_folder(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) && !ec;
}

// The files of `dir` with one of `extensions` (lower case), sorted; none if
// there is no such folder.
void add_files(std::vector<std::filesystem::path>& out, const std::filesystem::path& dir,
               std::initializer_list<std::string_view> extensions) {
    std::error_code ec;
    std::vector<std::filesystem::path> found;
    for (const auto& item : std::filesystem::directory_iterator(dir, ec)) {
        const std::string ext = formats::normalize_game_path(item.path().extension().string());
        if (std::find(extensions.begin(), extensions.end(), ext) != extensions.end()) {
            found.push_back(item.path());
        }
    }
    std::sort(found.begin(), found.end());
    out.insert(out.end(), found.begin(), found.end());
}

void add_parent_directories(std::unordered_set<std::string>& dirs, const std::string& file) {
    for (size_t slash = file.rfind('/'); slash != std::string::npos && slash > 0;
         slash = file.rfind('/', slash - 1)) {
        if (!dirs.insert(file.substr(0, slash)).second) {
            break; // Parents of an already-known directory are known too.
        }
    }
}

} // namespace

std::optional<std::filesystem::path> GameFileSystem::find_content_dir(const std::filesystem::path& game_dir) {
    std::error_code ec;
    for (const auto& candidate : {game_dir / "Vampire", game_dir}) {
        if (std::filesystem::exists(candidate / "pack000.vpk", ec)) {
            return candidate;
        }
    }
    return std::nullopt;
}

// What a folder holds, as mount() takes it.
struct GameFileSystem::Folder {
    std::vector<std::unique_ptr<formats::VpkArchive>> archives; // Lowest priority first.
    std::vector<std::filesystem::path> skipped;                 // Packs past a missing number.
    std::vector<std::pair<std::string, std::filesystem::path>> loose; // Each by its game path.

    static Folder read(const std::filesystem::path& root) {
        Folder folder;
        std::vector<std::pair<int, std::filesystem::path>> packs;
        // The iterator's paths are `root` as given and what follows it.
        // (filesystem::relative asks the system for each one's real path:
        // that was most of a big mod's start.)
        const std::size_t prefix = root.native().size();
        for (auto it = std::filesystem::recursive_directory_iterator(root); it != std::filesystem::recursive_directory_iterator();
             ++it) {
            if (!it->is_regular_file()) {
                continue;
            }
            const std::filesystem::path& file = it->path();
            if (it.depth() == 0) {
                if (auto n = pack_number(file)) {
                    packs.emplace_back(*n, file);
                    continue;
                }
            }
            folder.loose.emplace_back(
                formats::normalize_game_path(std::filesystem::path(file.native().substr(prefix)).generic_string()), file);
        }
        std::set<int> present;
        for (const auto& [number, file] : packs) {
            present.insert(number);
        }
        const std::vector<int> order = mounted_packs(present);
        for (const auto& [number, file] : packs) {
            if (std::find(order.begin(), order.end(), number) == order.end()) {
                folder.skipped.push_back(file);
            }
        }
        for (const int number : order) {
            folder.archives.push_back(formats::VpkArchive::open(
                std::find_if(packs.begin(), packs.end(), [&](const auto& p) { return p.first == number; })->second));
        }
        return folder;
    }
};

GameFileSystem::GameFileSystem(const std::filesystem::path& game_dir, const std::vector<std::string>& mods) {
    auto content = find_content_dir(game_dir);
    if (!content) {
        throw formats::FormatError(game_dir.string() + ": no pack000.vpk found here or in Vampire/");
    }
    content_dir_ = *content;
    const std::filesystem::path install_root = content_dir_.parent_path();
    for (const auto& mod : mods) {
        std::filesystem::path dir = std::filesystem::path(mod).is_absolute() ? std::filesystem::path(mod)
                                                                              : install_root / mod;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            std::string found;
            for (const ModInfo& m : find_mods(game_dir)) {
                found += (found.empty() ? " (found: " : ", ") + m.id;
            }
            throw formats::FormatError("mod folder not found: " + dir.string() + (found.empty() ? "" : found + ")"));
        }
        // The game's own folder is no mod (-game Vampire plays the game), and
        // a folder is on the original's search list once.
        const auto same = [&](const ModInfo& other) { return same_folder(dir, other.dir); };
        if (same_folder(dir, content_dir_) || std::any_of(mods_.begin(), mods_.end(), same)) {
            continue;
        }
        mods_.push_back(read_mod(dir));
    }
    // The saves and settings are those of the folder played (played_dir):
    // the others' are hidden, as the mod loader hides Vampire's ("Fix
    // Cfg-Saves").
    // Each folder is read on its own thread, then they are laid over each
    // other in their order.
    std::vector<std::future<Folder>> folders;
    folders.push_back(std::async(std::launch::async, &Folder::read, content_dir_));
    for (const ModInfo& mod : mods_) {
        folders.push_back(std::async(std::launch::async, &Folder::read, mod.dir));
    }
    mount(folders[0].get(), kGame, !mods_.empty());
    for (std::size_t i = 0; i < mods_.size(); ++i) {
        mount(folders[i + 1].get(), i, i != played_mod());
        native_code_.insert(native_code_.end(), mods_[i].native_code.begin(), mods_[i].native_code.end());
    }
    if (!mods_.empty()) {
        add_files(native_code_, install_root / "Bin" / "loader", {".vtm", ".asi"});
    }
    apply_patches();
}

std::size_t GameFileSystem::played_mod() const {
    for (std::size_t i = mods_.size(); i-- > 0;) {
        if (mods_[i].legacy()) {
            return i;
        }
    }
    return mods_.size() - 1;
}

// Adds a folder's archives and loose files on top of everything mounted so
// far, without its saves and config.cfg if `hide_user_files`. `mod` is its
// index in mods_, or kGame.
void GameFileSystem::mount(Folder folder, std::size_t mod, bool hide_user_files) {
    const auto place = [&](const std::string& path, Resolved file) {
        file.mod = mod;
        if (mod != kGame && path.starts_with("patches/")) {
            // A map's entities: patches/maps/<map>.ent for maps/<map>.bsp; its
            // static props: patches/maps/<map>.props.
            const bool in_maps = path.starts_with("patches/maps/") && path.find('/', 13) == std::string::npos;
            const bool map = in_maps && path.ends_with(".ent"), props = in_maps && path.ends_with(".props");
            auto& patches = map     ? map_patches_[path.substr(8, path.size() - 12) + ".bsp"]
                            : props ? map_prop_patches_[path.substr(8, path.size() - 14) + ".bsp"]
                                    : patches_[path.substr(8)];
            if (!patches.empty() && patches.back().mod == mod) {
                patches.back() = std::move(file); // Its loose file over its packed one.
            } else {
                patches.push_back(std::move(file));
            }
            return;
        }
        if (mod != kGame && path.starts_with("openbl/")) {
            own_.insert_or_assign({mod, path}, std::move(file)); // Loose over packed.
            return;
        }
        const auto [it, inserted] = files_.try_emplace(path, std::move(file));
        if (!inserted) { // (`file` is untouched then.)
            ++shadowed_count_;
            // Two mods' file; one mod's own (loose over packed) is no matter.
            if (it->second.mod != kGame && it->second.mod != mod) {
                contested_[path].push_back(it->second);
            }
            if (it->second.mod == kGame && mod != kGame) {
                game_files_.emplace(path, it->second);
            }
            it->second = std::move(file);
        }
        add_parent_directories(directories_, path);
    };
    skipped_packs_.insert(skipped_packs_.end(), folder.skipped.begin(), folder.skipped.end());

    // Lowest priority first; later insertions overwrite earlier ones.
    for (auto& archive : folder.archives) {
        const std::size_t archive_index = archives_.size();
        if (archive->kind() == formats::VpkKind::DirectoryIndex) {
            for (const auto& entry : archive->entries()) {
                directories_.insert(entry.path);
                add_parent_directories(directories_, entry.path);
            }
        } else {
            const auto entries = archive->entries();
            for (std::size_t i = 0; i < entries.size(); ++i) {
                place(entries[i].path, Resolved{archive_index, i, {}});
            }
        }
        archives_.push_back(std::move(archive));
    }

    for (auto& [path, file] : folder.loose) {
        if (hide_user_files && (path.starts_with("save/") || path == "cfg/config.cfg")) {
            continue;
        }
        if (mod != kGame && path == kModManifest) {
            continue;
        }
        place(path, Resolved{npos, 0, std::move(file)});
    }
}

const GameFileSystem::Resolved* GameFileSystem::resolve(std::string_view path) const {
    auto it = files_.find(formats::normalize_game_path(path));
    return it == files_.end() ? nullptr : &it->second;
}

std::optional<std::vector<std::byte>> GameFileSystem::read_own(std::size_t mod, std::string_view path) const {
    const auto it = own_.find({mod, formats::normalize_game_path(path)});
    return it != own_.end() && !mods_[mod].legacy() ? read(it->second) : std::nullopt;
}

std::optional<std::vector<std::byte>> GameFileSystem::read_game(std::string_view path) const {
    const std::string name = formats::normalize_game_path(path);
    if (const auto it = game_files_.find(name); it != game_files_.end()) {
        return read(it->second);
    }
    const auto it = files_.find(name);
    return it != files_.end() && it->second.mod == kGame ? read(it->second) : std::nullopt;
}

bool GameFileSystem::exists(std::string_view path) const {
    if (resolve(path) != nullptr || written(path)) {
        return true;
    }
    if (!any_fresh_) {
        return false;
    }
    std::shared_lock lock(written_mutex_);
    return fresh_.contains(formats::normalize_game_path(path));
}

std::optional<GameFileSystem::Source> GameFileSystem::source_of(std::string_view path) const {
    if (auto file = written(path)) {
        return Source{Source::Kind::Loose, std::move(*file)};
    }
    const Resolved* r = resolve(path);
    if (!r) {
        return std::nullopt;
    }
    if (r->archive == npos) {
        return Source{Source::Kind::Loose, r->loose_file};
    }
    return Source{Source::Kind::Archive, archives_[r->archive]->file_path()};
}

void GameFileSystem::set_written(std::string_view path, const std::filesystem::path& file) {
    std::unique_lock lock(written_mutex_);
    if (file.empty()) {
        written_.erase(formats::normalize_game_path(path));
    } else {
        written_[formats::normalize_game_path(path)] = file;
    }
    any_written_ = !written_.empty();
    turns_[formats::normalize_game_path(path)] = ++turn_;
}

void GameFileSystem::set_fresh(std::string_view path, std::vector<std::byte> bytes) {
    std::unique_lock lock(written_mutex_);
    fresh_[formats::normalize_game_path(path)] = std::move(bytes);
    any_fresh_ = true;
    turns_[formats::normalize_game_path(path)] = ++turn_;
}

std::vector<std::string> GameFileSystem::changed_since(std::uint64_t& turn) const {
    std::vector<std::string> out;
    if (turn == turn_) {
        return out;
    }
    std::shared_lock lock(written_mutex_);
    for (const auto& [path, at] : turns_) {
        if (at > turn) {
            out.push_back(path);
        }
    }
    turn = turn_;
    return out;
}

void GameFileSystem::set_derived(std::string_view path, std::vector<std::byte> bytes) const {
    std::unique_lock lock(written_mutex_);
    fresh_[formats::normalize_game_path(path)] = std::move(bytes);
    any_fresh_ = true;
}

std::optional<std::filesystem::path> GameFileSystem::written(std::string_view path) const {
    if (!any_written_) {
        return std::nullopt;
    }
    std::shared_lock lock(written_mutex_);
    const auto it = written_.find(formats::normalize_game_path(path));
    return it == written_.end() ? std::nullopt : std::optional(it->second);
}

std::optional<std::vector<std::byte>> GameFileSystem::read(std::string_view path) const {
    if (auto file = written(path)) {
        Resolved loose;
        loose.archive = npos;
        loose.loose_file = std::move(*file);
        return read(loose);
    }
    if (any_fresh_) {
        std::shared_lock lock(written_mutex_);
        if (const auto it = fresh_.find(formats::normalize_game_path(path)); it != fresh_.end()) {
            return it->second;
        }
    }
    if (!patched_.empty()) {
        if (const auto it = patched_.find(formats::normalize_game_path(path)); it != patched_.end()) {
            return it->second;
        }
    }
    if ((!map_patches_.empty() || !map_prop_patches_.empty()) && path.size() > 4 &&
        formats::iequals(path.substr(path.size() - 4), ".bsp")) {
        if (const std::string name = formats::normalize_game_path(path); map_patches_.contains(name) || map_prop_patches_.contains(name)) {
            MapPatchNotes notes;
            return read_map(path, notes);
        }
    }
    const Resolved* r = resolve(path);
    return r ? read(*r) : std::nullopt;
}

std::optional<std::vector<std::byte>> GameFileSystem::read_map(std::string_view path, MapPatchNotes& notes) const {
    const std::string name = formats::normalize_game_path(path);
    const auto patches = map_patches_.find(name);
    const auto props = map_prop_patches_.find(name);
    const bool patched = patches != map_patches_.end() || props != map_prop_patches_.end();
    const std::string props_patch = "patches/" + name.substr(0, name.size() - std::min<std::size_t>(name.size(), 4)) + ".props";
    const Resolved* file = written(path) ? nullptr : resolve(path);
    if (!patched || !file) {
        if (patched && !written(path)) {
            if (patches != map_patches_.end()) {
                for (const Resolved& p : patches->second) {
                    notes.problems.push_back({name, p.mod, "there is no such map", {}});
                }
            }
            if (props != map_prop_patches_.end()) {
                for (const Resolved& p : props->second) {
                    notes.problems.push_back({name, p.mod, "there is no such map", props_patch});
                }
            }
            return std::nullopt;
        }
        return read(path);
    }
    auto map = read(*file);
    if (!map) {
        return map;
    }
    // Its static props (formats/static_props.hpp), then its entities.
    if (props != map_prop_patches_.end()) {
        try {
            formats::PatchedEntities list{formats::bsp_static_prop_text(*map), true};
            std::set<std::string> said;
            bool any = false;
            for (const Resolved& p : props->second) {
                if (file->mod != kGame && file->mod > p.mod) {
                    notes.conflicts.push_back({name, file->mod, p.mod, {}}); // A later mod's own map.
                } else if (const auto patch = read(p)) {
                    list.apply({reinterpret_cast<const char*>(patch->data()), patch->size()}, p.mod, mods_[p.mod].id);
                    any = true;
                    // What this one's patch made that is no static prop.
                    for (std::string& problem : formats::static_prop_problems(list.text())) {
                        if (said.insert(problem).second) {
                            notes.problems.push_back({name, p.mod, std::move(problem), props_patch});
                        }
                    }
                } else {
                    notes.problems.push_back({name, p.mod, "the patch cannot be read", props_patch});
                }
            }
            for (const auto& p : list.problems()) {
                notes.problems.push_back(
                    {name, p.owner, (p.line ? "line " + std::to_string(p.line) + ": " : std::string()) + p.message, props_patch});
            }
            for (const auto& o : list.overrides()) {
                notes.conflicts.push_back({name, o.owner, o.loser, "static prop " + o.entry});
            }
            if (any) {
                *map = formats::with_bsp_static_props(*map, list.text(), [&](std::string_view model) { return model_box(model); }).bsp;
            }
        } catch (const formats::FormatError& e) {
            for (const Resolved& p : props->second) {
                notes.problems.push_back({name, p.mod, e.what(), props_patch});
            }
        }
    }
    if (patches == map_patches_.end()) {
        return map;
    }
    try {
        formats::PatchedEntities entities{std::string(formats::bsp_entity_text(*map))};
        bool any = false;
        for (const Resolved& p : patches->second) {
            if (file->mod != kGame && file->mod > p.mod) {
                notes.conflicts.push_back({name, file->mod, p.mod, {}}); // A later mod's own map.
            } else if (const auto patch = read(p)) {
                entities.apply({reinterpret_cast<const char*>(patch->data()), patch->size()}, p.mod, mods_[p.mod].id);
                any = true;
            } else {
                notes.problems.push_back({name, p.mod, "the patch cannot be read"});
            }
        }
        for (const auto& p : entities.problems()) {
            notes.problems.push_back({name, p.owner, (p.line ? "line " + std::to_string(p.line) + ": " : std::string()) + p.message});
        }
        for (const auto& o : entities.overrides()) {
            notes.conflicts.push_back({name, o.owner, o.loser, o.entry});
        }
        if (any) {
            return formats::with_bsp_entity_text(std::move(*map), entities.text());
        }
    } catch (const formats::FormatError& e) {
        for (const Resolved& p : patches->second) {
            notes.problems.push_back({name, p.mod, e.what()});
        }
    }
    return map;
}

std::optional<std::array<std::array<float, 3>, 2>> GameFileSystem::model_box(std::string_view model) const {
    try {
        if (const auto data = read(model)) {
            const formats::MdlFile mdl = formats::parse_mdl(*data);
            return std::array{formats::Vec3{mdl.hull_min[0], mdl.hull_min[1], mdl.hull_min[2]},
                              formats::Vec3{mdl.hull_max[0], mdl.hull_max[1], mdl.hull_max[2]}};
        }
    } catch (const formats::FormatError&) {
    }
    return std::nullopt;
}

std::vector<std::string> GameFileSystem::patched_maps() const {
    std::vector<std::string> out;
    for (const auto& [path, _] : map_patches_) {
        out.push_back(path);
    }
    for (const auto& [path, _] : map_prop_patches_) {
        if (!map_patches_.contains(path)) {
            out.push_back(path);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<std::vector<std::byte>> GameFileSystem::read(const Resolved& r) const {
    if (r.archive != npos) {
        const auto& archive = *archives_[r.archive];
        return archive.read(archive.entries()[r.entry]);
    }
    std::ifstream in(r.loose_file, std::ios::binary | std::ios::ate);
    if (!in) {
        return std::nullopt;
    }
    std::vector<std::byte> data(static_cast<std::size_t>(in.tellg()));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!in) {
        return std::nullopt;
    }
    return data;
}

namespace {

// A script's patch is run after it, in the same module: written at its end.
class ScriptPatchedText {
public:
    explicit ScriptPatchedText(std::string text) : text_(std::move(text)) {}
    void apply(std::string_view patch, std::size_t) {
        text_ += '\n';
        text_ += patch;
    }
    const std::string& text() const { return text_; }
    std::vector<formats::DlgPatchedText::Problem> problems() const { return {}; }
    std::vector<formats::DlgPatchedText::Override> overrides() const { return {}; }

private:
    std::string text_;
};

} // namespace

void GameFileSystem::apply_patches() {
    for (const auto& [path, patches] : patches_) {
        const auto fail = [&](std::size_t mod, std::string why) { patch_problems_.push_back({path, mod, std::move(why)}); };
        const Resolved* file = resolve(path);
        const auto data = file ? read(*file) : std::nullopt;
        const bool script = path.starts_with("python/") && path.ends_with(".py");
        const bool dialogue = path.starts_with("dlg/") && path.ends_with(".dlg");
        // The experience table is no KeyValues.
        const bool table = path.starts_with("vdata/") && path.ends_with(".txt") && path != "vdata/system/experience_table.txt";
        if (!(table || script || dialogue) || !data) {
            for (const Resolved& p : patches) {
                fail(p.mod, table || script || dialogue
                                ? "there is no such file"
                                : "only the KeyValues tables in vdata/, scripts and dialogue can be patched");
            }
            continue;
        }
        std::string whole(reinterpret_cast<const char*>(data->data()), data->size());
        const auto apply_all = [&](auto&& text) {
            apply_patches(path, *file, patches, text);
        };
        if (script) {
            apply_all(ScriptPatchedText(std::move(whole)));
        } else if (dialogue) {
            apply_all(formats::DlgPatchedText(std::move(whole)));
        } else {
            apply_all(formats::KvPatchedText(std::move(whole)));
        }
    }
}

template <class Text>
void GameFileSystem::apply_patches(const std::string& path, const Resolved& file, const std::vector<Resolved>& patches,
                                   Text& text) {
    const auto fail = [&](std::size_t mod, std::string why) { patch_problems_.push_back({path, mod, std::move(why)}); };
    for (const Resolved& p : patches) {
        if (file.mod != kGame && file.mod > p.mod) {
            patch_conflicts_.push_back({path, file.mod, p.mod, {}});
            continue;
        }
        if (const auto patch = read(p)) {
            text.apply({reinterpret_cast<const char*>(patch->data()), patch->size()}, p.mod);
        } else {
            fail(p.mod, "the patch cannot be read");
        }
    }
    for (const auto& p : text.problems()) {
        fail(p.owner, "line " + std::to_string(p.line) + ": " + p.message);
    }
    for (const auto& o : text.overrides()) {
        patch_conflicts_.push_back({path, o.owner, o.loser, o.entry});
    }
    const auto* bytes = reinterpret_cast<const std::byte*>(text.text().data());
    patched_.emplace(path, std::vector<std::byte>(bytes, bytes + text.text().size()));
}

std::vector<std::string> GameFileSystem::patched_files() const {
    std::vector<std::string> out;
    for (const auto& [path, _] : patched_) {
        out.push_back(path);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<GameFileSystem::Conflict> GameFileSystem::conflicts() const {
    std::vector<Conflict> out;
    for (const auto& [path, hidden] : contested_) {
        if (path.find('/') == std::string::npos) {
            continue; // A readme or the like beside the content folders.
        }
        const Resolved& winner = *resolve(path);
        const auto data = read(winner);
        Conflict c{path, winner.mod, {}};
        for (const Resolved& r : hidden) {
            if (read(r) != data) {
                c.losers.push_back(r.mod);
            }
        }
        if (!c.losers.empty()) {
            out.push_back(std::move(c));
        }
    }
    std::sort(out.begin(), out.end(), [](const Conflict& a, const Conflict& b) { return a.path < b.path; });
    return out;
}

std::shared_ptr<const formats::MdlFile> GameFileSystem::model(std::string_view path) const {
    std::string key = formats::normalize_game_path(path);
    {
        std::lock_guard lock(models_mutex_);
        if (const auto it = models_.find(key); it != models_.end()) {
            return it->second;
        }
    }
    // Parsed outside the lock: two threads asking at once may both parse
    // it, and the first one kept is everyone's.
    std::shared_ptr<const formats::MdlFile> file;
    if (const auto data = read(key)) {
        try {
            file = std::make_shared<const formats::MdlFile>(formats::parse_mdl(*data));
        } catch (const formats::FormatError& e) {
            std::fprintf(stderr, "model %s: %s\n", key.c_str(), e.what());
        }
    }
    std::lock_guard lock(models_mutex_);
    return models_.try_emplace(std::move(key), std::move(file)).first->second;
}

void GameFileSystem::trim_models() const {
    std::lock_guard lock(models_mutex_);
    std::erase_if(models_, [](const auto& m) { return m.second && m.second.use_count() == 1; });
}

std::vector<std::string> GameFileSystem::list_files() const {
    std::vector<std::string> out;
    out.reserve(files_.size());
    for (const auto& [path, _] : files_) {
        out.push_back(path);
    }
    {
        std::shared_lock lock(written_mutex_);
        for (const auto& [path, _] : written_) {
            if (!files_.contains(path)) {
                out.push_back(path);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool GameFileSystem::is_directory(std::string_view path) const {
    return directories_.contains(formats::normalize_game_path(path));
}

} // namespace openbl::vfs
