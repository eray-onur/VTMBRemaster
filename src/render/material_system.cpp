#include "openbl/render/material_system.hpp"

#include "openbl/core/jobs.hpp"
#include "openbl/core/load_progress.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/image_decode.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/render/face_shadow.hpp"
#include "openbl/render/hair_parts.hpp"
#include "openbl/render/shipped_bumps.hpp"
#include "openbl/render/sky_repair.hpp"
#include "openbl/render/surface_grain.hpp"
#include "openbl/render/texture_upload.hpp"

#include "half.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

namespace openbl::render {

namespace {

bool flag(const formats::Material& m, std::string_view name) {
    auto v = m.param(name);
    return v && std::atoi(std::string(*v).c_str()) != 0;
}

std::optional<formats::Material> read_material(const AssetSource& assets, const std::string& path, int depth = 0) {
    const auto data = assets.read(path);
    if (!data) {
        return std::nullopt;
    }
    auto mat = formats::parse_vmt(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
    if (formats::is_vmt_patch(mat)) {
        if (depth > 4) {
            throw formats::FormatError("patch materials nested too deeply: " + path);
        }
        auto base = read_material(assets, formats::vmt_patch_include(mat), depth + 1);
        if (!base) {
            return std::nullopt;
        }
        return formats::apply_vmt_patch(*base, mat);
    }
    return mat;
}

// A texture's VTF: put together from its .tth and .ttz, else its .vtf;
// nullopt if it has neither. Throws formats::FormatError if malformed.
std::optional<formats::VtfTexture> load_vtf(const AssetSource& assets, const std::string& path) {
    if (auto tth = assets.read(path + ".tth")) {
        const auto ttz = assets.read(path + ".ttz");
        auto assembled =
            formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt);
        return formats::VtfTexture::parse(std::move(assembled.data));
    }
    if (auto vtf = assets.read(path + ".vtf")) {
        return formats::VtfTexture::parse(std::move(*vtf));
    }
    return std::nullopt;
}

// OpenBL's surface detail: the textures a world material's grain is measured
// in, or nullopt for one that takes none: only plain and blended lightmapped
// surfaces, solid or cut out, that neither light themselves nor have a detail
// texture of their own, and are no picture (takes_grain).
struct GrainPaths {
    std::string base, base2; // The same for one layer.
};
std::optional<GrainPaths> grain_paths(std::string_view name, const formats::Material& mat) {
    const bool blend = mat.shader == "worldvertextransition";
    if ((!blend && !mat.shader.starts_with("lightmappedgeneric")) || !takes_grain(name)) {
        return std::nullopt;
    }
    for (const char* var : {"$translucent", "$additive", "$selfillum", "$decal"}) {
        if (flag(mat, var)) {
            return std::nullopt;
        }
    }
    const auto base = mat.texture_path("$basetexture");
    if (!base || mat.texture_path("$detail")) {
        return std::nullopt;
    }
    GrainPaths out{*base, *base};
    if (const auto second = blend ? mat.texture_path("$basetexture2") : std::nullopt) {
        out.base2 = *second;
    }
    return out;
}

std::string grain_key(const std::string& base, const std::string& base2) {
    return base + "+" + base2 + "#grain";
}

// The tile of two textures' grain (`second` null: one layer); empty if
// neither has any.
std::vector<std::vector<std::uint8_t>> make_grain(const formats::VtfTexture* first, const formats::VtfTexture* second) {
    const auto measured = [](const formats::VtfTexture* vtf) -> Grain {
        if (!vtf) {
            return {};
        }
        const std::uint32_t mip = vtf->largest_available_mip();
        const formats::VtfFormat format = vtf->header().format;
        if (!vtf->has_mip(mip) || !formats::can_decode_to_rgba8(format) || vtf->face_count() >= 6) {
            return {};
        }
        const std::uint32_t w = vtf->mip_width(mip), h = vtf->mip_height(mip);
        try {
            return measure_grain(formats::decode_to_rgba8(format, vtf->image(mip, 0, 0), w, h), w, h);
        } catch (const formats::FormatError&) {
            return {};
        }
    };
    const Grain a = measured(first);
    const Grain b = second ? measured(second) : a;
    if (grain_strength(a) < 0.002f && grain_strength(b) < 0.002f) {
        return {};
    }
    return grain_tile(a, b);
}

} // namespace

std::optional<std::array<float, 3>> parse_vmt_color(std::string_view value) {
    if (value.size() < 2) {
        return std::nullopt;
    }
    const bool bytes = value.front() == '{';
    if (!bytes && value.front() != '[') {
        return std::nullopt;
    }
    std::array<float, 3> c{};
    std::istringstream in(std::string(value.substr(1)));
    for (float& f : c) {
        if (!(in >> f)) {
            return std::nullopt;
        }
        f = bytes ? f / 255.0f : f;
    }
    return c;
}

MaterialSystem::MaterialSystem(rhi::Device& device, const AssetSource& assets)
    : device_(device), assets_(assets), checker_(create_checker_texture(device)) {
    const std::uint8_t flat[4] = {128, 128, 255, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(flat));
    flat_normal_ = device.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    const std::uint8_t white[4] = {255, 255, 255, 255};
    const std::span<const std::byte> white_mip = std::as_bytes(std::span(white));
    white_ = device.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&white_mip, 1));
    const std::uint8_t dark[4] = {0, 0, 0, 255};
    const std::span<const std::byte> dark_mip = std::as_bytes(std::span(dark));
    black_ = device.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&dark_mip, 1));
    const std::array<std::uint8_t, 24> black{0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255,
                                             0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
    const std::span<const std::byte> cube_mip = std::as_bytes(std::span(black));
    rhi::TextureDesc cube{1, 1, 1, rhi::Format::RGBA8_UNorm};
    cube.cube = true;
    black_cube_ = device.create_texture(cube, std::span(&cube_mip, 1));
}

MaterialSystem::~MaterialSystem() = default;

// A sphere map ($envmapsphere: a 2D picture of a mirrored ball, seen from the
// camera) resampled into a cube map, so the shaders need one lookup only. The
// sphere map is view-dependent; the cube treats it as seen looking along +x
// (Source's forward), with z up.
const rhi::Texture* MaterialSystem::sphere_cubemap(const std::string& path) {
    const std::string key = path + "#sphere";
    if (auto it = textures_.find(key); it != textures_.end()) {
        return it->second.get();
    }
    std::unique_ptr<rhi::Texture> cube;
    try {
        if (auto vtf = read_vtf(path)) {
            const auto& h = vtf->header();
            const std::uint32_t m = vtf->largest_available_mip();
            const std::uint32_t w = vtf->mip_width(m), hgt = vtf->mip_height(m);
            const auto rgba = formats::decode_to_rgba8(h.format, vtf->image(m, 0, 0), w, hgt);
            constexpr std::uint32_t kSize = 32;
            std::vector<std::uint8_t> faces(std::size_t{kSize} * kSize * 4 * 6);
            for (std::uint32_t f = 0; f < 6; ++f) {
                for (std::uint32_t y = 0; y < kSize; ++y) {
                    for (std::uint32_t x = 0; x < kSize; ++x) {
                        // Direction of this texel (Vulkan/D3D cube face conventions).
                        const float s = 2.0f * (static_cast<float>(x) + 0.5f) / kSize - 1.0f;
                        const float t = 2.0f * (static_cast<float>(y) + 0.5f) / kSize - 1.0f;
                        const std::array<std::array<float, 3>, 6> dirs{{{1, -t, -s}, {-1, -t, s}, {s, 1, t},
                                                                        {s, -1, -t}, {s, -t, 1}, {-s, -t, -1}}};
                        const auto& d = dirs[f];
                        // To view space looking along +x: right = -y, up = z, towards the viewer = -x.
                        const float vx = -d[1], vy = d[2], vz = -d[0];
                        const float len = std::sqrt(vx * vx + vy * vy + vz * vz);
                        const float rx = vx / len, ry = vy / len, rz = vz / len;
                        const float mm = 2.0f * std::sqrt(rx * rx + ry * ry + (rz + 1.0f) * (rz + 1.0f));
                        const float u = mm > 0.0f ? rx / mm + 0.5f : 0.5f;
                        const float v = mm > 0.0f ? -ry / mm + 0.5f : 0.5f;
                        const auto px = std::min(w - 1, static_cast<std::uint32_t>(u * static_cast<float>(w)));
                        const auto py = std::min(hgt - 1, static_cast<std::uint32_t>(v * static_cast<float>(hgt)));
                        const std::size_t src = (std::size_t{py} * w + px) * 4;
                        const std::size_t dst = ((std::size_t{f} * kSize + y) * kSize + x) * 4;
                        std::copy_n(rgba.begin() + static_cast<std::ptrdiff_t>(src), 4, faces.begin() + static_cast<std::ptrdiff_t>(dst));
                    }
                }
            }
            rhi::TextureDesc desc{kSize, kSize, 1, rhi::Format::RGBA8_UNorm};
            desc.cube = true;
            const std::span<const std::byte> mip = std::as_bytes(std::span(faces));
            cube = device_.create_texture(desc, std::span(&mip, 1));
        }
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "texture %s: %s\n", path.c_str(), e.what());
    }
    return textures_.emplace(key, std::move(cube)).first->second.get();
}

void MaterialSystem::set_map(const std::string& map_name, const std::vector<formats::BspCubemap>& cubemaps) {
    map_dir_ = "materials/maps/" + map_name + "/";
    default_envmap_ = map_dir_ + "cubemapdefault";
    cubemaps_ = cubemaps;
    cubemap_paths_.clear();
    for (std::size_t i = 0; i < cubemaps_.size(); ++i) {
        cubemap_paths_.emplace(cubemap_path(cubemaps_[i]), static_cast<std::int32_t>(i));
    }
}

std::vector<MaterialSystem::MapCubemap> MaterialSystem::map_cubemaps() {
    std::vector<MapCubemap> out;
    for (const formats::BspCubemap& c : cubemaps_) {
        if (const rhi::Texture* t = texture(cubemap_path(c)); t && t->desc().updatable) {
            out.push_back({{static_cast<float>(c.origin[0]), static_cast<float>(c.origin[1]),
                            static_cast<float>(c.origin[2])},
                           t});
        }
    }
    return out;
}

std::string MaterialSystem::cubemap_path(const formats::BspCubemap& cubemap) const {
    return map_dir_ + "c" + std::to_string(cubemap.origin[0]) + "_" + std::to_string(cubemap.origin[1]) + "_" +
           std::to_string(cubemap.origin[2]);
}

const rhi::Texture* MaterialSystem::nearest_cubemap(const std::array<float, 3>& position) {
    const formats::BspCubemap* best = nullptr;
    float best_d2 = 0.0f;
    for (const auto& c : cubemaps_) {
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = static_cast<float>(c.origin[k]) - position[k];
            d2 += d * d;
        }
        if (!best || d2 < best_d2) {
            best = &c;
            best_d2 = d2;
        }
    }
    if (best) {
        if (const auto* t = texture(cubemap_path(*best)); t && t->desc().cube) {
            return t;
        }
    }
    if (default_envmap_.empty()) {
        return nullptr;
    }
    const auto* t = texture(default_envmap_);
    return t && t->desc().cube ? t : nullptr;
}

std::optional<MaterialSystem::Pixels> MaterialSystem::base_pixels(std::string_view name) const {
    const std::string key = formats::normalize_game_path(name);
    try {
        const auto mat = read_material(assets_, "materials/" + key + ".vmt");
        if (!mat) {
            return std::nullopt;
        }
        const auto path = mat->texture_path("$basetexture");
        if (!path) {
            return std::nullopt;
        }
        const auto vtf = load_vtf(assets_, *path);
        if (!vtf) {
            return std::nullopt;
        }
        const formats::VtfFormat format = vtf->header().format;
        const std::uint32_t mip = vtf->largest_available_mip();
        if (!vtf->has_mip(mip) || !formats::can_decode_to_rgba8(format)) {
            return std::nullopt;
        }
        Pixels out;
        out.width = vtf->mip_width(mip);
        out.height = vtf->mip_height(mip);
        out.compressed = formats::vtf_format_is_compressed(format);
        out.rgb = formats::decode_to_rgb_float(format, vtf->image(mip, 0, 0), out.width, out.height);
        return out;
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "material %s: %s\n", key.c_str(), e.what());
    }
    return std::nullopt;
}

const rhi::Texture* MaterialSystem::shipped_bumpmap(std::string_view name, std::string_view mask) {
    const ShippedBump* shipped = shipped_bump(name);
    if (!shipped) {
        return nullptr;
    }
    const std::string kept = std::string(name) + "#shipped";
    if (const auto it = textures_.find(kept); it != textures_.end()) {
        return it->second.get();
    }
    auto& made = textures_[kept]; // Null from here on if it cannot be made.
    const auto read = [&](const std::string& path, std::uint32_t& width, std::uint32_t& height) {
        std::vector<std::uint8_t> texels;
        if (const auto vtf = load_vtf(assets_, path)) {
            const std::uint32_t mip = vtf->largest_available_mip();
            if (vtf->has_mip(mip) && formats::can_decode_to_rgba8(vtf->header().format)) {
                width = vtf->mip_width(mip);
                height = vtf->mip_height(mip);
                texels = formats::decode_to_rgba8(vtf->header().format, vtf->image(mip, 0, 0), width, height);
            }
        }
        return texels;
    };
    try {
        std::uint32_t width = 0, height = 0, mask_width = 0, mask_height = 0;
        const auto normals = read("materials/" + std::string(shipped->map), width, height);
        if (normals.empty()) {
            return nullptr;
        }
        const auto shine = mask.empty() ? std::vector<std::uint8_t>{} : read(std::string(mask), mask_width, mask_height);
        const float depth = shipped->depth;
        std::vector<float> top(normals.size());
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::size_t i = (std::size_t{y} * width + x) * 4;
                for (std::size_t c = 0; c < 3; ++c) {
                    top[i + c] = c < 2 ? 127.5f + (normals[i + c] - 127.5f) * depth : normals[i + c];
                }
                top[i + 3] = 255.0f;
                if (!shine.empty()) {
                    const std::size_t m = (std::size_t{y * mask_height / height} * mask_width + x * mask_width / width) * 4;
                    top[i + 3] = (shine[m] + shine[m + 1] + shine[m + 2]) / 3.0f;
                }
            }
        }
        for (int pass = 0; pass < shipped->soften * 2; ++pass) {
            // Across, then down; the picture repeats.
            const std::vector<float> was = top;
            const std::uint32_t dx = pass % 2 == 0 ? 1 : 0, dy = 1 - dx;
            for (std::uint32_t y = 0; y < height; ++y) {
                for (std::uint32_t x = 0; x < width; ++x) {
                    const auto at = [&](std::uint32_t u, std::uint32_t v) {
                        return (std::size_t{v % height} * width + u % width) * 4;
                    };
                    const std::size_t here = at(x, y), before = at(x + width - dx, y + height - dy), after = at(x + dx, y + dy);
                    for (std::size_t c = 0; c < 3; ++c) {
                        top[here + c] = (was[before + c] + 2.0f * was[here + c] + was[after + c]) * 0.25f;
                    }
                }
            }
        }
        const std::vector<std::vector<float>> smaller = flat_mips(top, width, height, 4);
        std::vector<std::vector<std::uint8_t>> levels(smaller.size() + 1);
        std::vector<std::span<const std::byte>> mips;
        for (std::size_t l = 0; l < levels.size(); ++l) {
            const std::vector<float>& from = l == 0 ? top : smaller[l - 1];
            levels[l].resize(from.size());
            std::transform(from.begin(), from.end(), levels[l].begin(),
                           [](float v) { return static_cast<std::uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); });
            mips.push_back(std::as_bytes(std::span(levels[l])));
        }
        made = device_.create_texture({width, height, static_cast<std::uint32_t>(mips.size()), rhi::Format::RGBA8_UNorm}, mips);
        return made.get();
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "material %s: %s\n", std::string(name).c_str(), e.what());
    }
    return nullptr;
}

const rhi::Texture* MaterialSystem::repaired_base(std::string_view name) {
    const std::string key = formats::normalize_game_path(name);
    try {
        const auto mat = read_material(assets_, "materials/" + key + ".vmt");
        if (!mat) {
            return nullptr;
        }
        const auto path = mat->texture_path("$basetexture");
        if (!path) {
            return nullptr;
        }
        const std::string kept = *path + "#repaired";
        if (const auto it = textures_.find(kept); it != textures_.end()) {
            return it->second.get();
        }
        auto& texture = textures_[kept]; // Null from here on if it cannot be made.
        const auto start = std::chrono::steady_clock::now();
        const auto vtf = load_vtf(assets_, *path);
        if (!vtf) {
            return nullptr;
        }
        const formats::VtfFormat format = vtf->header().format;
        const std::uint32_t mip = vtf->largest_available_mip();
        if (!vtf->has_mip(mip) || !formats::can_decode_to_rgba8(format) || !formats::vtf_format_is_compressed(format) ||
            vtf->header().frame_count > 1) {
            return nullptr;
        }
        FlatPicture picture;
        picture.width = vtf->mip_width(mip);
        picture.height = vtf->mip_height(mip);
        picture.compressed = true;
        picture.rgb = formats::decode_to_rgb_float(format, vtf->image(mip, 0, 0), picture.width, picture.height);
        SkyRepairStats stats;
        core::JobPool& pool = core::JobPool::shared();
        if (!flat_repair(
                picture, [&](std::size_t count, const auto& body) { pool.parallel_for(count, body); }, &stats)) {
            return nullptr;
        }
        if (!flat_kept(stats.light_move) || !flat_worth(stats.mean_move)) {
            ++repaired_stats_.left;
            repaired_stats_.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            return nullptr;
        }
        const std::vector<std::uint8_t> stored =
            formats::decode_to_rgba8(format, vtf->image(mip, 0, 0), picture.width, picture.height);
        const std::size_t texels = std::size_t{picture.width} * picture.height;
        std::vector<float> top(texels * 4);
        constexpr float kLevel = 1.0f / 255.0f;
        for (std::size_t i = 0; i < texels; ++i) {
            top[i * 4 + 0] = picture.rgb[i * 3 + 0] * kLevel;
            top[i * 4 + 1] = picture.rgb[i * 3 + 1] * kLevel;
            top[i * 4 + 2] = picture.rgb[i * 3 + 2] * kLevel;
            top[i * 4 + 3] = static_cast<float>(stored[i * 4 + 3]) * kLevel;
        }
        const std::vector<std::vector<float>> smaller = flat_mips(top, picture.width, picture.height, 4);
        std::vector<std::vector<std::uint16_t>> levels(smaller.size() + 1);
        std::size_t bytes = 0;
        for (std::size_t l = 0; l < levels.size(); ++l) {
            const std::vector<float>& from = l == 0 ? top : smaller[l - 1];
            levels[l].resize(from.size());
            for (std::size_t i = 0; i < from.size(); ++i) {
                levels[l][i] = detail::to_half(from[i]);
            }
            bytes += levels[l].size() * sizeof(std::uint16_t);
        }
        std::vector<std::span<const std::byte>> mips;
        for (const auto& level : levels) {
            mips.push_back(std::as_bytes(std::span(level)));
        }
        texture = device_.create_texture(
            {picture.width, picture.height, static_cast<std::uint32_t>(mips.size()), rhi::Format::RGBA16_Float}, mips);
        ++repaired_stats_.pictures;
        repaired_stats_.bytes += bytes;
        repaired_stats_.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        repaired_moved_ += static_cast<double>(stats.mean_move) * static_cast<double>(texels * 3);
        repaired_channels_ += static_cast<double>(texels * 3);
        repaired_stats_.mean_move = static_cast<float>(repaired_moved_ / repaired_channels_);
        repaired_stats_.max_move = std::max(repaired_stats_.max_move, stats.max_move);
        return texture.get();
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "material %s: %s\n", key.c_str(), e.what());
    }
    return nullptr;
}

const rhi::Texture* MaterialSystem::grain_texture(const std::string& base, const std::string& base2) {
    const std::string key = grain_key(base, base2);
    if (const auto it = textures_.find(key); it != textures_.end()) {
        return it->second.get();
    }
    auto& texture = textures_[key]; // Null from here on if there is none.
    std::vector<std::vector<std::uint8_t>> made;
    if (auto it = prefetched_grain_.find(key); it != prefetched_grain_.end()) {
        made = std::move(it->second.mips);
        grain_stats_.seconds += it->second.seconds;
        prefetched_grain_.erase(it);
    } else {
        const auto start = std::chrono::steady_clock::now();
        std::optional<formats::VtfTexture> first, second;
        try {
            first = load_vtf(assets_, base);
            second = base2 == base ? std::nullopt : load_vtf(assets_, base2);
        } catch (const formats::FormatError&) { // (texture() has said so.)
        }
        made = make_grain(first ? &*first : nullptr, second ? &*second : nullptr);
        grain_stats_.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }
    if (made.empty()) {
        return nullptr;
    }
    std::vector<std::span<const std::byte>> mips;
    for (const auto& level : made) {
        mips.push_back(std::as_bytes(std::span(level)));
        grain_stats_.bytes += level.size();
    }
    texture = device_.create_texture(
        {kGrainTile, kGrainTile, static_cast<std::uint32_t>(mips.size()), rhi::Format::RGBA8_UNorm}, mips);
    ++grain_stats_.tiles;
    return texture.get();
}

std::optional<formats::VtfTexture> MaterialSystem::read_vtf(const std::string& path) {
    if (auto it = prefetched_textures_.find(path); it != prefetched_textures_.end()) {
        auto vtf = std::move(it->second);
        prefetched_textures_.erase(it);
        return vtf;
    }
    try {
        return load_vtf(assets_, path);
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "texture %s: %s\n", path.c_str(), e.what());
    }
    return std::nullopt;
}

void MaterialSystem::prefetch(const std::vector<std::string>& names) {
    prefetching_ = true;
    std::unordered_set<std::string> seen_materials;
    std::vector<std::string> keys;
    const auto add_material = [&](std::string_view name) {
        std::string key = formats::normalize_game_path(name);
        if (!key.empty() && !materials_.contains(key) && !prefetched_materials_.contains(key) &&
            seen_materials.insert(key).second) {
            keys.push_back(std::move(key));
        }
    };
    for (const std::string& name : names) {
        add_material(name);
    }
    std::unordered_set<std::string> seen_textures;
    std::vector<std::string> paths;
    std::vector<GrainPaths> grains;
    std::unordered_set<std::string> seen_grains;
    const auto add_texture = [&](const std::string& path) {
        if (!path.empty() && !textures_.contains(path) && !prefetched_textures_.contains(path) &&
            seen_textures.insert(path).second) {
            paths.push_back(path);
        }
    };
    for (const formats::BspCubemap& c : cubemaps_) {
        add_texture(cubemap_path(c));
    }
    add_texture(default_envmap_);
    // Materials, then those they name (water's $bottommaterial, a decal's
    // $modelmaterial) as the next round.
    for (int round = 0; round < 3 && !keys.empty(); ++round) {
        // Unread where reading throws: load() reads it again, and reports it.
        std::vector<std::optional<std::optional<formats::Material>>> read(keys.size());
        core::JobPool::shared().parallel_for(keys.size(), [&](std::size_t i) {
            try {
                read[i].emplace(read_material(assets_, "materials/" + keys[i] + ".vmt"));
            } catch (const std::exception&) {
            }
        });
        const std::vector<std::string> round_keys = std::move(keys);
        keys.clear();
        for (std::size_t i = 0; i < round_keys.size(); ++i) {
            if (!read[i]) {
                continue;
            }
            if (const auto& mat = *read[i]) {
                if (auto grain = make_grain_ ? grain_paths(round_keys[i], *mat) : std::nullopt) {
                    const std::string key = grain_key(grain->base, grain->base2);
                    if (!textures_.contains(key) && !prefetched_grain_.contains(key) && seen_grains.insert(key).second) {
                        grains.push_back(std::move(*grain));
                    }
                }
                // The textures load() and register_dynamic() take.
                for (const char* var : {"$basetexture", "$basetexture2", "$iris", "$texture2", "$bumpmap",
                                        "$normalmap", "$envmapmask", "$detail", "$dudvmap"}) {
                    if (auto path = mat->texture_path(var)) {
                        add_texture(*path);
                    }
                }
                if (auto env = mat->param("$envmap"); env && !env->empty()) {
                    add_texture(formats::normalize_game_path(*env) == "env_cubemap" ? default_envmap_
                                                                                    : formats::material_texture_path(*env));
                }
                for (const char* var : {"$bottommaterial", "$modelmaterial", "$crackmaterial"}) {
                    if (auto other = mat->param(var); other && !other->empty()) {
                        add_material(*other);
                    }
                }
            }
            prefetched_materials_.emplace(round_keys[i], std::move(*read[i]));
        }
    }
    // Read, and decoded for the device (upload_vtf's first step).
    std::vector<std::optional<std::optional<formats::VtfTexture>>> vtfs(paths.size());
    std::vector<std::optional<PreparedTexture>> prepared(paths.size());
    std::atomic<std::size_t> ready{0};
    core::JobPool::shared().parallel_for(paths.size(), [&](std::size_t i) {
        core::LoadProgress::within(ready++, paths.size());
        try {
            vtfs[i].emplace(load_vtf(assets_, paths[i]));
            if (*vtfs[i]) {
                prepared[i].emplace(cubemap_size_ && cubemap_paths_.contains(paths[i])
                                        ? prepare_cube_upscaled(**vtfs[i], cubemap_size_)
                                        : prepare_vtf(**vtfs[i]));
            }
        } catch (const std::exception&) {
        }
    });
    // The grain of the textures read just now (the rest's as they are loaded).
    std::unordered_map<std::string_view, const formats::VtfTexture*> read_now;
    for (std::size_t i = 0; i < paths.size() && !grains.empty(); ++i) {
        if (vtfs[i] && *vtfs[i]) {
            read_now.emplace(paths[i], &**vtfs[i]);
        }
    }
    std::vector<GrainTile> tiles(grains.size());
    const auto find_read = [&](const std::string& path) {
        const auto it = read_now.find(path);
        return it == read_now.end() ? nullptr : it->second;
    };
    core::JobPool::shared().parallel_for(grains.size(), [&](std::size_t i) {
        const auto start = std::chrono::steady_clock::now();
        tiles[i].mips = make_grain(find_read(grains[i].base),
                                   grains[i].base2 == grains[i].base ? nullptr : find_read(grains[i].base2));
        tiles[i].seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    });
    for (std::size_t i = 0; i < grains.size(); ++i) {
        if (find_read(grains[i].base)) {
            prefetched_grain_.emplace(grain_key(grains[i].base, grains[i].base2), std::move(tiles[i]));
        }
    }
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (vtfs[i]) {
            prefetched_textures_.emplace(paths[i], std::move(*vtfs[i]));
        }
        if (prepared[i]) {
            prefetched_uploads_.emplace(paths[i], std::move(*prepared[i]));
        }
    }
}

void MaterialSystem::end_prefetch() {
    prefetching_ = false;
    prefetched_materials_.clear();
    prefetched_textures_.clear();
    prefetched_uploads_.clear();
    prefetched_grain_.clear();
}

const rhi::Texture* MaterialSystem::texture(const std::string& path) {
    const std::string& key = path;
    auto it = textures_.find(key);
    if (it != textures_.end()) {
        return it->second.get();
    }
    std::unique_ptr<rhi::Texture> tex;
    try {
        if (auto vtf = read_vtf(path)) {
            if (auto prepared = prefetched_uploads_.extract(path)) {
                tex = upload_prepared(device_, *vtf, prepared.mapped());
            } else if (cubemap_size_ && cubemap_paths_.contains(path)) {
                tex = upload_prepared(device_, *vtf, prepare_cube_upscaled(*vtf, cubemap_size_));
            } else {
                tex = upload_vtf(device_, *vtf);
            }
            texture_alpha_[key] = (vtf->header().flags & (0x1000u | 0x2000u)) != 0; // ONEBITALPHA, EIGHTBITALPHA.
            if (prefetching_ && vtf->header().frame_count > 1) {
                prefetched_textures_.emplace(path, std::move(vtf)); // For texture_frames.
            }
        }
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "texture %s: %s\n", path.c_str(), e.what());
    }
    if (!tex) {
        ++missing_textures_;
    }
    return textures_.emplace(key, std::move(tex)).first->second.get();
}

std::vector<const rhi::Texture*> MaterialSystem::texture_frames(const std::string& path) {
    const std::string& key = path;
    if (auto it = frames_.find(key); it != frames_.end()) {
        return it->second;
    }
    std::vector<const rhi::Texture*> frames;
    if (const auto* first = texture(path)) {
        frames.push_back(first);
        if (auto vtf = read_vtf(path)) {
            for (std::uint32_t f = 1; f < vtf->header().frame_count; ++f) {
                try {
                    auto tex = upload_vtf(device_, *vtf, f);
                    frames.push_back(tex.get());
                    textures_.emplace(key + "#frame" + std::to_string(f), std::move(tex));
                } catch (const formats::FormatError& e) {
                    std::fprintf(stderr, "texture %s frame %u: %s\n", path.c_str(), f, e.what());
                    break;
                }
            }
        }
    }
    return frames_.emplace(key, std::move(frames)).first->second;
}

const RenderMaterial& MaterialSystem::material(std::string_view name) {
    const std::string key = formats::normalize_game_path(name);
    auto it = materials_.find(key);
    if (it != materials_.end()) {
        return it->second;
    }
    std::optional<formats::Material> source;
    RenderMaterial& out = materials_.emplace(key, load(key, source)).first->second;
    if (source) {
        register_dynamic(out, *source);
        if (out.shader == "sprite" && out.base_frames.empty()) {
            // A sprite's picture of several frames (a candle's flame): its
            // entity steps it, with no proxy in the material.
            if (const auto path = source->texture_path("$basetexture")) {
                auto frames = texture_frames(*path);
                if (frames.size() > 1) {
                    out.base_frames = std::move(frames);
                    out.entity_frames = true;
                }
            }
        }
        // After `out` is cached, so materials naming themselves (or each other) resolve.
        if (out.water) {
            if (const auto bottom = source->param("$bottommaterial"); bottom && !bottom->empty()) {
                const RenderMaterial& b = material(*bottom);
                out.bottom = b.water && !b.missing ? &b : nullptr;
            }
        }
    }
    return out;
}

namespace {

std::array<float, 3> to_linear(std::array<float, 3> c) {
    for (float& f : c) {
        f = std::pow(std::max(f, 0.0f), 2.2f);
    }
    return c;
}

// The params row described by a material's variables (static values, or
// values after its proxies ran).
MaterialParams params_from(const formats::MaterialProxies& vars) {
    MaterialParams p;
    if (const auto* t = vars.var("$basetexturetransform"); t && t->is_matrix) {
        p.transform_u = {t->m[0], t->m[1], t->m[2], 0};
        p.transform_v = {t->m[3], t->m[4], t->m[5], 0};
    }
    if (const auto* t = vars.var("$texture2transform"); t && t->is_matrix) {
        p.transform2_u = {t->m[0], t->m[1], t->m[2], 0};
        p.transform2_v = {t->m[3], t->m[4], t->m[5], 0};
    }
    auto rgb = [](const formats::ProxyVar& v) {
        return v.count >= 3 ? std::array<float, 3>{v.v[0], v.v[1], v.v[2]} : std::array<float, 3>{v.v[0], v.v[0], v.v[0]};
    };
    // Material colours are authored in gamma space; the shaders work in linear.
    if (const auto* c = vars.var("$color"); c && !c->is_matrix) {
        const auto lin = to_linear(rgb(*c));
        p.color = {lin[0], lin[1], lin[2], 1};
    }
    if (const auto* a = vars.var("$alpha"); a && !a->is_matrix) {
        p.color[3] = std::clamp(a->v[0], 0.0f, 1.0f);
    }
    if (const auto* s = vars.var("$selfillumtint"); s && !s->is_matrix) {
        const auto lin = to_linear(rgb(*s));
        p.self_illum_tint = {lin[0], lin[1], lin[2], 0};
    }
    // The original multiplies the encoded envmap colour by these as authored.
    if (const auto* t = vars.var("$envmaptint"); t && !t->is_matrix) {
        const auto c = rgb(*t);
        p.envmap_tint = {c[0], c[1], c[2], p.envmap_tint[3]};
    }
    if (const auto* c = vars.var("$envmapcontrast"); c && !c->is_matrix) {
        p.envmap_tint[3] = c->v[0];
    }
    if (const auto* s = vars.var("$envmapsaturation"); s && !s->is_matrix) {
        p.envmap_tone[0] = s->v[0];
    }
    if (const auto* s = vars.var("$detailscale"); s && !s->is_matrix) {
        p.envmap_tone[1] = s->v[0];
    }
    return p;
}

// Water's dudv and normal map transform: $bumptransform or $bumpoffset
// (materials scroll either), a matrix once TextureScroll has run, else an offset.
std::array<float, 6> bump_transform(const formats::MaterialProxies& vars) {
    const auto* v = vars.var("$bumptransform");
    if (!v || !v->is_matrix) {
        v = vars.var("$bumpoffset");
    }
    if (!v) {
        return {1, 0, 0, 0, 1, 0};
    }
    if (v->is_matrix) {
        return v->m;
    }
    return {1, 0, v->v[0], 0, 1, v->count >= 2 ? v->v[1] : v->v[0]};
}

bool is_default(const MaterialParams& p) {
    const MaterialParams d;
    return p.transform_u == d.transform_u && p.transform_v == d.transform_v && p.color == d.color &&
           p.self_illum_tint == d.self_illum_tint && p.transform2_u == d.transform2_u &&
           p.transform2_v == d.transform2_v && p.envmap_tint == d.envmap_tint && p.envmap_tone == d.envmap_tone;
}

} // namespace

void MaterialSystem::register_dynamic(RenderMaterial& material, const formats::Material& source) {
    formats::MaterialProxies proxies(source, static_cast<std::uint32_t>(dynamic_.size() + 1));
    std::string base_var, normal_var;
    for (const auto& [texture_var, frame_var] : proxies.animated_textures()) {
        const bool normal = texture_var == "$normalmap" || texture_var == "$bumpmap";
        if (texture_var != "$basetexture" && !normal) {
            continue; // Other layers are not animated in OpenBL yet.
        }
        const auto path = source.texture_path(texture_var);
        if (!path) {
            continue;
        }
        auto frames = texture_frames(*path);
        if (frames.size() <= 1) {
            continue;
        }
        proxies.set_frame_count(texture_var, static_cast<std::uint32_t>(frames.size()));
        if (material.water && texture_var == "$bumpmap") {
            // Water steps its dudv map ($bumpmap) and normal map together.
            material.dudv_frames = std::move(frames);
            if (const auto normal_path = source.texture_path("$normalmap")) {
                material.normal_frames = texture_frames(*normal_path);
            }
        } else {
            (normal ? material.normal_frames : material.base_frames) = std::move(frames);
        }
        (normal ? normal_var : base_var) = frame_var;
    }
    MaterialParams initial = params_from(proxies);
    initial.envmap_tone[2] = material.envmap_soften;
    initial.envmap_tone[3] = material.no_fog ? 1.0f : 0.0f;
    if (proxies.empty() && is_default(initial) && material.envmap_index < 0) {
        return;
    }
    material.params_index = static_cast<std::uint32_t>(params_.size());
    params_.push_back(initial);
    if (material.envmap_index >= 0) {
        cubemap_rows_.push_back({material.params_index, static_cast<std::uint32_t>(material.envmap_index)});
    }
    if (!proxies.empty()) {
        dynamic_.push_back({&material, std::move(proxies), base_var, normal_var});
    }
}

const RenderMaterial& MaterialSystem::add_own_material(const std::string& name, RenderMaterial material,
                                                       std::uint32_t width, std::uint32_t height,
                                                       std::span<const std::uint8_t> rgba, const MaterialParams& params) {
    const std::string key = formats::normalize_game_path(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    // Its mips, each texel the mean of the four under it.
    std::vector<std::vector<std::uint8_t>> levels{std::vector<std::uint8_t>(rgba.begin(), rgba.end())};
    std::uint32_t w = width, h = height;
    while (w > 1 || h > 1) {
        const std::uint32_t nw = std::max(w / 2, 1u), nh = std::max(h / 2, 1u);
        const std::vector<std::uint8_t>& from = levels.back();
        std::vector<std::uint8_t> to(static_cast<std::size_t>(nw) * nh * 4);
        for (std::uint32_t y = 0; y < nh; ++y) {
            for (std::uint32_t x = 0; x < nw; ++x) {
                for (std::uint32_t c = 0; c < 4; ++c) {
                    unsigned sum = 0;
                    for (std::uint32_t dy = 0; dy < 2; ++dy) {
                        for (std::uint32_t dx = 0; dx < 2; ++dx) {
                            const std::uint32_t sx = std::min(x * 2 + dx, w - 1), sy = std::min(y * 2 + dy, h - 1);
                            sum += from[(static_cast<std::size_t>(sy) * w + sx) * 4 + c];
                        }
                    }
                    to[(static_cast<std::size_t>(y) * nw + x) * 4 + c] = static_cast<std::uint8_t>((sum + 2) / 4);
                }
            }
        }
        levels.push_back(std::move(to));
        w = nw;
        h = nh;
    }
    std::vector<std::span<const std::byte>> mips;
    for (const auto& level : levels) {
        mips.push_back(std::as_bytes(std::span(level)));
    }
    const std::string path = "materials/" + key;
    auto& texture = textures_[path];
    texture = device_.create_texture({width, height, static_cast<std::uint32_t>(mips.size()), rhi::Format::RGBA8_UNorm},
                                     mips);
    texture_alpha_[path] = true;
    material.name = key;
    material.base = material.base2 = texture.get();
    if (!is_default(params)) {
        material.params_index = static_cast<std::uint32_t>(params_.size());
        params_.push_back(params);
    }
    return materials_.emplace(key, std::move(material)).first->second;
}

float MaterialSystem::entity_alpha(const RenderMaterial& material, const formats::ProxyContext& context) {
    for (Dynamic& d : dynamic_) {
        if (d.material == &material) {
            d.proxies.evaluate(context);
            const auto* a = d.proxies.var("$alpha");
            return a && !a->is_matrix ? std::clamp(a->v[0], 0.0f, 1.0f) : 1.0f;
        }
    }
    return material.params_index < params_.size() ? params_[material.params_index].color[3] : 1.0f;
}

std::size_t MaterialSystem::animated_materials() const {
    return static_cast<std::size_t>(std::count_if(dynamic_.begin(), dynamic_.end(), [](const Dynamic& d) {
        return !d.base_frame_var.empty() || !d.normal_frame_var.empty();
    }));
}

void MaterialSystem::update(const formats::ProxyContext& context) {
    for (Dynamic& d : dynamic_) {
        d.proxies.evaluate(context);
        params_[d.material->params_index] = params_from(d.proxies);
        params_[d.material->params_index].envmap_tone[2] = d.material->envmap_soften;
        params_[d.material->params_index].envmap_tone[3] = d.material->no_fog ? 1.0f : 0.0f;
        auto frame = [&](const std::string& var, std::size_t count) -> std::uint32_t {
            const auto* v = var.empty() ? nullptr : d.proxies.var(var);
            if (!v || count == 0) {
                return 0;
            }
            return static_cast<std::uint32_t>(std::max(0.0f, v->v[0])) % static_cast<std::uint32_t>(count);
        };
        d.material->base_frame = frame(d.base_frame_var, d.material->base_frames.size());
        d.material->normal_frame = frame(d.normal_frame_var,
                                         std::max(d.material->normal_frames.size(), d.material->dudv_frames.size()));
        if (d.material->water) {
            d.material->bump_transform = bump_transform(d.proxies);
        }
    }
}

RenderMaterial MaterialSystem::load(const std::string& name, std::optional<formats::Material>& mat) {
    RenderMaterial out;
    out.name = name;
    out.base = out.base2 = checker_.get();

    try {
        if (auto it = prefetched_materials_.find(name); it != prefetched_materials_.end()) {
            mat = std::move(it->second);
            prefetched_materials_.erase(it);
        } else {
            mat = read_material(assets_, "materials/" + name + ".vmt");
        }
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "material %s: %s\n", name.c_str(), e.what());
    }
    if (!mat) {
        out.missing = true;
        return out;
    }
    out.shader = mat->shader;
    out.camera_feed = mat->texture_path("$basetexture") == "materials/engine/camerarendertarget";
    if (auto path = mat->texture_path("$basetexture")) {
        if (const auto* t = texture(*path)) {
            out.base = out.base2 = t;
        }
    }
    if (out.shader == "worldvertextransition") {
        if (auto path = mat->texture_path("$basetexture2")) {
            if (const auto* t = texture(*path)) {
                out.base2 = t;
                out.blend_layers = true;
            }
        }
    }
    if (out.shader == "eyes") {
        if (auto path = mat->texture_path("$iris")) {
            if (const auto* t = texture(*path)) {
                out.base2 = t;
                out.eyes = true;
            }
        }
        // The Eyes_Vampire pixel shaders (stdshader_dx8.dll 0x10005473: $vampire's integer value).
        out.eyes_vampire = out.eyes && flag(*mat, "$vampire");
    }
    if (out.shader == "teeth") {
        out.teeth = true;
        // StudioRender.dll sets the mouth's values on a material of this
        // client shader alone (0x2c013a03: $clientShader, "MouthShader",
        // whatever its case).
        const auto client = mat->param("$clientshader");
        out.mouth_shader = client && formats::iequals(*client, "mouthshader");
    }
    if (out.shader == "unlittwotexture") {
        if (auto path = mat->texture_path("$texture2")) {
            if (const auto* t = texture(*path)) {
                out.base2 = t;
                out.multiply_layers = true;
            }
        }
    }
    out.alpha_test = flag(*mat, "$alphatest");
    if (auto ref = mat->param("$alphatestreference")) {
        out.alpha_ref = static_cast<float>(std::atof(std::string(*ref).c_str()));
    }
    out.cover_by_share = cover_by_share_ && covers_by_share(out.alpha_test, out.alpha_ref);
    out.additive = flag(*mat, "$additive");
    // Every fog helper of the original's shaders turns the fog off for it
    // (stdshader_dx8.dll 0x10016ca0 to 0x10016d60, the material flag 0x4000).
    out.no_fog = flag(*mat, "$nofog");
    // One with both $translucent and $alphatest is a cut-out: the original's
    // blending is turned on for a translucent picture only without the alpha
    // test (stdshader_dx8.dll 0x10016b50; else 0x10016b30: none, and the
    // depth written). Blended, the observatory's burning pines and the flames
    // in them took turns to be drawn over each other.
    out.cut_out = flag(*mat, "$translucent") && out.alpha_test && !out.additive;
    out.translucent = (flag(*mat, "$translucent") && !out.cut_out) || out.additive;
    out.self_illum = flag(*mat, "$selfillum");
    // LightmappedGeneric and VertexLitGeneric drop $selfillum and
    // $basealphaenvmapmask when the base texture has no alpha
    // (stdshader_dx8.dll's instance init, 0x100069f1 for
    // LightmappedGeneric_NoBump_DX8 and 0x10011bb3 for VertexLitGeneric_DX8:
    // !IsTranslucent() clears flags 0x40 and 0x100000). Read as alpha 1, the
    // whole surface glowed at full brightness: hw_hub_1's jeweller's front
    // (stone/jewwlla, DXT1) shone white whatever the light.
    const bool alpha_masks = out.shader.starts_with("lightmappedgeneric") || out.shader.starts_with("vertexlitgeneric");
    bool base_alpha = true;
    if (auto path = mat->texture_path("$basetexture"); path && alpha_masks) {
        if (auto it = texture_alpha_.find(*path); it != texture_alpha_.end()) {
            base_alpha = it->second;
        }
    }
    if (!base_alpha) {
        out.self_illum = false;
    }
    out.base_opaque = !base_alpha;
    // The Eyes shader never reads $selfillum (stdshader_dx8.dll's Eyes,
    // 0x100053f0: its shaders and textures only, no flag tested). Ming
    // Xiao's eyeball_r.vmt sets it and eyeball_l.vmt does not; drawn, her
    // right eye glowed pale beside the left.
    if (out.shader == "eyes") {
        out.self_illum = false;
    }
    out.no_cull = flag(*mat, "$nocull");
    out.decal = flag(*mat, "$decal");
    out.unlit = out.shader.starts_with("unlitgeneric") || out.shader == "sprite" || out.shader == "unlittwotexture";
    out.modulate = out.shader == "decalmodulate";
    if (auto variant = mat->param("$modelmaterial")) {
        out.model_material = std::string(*variant);
    }
    if (auto crack = mat->param("$crackmaterial")) {
        out.crack_material = std::string(*crack);
    }
    if (auto scale = mat->param("$decalscale")) {
        out.decal_scale = static_cast<float>(std::atof(std::string(*scale).c_str()));
    }
    if (out.shader == "cable") {
        if (auto v = mat->param("$minlight")) {
            out.min_light = static_cast<float>(std::atof(std::string(*v).c_str()));
        }
        if (auto v = mat->param("$maxlight")) {
            out.max_light = static_cast<float>(std::atof(std::string(*v).c_str()));
        }
    }
    if (out.shader == "sprite") {
        if (auto o = mat->param("$spriteorientation")) {
            const std::string v = formats::normalize_game_path(*o);
            out.sprite_orientation = v == "parallel_upright"       ? RenderMaterial::SpriteOrientation::ParallelUpright
                                     : v == "oriented"             ? RenderMaterial::SpriteOrientation::Oriented
                                     : v == "vp_parallel_oriented" ? RenderMaterial::SpriteOrientation::ViewParallelOriented
                                                                   : RenderMaterial::SpriteOrientation::ViewParallel;
        }
        if (auto o = mat->param("$spriteorigin")) {
            std::istringstream in{std::string(*o)};
            char bracket = 0;
            in >> bracket >> out.sprite_origin[0] >> out.sprite_origin[1];
        }
    }
    // Environment map: a cube texture; "env_cubemap" (left unpatched by the
    // map compiler, e.g. on models) means the map's default cubemap.
    if (auto env = mat->param("$envmap"); env && !env->empty()) {
        const std::string path = formats::normalize_game_path(*env) == "env_cubemap" ? default_envmap_
                                                                                     : formats::material_texture_path(*env);
        if (!path.empty()) {
            const auto* t = flag(*mat, "$envmapsphere") ? sphere_cubemap(path) : texture(path);
            if (t && t->desc().cube) {
                out.envmap = t;
                out.envmap_nearest = formats::normalize_game_path(*env) == "env_cubemap";
                if (const auto at = cubemap_paths_.find(path); at != cubemap_paths_.end()) {
                    out.envmap_index = at->second;
                }
                constexpr float kStoredSize = 32.0f; // A side of the cubemaps the map compiler drew.
                if (static_cast<float>(cubemap_size_) > kStoredSize && (out.envmap_nearest || cubemap_paths_.contains(path))) {
                    out.envmap_soften = std::log2(static_cast<float>(cubemap_size_) / kStoredSize);
                }
            }
        }
    }
    if (out.envmap) {
        out.envmap_mask = white_.get();
        if (flag(*mat, "$basealphaenvmapmask") && base_alpha) {
            out.envmap_mask_mode = RenderMaterial::EnvmapMask::BaseAlpha;
        } else if (flag(*mat, "$normalmapalphaenvmapmask") || flag(*mat, "$normalalphaenvmapmask")) {
            if (auto path = mat->texture_path("$bumpmap"); path && texture(*path)) {
                out.envmap_mask = texture(*path);
                out.envmap_mask_mode = RenderMaterial::EnvmapMask::MaskAlpha;
            }
        } else if (auto path = mat->texture_path("$envmapmask"); path && texture(*path)) {
            out.envmap_mask = texture(*path);
            out.envmap_mask_mode = RenderMaterial::EnvmapMask::Texture;
        }
    }
    // World normal maps: lit from the face's three directional lightmaps
    // where it has them, and bending envmap reflections
    // (docs/RENDERING.md#bump-mapped-lightmaps). A WorldVertexTransition's
    // one normal map serves both layers. Models light their ambient cube per
    // pixel with it. Cables shade across their width with it.
    if (out.shader == "lightmappedgeneric" || out.shader == "worldvertextransition" ||
        out.shader == "vertexlitgeneric" || out.shader == "cable") {
        if (auto path = mat->texture_path("$bumpmap")) {
            out.bumpmap = texture(*path);
        }
    }
    // Detail textures. In the shipped data only shader tests and the cracked
    // breakable glass use them; the shaders support them on every surface.
    if (auto path = mat->texture_path("$detail")) {
        out.detail = texture(*path);
    }
    if (make_grain_ && !out.detail) {
        if (const auto grain = grain_paths(name, *mat)) {
            out.grain = grain_texture(grain->base, grain->base2);
        }
    }
    out.water = out.shader == "water" || out.shader == "waterwarp";
    if (out.water) {
        out.translucent = true;
        out.no_cull = true;
        // A flat normal map is also a zero dudv offset (both 0.5, 0.5).
        out.normal_map = out.dudv = flat_normal_.get();
        if (auto path = mat->texture_path("$normalmap")) {
            if (const auto* t = texture(*path)) {
                out.normal_map = t;
            }
        }
        if (auto path = mat->texture_path("$bumpmap")) {
            if (const auto* t = texture(*path)) {
                out.dudv = t;
            }
        }
        auto number = [&](const char* key) {
            const auto v = mat->param(key);
            return v ? static_cast<float>(std::atof(std::string(*v).c_str())) : 0.0f;
        };
        out.reflect = mat->param("$reflecttexture").has_value();
        out.refract = mat->param("$refracttexture").has_value();
        out.reflect_amount = number("$reflectamount");
        out.refract_amount = number("$refractamount");
        if (auto c = mat->param("$fogcolor"); c && parse_vmt_color(*c)) {
            out.fog_color = *parse_vmt_color(*c);
        }
        if (flag(*mat, "$fogenable")) {
            out.fog_start = number("$fogstart");
            out.fog_end = number("$fogend");
        }
        if (auto c = mat->param("$reflecttint"); c && parse_vmt_color(*c)) {
            out.reflect_tint = *parse_vmt_color(*c);
        }
        if (auto c = mat->param("$refracttint"); c && parse_vmt_color(*c)) {
            out.refract_tint = *parse_vmt_color(*c);
        }
        out.cheap_start = number("$cheapwaterstartdistance");
        out.cheap_end = number("$cheapwaterenddistance");
        out.force_cheap = flag(*mat, "$forcecheap");
    }
    // Tool materials are compiled into the map but never drawn. Other materials
    // in tools/ are ordinary surfaces: tools/black makes the ceiling-fan rod in
    // sp_tutorial_1 and blacks out openings in 31 maps.
    for (const char* tool : {"%compilenodraw", "%compiletrigger", "%compileclip", "%compileplayerclip",
                             "%compilenpcclip", "%compileinvisible", "%compilehint", "%compileskip",
                             "%compileareaportal", "%compileorigin", "%compilefog"}) {
        out.skip = out.skip || flag(*mat, tool);
    }
    for (const formats::KvNode& proxy : mat->proxies) {
        out.text_console = out.text_console || formats::iequals(proxy.key, "TextConsole");
    }
    if (out.text_console || name == "models/scenery/furniture/alarmkeypad/screen") {
        // A terminal's screen: dark until its text is painted on it (the
        // texture it names is eight magenta texels square). A keypad's is
        // the same placeholder, with no proxy: left dark.
        out.base = out.base2 = black_.get();
    }
    if (out.shader == "refract") {
        // Refract (docs/RENDERING.md#refract-glass): glass that bends what
        // is behind it by a dudv map and adds its reflection. OpenBL draws
        // the reflection alone, added to what is behind (which is left
        // unbent and untinted); one with no reflection (the rain on Santa
        // Monica's windows) is clear, and not drawn.
        out.base = out.base2 = black_.get();
        out.translucent = out.additive = true;
        out.glass_only = !out.skip && !out.envmap;
        out.skip = out.skip || !out.envmap;
        // What a real refraction needs (the characters' Blood Shield draws
        // one: CharacterRenderer::draw_refraction): its $dudvmap (biased
        // offsets, 0.5 none), $refracttint and $refractamount.
        out.refract = true;
        out.dudv = flat_normal_.get();
        if (auto path = mat->texture_path("$dudvmap")) {
            if (const auto* t = texture(*path)) {
                out.dudv = t;
            }
        }
        if (auto c = mat->param("$refracttint"); c && parse_vmt_color(*c)) {
            out.refract_tint = *parse_vmt_color(*c);
        }
        if (const auto v = mat->param("$refractamount")) {
            out.refract_amount = static_cast<float>(std::atof(std::string(*v).c_str()));
        }
    } else if (out.base == checker_.get() && !mat->param("$basetexture")) {
        // No $basetexture named at all: lit, and otherwise plain. (The
        // checkerboard is for a texture that is named and not there.)
        out.base = out.base2 = white_.get();
    }
    // OpenBL's: which are panes of glass. The .vmt's $surfaceprop says so for
    // some, the folder for most.
    if (out.translucent && !out.additive && !out.water && !out.refract && !out.modulate && !out.decal) {
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::replace(lower.begin(), lower.end(), '\\', '/');
        // (The map compiler's own copies are maps/<map>/<name>_<x>_<y>_<z>.)
        if (lower.rfind("maps/", 0) == 0) {
            lower.erase(0, std::min(lower.find('/', 5), lower.size() - 1) + 1);
        }
        const auto surface = mat->param("$surfaceprop");
        out.glass = lower.rfind("dev/", 0) != 0 && lower.rfind("decals/", 0) != 0 &&
                    (lower.rfind("glass/", 0) == 0 || (surface && formats::iequals(*surface, "glass")));
    }
    if (out.envmap && !out.water && !out.translucent && !out.additive && !out.decal) {
        const auto surface = mat->param("$surfaceprop");
        out.painted_water = surface && formats::iequals(*surface, "water");
    }
    // OpenBL's: which character materials are skin, by name (the .vmt
    // says nothing of it). Heads and faces are textures of their own;
    // bodies share theirs with the clothes, as the first-person hands
    // (models/hands/..., *hand*: not their rings and bracelets) with the sleeves.
    if (!out.eyes && !out.translucent && !out.additive && !out.unlit && !out.self_illum && !out.alpha_test) {
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::replace(lower.begin(), lower.end(), '\\', '/');
        const auto has = [&](const char* s) { return lower.find(s) != std::string::npos; };
        if (lower.rfind("models/character/", 0) == 0 && !has("hair") && !has("teeth") && !has("tooth") &&
            !has("lens") && !has("eye") && !has("beard") && !has("mouth") && !has("tongue") &&
            !has("/gibs/") && !has("wolfform") && !has("werewolf")) {
            const std::string file = lower.substr(lower.find_last_of('/') + 1);
            out.skin = file.find("head") != std::string::npos || file.find("face") != std::string::npos ? 2 : 1;
        } else if (lower.rfind("models/hands/", 0) == 0 &&
                   lower.substr(lower.find_last_of('/') + 1).find("hand") != std::string::npos) {
            out.skin = 1;
        }
    }
    if (out.shader == "vertexlitgeneric" && !out.bumpmap && !out.additive && !out.unlit) {
        out.shipped_bumpmap =
            shipped_bumpmap(formats::normalize_game_path(name), mat->texture_path("$envmapmask").value_or(""));
    }
    if (!out.additive && !out.unlit && !out.self_illum) {
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::replace(lower.begin(), lower.end(), '\\', '/');
        const bool hair = hair_name(lower);
        out.hair = hair && !out.translucent;
        // See-through hair, for its two parts: plainly blended and nothing else.
        out.hair_blended = hair && out.translucent && !out.alpha_test && !out.refract && !out.modulate &&
                           !out.decal && !out.water;
        out.lens = lens_name(lower, out.translucent) && !out.refract && !out.modulate && !out.decal && !out.water;
    }
    return out;
}

} // namespace openbl::render
