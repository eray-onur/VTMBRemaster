#include "openbl/vfs/mod_settings.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace openbl::vfs {

namespace {

constexpr std::string_view kPath = "openbl/settings.txt";

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::optional<double> number_in(std::string_view text) {
    const std::string s(text);
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    return !s.empty() && *end == '\0' && std::isfinite(v) ? std::optional(v) : std::nullopt;
}

std::string text_of(double v) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

} // namespace

std::string ModSetting::valid(std::string_view text) const {
    switch (kind) {
    case Kind::Switch:
        return number_in(text).value_or(0) != 0 ? "1" : "0";
    case Kind::Number: {
        const auto v = number_in(text);
        if (!v) {
            return standard;
        }
        return text_of(std::clamp(min + std::round((std::clamp(*v, min, max) - min) / step) * step, min, max));
    }
    case Kind::Choice:
        for (const Option& o : options) {
            if (formats::iequals(o.value, text)) {
                return o.value;
            }
        }
        return standard;
    case Kind::Key: {
        const bool good = !text.empty() && text.size() <= 24 && std::none_of(text.begin(), text.end(), [](char c) {
            return static_cast<unsigned char>(c) <= ' ' || c == '"';
        });
        return good ? std::string(text) : standard;
    }
    }
    return standard;
}

std::string ModSetting::shown(std::string_view value) const {
    if (kind == Kind::Switch) {
        return value == "1" ? "On" : "Off";
    }
    for (const Option& o : options) {
        if (o.value == value) {
            return o.name;
        }
    }
    if (kind == Kind::Key) {
        std::string out(value);
        std::transform(out.begin(), out.end(), out.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
        return out;
    }
    return std::string(value);
}

std::string ModSetting::next(std::string_view value, int steps) const {
    if (kind == Kind::Switch) {
        return value == "1" ? "0" : "1";
    }
    if (kind == Kind::Number) {
        return valid(text_of(number_in(value).value_or(min) + steps * step));
    }
    if (kind == Kind::Key) {
        return std::string(value);
    }
    const auto count = static_cast<int>(options.size());
    const auto at = static_cast<int>(
        std::find_if(options.begin(), options.end(), [&](const Option& o) { return o.value == value; }) - options.begin());
    return options[static_cast<std::size_t>((((at + steps) % count) + count) % count)].value;
}

ModSettings::ModSettings(const GameFileSystem& files, std::vector<ModFileProblem>* problems) {
    for (std::size_t mod = 0; mod < files.mods().size(); ++mod) {
        const auto data = files.read_own(mod, kPath);
        if (!data) {
            continue;
        }
        const auto wrong = [&](std::size_t line, std::string message) {
            if (problems) {
                problems->push_back({mod, std::string(kPath), line, std::move(message)});
            }
        };
        const auto doc =
            formats::parse_keyvalues(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
        for (const auto& d : doc.diagnostics) {
            wrong(d.line, d.message);
        }
        const auto root = std::find_if(doc.roots.begin(), doc.roots.end(), [](const formats::KvNode& n) {
            return n.is_block && formats::iequals(n.key, "Settings");
        });
        if (root == doc.roots.end()) {
            wrong(0, "no \"Settings\" block");
            continue;
        }
        Group group{files.mods()[mod].id, files.mods()[mod].name, {}};
        for (const formats::KvNode& n : root->children) {
            const auto text = [&](std::string_view key) {
                const formats::KvNode* v = n.find(key);
                return v && !v->is_block ? v->value : std::string();
            };
            if (!n.is_block) {
                wrong(n.line, "\"" + n.key + "\" is no setting: it needs a block");
                continue;
            }
            ModSetting s;
            s.key = lower(n.key);
            s.name = text("name").empty() ? n.key : text("name");
            s.help = text("help");
            const std::string type = lower(text("type"));
            const std::string standard = text("default");
            if (std::any_of(group.settings.begin(), group.settings.end(), [&](const ModSetting& o) { return o.key == s.key; })) {
                wrong(n.line, "two settings called " + n.key);
                continue;
            }
            if (type == "switch") {
                s.kind = ModSetting::Kind::Switch;
            } else if (type == "number") {
                s.kind = ModSetting::Kind::Number;
                const auto lo = number_in(text("min")), hi = number_in(text("max"));
                if (!lo || !hi || *lo >= *hi) {
                    wrong(n.line, n.key + ": a number needs \"min\" and \"max\", the first the smaller");
                    continue;
                }
                s.min = *lo;
                s.max = *hi;
                s.step = number_in(text("step")).value_or(1.0);
                if (s.step <= 0) {
                    wrong(n.line, n.key + ": \"step\" is not above 0");
                    s.step = 1;
                }
            } else if (type == "choice") {
                s.kind = ModSetting::Kind::Choice;
                if (const formats::KvNode* options = n.find("options")) {
                    for (const formats::KvNode& o : options->children) {
                        if (!o.is_block) {
                            s.options.push_back({o.key, o.value.empty() ? o.key : o.value});
                        }
                    }
                }
                if (s.options.empty()) {
                    wrong(n.line, n.key + ": a choice needs \"options\"");
                    continue;
                }
            } else if (type == "key") {
                s.kind = ModSetting::Kind::Key;
                if (s.valid(standard).empty()) {
                    wrong(n.line, n.key + ": a key needs a \"default\": \"j\", \"F6\"");
                    continue;
                }
                s.standard = s.valid(standard);
                group.settings.push_back(std::move(s));
                continue;
            } else {
                wrong(n.line, n.key + ": \"type\" is \"" + type + "\", not switch, number, choice or key");
                continue;
            }
            s.standard = s.kind == ModSetting::Kind::Choice   ? s.options.front().value
                         : s.kind == ModSetting::Kind::Number ? text_of(s.min)
                                                              : "0";
            if (!standard.empty()) {
                s.standard = s.valid(standard);
                const auto meant = number_in(standard), is = number_in(s.standard);
                if (s.kind == ModSetting::Kind::Choice ? !formats::iequals(s.standard, standard) : meant != is) {
                    wrong(n.line, n.key + ": \"default\" is \"" + standard + "\", which it cannot be");
                }
            }
            group.settings.push_back(std::move(s));
        }
        if (!group.settings.empty()) {
            groups_.push_back(std::move(group));
        }
    }
}

const ModSetting* ModSettings::find(std::string_view mod, std::string_view key) const {
    for (const Group& g : groups_) {
        if (formats::iequals(g.mod, mod)) {
            for (const ModSetting& s : g.settings) {
                if (formats::iequals(s.key, key)) {
                    return &s;
                }
            }
        }
    }
    return nullptr;
}

std::optional<std::string> ModSettings::value(std::string_view mod, std::string_view key) const {
    const ModSetting* s = find(mod, key);
    if (!s) {
        return std::nullopt;
    }
    if (const auto m = values_.find(lower(mod)); m != values_.end()) {
        if (const auto v = m->second.find(s->key); v != m->second.end()) {
            return s->valid(v->second);
        }
    }
    return s->standard;
}

std::optional<double> ModSettings::number(std::string_view mod, std::string_view key) const {
    const auto v = value(mod, key);
    return v ? std::optional(number_in(*v).value_or(0)) : std::nullopt;
}

void ModSettings::set(std::string_view mod, std::string_view key, std::string_view value) {
    if (const ModSetting* s = find(mod, key)) {
        // One set back to its standard follows the mod's, should that change.
        const std::string v = s->valid(value);
        if (v == s->standard) {
            values_[lower(mod)].erase(s->key);
        } else {
            values_[lower(mod)][s->key] = v;
        }
    }
}

void ModSettings::set_standard() {
    for (const Group& g : groups_) {
        values_.erase(lower(g.mod));
    }
}

void ModSettings::read(const std::filesystem::path& file) {
    values_.clear();
    std::ifstream in(file, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto root = formats::read_state_tree(text);
    if (!root || root->key != "ModSettings") {
        return;
    }
    for (const formats::KvNode& mod : root->children) {
        for (const formats::KvNode& v : mod.children) {
            if (!v.is_block) {
                values_[mod.key][v.key] = v.value;
            }
        }
    }
}

bool ModSettings::write(const std::filesystem::path& file) const {
    formats::KvNode root;
    root.key = "ModSettings";
    root.is_block = true;
    for (const auto& [mod, values] : values_) {
        if (!values.empty()) {
            formats::KvNode& block = formats::add_block(root, mod);
            for (const auto& [key, value] : values) {
                formats::add_value(block, key, value);
            }
        }
    }
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << formats::write_state_tree(root);
    return static_cast<bool>(out);
}

} // namespace openbl::vfs
