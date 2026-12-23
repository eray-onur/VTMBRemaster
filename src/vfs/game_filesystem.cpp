#include "openbl/vfs/game_filesystem.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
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

// The 32-bit libraries a mod folder brings in place of the game's.
std::vector<std::filesystem::path> mod_native_code(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> out;
    add_files(out, dir / "dlls", {".dll"});
    add_files(out, dir / "cl_dlls", {".dll"});
    return out;
}

bool has_mod_content(const std::filesystem::path& dir) {
    std::error_code ec;
    for (const char* folder : {"cfg", "dlg", "maps", "materials", "media", "models", "particles", "python", "resource",
                               "scripts", "sound", "vdata"}) {
        if (std::filesystem::is_directory(dir / folder, ec)) {
            return true;
        }
    }
    return std::filesystem::exists(dir / "pack000.vpk", ec) || std::filesystem::exists(dir / "pack100.vpk", ec);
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

std::vector<GameFileSystem::ModFolder> GameFileSystem::find_mods(const std::filesystem::path& game_dir) {
    std::vector<ModFolder> out;
    const auto content = find_content_dir(game_dir);
    if (!content) {
        return out;
    }
    std::error_code ec;
    for (const auto& item : std::filesystem::directory_iterator(content->parent_path(), ec)) {
        if (item.is_directory(ec) && !same_folder(item.path(), *content) && has_mod_content(item.path())) {
            out.push_back({item.path().filename().string(), item.path(), mod_native_code(item.path())});
        }
    }
    std::sort(out.begin(), out.end(), [](const ModFolder& a, const ModFolder& b) { return a.name < b.name; });
    return out;
}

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
            for (const ModFolder& m : find_mods(game_dir)) {
                found += (found.empty() ? " (found: " : ", ") + m.name;
            }
            throw formats::FormatError("mod folder not found: " + dir.string() + (found.empty() ? "" : found + ")"));
        }
        // The game's own folder is no mod (-game Vampire plays the game), and
        // a folder is on the original's search list once.
        const auto same = [&](const std::filesystem::path& other) { return same_folder(dir, other); };
        if (same(content_dir_) || std::any_of(mod_dirs_.begin(), mod_dirs_.end(), same)) {
            continue;
        }
        mod_dirs_.push_back(dir);
    }
    // The saves and settings are those of the folder played, the last one:
    // the others' are hidden, as the mod loader hides Vampire's ("Fix
    // Cfg-Saves").
    mount(content_dir_, !mod_dirs_.empty());
    for (std::size_t i = 0; i < mod_dirs_.size(); ++i) {
        mount(mod_dirs_[i], i + 1 < mod_dirs_.size());
        const auto native = mod_native_code(mod_dirs_[i]);
        native_code_.insert(native_code_.end(), native.begin(), native.end());
    }
    if (!mod_dirs_.empty()) {
        add_files(native_code_, install_root / "Bin" / "loader", {".vtm", ".asi"});
    }
}

// Adds a folder's archives and loose files on top of everything mounted so
// far, without its saves and config.cfg if `hide_user_files`.
void GameFileSystem::mount(const std::filesystem::path& root, bool hide_user_files) {
    std::vector<std::pair<int, std::filesystem::path>> packs;
    std::vector<std::filesystem::path> loose;
    for (const auto& item : std::filesystem::recursive_directory_iterator(root)) {
        if (!item.is_regular_file()) {
            continue;
        }
        if (item.path().parent_path() == root) {
            if (auto n = pack_number(item.path())) {
                packs.emplace_back(*n, item.path());
                continue;
            }
        }
        loose.push_back(item.path());
    }
    std::set<int> present;
    for (const auto& [number, file] : packs) {
        present.insert(number);
    }
    const std::vector<int> order = mounted_packs(present);
    for (const auto& [number, file] : packs) {
        if (std::find(order.begin(), order.end(), number) == order.end()) {
            skipped_packs_.push_back(file);
        }
    }

    // Lowest priority first; later insertions overwrite earlier ones.
    for (const int number : order) {
        const auto& file = std::find_if(packs.begin(), packs.end(), [&](const auto& p) { return p.first == number; })->second;
        auto archive = formats::VpkArchive::open(file);
        const std::size_t archive_index = archives_.size();
        if (archive->kind() == formats::VpkKind::DirectoryIndex) {
            for (const auto& entry : archive->entries()) {
                directories_.insert(entry.path);
                add_parent_directories(directories_, entry.path);
            }
        } else {
            const auto entries = archive->entries();
            for (std::size_t i = 0; i < entries.size(); ++i) {
                auto [it, inserted] = files_.insert_or_assign(entries[i].path, Resolved{archive_index, i, {}});
                shadowed_count_ += inserted ? 0 : 1;
                add_parent_directories(directories_, entries[i].path);
            }
        }
        archives_.push_back(std::move(archive));
    }

    for (const auto& file : loose) {
        std::string path = formats::normalize_game_path(std::filesystem::relative(file, root).generic_string());
        if (hide_user_files && (path.starts_with("save/") || path == "cfg/config.cfg")) {
            continue;
        }
        auto [it, inserted] = files_.insert_or_assign(path, Resolved{npos, 0, file});
        shadowed_count_ += inserted ? 0 : 1;
        add_parent_directories(directories_, path);
    }
}

const GameFileSystem::Resolved* GameFileSystem::resolve(std::string_view path) const {
    auto it = files_.find(formats::normalize_game_path(path));
    return it == files_.end() ? nullptr : &it->second;
}

bool GameFileSystem::exists(std::string_view path) const {
    return resolve(path) != nullptr;
}

std::optional<GameFileSystem::Source> GameFileSystem::source_of(std::string_view path) const {
    const Resolved* r = resolve(path);
    if (!r) {
        return std::nullopt;
    }
    if (r->archive == npos) {
        return Source{Source::Kind::Loose, r->loose_file};
    }
    return Source{Source::Kind::Archive, archives_[r->archive]->file_path()};
}

std::optional<std::vector<std::byte>> GameFileSystem::read(std::string_view path) const {
    const Resolved* r = resolve(path);
    if (!r) {
        return std::nullopt;
    }
    if (r->archive != npos) {
        const auto& archive = *archives_[r->archive];
        return archive.read(archive.entries()[r->entry]);
    }
    std::ifstream in(r->loose_file, std::ios::binary | std::ios::ate);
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
    std::sort(out.begin(), out.end());
    return out;
}

bool GameFileSystem::is_directory(std::string_view path) const {
    return directories_.contains(formats::normalize_game_path(path));
}

} // namespace openbl::vfs
