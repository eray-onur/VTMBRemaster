#include "openbl/vfs/mod_changes.hpp"

#include "openbl/formats/path.hpp"

#include <chrono>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace openbl::vfs {

namespace fs = std::filesystem;

namespace {

std::string read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Beside it first, so that the other program never reads half of it.
void write_file(const fs::path& file, const std::string& text) {
    fs::path fresh = file;
    fresh += ".new";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out << text;
    }
    fs::rename(fresh, file, ec);
}

fs::path answers(fs::path file) { return file += ".answer"; }

} // namespace

FolderFiles folder_files(const std::vector<ModInfo>& mods) {
    FolderFiles out;
    for (const ModInfo& mod : mods) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(mod.dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code gone;
            if (it->is_regular_file(gone)) {
                const auto size = it->file_size(gone);
                const auto time = it->last_write_time(gone);
                if (!gone) {
                    out[it->path()] = {size, time};
                }
            }
        }
    }
    return out;
}

std::vector<std::string> changed_files(const std::vector<ModInfo>& mods, const FolderFiles& before, const FolderFiles& now) {
    std::set<std::string> out;
    const auto add = [&](const fs::path& file) {
        for (const ModInfo& mod : mods) {
            const fs::path rel = file.lexically_relative(mod.dir);
            if (rel.empty() || *rel.begin() == "..") {
                continue;
            }
            const std::u8string name = rel.generic_u8string();
            std::string path = formats::normalize_game_path(std::string(name.begin(), name.end()));
            constexpr std::string_view kPatches = "patches/";
            if (path.starts_with(kPatches)) {
                path.erase(0, kPatches.size());
            }
            out.insert(path);
        }
    };
    for (const auto& [file, state] : now) {
        const auto it = before.find(file);
        if (it == before.end() || it->second != state) {
            add(file);
        }
    }
    for (const auto& [file, _] : before) {
        if (!now.contains(file)) {
            add(file);
        }
    }
    return {out.begin(), out.end()};
}

void ChangeLine::ask() {
    const std::string last = number_.empty() ? asked() : number_;
    do {
        number_ = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    } while (number_ == last);
    write_file(file_, number_ + "\n");
}

std::optional<ChangeLine::Answer> ChangeLine::answer() const {
    const std::string text = read_file(answers(file_));
    const std::string head = number_ + (text.starts_with(number_ + " done\n") ? " done\n" : " waits\n");
    if (number_.empty() || !text.starts_with(head)) {
        return std::nullopt;
    }
    return Answer{head.ends_with("done\n"), text.substr(head.size())};
}

std::string ChangeLine::asked() const {
    const std::string text = read_file(file_);
    return text.substr(0, text.find_first_of("\r\n"));
}

void ChangeLine::reply(const std::string& number, bool done, const std::string& text) const {
    write_file(answers(file_), number + (done ? " done\n" : " waits\n") + text);
}

} // namespace openbl::vfs
