#include "openbl/formats/vmt.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"

namespace openbl::formats {

namespace {

std::string to_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

} // namespace

std::optional<std::string_view> Material::param(std::string_view name) const {
    auto it = params.find(to_lower(name));
    if (it == params.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<std::string> Material::texture_path(std::string_view name) const {
    auto value = param(name);
    if (!value || value->empty()) {
        return std::nullopt;
    }
    return material_texture_path(*value);
}

std::string material_texture_path(std::string_view value) {
    std::string path = normalize_game_path(value);
    for (std::string_view ext : {".vtf", ".tth", ".ttz"}) {
        if (path.ends_with(ext)) {
            path.erase(path.size() - ext.size());
            break;
        }
    }
    if (!path.starts_with("materials/")) {
        path.insert(0, "materials/");
    }
    return path;
}

bool is_vmt_patch(const Material& material) {
    return material.shader == "patch";
}

std::string vmt_patch_include(const Material& patch) {
    auto include = patch.param("include");
    if (!include) {
        throw FormatError("patch material has no include");
    }
    std::string path = normalize_game_path(*include);
    if (!path.starts_with("materials/")) {
        path.insert(0, "materials/");
    }
    if (!path.ends_with(".vmt")) {
        path += ".vmt";
    }
    return path;
}

Material apply_vmt_patch(const Material& base, const Material& patch) {
    Material out = base;
    for (const KvNode& block : patch.sub_blocks) {
        if (!iequals(block.key, "insert") && !iequals(block.key, "replace")) {
            continue;
        }
        for (const KvNode& child : block.children) {
            if (!child.is_block) {
                out.params[to_lower(child.key)] = child.value;
            }
        }
    }
    out.diagnostics.insert(out.diagnostics.end(), patch.diagnostics.begin(), patch.diagnostics.end());
    return out;
}

Material parse_vmt(std::string_view text) {
    KvDocument doc = parse_keyvalues(text);
    if (doc.roots.empty() || !doc.roots.front().is_block) {
        throw FormatError("material has no shader block");
    }
    // A line "commented out" with two backslashes is no comment: the
    // backslashes are a token, and with an odd number of tokens on the line
    // every pair after it is off by one. Five materials lose their
    // $basetexture so (metal/fireescape1a: Chinatown's fire escapes), and
    // would be drawn with no texture at all. Those, and only those, are read
    // again with such lines as the comments they were meant to be
    // (docs/formats/materials.md).
    const auto has_base = [](const KvDocument& d) {
        return d.roots.front().find("$basetexture") != nullptr;
    };
    bool reread = false;
    if (!has_base(doc) && text.find("\\\\") != std::string_view::npos) {
        KvDocument lenient = parse_keyvalues(text, KvOptions{.backslash_comments = true});
        if (!lenient.roots.empty() && lenient.roots.front().is_block && has_base(lenient)) {
            doc = std::move(lenient);
            reread = true;
        }
    }
    if (reread) {
        doc.diagnostics.push_back({doc.roots.front().line, "read with \\\\ lines as comments: it had no $basetexture otherwise"});
    }
    if (doc.roots.size() > 1) {
        doc.diagnostics.push_back({doc.roots[1].line, "content after the shader block is ignored"});
    }

    KvNode& root = doc.roots.front();
    Material mat;
    mat.shader = to_lower(root.key);
    for (KvNode& child : root.children) {
        if (child.is_block) {
            if (iequals(child.key, "proxies")) {
                for (KvNode& proxy : child.children) {
                    mat.proxies.push_back(std::move(proxy));
                }
            } else {
                mat.sub_blocks.push_back(std::move(child));
            }
            continue;
        }
        mat.params[to_lower(child.key)] = std::move(child.value);
    }
    mat.diagnostics = std::move(doc.diagnostics);
    return mat;
}

} // namespace openbl::formats
