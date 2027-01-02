#include "openbl/vfs/script_files.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace openbl::vfs {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

// Whether a file or folder can have the name on Windows, meaning just that:
// no drive, stream or device, and nothing Windows would trim into another.
bool plain_name(std::string_view part) {
    if (part.empty() || part.size() > 128 || part.back() == '.' || part.back() == ' ') {
        return false;
    }
    for (const char c : part) {
        if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"|?*/\\").find(c) != std::string_view::npos) {
            return false;
        }
    }
    std::string_view stem = part.substr(0, part.find('.'));
    while (!stem.empty() && stem.back() == ' ') {
        stem.remove_suffix(1);
    }
    for (const std::string_view device : {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"}) {
        if (stem == device) {
            return false;
        }
    }
    if (stem.size() < 4 || !(stem.starts_with("com") || stem.starts_with("lpt"))) {
        return true;
    }
    // com1, and Windows' superscript digits after it.
    const auto digit = static_cast<unsigned char>(stem[3]);
    return !((stem.size() == 4 && ((digit >= '0' && digit <= '9') || digit >= 128)) ||
             (stem.size() == 5 && digit >= 128));
}

std::string_view first_part(std::string_view path) { return path.substr(0, path.find('/')); }

std::string_view after_first(std::string_view path) {
    const auto slash = path.find('/');
    return slash == std::string_view::npos ? std::string_view{} : path.substr(slash + 1);
}

std::string parent_of(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash);
}

std::time_t modified(const fs::path& file) {
    std::error_code ec;
    const auto t = fs::last_write_time(file, ec);
    if (ec) {
        return 0;
    }
    const auto system = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(system);
}

} // namespace

ScriptFiles::ScriptFiles(Options options, GameFileSystem* game) : options_(std::move(options)), game_(game) {
    options_.played = lower(options_.played);
    std::error_code ec;
    // The game's folder and the mods', by the names scripts spell them with.
    const fs::path vampire = options_.install_root / "Vampire";
    if (fs::is_directory(vampire, ec)) {
        folders_["vampire"] = vampire;
    }
    for (const ModInfo& mod : options_.mods) {
        folders_.try_emplace(lower(mod.dir.filename().string()), mod.dir);
    }
    // What was written in earlier runs.
    if (game_ && !options_.written.empty() && plain_name(options_.played)) {
        const fs::path root = options_.written / options_.played;
        for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            std::error_code file_error;
            if (it->is_regular_file(file_error)) {
                tell_game(options_.played + "/" + lower(it->path().lexically_relative(root).generic_string()));
            }
        }
    }
}

std::string ScriptFiles::game_name(std::string_view path) {
    std::string start = lower(path.substr(0, kRoot.size()));
    std::replace(start.begin(), start.end(), '/', '\\');
    if (start == lower(kRoot)) {
        if (const auto at = resolve(path)) {
            if (const std::size_t slash = at->find('/'); slash != std::string::npos) {
                return at->substr(slash + 1);
            }
        }
    }
    return std::string(path);
}

std::optional<std::string> ScriptFiles::resolve(std::string_view path) {
    std::string text = lower(path);
    std::replace(text.begin(), text.end(), '\\', '/');
    std::string root = lower(kRoot);
    std::replace(root.begin(), root.end(), '\\', '/');
    if (text.starts_with(root) && (text.size() == root.size() || text[root.size()] == '/')) {
        text.erase(0, root.size());
    } else if (text.starts_with('/')) {
        return std::nullopt; // The drive's root, or another machine.
    }
    std::string out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find('/', start), text.size());
        const std::string_view part(text.data() + start, end - start);
        if (!part.empty() && part != ".") {
            if (!plain_name(part)) { // ".." too.
                return std::nullopt;
            }
            out += (out.empty() ? "" : "/") + std::string(part);
        }
        start = end + 1;
    }
    if (out.size() > 512) {
        return std::nullopt;
    }
    return out;
}

bool ScriptFiles::is_config(const std::string& path) const {
    return !options_.config.empty() && path == options_.played + "/cfg/config.cfg";
}

std::vector<fs::path> ScriptFiles::places(const std::string& path) const {
    std::vector<fs::path> out;
    if (path.empty()) {
        return out;
    }
    std::error_code ec;
    if (!options_.written.empty()) {
        out.push_back(options_.written / path);
    }
    if (is_config(path)) {
        // The game writes it too: whichever was written last.
        const auto theirs = out.empty() ? fs::file_time_type::min() : fs::last_write_time(out.front(), ec);
        if (out.empty() || ec || theirs < fs::last_write_time(options_.config, ec)) {
            out.insert(out.begin(), options_.config);
        } else {
            out.push_back(options_.config);
        }
    }
    const std::string folder(first_part(path));
    if (folder != options_.played) {
        // Another mod's: what the set that plays it wrote, the latest first.
        std::vector<std::pair<fs::file_time_type, fs::path>> found;
        for (const fs::path& other : options_.others) {
            const fs::path file = other / path;
            std::error_code none;
            if (const auto t = fs::last_write_time(file, none); !none) {
                found.emplace_back(t, file);
            }
        }
        if (after_first(path) == "cfg/config.cfg") {
            // And its settings: those of the sets that play it.
            for (const auto& [played, file] : options_.other_configs) {
                std::error_code none;
                if (played != folder) {
                    continue;
                }
                if (const auto t = fs::last_write_time(file, none); !none) {
                    found.emplace_back(t, file);
                }
            }
        }
        std::sort(found.rbegin(), found.rend());
        for (auto& [_, file] : found) {
            out.push_back(std::move(file));
        }
    }
    if (const auto it = folders_.find(folder); it != folders_.end()) {
        const std::string_view rest = after_first(path);
        out.push_back(rest.empty() ? it->second : it->second / rest);
    }
    return out;
}

std::optional<fs::path> ScriptFiles::find(const std::string& path) const {
    for (const fs::path& place : places(path)) {
        std::error_code ec;
        if (fs::exists(place, ec)) {
            return place;
        }
    }
    return std::nullopt;
}

std::optional<ScriptFiles::Info> ScriptFiles::stat(std::string_view name) const {
    const auto path = resolve(name);
    if (!path) {
        return std::nullopt;
    }
    if (path->empty()) {
        return Info{true, 0, 0, false};
    }
    const auto file = find(*path);
    if (!file) {
        return std::nullopt;
    }
    std::error_code ec;
    Info info;
    info.folder = fs::is_directory(*file, ec);
    info.modified = modified(*file);
    info.writable = !options_.written.empty();
    if (!info.folder) {
        if (!fs::is_regular_file(*file, ec)) {
            return std::nullopt;
        }
        info.size = fs::file_size(*file, ec);
        if (ec) {
            return std::nullopt;
        }
    }
    return info;
}

std::optional<std::vector<std::string>> ScriptFiles::list(std::string_view name) const {
    const auto path = resolve(name);
    if (!path) {
        return std::nullopt;
    }
    std::map<std::string, std::string> names; // By lower case: a file in two places once.
    if (path->empty()) {
        for (const auto& [key, dir] : folders_) {
            names.emplace(key, dir.filename().string());
        }
    } else {
        bool found = false;
        for (const fs::path& place : places(*path)) {
            std::error_code ec;
            if (!fs::is_directory(place, ec)) {
                continue;
            }
            found = true;
            for (auto it = fs::directory_iterator(place, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
                const std::string file = it->path().filename().string();
                names.insert_or_assign(lower(file), file); // The install's spelling, if it has it.
            }
        }
        if (!found) {
            return std::nullopt;
        }
    }
    std::vector<std::string> out;
    for (auto& [_, file] : names) {
        out.push_back(std::move(file));
    }
    return out;
}

ScriptFiles::Error ScriptFiles::read(std::string_view name, std::string& data) const {
    const auto path = resolve(name);
    if (!path) {
        return Error::Denied;
    }
    const auto info = stat(name);
    if (!info) {
        return Error::NotFound;
    }
    if (info->folder) {
        return Error::IsFolder;
    }
    if (info->size > kMaxFile) {
        return Error::TooLarge;
    }
    const auto file = find(*path);
    std::ifstream in(file ? *file : fs::path{}, std::ios::binary);
    data.resize(static_cast<std::size_t>(info->size));
    in.read(data.data(), static_cast<std::streamsize>(data.size()));
    return in ? Error::None : Error::Failed;
}

ScriptFiles::Error ScriptFiles::can_write(std::string_view name) const {
    const auto path = resolve(name);
    if (!path || path->find('/') == std::string::npos || options_.written.empty()) {
        return Error::Denied; // Beside the folders there is nothing to write.
    }
    const auto folder = stat(parent_of(*path));
    if (!folder) {
        return Error::NotFound;
    }
    if (!folder->folder) {
        return Error::NotFolder;
    }
    const auto info = stat(*path);
    return info && info->folder ? Error::IsFolder : Error::None;
}

std::uint64_t ScriptFiles::written_size() const {
    std::uint64_t total = 0;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(options_.written, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code file_error;
        if (const auto size = it->file_size(file_error); !file_error) {
            total += size;
        }
    }
    return total;
}

ScriptFiles::Error ScriptFiles::write(std::string_view name, std::string_view data) {
    if (const Error e = can_write(name); e != Error::None) {
        return e;
    }
    const std::string path = *resolve(name);
    const fs::path file = options_.written / path;
    std::error_code ec;
    std::uint64_t old = fs::file_size(file, ec);
    if (ec) {
        old = 0;
    }
    if (!written_total_) {
        written_total_ = written_size();
    }
    const std::uint64_t total = *written_total_ - std::min(old, *written_total_) + data.size();
    if (data.size() > kMaxFile || total > kMaxTotal) {
        return Error::TooLarge;
    }
    if (!fs::is_directory(file.parent_path(), ec)) {
        fs::create_directories(file.parent_path(), ec);
    }
    written_total_.reset(); // Counted again if this fails.
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) {
        return Error::Failed;
    }
    written_total_ = total;
    tell_game(path);
    return Error::None;
}

ScriptFiles::Error ScriptFiles::make_folder(std::string_view name) {
    if (const auto info = stat(name)) {
        return Error::Exists;
    }
    if (const Error e = can_write(name); e != Error::None) {
        return e;
    }
    std::error_code ec;
    fs::create_directories(options_.written / *resolve(name), ec);
    return ec ? Error::Failed : Error::None;
}

ScriptFiles::Error ScriptFiles::remove(std::string_view name) {
    const auto info = stat(name);
    if (!info) {
        return resolve(name) ? Error::NotFound : Error::Denied;
    }
    if (info->folder) {
        return Error::IsFolder;
    }
    const std::string path = *resolve(name);
    std::error_code ec;
    if (options_.written.empty() || !fs::is_regular_file(options_.written / path, ec)) {
        return Error::Denied;
    }
    written_total_.reset();
    if (!fs::remove(options_.written / path, ec)) {
        return Error::Failed;
    }
    tell_game(path);
    return Error::None;
}

ScriptFiles::Error ScriptFiles::remove_folder(std::string_view name) {
    const auto info = stat(name);
    if (!info) {
        return resolve(name) ? Error::NotFound : Error::Denied;
    }
    if (!info->folder) {
        return Error::NotFolder;
    }
    const std::string path = *resolve(name);
    std::error_code ec;
    if (path.find('/') == std::string::npos || options_.written.empty() ||
        !fs::is_directory(options_.written / path, ec)) {
        return Error::Denied;
    }
    if (const auto names = list(name); names && !names->empty()) {
        return Error::NotEmpty;
    }
    return fs::remove(options_.written / path, ec) ? Error::None : Error::Failed;
}

ScriptFiles::Error ScriptFiles::rename(std::string_view from, std::string_view to) {
    written_total_.reset(); // What was there goes.
    const auto info = stat(from);
    if (!info) {
        return resolve(from) ? Error::NotFound : Error::Denied;
    }
    const auto old_path = resolve(from);
    std::error_code ec;
    if (info->folder || options_.written.empty() || !fs::is_regular_file(options_.written / *old_path, ec)) {
        return Error::Denied; // OpenBL's: files alone, and those scripts wrote.
    }
    if (stat(to)) {
        return Error::Exists;
    }
    std::string data;
    if (const Error e = read(from, data); e != Error::None) {
        return e;
    }
    if (const Error e = write(to, data); e != Error::None) {
        return e;
    }
    return remove(from);
}

void ScriptFiles::tell_game(const std::string& path) const {
    if (!game_ || first_part(path) != options_.played) {
        return;
    }
    const std::string rest(after_first(path));
    // The settings and saves are the game's own to read.
    if (rest == "cfg/config.cfg" || rest.starts_with("save/")) {
        return;
    }
    const fs::path file = options_.written / path;
    std::error_code ec;
    game_->set_written(rest, fs::is_regular_file(file, ec) ? file : fs::path{});
}

} // namespace openbl::vfs
