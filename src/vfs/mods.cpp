#include "openbl/vfs/mods.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include "legacy_mods.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>

namespace openbl::vfs {

namespace {

namespace fs = std::filesystem;

std::string utf8(const fs::path& path) {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}

fs::path from_utf8(std::string_view s) {
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool same_folder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

bool valid_id(std::string_view id) {
    return !id.empty() && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

std::optional<std::string> read_text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (text.starts_with("\xef\xbb\xbf")) {
        text.erase(0, 3);
    }
    return text;
}

constexpr std::string_view kContentFolders[] = {"cfg",     "dlg",    "maps",     "materials", "media", "models", "openbl", "particles",
                                                "patches", "python", "resource", "scripts",   "sound", "vdata"};

bool has_content(const fs::path& dir) {
    std::error_code ec;
    for (const std::string_view folder : kContentFolders) {
        if (fs::is_directory(dir / folder, ec)) {
            return true;
        }
    }
    return fs::exists(dir / "pack000.vpk", ec) || fs::exists(dir / "pack100.vpk", ec);
}

void add_dlls(std::vector<fs::path>& out, const fs::path& dir) {
    std::error_code ec;
    std::vector<fs::path> found;
    for (const auto& item : fs::directory_iterator(dir, ec)) {
        if (lower(utf8(item.path().extension())) == ".dll") {
            found.push_back(item.path());
        }
    }
    std::sort(found.begin(), found.end());
    out.insert(out.end(), found.begin(), found.end());
}

void read_manifest(ModInfo& mod, std::string_view text) {
    const formats::KvDocument doc = formats::parse_keyvalues(text);
    if (!doc.diagnostics.empty()) {
        mod.problem = "line " + std::to_string(doc.diagnostics.front().line) + ": " + doc.diagnostics.front().message;
        return;
    }
    const auto root = std::find_if(doc.roots.begin(), doc.roots.end(), [](const formats::KvNode& n) {
        return n.is_block && formats::iequals(n.key, "Mod");
    });
    if (root == doc.roots.end()) {
        mod.problem = "no \"Mod\" block";
        return;
    }
    // Its format first: what follows may be written in a later one.
    if (const formats::KvNode* format = root->find("format"); format && !format->is_block) {
        const std::string& f = format->value;
        const bool numbers = !f.empty() && f.front() != '.' && f.back() != '.' && f.find("..") == std::string::npos &&
                             std::all_of(f.begin(), f.end(), [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
        if (!numbers) {
            mod.problem = "\"format\" \"" + f + "\" is not a version (\"" + std::string(kModFormat) + "\")";
        } else {
            mod.format = f;
            if (compare_versions(f, kModFormat) > 0) {
                mod.problem = "made for mod format " + f + ", and this OpenBL reads up to " + std::string(kModFormat) +
                              ": it needs a newer OpenBL";
            }
        }
    }
    std::string id;
    const auto known = [&](const std::string& other) {
        if (!valid_id(other) && mod.problem.empty()) {
            mod.problem = "\"" + other + "\" is not a mod's id (letters, digits, '.', '_' and '-')";
        }
        return other;
    };
    for (const formats::KvNode& n : root->children) {
        const auto is = [&](std::string_view key) { return formats::iequals(n.key, key); };
        if (is("needs") && n.is_block) {
            for (const formats::KvNode& need : n.children) {
                mod.needs.push_back({known(lower(need.key)), need.value});
            }
        } else if (n.is_block) {
            continue; // For later versions.
        } else if (is("id")) {
            id = lower(n.value);
        } else if (is("name")) {
            mod.name = n.value;
        } else if (is("version")) {
            mod.version = n.value;
        } else if (is("author")) {
            mod.author = n.value;
        } else if (is("description")) {
            mod.description = n.value;
        } else if (is("made_for")) {
            if (formats::iequals(n.value, "original")) {
                mod.kind = ModKind::Legacy;
            } else if (!formats::iequals(n.value, "openbl") && mod.problem.empty()) {
                mod.problem = "\"made_for\" is \"" + n.value + "\", not \"original\" or \"openbl\"";
            }
        } else if (is("after")) {
            mod.after.push_back(known(lower(n.value)));
        } else if (is("conflicts")) {
            mod.conflicts.push_back(known(lower(n.value)));
        }
    }
    if (id.empty()) {
        if (mod.problem.empty()) {
            mod.problem = "no \"id\"";
        }
        return;
    }
    mod.id = known(id);
}

std::string label(const ModInfo& mod) {
    return mod.id + (mod.version.empty() ? "" : " " + mod.version);
}

// A mod's loose files in one of its folders, by their paths from there in lower
// case, with their sizes.
std::map<std::string, std::uintmax_t> loose_files(const fs::path& dir) {
    std::map<std::string, std::uintmax_t> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code each;
        if (it->is_regular_file(each)) {
            out.emplace(lower(utf8(it->path().lexically_relative(dir))), it->file_size(each));
        }
    }
    return out;
}

bool meant_over(const ModInfo& upper, const ModInfo& lower_one) {
    return std::any_of(upper.needs.begin(), upper.needs.end(), [&](const ModInfo::Need& n) { return n.id == lower_one.id; }) ||
           std::find(upper.after.begin(), upper.after.end(), lower_one.id) != upper.after.end();
}

// What the player should know of the order: patches lost to a whole file that
// loads after them, and two mods for the original that are each most of a game.
// Only loose files are looked at; `mods conflicts` knows all.
void note_losses(ModOrder& order) {
    constexpr std::size_t kMostOfAGame = 50; // Tables, scripts and dialogues of one name.
    constexpr const char* kStory[] = {"vdata", "python", "dlg"};
    std::vector<std::map<std::string, std::uintmax_t>> story(order.mods.size());
    if (std::count_if(order.mods.begin(), order.mods.end(), [](const ModInfo& m) { return m.legacy(); }) > 1) {
        for (std::size_t i = 0; i < order.mods.size(); ++i) {
            for (const char* folder : kStory) {
                if (order.mods[i].legacy()) {
                    for (auto& [path, size] : loose_files(order.mods[i].dir / folder)) {
                        if (!path.ends_with(".pyc")) {
                            story[i].emplace(std::string(folder) + "/" + path, size);
                        }
                    }
                }
            }
        }
    }
    for (std::size_t i = 0; i < order.mods.size(); ++i) {
        const ModInfo& mod = order.mods[i];
        const auto patches = i + 1 < order.mods.size() ? loose_files(mod.dir / "patches") : std::map<std::string, std::uintmax_t>();
        for (std::size_t j = i + 1; j < order.mods.size(); ++j) {
            const ModInfo& later = order.mods[j];
            const auto lost = std::count_if(patches.begin(), patches.end(), [&](const auto& patch) {
                fs::path whole = from_utf8(patch.first);
                if (const std::string end = utf8(whole.extension()); end == ".ent" || end == ".props") {
                    whole.replace_extension(".bsp");
                }
                std::error_code ec;
                return fs::exists(later.dir / whole, ec);
            });
            if (lost) {
                order.notes.push_back(mod.name + " loses its changes to " + std::to_string(lost) + " of " + std::to_string(patches.size()) +
                                      " files: " + later.name + " loads after it and brings those whole");
            }
            const auto both = std::count_if(story[i].begin(), story[i].end(), [&](const auto& file) {
                const auto other = story[j].find(file.first);
                return other != story[j].end() && other->second != file.second;
            });
            if (static_cast<std::size_t>(both) >= kMostOfAGame && !meant_over(later, mod)) {
                order.notes.push_back(mod.name + " and " + later.name + " each change most of the game, " + std::to_string(both) +
                                      " tables, scripts and dialogues in their own ways: " + later.name + ", the lower one, wins");
            }
        }
    }
}

} // namespace

bool is_content_folder(std::string_view name) {
    return std::find(std::begin(kContentFolders), std::end(kContentFolders), lower(name)) != std::end(kContentFolders);
}

void read_mod_manifest(ModInfo& mod, std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf")) {
        text.remove_prefix(3);
    }
    mod.manifest = true;
    mod.kind = ModKind::OpenBL; // If it does not say otherwise.
    read_manifest(mod, text);
}

ModInfo read_mod(const fs::path& dir) {
    ModInfo mod;
    mod.dir = dir;
    // "Mod/" has no file name of its own.
    mod.name = utf8(dir.has_filename() ? dir.filename() : dir.parent_path().filename());
    mod.id = lower(mod.name);
    add_dlls(mod.native_code, dir / "dlls");
    add_dlls(mod.native_code, dir / "cl_dlls");
    if (const auto text = read_text(dir / kModManifest)) {
        read_mod_manifest(mod, *text);
    } else {
        name_legacy_mod(mod);
    }
    return mod;
}

std::vector<ModInfo> find_mods(const fs::path& game_dir, const fs::path& user_mods) {
    std::vector<ModInfo> out;
    const auto content = GameFileSystem::find_content_dir(game_dir);
    const auto look_in = [&](const fs::path& parent) {
        std::error_code ec;
        for (const auto& item : fs::directory_iterator(parent, ec)) {
            std::error_code each;
            if (!item.is_directory(each) || (content && same_folder(item.path(), *content)) ||
                (!fs::exists(item.path() / kModManifest, each) && !has_content(item.path()))) {
                continue;
            }
            out.push_back(read_mod(item.path()));
            out.back().installed = true;
        }
    };
    if (content) {
        look_in(content->parent_path());
    }
    if (!user_mods.empty()) {
        look_in(user_mods);
    }
    std::stable_sort(out.begin(), out.end(), [](const ModInfo& a, const ModInfo& b) { return a.id < b.id; });
    return out;
}

ModOrder resolve_mods(const fs::path& game_dir, const fs::path& user_mods, const std::vector<std::string>& wanted) {
    ModOrder out;
    if (wanted.empty()) {
        return out;
    }
    const std::vector<ModInfo> installed = find_mods(game_dir, user_mods);
    const auto content = GameFileSystem::find_content_dir(game_dir);

    // The mods to play: those asked for, then what they need.
    std::vector<ModInfo> chosen;
    const auto position = [&](std::string_view id) {
        return static_cast<std::size_t>(
            std::find_if(chosen.begin(), chosen.end(), [&](const ModInfo& m) { return m.id == id; }) - chosen.begin());
    };
    const auto choose = [&](const ModInfo& mod) {
        if (!mod.problem.empty()) {
            throw formats::FormatError("mod " + utf8(mod.dir) + ": " + std::string(kModManifest) + ": " + mod.problem);
        }
        if (const std::size_t at = position(mod.id); at == chosen.size()) {
            chosen.push_back(mod);
        } else if (!same_folder(chosen[at].dir, mod.dir)) {
            throw formats::FormatError("two mods are called " + mod.id + ": " + utf8(chosen[at].dir) + " and " +
                                       utf8(mod.dir));
        }
    };
    // By id, or by the folder's name; null if there is none.
    const auto find_installed = [&](std::string_view name, bool folders) -> const ModInfo* {
        const ModInfo* found = nullptr;
        for (const ModInfo& mod : installed) {
            if (mod.id != lower(name) && !(folders && formats::iequals(utf8(mod.dir.filename()), name))) {
                continue;
            }
            if (found) {
                throw formats::FormatError("two mods are called " + std::string(name) + ": " + utf8(found->dir) +
                                           " and " + utf8(mod.dir) + " (give the folder's path)");
            }
            found = &mod;
        }
        return found;
    };
    for (const std::string& name : wanted) {
        fs::path path = from_utf8(name);
        std::error_code ec;
        // One from where the program was started, if it is more than a name.
        if (path.is_relative() && path.has_parent_path() && fs::is_directory(path, ec)) {
            path = fs::absolute(path, ec).lexically_normal();
        }
        if (path.is_absolute() && fs::is_directory(path, ec)) {
            const auto known = std::find_if(installed.begin(), installed.end(),
                                            [&](const ModInfo& m) { return same_folder(m.dir, path); });
            choose(known != installed.end() ? *known : read_mod(path));
            continue;
        }
        // The game's own folder is no mod: -game Vampire plays the game.
        if (content && formats::iequals(utf8(content->filename()), name)) {
            continue;
        }
        const ModInfo* mod = find_installed(name, true);
        if (!mod) {
            std::string found;
            for (const ModInfo& m : installed) {
                found += (found.empty() ? " (found: " : ", ") + m.id;
            }
            throw formats::FormatError("mod not found: " + name + (found.empty() ? "" : found + ")"));
        }
        choose(*mod);
    }
    for (std::size_t i = 0; i < chosen.size(); ++i) { // Grows as it goes.
        const ModInfo mod = chosen[i];
        for (const ModInfo::Need& need : mod.needs) {
            if (position(need.id) == chosen.size()) {
                const ModInfo* found = find_installed(need.id, false);
                if (!found) {
                    throw formats::FormatError(mod.id + " needs the mod " + need.id +
                                               (need.version.empty() ? "" : " " + need.version) +
                                               ", which is not installed");
                }
                choose(*found);
                out.notes.push_back(need.id + " is added: " + mod.id + " needs it");
            }
            const ModInfo& has = chosen[position(need.id)];
            if (need.version.empty()) {
                continue;
            }
            if (has.version.empty()) {
                out.notes.push_back(mod.id + " needs " + need.id + " " + need.version + " or later; " + need.id +
                                    " does not say its version");
            } else if (compare_versions(has.version, need.version) < 0) {
                throw formats::FormatError(mod.id + " needs " + need.id + " " + need.version + " or later, not " +
                                           has.version);
            }
        }
    }
    for (const ModInfo& mod : chosen) {
        for (const std::string& other : mod.conflicts) {
            if (other != mod.id && position(other) != chosen.size()) {
                throw formats::FormatError(mod.id + " cannot be played with " + other);
            }
        }
    }

    // Each after those it needs or follows, otherwise as asked.
    enum class State { Waiting, Placing, Placed };
    std::vector<State> state(chosen.size(), State::Waiting);
    std::vector<std::string> path;
    const std::function<void(std::size_t)> place = [&](std::size_t i) {
        if (state[i] == State::Placed) {
            return;
        }
        path.push_back(chosen[i].id);
        if (state[i] == State::Placing) {
            std::string circle;
            for (auto it = std::find(path.begin(), path.end(), chosen[i].id); it != path.end(); ++it) {
                circle += (circle.empty() ? "" : " after ") + *it;
            }
            throw formats::FormatError("mods load after each other in a circle: " + circle);
        }
        state[i] = State::Placing;
        for (const ModInfo::Need& need : chosen[i].needs) {
            place(position(need.id));
        }
        for (const std::string& other : chosen[i].after) {
            if (const std::size_t at = position(other); at != chosen.size()) {
                place(at);
            }
        }
        state[i] = State::Placed;
        path.pop_back();
        out.mods.push_back(chosen[i]);
    };
    for (std::size_t i = 0; i < chosen.size(); ++i) {
        place(i);
    }
    note_losses(out);
    return out;
}

int compare_versions(std::string_view a, std::string_view b) {
    const auto next = [](std::string_view& s) {
        std::uint64_t n = 0;
        const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
        (void)end;
        const std::size_t dot = s.find('.');
        s = dot == std::string_view::npos ? std::string_view() : s.substr(dot + 1);
        return ec == std::errc() ? n : 0;
    };
    while (!a.empty() || !b.empty()) {
        const std::uint64_t x = next(a), y = next(b);
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

std::string unnamed_set(const std::vector<ModInfo>& mods) {
    std::string out;
    std::uint32_t hash = 2166136261u; // FNV-1a.
    for (const ModInfo& mod : mods) {
        out += "+" + mod.id;
    }
    bool plain = out.size() <= 80;
    for (char& c : out) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
        // A folder's name can be anything the file system takes, but may not
        // end with a dot or a space here.
        if (const std::string one(1, c); c != '+' && c != ' ' && !valid_id(one)) {
            c = '_';
            plain = false;
        }
    }
    if (plain && (out.empty() || (out.back() != '.' && out.back() != ' '))) {
        return out;
    }
    char tail[12];
    std::snprintf(tail, sizeof(tail), "~%08x", hash);
    return out.substr(0, 80) + tail;
}

bool valid_set_name(std::string_view name) {
    const auto edge = [](char c) { return c == ' ' || c == '.'; };
    return !name.empty() && name.size() <= 80 && !edge(name.front()) && !edge(name.back()) &&
           std::all_of(name.begin(), name.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' ||
                      c == '-' || c == '_' || c == '.';
           });
}

std::vector<std::string> read_mod_set(const fs::path& set_dir) {
    const auto text = read_text(set_dir / "set.txt");
    const auto root = text ? formats::read_state_tree(*text) : std::nullopt;
    if (!root || root->key != "ModSet") {
        std::string found;
        std::error_code ec;
        for (const auto& item : fs::directory_iterator(set_dir.parent_path(), ec)) {
            // The named ones: "+a+b" is not to be asked for by name.
            if (std::error_code each; valid_set_name(utf8(item.path().filename())) && fs::exists(item.path() / "set.txt", each)) {
                found += (found.empty() ? " (found: " : ", ") + utf8(item.path().filename());
            }
        }
        throw formats::FormatError("no mod set " + utf8(set_dir.filename()) + (found.empty() ? "" : found + ")"));
    }
    std::vector<std::string> out;
    for (const formats::KvNode& n : root->children) {
        if (!n.is_block && n.key == "mod") {
            out.push_back(n.value);
        }
    }
    return out;
}

std::string played_folder_of(const std::vector<std::string>& set_mods, const std::vector<ModInfo>& known) {
    std::string last;
    for (std::size_t i = set_mods.size(); i-- > 0;) {
        const std::string& asked = set_mods[i];
        const fs::path as_path(asked);
        const ModInfo* mod = nullptr;
        for (const ModInfo& m : known) {
            std::error_code ec;
            if (m.id == lower(asked) || (as_path.is_absolute() && fs::equivalent(m.dir, as_path, ec))) {
                mod = &m;
                break;
            }
        }
        const std::string folder = lower(utf8(mod ? mod->dir.filename() : as_path.filename()));
        if (!mod || mod->legacy()) {
            return folder;
        }
        if (last.empty()) {
            last = folder;
        }
    }
    return last;
}

bool write_mod_set(const fs::path& set_dir, const std::vector<ModInfo>& mods) {
    formats::KvNode root;
    root.key = "ModSet";
    root.is_block = true;
    for (const ModInfo& mod : mods) {
        std::error_code ec;
        formats::add_value(root, "mod", mod.installed ? mod.id : utf8(fs::absolute(mod.dir, ec)));
    }
    std::error_code ec;
    fs::create_directories(set_dir, ec);
    std::ofstream out(set_dir / "set.txt", std::ios::binary);
    out << formats::write_state_tree(root);
    return static_cast<bool>(out);
}

} // namespace openbl::vfs
