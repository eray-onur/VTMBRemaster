#include "openbl/modding/project.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/modding/mod_patches.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <stdexcept>
#include <system_error>

namespace openbl::modding {

namespace fs = std::filesystem;

namespace {

std::optional<std::string> read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

fs::path from_utf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string utf8(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

std::string manifest_text(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        out += c == '"' ? '\'' : c == '\r' || c == '\n' ? ' ' : c; // The manifest has no escapes.
    }
    return out + "\"";
}

bool within(const fs::path& file, const fs::path& dir) {
    std::error_code ec;
    const fs::path rel = fs::weakly_canonical(file, ec).lexically_relative(fs::weakly_canonical(dir, ec));
    return !rel.empty() && *rel.begin() != "..";
}

} // namespace

fs::path create_mod(const fs::path& mods_dir, const NewMod& mod) {
    const bool fits = !mod.id.empty() && mod.id.front() != '.' && mod.id.back() != '.' &&
                      std::all_of(mod.id.begin(), mod.id.end(), [](char c) {
                          return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
                      });
    if (!fits) {
        throw formats::FormatError("a mod's id is of small letters, digits, '.', '_' and '-', and does not start or end with '.'");
    }
    const fs::path dir = mods_dir / from_utf8(mod.id);
    std::error_code ec;
    if (fs::exists(dir, ec)) {
        throw formats::FormatError("there is a mod " + mod.id + " already");
    }
    std::string text = "\"Mod\"\n{\n\t\"id\"          " + manifest_text(mod.id) + "\n\t\"format\"      " + manifest_text(vfs::kModFormat) +
                       "\n\t\"name\"        " + manifest_text(mod.name.empty() ? mod.id : mod.name) + "\n\t\"version\"     \"1.0\"\n";
    if (!mod.author.empty()) {
        text += "\t\"author\"      " + manifest_text(mod.author) + "\n";
    }
    if (!mod.description.empty()) {
        text += "\t\"description\" " + manifest_text(mod.description) + "\n";
    }
    if (!mod.needs.empty()) {
        text += "\t\"needs\"\n\t{\n";
        for (const std::string& id : mod.needs) {
            text += "\t\t" + manifest_text(id) + " \"\"\n";
        }
        text += "\t}\n";
    }
    text += "}\n";
    fs::create_directories(dir);
    std::ofstream out(dir / vfs::kModManifest, std::ios::binary);
    out << text;
    out.close();
    if (!out) {
        throw formats::FormatError("cannot write " + utf8(dir / vfs::kModManifest));
    }
    return dir;
}

ModProject::ModProject(const fs::path& game_dir, const fs::path& user_mods, const std::string& mod) {
    const vfs::ModOrder order = vfs::resolve_mods(game_dir, user_mods, {mod});
    if (order.mods.empty()) {
        throw formats::FormatError("not a mod: " + mod);
    }
    std::vector<std::string> folders;
    for (const auto& m : order.mods) {
        folders.push_back(utf8(m.dir));
    }
    mod_ = order.mods.back();
    with_ = std::make_unique<vfs::GameFileSystem>(game_dir, folders);
    folders.pop_back();
    base_ = std::make_unique<vfs::GameFileSystem>(game_dir, folders);
    editable_ = !within(mod_.dir, base_->content_dir().parent_path());
}

std::optional<ModProject::Kind> ModProject::kind_of(std::string_view path) {
    if (path.starts_with("dlg/") && path.ends_with(".dlg")) {
        return Kind::Dialogue;
    }
    if (path.starts_with("python/") && path.ends_with(".py")) {
        return Kind::Script;
    }
    return patchable(std::string(path)) ? std::optional(Kind::Table) : std::nullopt;
}

fs::path ModProject::own(const std::string& path) const { return mod_.dir / from_utf8(path); }
fs::path ModProject::own_patch(const std::string& path) const { return mod_.dir / "patches" / from_utf8(path); }

std::vector<ModProject::File> ModProject::files() const {
    std::map<std::string, State> found;
    for (const std::string& path : with_->list_files()) {
        if (kind_of(path)) {
            found.emplace(path, State::Game);
        }
    }
    // What was saved since it was opened.
    const auto look = [&](const fs::path& dir) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                const std::string path = formats::normalize_game_path(utf8(it->path().lexically_relative(dir)));
                if (kind_of(path)) {
                    found.emplace(path, State::Game);
                }
            }
        }
    };
    for (const char* top : {"vdata", "dlg", "python"}) {
        std::error_code ec;
        const fs::path dir = mod_.dir / top;
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                const std::string path = formats::normalize_game_path(utf8(it->path().lexically_relative(mod_.dir)));
                if (kind_of(path)) {
                    found.emplace(path, State::Game);
                }
            }
        }
    }
    look(mod_.dir / "patches");
    std::vector<File> out;
    for (const auto& [path, _] : found) {
        const State s = state(path);
        if (s == State::Game && !base_->exists(path)) {
            continue; // Reverted since.
        }
        out.push_back({path, *kind_of(path), s});
    }
    return out;
}

ModProject::State ModProject::state(const std::string& path) const {
    std::error_code ec;
    const auto packed = with_->source_of(path);
    const bool in_pack = packed && packed->kind == vfs::GameFileSystem::Source::Kind::Archive && within(packed->file, mod_.dir);
    if (fs::is_regular_file(own(path), ec) || in_pack) {
        return base_->exists(path) ? State::Whole : State::New;
    }
    return fs::is_regular_file(own_patch(path), ec) ? State::Patched : State::Game;
}

std::optional<std::string> ModProject::base_text(const std::string& path) const {
    const auto data = base_->read(path);
    return data ? std::optional(std::string(reinterpret_cast<const char*>(data->data()), data->size())) : std::nullopt;
}

std::optional<std::vector<std::byte>> ModProject::read(const std::string& path) const {
    if (const auto fresh = read_file(own(path))) { // Perhaps put there since the mod was opened.
        const auto bytes = std::as_bytes(std::span(*fresh));
        return std::vector<std::byte>(bytes.begin(), bytes.end());
    }
    auto data = with_->read(path);
    if (!data) {
        return std::nullopt;
    }
    return std::vector<std::byte>(data->begin(), data->end());
}

bool ModProject::exists(const std::string& path) const {
    std::error_code ec;
    return fs::is_regular_file(own(path), ec) || with_->exists(path);
}

std::string ModProject::patch(const std::string& path) const { return read_file(own_patch(path)).value_or(""); }

std::optional<std::string> ModProject::text(const std::string& path) const {
    std::optional<std::string> whole = read_file(own(path));
    if (!whole && state(path) != State::Game && state(path) != State::Patched) {
        const auto data = with_->read(path); // In its pack.
        whole = data ? std::optional(std::string(reinterpret_cast<const char*>(data->data()), data->size())) : std::nullopt;
    }
    if (!whole) {
        whole = base_text(path);
    }
    const std::string changes = patch(path);
    if (!whole || changes.empty()) {
        return whole;
    }
    switch (*kind_of(path)) {
    case Kind::Table: {
        formats::KvPatchedText t(std::move(*whole));
        t.apply(changes, 0);
        return t.text();
    }
    case Kind::Dialogue: {
        formats::DlgPatchedText t(std::move(*whole));
        t.apply(changes, 0);
        return t.text();
    }
    case Kind::Script:
        break;
    }
    return *whole + "\n" + changes;
}

void ModProject::write(const fs::path& file, const std::string& text) const {
    if (!editable_) {
        throw std::runtime_error("this mod is in the game's own folder, which is not written to: make a mod that needs it");
    }
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    // Beside it first, so that a full disk or a crash leaves the old one.
    fs::path fresh = file;
    fresh += ".new";
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) {
            fs::remove(fresh, ec);
            throw std::runtime_error("cannot write " + utf8(file));
        }
    }
    fs::rename(fresh, file, ec);
    if (ec) {
        const std::string why = ec.message();
        fs::remove(fresh, ec);
        throw std::runtime_error("cannot write " + utf8(file) + ": " + why);
    }
}

ModProject::Saved ModProject::save_table(const std::string& path, const std::vector<formats::KvNode>& entries) {
    const std::string wanted = formats::write_keyvalues(entries);
    const State now = state(path);
    if (now == State::Whole || now == State::New) {
        // Its own text with the changes in it keeps its comments.
        const std::string text_now = text(path).value_or("");
        const formats::KvDiff d = formats::diff_keyvalues(text_now, wanted);
        std::string out = wanted;
        if (d.problem.empty()) {
            formats::KvPatchedText t(text_now);
            t.apply(d.patch, 0);
            out = t.text();
        }
        write(own(path), out);
        std::error_code ec;
        fs::remove(own_patch(path), ec); // It is in the text now.
        return {now, {}};
    }
    const auto below = base_text(path);
    if (!below) {
        write(own(path), wanted);
        return {State::New, {}};
    }
    const formats::KvDiff d = formats::diff_keyvalues(*below, wanted);
    if (!d.problem.empty()) {
        write(own(path), wanted);
        std::error_code ec;
        fs::remove(own_patch(path), ec);
        return {State::Whole, d.problem};
    }
    if (d.patch.empty()) {
        revert(path);
        return {State::Game, {}};
    }
    write(own_patch(path), d.patch);
    return {State::Patched, {}};
}

ModProject::Saved ModProject::save_dialogue(const std::string& path, const std::vector<formats::DlgLine>& lines) {
    const std::string wanted = formats::write_dlg(lines);
    const State now = state(path);
    const auto below = base_text(path);
    if (now == State::Whole || now == State::New || !below) {
        std::string out = wanted;
        const std::string text_now = text(path).value_or("");
        if (const formats::DlgDiff d = formats::diff_dlg(text_now, wanted); !text_now.empty() && d.problem.empty()) {
            formats::DlgPatchedText t(text_now); // The rest stays as it is written.
            t.apply(d.patch, 0);
            out = t.text();
        }
        write(own(path), out);
        std::error_code ec;
        fs::remove(own_patch(path), ec);
        return {below ? State::Whole : State::New, {}};
    }
    const formats::DlgDiff d = formats::diff_dlg(*below, wanted);
    if (!d.problem.empty()) {
        write(own(path), wanted);
        std::error_code ec;
        fs::remove(own_patch(path), ec);
        return {State::Whole, d.problem};
    }
    if (d.patch.empty()) {
        revert(path);
        return {State::Game, {}};
    }
    write(own_patch(path), d.patch);
    return {State::Patched, {}};
}

ModProject::Saved ModProject::save_script(const std::string& path, const std::string& text) {
    const State now = state(path);
    if (now == State::Whole || now == State::New || !base_->exists(path)) {
        write(own(path), text);
        return {state(path), {}};
    }
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
        revert(path);
        return {State::Game, {}};
    }
    write(own_patch(path), text);
    return {State::Patched, {}};
}

void ModProject::save_text(const std::string& path, const std::string& text) { write(own(path), text); }

void ModProject::need_format(const std::string& format) {
    if (vfs::compare_versions(mod_.format, format) >= 0) {
        return;
    }
    const fs::path file = mod_.dir / vfs::kModManifest;
    std::string text = read_file(file).value_or("");
    const auto doc = formats::parse_keyvalues(text);
    if (doc.roots.empty() || !doc.roots.front().is_block) {
        throw std::runtime_error("the mod has no " + std::string(vfs::kModManifest) + " to say it needs mod format " + format);
    }
    const formats::KvNode& root = doc.roots.front();
    if (const formats::KvNode* n = root.find("format")) {
        text.replace(n->body_begin, n->body_end - n->body_begin, "\"" + format + "\"");
    } else {
        text.insert(root.body_begin, "\n\t\"format\"      \"" + format + "\"");
    }
    write(file, text);
    mod_.format = format;
}

void ModProject::revert(const std::string& path) {
    if (!editable_) {
        throw std::runtime_error("this mod is in the game's own folder, which is not written to");
    }
    for (const fs::path& file : {own(path), own_patch(path)}) {
        std::error_code ec;
        fs::remove(file, ec);
        if (ec) {
            throw std::runtime_error("cannot remove " + utf8(file) + ": " + ec.message());
        }
        // The folders it was alone in, as far as the mod's.
        for (fs::path dir = file.parent_path(); dir != mod_.dir && fs::is_empty(dir, ec) && !ec; dir = dir.parent_path()) {
            fs::remove(dir, ec);
        }
    }
}

} // namespace openbl::modding
