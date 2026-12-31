#include "openbl/vfs/mod_list.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <fstream>
#include <utility>

namespace openbl::vfs {

namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& path) {
    const std::u8string s = path.u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

} // namespace

ModList::ModList(fs::path game_dir, fs::path user_mods, const std::vector<ModInfo>& playing)
    : game_dir_(std::move(game_dir)), user_mods_(std::move(user_mods)) {
    for (const ModInfo& mod : playing) {
        entries_.push_back({mod, true});
    }
    std::vector<ModInfo> rest = find_mods(game_dir_, user_mods_);
    std::erase_if(rest, [&](const ModInfo& m) {
        return std::any_of(playing.begin(), playing.end(), [&](const ModInfo& p) {
            std::error_code ec;
            return fs::equivalent(p.dir, m.dir, ec);
        });
    });
    std::stable_sort(rest.begin(), rest.end(), [](const ModInfo& a, const ModInfo& b) { return a.name < b.name; });
    for (ModInfo& mod : rest) {
        entries_.push_back({std::move(mod), false});
    }
    std::stable_partition(entries_.begin(), entries_.end(), [](const Entry& e) { return e.mod.legacy(); });
    // Started so from the command line, or before the menu kept them apart.
    if (!std::is_partitioned(playing.begin(), playing.end(), [](const ModInfo& m) { return m.legacy(); })) {
        reordered_ = "Played now in another order. Play puts the mods made for the original first; saves of a set without a name "
                     "stay with the order they were made in: " +
                     unnamed_set(playing);
    }
    resolve();
}

void ModList::toggle(std::size_t index) {
    if (index >= entries_.size() || (!entries_[index].on && !entries_[index].mod.problem.empty())) {
        return;
    }
    entries_[index].on = !entries_[index].on;
    reordered_.clear();
    resolve();
}

std::size_t ModList::put(const ModInfo& mod) {
    auto at = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.mod.id == mod.id; });
    if (at == entries_.end()) {
        at = !mod.legacy() ? entries_.end()
                           : std::find_if(entries_.begin(), entries_.end(), [](const Entry& e) { return !e.mod.legacy(); });
        at = entries_.insert(at, Entry{});
    }
    at->mod = mod;
    at->on = at->on && mod.problem.empty();
    // One of the same id may have been of the other kind before.
    std::stable_partition(entries_.begin(), entries_.end(), [](const Entry& e) { return e.mod.legacy(); });
    at = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.mod.id == mod.id; });
    const auto index = static_cast<std::size_t>(at - entries_.begin());
    resolve();
    return index;
}

bool ModList::can_move(std::size_t index, int by) const {
    const auto to = static_cast<std::ptrdiff_t>(index) + by;
    return index < entries_.size() && to >= 0 && to < static_cast<std::ptrdiff_t>(entries_.size()) &&
           entries_[index].mod.kind == entries_[static_cast<std::size_t>(to)].mod.kind;
}

std::size_t ModList::move(std::size_t index, int by) {
    if (!can_move(index, by)) {
        return index;
    }
    const auto other = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(index) + by);
    std::swap(entries_[index], entries_[other]);
    reordered_.clear();
    resolve();
    return other;
}

std::vector<std::string> ModList::wanted() const {
    std::vector<std::string> out;
    for (const Entry& e : entries_) {
        if (e.on) {
            std::error_code ec;
            out.push_back(e.mod.installed ? e.mod.id : utf8(fs::absolute(e.mod.dir, ec)));
        }
    }
    return out;
}

void ModList::resolve() {
    order_ = {};
    problem_.clear();
    try {
        order_ = resolve_mods(game_dir_, user_mods_, wanted());
    } catch (const formats::FormatError& e) {
        problem_ = e.what();
    }
    if (!reordered_.empty()) {
        order_.notes.insert(order_.notes.begin(), reordered_);
    }
}

std::optional<std::string> take_last_set(const fs::path& user_dir) {
    const fs::path file = user_dir / "lastset.txt";
    std::string name;
    {
        std::ifstream in(file, std::ios::binary);
        std::getline(in, name);
    }
    std::error_code ec;
    fs::remove(file, ec);
    while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) {
        name.pop_back();
    }
    // A folder of modsets/, nothing outside it.
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos) {
        return std::nullopt;
    }
    return name;
}

void write_last_set(const fs::path& user_dir, const std::string& set) {
    std::error_code ec;
    if (set.empty()) {
        fs::remove(user_dir / "lastset.txt", ec);
        return;
    }
    fs::create_directories(user_dir, ec);
    std::ofstream(user_dir / "lastset.txt", std::ios::binary) << set << "\n";
}

std::optional<fs::path> install_root(const fs::path& picked) {
    const fs::path dir = picked.has_filename() ? picked : picked.parent_path(); // No separator at its end.
    const auto content = GameFileSystem::find_content_dir(dir);
    if (!content) {
        return std::nullopt;
    }
    // Vampire/ itself: the folder over it.
    return *content == dir && GameFileSystem::find_content_dir(dir.parent_path()) ? dir.parent_path() : dir;
}

std::optional<fs::path> read_game_dir(const fs::path& user_dir) {
    std::string line;
    std::ifstream in(user_dir / "gamedir.txt", std::ios::binary);
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
        line.pop_back();
    }
    const fs::path dir(std::u8string(line.begin(), line.end()));
    return !line.empty() && GameFileSystem::find_content_dir(dir) ? std::optional(dir) : std::nullopt;
}

void write_game_dir(const fs::path& user_dir, const fs::path& game_dir) {
    std::error_code ec;
    fs::create_directories(user_dir, ec);
    std::ofstream(user_dir / "gamedir.txt", std::ios::binary) << utf8(game_dir) << "\n";
}

} // namespace openbl::vfs
