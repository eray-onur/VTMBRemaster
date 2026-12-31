#include "openbl/modding/project.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/static_props.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/modding/mod_patches.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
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

// A game's file can name another in the game's own encoding, by mistake even
// (the curly quotes in plaster/malkcelldoora.vmt), which is no path in UTF-8.
fs::path from_utf8(std::string_view s) {
    try {
        return fs::path(std::u8string(s.begin(), s.end()));
    } catch (const std::system_error&) {
        const std::string t = formats::cp1252_to_utf8(s);
        return fs::path(std::u8string(t.begin(), t.end()));
    }
}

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

std::string lower_case(std::string s) {
    for (char& c : s) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return s;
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
    game_dir_ = game_dir;
    for (const auto& m : order.mods) {
        folders_.push_back(utf8(m.dir));
    }
    mod_ = order.mods.back();
    with_ = std::make_unique<vfs::GameFileSystem>(game_dir_, folders_);
    std::vector<std::string> below = folders_;
    below.pop_back();
    base_ = std::make_unique<vfs::GameFileSystem>(game_dir_, below);
    editable_ = !mod_.legacy() && !within(mod_.dir, base_->content_dir().parent_path());
}

void ModProject::read_again() { with_ = std::make_unique<vfs::GameFileSystem>(game_dir_, folders_); }

std::string ModProject::named_file(std::string_view value) const {
    const std::string name = formats::normalize_game_path(value);
    if (name.empty()) {
        return {};
    }
    const auto shown = [&](const std::string& path) {
        const auto kind = kind_of(path);
        return kind && exists(path);
    };
    // As it is written; a sound; a picture or a material, with or without
    // its folder and ending; a particle effect.
    std::string bare = name;
    for (const std::string_view end : {".vmt", ".tth", ".vtf"}) {
        if (bare.ends_with(end)) {
            bare.resize(bare.size() - end.size());
        }
    }
    if (bare.starts_with("materials/")) {
        bare.erase(0, 10);
    }
    for (const std::string& path : {name, "sound/" + name, "materials/" + bare + ".vmt", "materials/" + bare + ".tth",
                                    "materials/" + bare + ".vtf", "particles/" + name + ".txt", "particles/" + name + ".tga"}) {
        if (shown(path)) {
            return path;
        }
    }
    return {};
}

std::optional<ModProject::Kind> ModProject::kind_of(std::string_view path) {
    if (path.starts_with("dlg/") && path.ends_with(".dlg")) {
        return Kind::Dialogue;
    }
    if (path.starts_with("python/") && path.ends_with(".py")) {
        return Kind::Script;
    }
    if (path.starts_with("maps/") && path.ends_with(".bsp") && path.find('/', 5) == std::string_view::npos) {
        return Kind::Map;
    }
    if (path.starts_with("models/") && path.ends_with(".mdl")) {
        return Kind::Model;
    }
    if (path.starts_with("materials/") && path.ends_with(".vmt")) {
        return Kind::Material;
    }
    if (((path.ends_with(".tth") || path.ends_with(".vtf")) && path.starts_with("materials/")) || path.ends_with(".tga")) {
        return Kind::Texture;
    }
    if (path.starts_with("particles/") && path.ends_with(".txt")) {
        return Kind::Particle;
    }
    if (path.starts_with("sound/") && (path.ends_with(".wav") || path.ends_with(".mp3"))) {
        return Kind::Sound;
    }
    return patchable(std::string(path)) ? std::optional(Kind::Table) : std::nullopt;
}

fs::path ModProject::own(const std::string& path) const { return mod_.dir / from_utf8(path); }
fs::path ModProject::own_patch(const std::string& path) const {
    // A map's is patches/maps/<map>.ent, the others' are named as their files.
    return kind_of(path) == Kind::Map ? mod_.dir / from_utf8(patch_path(path)) : mod_.dir / "patches" / from_utf8(path);
}

fs::path ModProject::own_props_patch(const std::string& path) const { return mod_.dir / from_utf8(props_patch_path(path)); }

std::vector<ModProject::File> ModProject::files() const {
    // The mod's own as they are on the disk now, with what was saved since it
    // was opened: found in one go, as there are tens of thousands of the game's.
    std::set<std::string> loose, patched;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(mod_.dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unreadable;
        if (it->is_regular_file(unreadable)) {
            constexpr std::string_view kPatches = "patches/";
            const std::string path = formats::normalize_game_path(utf8(it->path().lexically_relative(mod_.dir)));
            if (!path.starts_with(kPatches)) {
                loose.insert(path);
            } else if (path.starts_with("patches/maps/") && path.ends_with(".ent")) {
                patched.insert(path.substr(kPatches.size(), path.size() - kPatches.size() - 4) + ".bsp");
            } else if (path.starts_with("patches/maps/") && path.ends_with(".props")) {
                patched.insert(path.substr(kPatches.size(), path.size() - kPatches.size() - 6) + ".bsp");
            } else {
                patched.insert(path.substr(kPatches.size()));
            }
        }
    }
    std::map<fs::path, bool> packs; // Whether each is the mod's.
    const auto in_pack = [&](const std::string& path) {
        const auto source = with_->source_of(path);
        if (!source || source->kind != vfs::GameFileSystem::Source::Kind::Archive) {
            return false;
        }
        const auto it = packs.find(source->file);
        return it != packs.end() ? it->second : packs.emplace(source->file, within(source->file, mod_.dir)).first->second;
    };
    std::vector<std::string> paths = with_->list_files();
    paths.insert(paths.end(), loose.begin(), loose.end());
    paths.insert(paths.end(), patched.begin(), patched.end());
    std::erase_if(paths, [](const std::string& path) { return !kind_of(path); });
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    std::vector<File> out;
    out.reserve(paths.size());
    for (const std::string& path : paths) {
        const bool below = base_->exists(path);
        State s = State::Game;
        if (loose.contains(path) || in_pack(path)) {
            s = below ? State::Whole : State::New;
        } else if (patched.contains(path)) {
            s = State::Patched;
        } else if (!below) {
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
    return fs::is_regular_file(own_patch(path), ec) || (kind_of(path) == Kind::Map && fs::is_regular_file(own_props_patch(path), ec))
               ? State::Patched
               : State::Game;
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
std::string ModProject::props_patch(const std::string& path) const { return read_file(own_props_patch(path)).value_or(""); }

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
    default:
        return *whole + "\n" + changes; // A script.
    }
}

void ModProject::write(const fs::path& file, const std::string& text) const {
    if (!editable_) {
        throw std::runtime_error("this mod was made for the original or is in the game's own folder, and is not written to: make a mod that needs it");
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

std::optional<ModProject::MapBelow> ModProject::map_below(const std::string& path) const {
    const State s = state(path);
    if (s == State::Whole || s == State::New) {
        auto bytes = read(path);
        return bytes ? std::optional(MapBelow{std::move(*bytes), true}) : std::nullopt;
    }
    auto bytes = base_->read(path);
    return bytes ? std::optional(MapBelow{std::move(*bytes), false}) : std::nullopt;
}

ModProject::Saved ModProject::save_map(const std::string& path, const std::string& patch, const std::string& text,
                                       const std::string& props_patch, const std::optional<std::string>& props_text) {
    const State now = state(path);
    if (now == State::Whole || now == State::New) {
        auto bytes = read(path);
        if (!bytes) {
            throw std::runtime_error("cannot read " + path);
        }
        try {
            if (props_text) {
                *bytes = formats::with_bsp_static_props(*bytes, *props_text, [&](std::string_view model) { return with_->model_box(model); }).bsp;
            }
            const std::vector<std::byte> made = formats::with_bsp_entity_text(std::move(*bytes), text);
            write(own(path), std::string(reinterpret_cast<const char*>(made.data()), made.size()));
        } catch (const formats::FormatError& e) {
            throw std::runtime_error(e.what());
        }
        return {now, {}};
    }
    if (patch.empty() && props_patch.empty()) {
        revert(path);
        return {State::Game, {}};
    }
    // Each of the two that says nothing is not there.
    const auto put = [&](const fs::path& file, const std::string& what, const char* format) {
        if (what.empty()) {
            std::error_code ec;
            fs::remove(file, ec);
            return;
        }
        write(file, what);
        need_format(format);
    };
    put(own_patch(path), patch, "1.3");
    put(own_props_patch(path), props_patch, "1.4");
    return {State::Patched, {}};
}

void ModProject::save_text(const std::string& path, const std::string& text) { write(own(path), text); }

void ModProject::set_manifest(const std::vector<std::pair<std::string, std::string>>& values) const {
    const fs::path file = mod_.dir / vfs::kModManifest;
    std::string text = read_file(file).value_or("");
    for (const auto& [key, value] : values) {
        const auto doc = formats::parse_keyvalues(text);
        if (doc.roots.empty() || !doc.roots.front().is_block) {
            throw std::runtime_error("the mod has no " + std::string(vfs::kModManifest) + " to put its " + key + " in");
        }
        const formats::KvNode& root = doc.roots.front();
        if (const formats::KvNode* n = root.find(key); n && !n->is_block) {
            if (n->value != value) {
                text.replace(n->body_begin, n->body_end - n->body_begin, manifest_text(value));
            }
        } else if (!value.empty()) {
            // Behind the id, where a mod made here has them.
            const formats::KvNode* id = root.find("id");
            const std::string spaces(key.size() < 11 ? 12 - key.size() : 1, ' ');
            text.insert(id ? id->body_end : root.body_begin, "\n\t\"" + key + "\"" + spaces + manifest_text(value));
        }
    }
    write(file, text);
}

void ModProject::need_format(const std::string& format) {
    if (vfs::compare_versions(mod_.format, format) >= 0) {
        return;
    }
    set_manifest({{"format", format}});
    mod_.format = format;
}

void ModProject::set_details(const Details& d) {
    const std::string& v = d.version;
    if (!v.empty() && (v.front() == '.' || v.back() == '.' || v.find("..") != std::string::npos ||
                       v.find_first_not_of("0123456789.") != std::string::npos)) {
        throw std::runtime_error("\"" + v + "\" is not a version: use numbers and dots, as 1.2");
    }
    set_manifest({{"description", d.description}, {"author", d.author}, {"version", d.version}, {"name", d.name}});
    const vfs::ModInfo now = vfs::read_mod(mod_.dir);
    mod_.name = now.name;
    mod_.version = now.version;
    mod_.author = now.author;
    mod_.description = now.description;
}

std::string package_name(const vfs::ModInfo& mod) {
    return mod.id + (mod.version.empty() ? "" : "-" + mod.version) + ".zip";
}

Shared pack_to_share(const fs::path& game_dir, const fs::path& user_mods, const std::string& mod, const fs::path& out) {
    const vfs::ModOrder order = vfs::resolve_mods(game_dir, user_mods, {mod});
    if (order.mods.empty()) {
        throw formats::FormatError("not a mod: " + mod);
    }
    const vfs::ModInfo& info = order.mods.back();
    if (!info.manifest) {
        throw formats::FormatError(info.id + " has no " + std::string(vfs::kModManifest) + ", as mods made for the original: it is not packed");
    }
    std::vector<std::string> below;
    for (const auto& m : order.mods) {
        if (&m != &info) {
            below.push_back(utf8(m.dir));
        }
    }
    const vfs::GameFileSystem base(game_dir, below);
    Shared done;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(info.dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code each;
        const std::string name = utf8(it->path().lexically_relative(info.dir));
        const std::string path = formats::normalize_game_path(name);
        if (!it->is_regular_file(each) || !vfs::is_content_folder(path.substr(0, path.find('/'))) || path.starts_with("patches/") ||
            !base.exists(path)) {
            continue;
        }
        const auto theirs = base.read(path);
        if (!theirs || it->file_size(each) != theirs->size()) {
            continue;
        }
        const auto own = read_file(it->path());
        if (own && std::equal(own->begin(), own->end(), theirs->begin(), theirs->end(),
                              [](char a, std::byte b) { return static_cast<std::byte>(a) == b; })) {
            done.copies.push_back(name);
        }
    }
    std::sort(done.copies.begin(), done.copies.end());
    const bool folder = lower_case(utf8(out.extension())) != ".zip";
    done.packed = vfs::pack_mod(info.dir, folder ? out / package_name(info) : out, done.copies);
    return done;
}

void ModProject::revert(const std::string& path) {
    if (!editable_) {
        throw std::runtime_error("this mod was made for the original or is in the game's own folder, and is not written to");
    }
    std::vector<fs::path> its{own(path), own_patch(path)};
    if (kind_of(path) == Kind::Map) {
        its.push_back(own_props_patch(path));
    }
    for (const fs::path& file : its) {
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
