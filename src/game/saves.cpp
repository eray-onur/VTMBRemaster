#include "openbl/game/saves.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/sav.hpp"
#include "openbl/formats/state_tree.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>

namespace openbl::game {

std::optional<SaveRefusal> save_refusal(const PlayerHeld& held) {
    // The engine shows the infobar message of the reason it was given
    // (engine.dll 0x200957f0): its number is also its line's. Fixed: the
    // shipped lines of the two NoSave_Cutscene types are the wrong way round
    // (70, a cutscene's, is "... while frenzying"), docs/ORIGINAL_ISSUES.md.
    if (held.talking) {
        return SaveRefusal{"NoSave_Dialog", 66};
    }
    if (held.grappling) {
        return SaveRefusal{"NoSave_Grappling", 67};
    }
    if (held.in_use) {
        return SaveRefusal{"NoSave_Using", 68};
    }
    if (held.frenzying) {
        return SaveRefusal{"NoSave_Cutscene", 70};
    }
    if (held.cutscene) {
        return SaveRefusal{"NoSave_Cutscene", 71};
    }
    if (held.window) {
        return SaveRefusal{"Cannot_Save_Game", 55};
    }
    if (held.dead) {
        return SaveRefusal{"NoSave_Dead", 69};
    }
    return std::nullopt;
}

namespace {

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trim(std::string_view s) {
    const auto b = s.find_first_not_of(" \t");
    const auto e = s.find_last_not_of(" \t");
    return b == std::string_view::npos ? std::string() : std::string(s.substr(b, e - b + 1));
}

// As the C library's asctime, without the newline: "Mon Oct 12 16:06:19 2026".
std::string stamp_of(std::filesystem::file_time_type t) {
    const auto system = std::chrono::clock_cast<std::chrono::system_clock>(t);
    const std::time_t tt = std::chrono::system_clock::to_time_t(system);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &tt);
#else
    localtime_r(&tt, &local);
#endif
    char text[64];
    std::strftime(text, sizeof(text), "%a %b %d %H:%M:%S %Y", &local);
    return text;
}

} // namespace

std::map<std::string, std::string> map_titles(const vfs::GameFileSystem& files) {
    std::map<std::string, std::string> out;
    const auto data = files.read("vdata/system/MapNames_Localized.txt");
    if (!data) {
        return out;
    }
    const auto doc = formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()),
                                              {.escaped_quotes = true});
    for (const auto& root : doc.roots) {
        for (const auto& entry : root.children) {
            if (!entry.is_block) {
                out[lower(entry.key)] = entry.value;
            }
        }
    }
    return out;
}

std::vector<SaveSummary> list_saves(const std::filesystem::path& dir,
                                    const std::map<std::string, std::string>& titles) {
    std::vector<SaveSummary> out;
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(dir, ec)) {
        const std::string ext = lower(file.path().extension().string());
        if (!file.is_regular_file() || (ext != ".sav" && ext != ".oblsave")) {
            continue;
        }
        std::ifstream in(file.path(), std::ios::binary);
        const std::vector<char> raw{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        SaveSummary s;
        if (ext == ".oblsave") {
            // OpenBL's: the header's title, map and play time.
            const auto root = formats::read_state_tree(std::string_view(raw.data(), raw.size()));
            if (!root || root->key != "OpenBLSave") {
                continue;
            }
            s.openbl = true;
            s.mods_known = formats::block_of(*root, "mods") != nullptr;
            s.name = std::string(formats::value_of(*root, "title"));
            const std::string map(formats::value_of(*root, "map"));
            const auto title = titles.find(lower(map));
            s.map = title != titles.end() ? title->second : map;
            s.elapsed = elapsed_text(formats::number_of(*root, "play_time"));
            s.path = file.path();
            s.written = file.last_write_time();
            s.stamp = stamp_of(s.written);
            out.push_back(std::move(s));
            continue;
        }
        try {
            const auto save = formats::parse_sav(std::as_bytes(std::span(raw.data(), raw.size())));
            if (const auto* f = save.field("userName")) {
                s.name = f->as_string();
            }
            std::string map;
            if (const auto* f = save.field("mapName")) {
                map = f->as_string();
            }
            const auto title = titles.find(lower(map));
            s.map = title != titles.end() ? title->second : map;
            // "maps/hw_hub_1.bsp    ...    00:57": the play time is the last word.
            if (const auto* f = save.field("comment")) {
                const std::string comment = trim(f->as_string());
                const auto space = comment.find_last_of(" \t");
                s.elapsed = space == std::string::npos ? std::string() : comment.substr(space + 1);
            }
        } catch (const std::exception&) {
            continue;
        }
        s.path = file.path();
        s.written = file.last_write_time();
        s.stamp = stamp_of(s.written);
        out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end(), [](const SaveSummary& a, const SaveSummary& b) { return a.written > b.written; });
    return out;
}

std::vector<SaveSummary> list_saves(const std::vector<std::filesystem::path>& dirs,
                                    const std::map<std::string, std::string>& titles) {
    std::vector<SaveSummary> out;
    for (const auto& dir : dirs) {
        auto some = list_saves(dir, titles);
        out.insert(out.end(), std::make_move_iterator(some.begin()), std::make_move_iterator(some.end()));
    }
    std::stable_sort(out.begin(), out.end(), [](const SaveSummary& a, const SaveSummary& b) { return a.written > b.written; });
    return out;
}

std::vector<SaveSummary> list_saves(const std::vector<std::filesystem::path>& dirs, const std::filesystem::path& shared,
                                    const std::map<std::string, std::string>& titles) {
    std::vector<SaveSummary> out = list_saves(dirs, titles);
    if (std::find(dirs.begin(), dirs.end(), shared) != dirs.end()) {
        return out;
    }
    for (SaveSummary& s : list_saves(shared, titles)) {
        if (s.openbl && !s.mods_known) {
            out.push_back(std::move(s));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const SaveSummary& a, const SaveSummary& b) { return a.written > b.written; });
    return out;
}

std::vector<std::string> saved_mod_changes(const formats::KvNode& save, const std::vector<vfs::ModInfo>& now) {
    std::vector<std::string> out;
    const formats::KvNode* saved = formats::block_of(save, "mods");
    if (!saved) {
        return out;
    }
    const auto version = [](const std::string& v) { return v.empty() ? std::string() : " " + v; };
    std::vector<std::string> before, after; // Those in both, in each one's order.
    for (const formats::KvNode& was : saved->children) {
        const auto it = std::find_if(now.begin(), now.end(), [&](const vfs::ModInfo& m) { return m.id == was.key; });
        if (it == now.end()) {
            out.push_back("without " + was.key + version(was.value));
            continue;
        }
        before.push_back(was.key);
        if (it->version != was.value) {
            out.push_back(was.key + version(it->version) + " in place of" +
                          (was.value.empty() ? " an unknown version" : version(was.value)));
        }
    }
    for (const vfs::ModInfo& mod : now) {
        if (std::find(before.begin(), before.end(), mod.id) != before.end()) {
            after.push_back(mod.id);
        } else {
            out.push_back("with " + mod.id + version(mod.version) + " added");
        }
    }
    if (before != after) {
        out.push_back("in another load order");
    }
    return out;
}

int compare_saves(const SaveSummary& a, const SaveSummary& b, SaveColumn column) {
    if (column == SaveColumn::Stamp) {
        return a.written > b.written ? -1 : a.written < b.written ? 1 : 0;
    }
    const std::string& x = column == SaveColumn::Name ? a.name : column == SaveColumn::Map ? a.map : a.elapsed;
    const std::string& y = column == SaveColumn::Name ? b.name : column == SaveColumn::Map ? b.map : b.elapsed;
    const std::string lx = lower(x), ly = lower(y);
    return lx < ly ? -1 : lx > ly ? 1 : 0;
}

std::string elapsed_text(double seconds) {
    const long total = static_cast<long>(std::max(seconds, 0.0));
    char text[32];
    std::snprintf(text, sizeof(text), "%02ld:%02ld", total / 60, total % 60);
    return text;
}

void roll_saves(const std::filesystem::path& dir, const std::string& name, int keep) {
    const auto numbered = [&](int n) {
        char number[16] = "";
        if (n > 0) {
            std::snprintf(number, sizeof(number), "%02d", n);
        }
        return dir / (name + number + ".oblsave");
    };
    std::error_code ec;
    for (int n = keep; n > 0; --n) {
        if (std::filesystem::exists(numbered(n - 1), ec)) {
            std::filesystem::rename(numbered(n - 1), numbered(n), ec); // (Over the one there.)
        }
    }
}

std::filesystem::path new_save_path(const std::filesystem::path& dir) {
    for (int n = 0;; ++n) {
        char name[32];
        std::snprintf(name, sizeof(name), "Vampire-%03d.oblsave", n);
        if (std::error_code ec; !std::filesystem::exists(dir / name, ec)) {
            return dir / name;
        }
    }
}

} // namespace openbl::game
