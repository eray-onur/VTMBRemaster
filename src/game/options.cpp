#include "openbl/game/options.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>

namespace openbl::game {

namespace {

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// The quoted (or bare) words of a line: "+forward"  "Move forward".
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < line.size()) {
        if (std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        } else if (line[i] == '"') {
            const auto end = line.find('"', i + 1);
            out.push_back(line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1));
            i = end == std::string::npos ? line.size() : end + 1;
        } else if (line.compare(i, 2, "//") == 0) {
            break;
        } else {
            std::size_t end = i;
            while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end]))) {
                ++end;
            }
            out.push_back(line.substr(i, end - i));
            i = end;
        }
    }
    return out;
}

std::vector<std::vector<std::string>> lines_of(const vfs::GameFileSystem& files, const std::string& path) {
    std::vector<std::vector<std::string>> out;
    const auto data = files.read(path);
    if (!data) {
        return out;
    }
    std::istringstream in(std::string(reinterpret_cast<const char*>(data->data()), data->size()));
    std::string line;
    while (std::getline(in, line)) {
        if (auto w = words(line); !w.empty()) {
            out.push_back(std::move(w));
        }
    }
    return out;
}

} // namespace

std::vector<KeyBinding> key_bindings(const vfs::GameFileSystem& files) {
    std::vector<KeyBinding> out;
    for (const auto& w : lines_of(files, "scripts/kb_act.lst")) {
        if (w.size() >= 2) {
            out.push_back({w[0], w[1], {}, {}});
        }
    }
    // Key numbers (scripts/kb_keys.lst: number, name, ...): the menu lists an
    // action's keys from the highest number down (UPARROW before w, a
    // before the comma), as if each key it meets in order pushed the one
    // before it to Alternate.
    std::map<std::string, int, std::less<>> numbers;
    for (const auto& w : lines_of(files, "scripts/kb_keys.lst")) {
        if (w.size() >= 2) {
            numbers.emplace(lower(w[1]), std::atoi(w[0].c_str()));
        }
    }
    std::map<std::string, std::vector<std::pair<int, std::string>>> keys;
    for (const auto& w : lines_of(files, "cfg/default.cfg")) {
        if (w.size() >= 3 && w[0] == "bind") {
            const auto n = numbers.find(lower(w[1]));
            keys[w[2]].emplace_back(n == numbers.end() ? 0 : n->second, w[1]);
        }
    }
    for (KeyBinding& b : out) {
        auto& k = keys[b.command];
        std::stable_sort(k.begin(), k.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        if (!k.empty()) {
            b.key = k[0].second;
        }
        if (k.size() > 1) {
            b.alternate = k[1].second;
        }
    }
    return out;
}

} // namespace openbl::game
