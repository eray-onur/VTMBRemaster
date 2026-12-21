#include "openbl/render/texture_upload.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/image_decode.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace openbl::render {

namespace {

std::optional<rhi::Format> native_format(formats::VtfFormat f) {
    using formats::VtfFormat;
    switch (f) {
    case VtfFormat::DXT1:
    case VtfFormat::DXT1_OneBitAlpha:
        return rhi::Format::BC1_UNorm;
    case VtfFormat::DXT3:
        return rhi::Format::BC2_UNorm;
    case VtfFormat::DXT5:
        return rhi::Format::BC3_UNorm;
    case VtfFormat::RGBA8888:
        return rhi::Format::RGBA8_UNorm;
    case VtfFormat::BGRA8888:
        return rhi::Format::BGRA8_UNorm;
    default:
        return std::nullopt;
    }
}

} // namespace

PreparedTexture prepare_vtf(const formats::VtfTexture& vtf, std::uint32_t frame) {
    const auto& h = vtf.header();
    const std::uint32_t first = vtf.largest_available_mip();
    if (first >= h.mip_count) {
        throw formats::FormatError("texture has no image data");
    }
    PreparedTexture out;
    out.frame = frame;
    rhi::TextureDesc& desc = out.desc;
    desc.width = vtf.mip_width(first);
    desc.height = vtf.mip_height(first);
    desc.mip_levels = h.mip_count - first;
    // Cube maps: the first six faces (the seventh is a sphere map). VTF faces
    // are stored in the order +X, -X, +Y, -Y, +Z, -Z of Source's world axes,
    // which a cube lookup with a world-space direction uses directly.
    desc.cube = vtf.face_count() >= 6 && desc.width == desc.height;
    const std::uint32_t faces = desc.cube ? 6 : 1;

    const auto native = native_format(h.format);
    desc.format = native ? *native : rhi::Format::RGBA8_UNorm;
    if (native && faces == 1) {
        return out;
    }
    for (std::uint32_t m = first; m < h.mip_count; ++m) {
        // Decoded, or faces gathered into one block per mip.
        std::vector<std::uint8_t> block;
        for (std::uint32_t f = 0; f < faces; ++f) {
            const auto image = vtf.image(m, frame, f);
            if (native) {
                const auto* p = reinterpret_cast<const std::uint8_t*>(image.data());
                block.insert(block.end(), p, p + image.size());
            } else {
                const auto rgba = formats::decode_to_rgba8(h.format, image, vtf.mip_width(m), vtf.mip_height(m));
                block.insert(block.end(), rgba.begin(), rgba.end());
            }
        }
        out.blocks.push_back(std::move(block));
    }
    return out;
}

PreparedTexture prepare_cube_upscaled(const formats::VtfTexture& vtf, std::uint32_t size) {
    const auto& h = vtf.header();
    const std::uint32_t first = vtf.largest_available_mip();
    if (first >= h.mip_count) {
        throw formats::FormatError("texture has no image data");
    }
    const std::uint32_t w = vtf.mip_width(first);
    if (vtf.face_count() < 6 || w != vtf.mip_height(first) || size == 0 || (size & (size - 1)) != 0) {
        return prepare_vtf(vtf);
    }
    PreparedTexture out;
    std::uint32_t levels = 1;
    while ((size >> levels) != 0) {
        ++levels;
    }
    out.desc = {size, size, levels, rhi::Format::RGBA8_UNorm};
    out.desc.cube = true;
    out.desc.updatable = true;
    std::vector<std::uint8_t> level(std::size_t{size} * size * 4 * 6);
    const float scale = static_cast<float>(w) / static_cast<float>(size);
    for (std::uint32_t f = 0; f < 6; ++f) {
        const auto rgba = formats::decode_to_rgba8(h.format, vtf.image(first, 0, f), w, w);
        const auto at = [&](std::uint32_t x, std::uint32_t y, std::uint32_t c) {
            return static_cast<float>(rgba[(std::size_t{y} * w + x) * 4 + c]);
        };
        for (std::uint32_t y = 0; y < size; ++y) {
            const float sy = std::clamp((static_cast<float>(y) + 0.5f) * scale - 0.5f, 0.0f, static_cast<float>(w - 1));
            const auto y0 = static_cast<std::uint32_t>(sy);
            const std::uint32_t y1 = std::min(y0 + 1, w - 1);
            const float ty = sy - static_cast<float>(y0);
            for (std::uint32_t x = 0; x < size; ++x) {
                const float sx =
                    std::clamp((static_cast<float>(x) + 0.5f) * scale - 0.5f, 0.0f, static_cast<float>(w - 1));
                const auto x0 = static_cast<std::uint32_t>(sx);
                const std::uint32_t x1 = std::min(x0 + 1, w - 1);
                const float tx = sx - static_cast<float>(x0);
                std::uint8_t* dst = &level[((std::size_t{f} * size + y) * size + x) * 4];
                for (std::uint32_t c = 0; c < 4; ++c) {
                    const float top = at(x0, y0, c) + (at(x1, y0, c) - at(x0, y0, c)) * tx;
                    const float bottom = at(x0, y1, c) + (at(x1, y1, c) - at(x0, y1, c)) * tx;
                    dst[c] = static_cast<std::uint8_t>(std::lround(top + (bottom - top) * ty));
                }
            }
        }
    }
    out.blocks.push_back(std::move(level));
    for (std::uint32_t m = 1; m < levels; ++m) {
        const std::uint32_t from = size >> (m - 1), to = size >> m;
        const std::vector<std::uint8_t>& above = out.blocks.back();
        std::vector<std::uint8_t> next(std::size_t{to} * to * 4 * 6);
        for (std::uint32_t f = 0; f < 6; ++f) {
            for (std::uint32_t y = 0; y < to; ++y) {
                for (std::uint32_t x = 0; x < to; ++x) {
                    for (std::uint32_t c = 0; c < 4; ++c) {
                        const auto src = [&](std::uint32_t sx, std::uint32_t sy) {
                            return static_cast<unsigned>(above[((std::size_t{f} * from + sy) * from + sx) * 4 + c]);
                        };
                        next[((std::size_t{f} * to + y) * to + x) * 4 + c] = static_cast<std::uint8_t>(
                            (src(2 * x, 2 * y) + src(2 * x + 1, 2 * y) + src(2 * x, 2 * y + 1) +
                             src(2 * x + 1, 2 * y + 1) + 2) / 4);
                    }
                }
            }
        }
        out.blocks.push_back(std::move(next));
    }
    return out;
}

std::unique_ptr<rhi::Texture> upload_prepared(rhi::Device& device, const formats::VtfTexture& vtf,
                                              const PreparedTexture& prepared) {
    std::vector<std::span<const std::byte>> mips;
    if (prepared.blocks.empty()) {
        const std::uint32_t first = vtf.largest_available_mip();
        for (std::uint32_t m = first; m < vtf.header().mip_count; ++m) {
            mips.push_back(vtf.image(m, prepared.frame));
        }
    }
    for (const auto& block : prepared.blocks) {
        mips.push_back(std::as_bytes(std::span(block)));
    }
    return device.create_texture(prepared.desc, mips);
}

std::unique_ptr<rhi::Texture> upload_vtf(rhi::Device& device, const formats::VtfTexture& vtf, std::uint32_t frame) {
    return upload_prepared(device, vtf, prepare_vtf(vtf, frame));
}

std::unique_ptr<rhi::Texture> create_checker_texture(rhi::Device& device) {
    constexpr std::uint32_t kSize = 64;
    std::vector<std::uint8_t> pixels(kSize * kSize * 4);
    for (std::uint32_t y = 0; y < kSize; ++y) {
        for (std::uint32_t x = 0; x < kSize; ++x) {
            const bool on = ((x / 8) + (y / 8)) % 2 == 0;
            const std::size_t i = (y * kSize + x) * 4;
            pixels[i + 0] = on ? 255 : 40;
            pixels[i + 1] = on ? 0 : 40;
            pixels[i + 2] = on ? 255 : 40;
            pixels[i + 3] = 255;
        }
    }
    const std::span<const std::byte> mip = std::as_bytes(std::span(pixels));
    return device.create_texture({kSize, kSize, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
}

} // namespace openbl::render
