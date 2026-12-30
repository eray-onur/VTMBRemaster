#pragma once

// OpenBL's surface detail (docs/RENDERING.md#surface-detail): the fine grain
// of a world texture, for a wall seen so close that its texels are several
// pixels wide. How strong the texture's own fine variation is at each size,
// measured where the texture is calm, gives a tile of noise with the same
// strength at each size and none of the texture's shapes; the world shader
// lays it over the texture several times finer.

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace openbl::render {

constexpr std::uint32_t kGrainTile = 128;  // Texels a side of the tile.
constexpr std::uint32_t kGrainWindow = 64; // And of the pieces of the texture it is measured in.
constexpr float kGrainMost = 0.13f;        // The most a tile varies (standard deviation, a share of the brightness).

// A texture's fine grain: its variation about its surroundings as a share of
// its brightness (encoded values).
struct Grain {
    // The mean power at each distance from the spectrum's middle, one a
    // cycle per window (kGrainWindow), without the few that stand out.
    std::array<float, kGrainWindow / 2 + 1> power{};
    // How it leans: brushed metal and sawn wood have more across than along
    // (the power's cos 2a and sin 2a parts, a the direction it varies in).
    float lean_x = 0.0f, lean_y = 0.0f;

    bool operator==(const Grain&) const = default;
};

// `rgba`: the texture's texels, 8 bits a channel, rows from the top. A
// texture smaller than a window has none.
Grain measure_grain(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height);
// How much a tile made of it varies (standard deviation), at most kGrainMost.
float grain_strength(const Grain& grain);

// The tile's mips, RGBA8, largest first: two unlike tiles of `first` in red
// and green and two of `second` in blue and alpha (a two-layer blend's other
// texture). A value v is a grain of v / 255 - 0.5 (127.5: none); each smaller mip
// is the mean of the one before, so a tile drawn small fades to none.
std::vector<std::vector<std::uint8_t>> grain_tile(const Grain& first, const Grain& second);

// Whether a world material of this name (materials/ left out) takes grain:
// not signs, posters, pictures and screens, nor the tools' and effects'.
bool takes_grain(std::string_view name);

} // namespace openbl::render
