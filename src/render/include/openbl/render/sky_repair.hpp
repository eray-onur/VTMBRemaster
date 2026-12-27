#pragma once

// OpenBL's repair of a 2D skybox's six pictures (docs/RENDERING.md#the-sky;
// header-only, so that the tests reach it).
//
// The game's skies are stored DXT-compressed and most are nearly black. The
// compression keeps a block of 4 x 4 texels as two colours of 5, 6 and 5 bits
// and two between them, so a dark colour is rounded to steps of 8 levels of
// 255 in red and blue and 4 in green: an even dark grey comes out as squares
// of teal and brown, and its slow shades as steps. Stretched over the screen
// (a texel is 5 to 10 pixels wide) the squares show.
//
// The repair lets each texel move toward its neighbours by no more than that
// rounding: its colour (red and blue less its brightness) by kSkyColourReach,
// its brightness by kSkyLightReach, and no channel by more than the first of
// the two. What the compression's rounding made goes; what was painted, which
// is larger, stays where it is. The pictures are kept as floats, and a face's
// neighbours past its edge are the faces there, so that the six stay one sky.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace openbl::render {

// A sky face: where it lies, and the directions of rising u and of falling v
// across its picture, seen from inside the cube (checked by the colours'
// continuity across every edge of the shipped skies: docs/formats/maps.md).
struct SkyFace {
    const char* suffix;
    std::array<float, 3> dir, right, up;
};
inline constexpr SkyFace kSkyFaces[6] = {
    {"rt", {1, 0, 0}, {0, -1, 0}, {0, 0, 1}},  {"lf", {-1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
    {"bk", {0, 1, 0}, {1, 0, 0}, {0, 0, 1}},   {"ft", {0, -1, 0}, {-1, 0, 0}, {0, 0, 1}},
    {"up", {0, 0, 1}, {0, -1, 0}, {-1, 0, 0}}, {"dn", {0, 0, -1}, {0, -1, 0}, {1, 0, 0}},
};

// One face's picture: `size` texels a side, rows from the top, three floats
// a texel in levels of 255, encoded as stored.
struct SkyPicture {
    std::uint32_t size = 0;
    bool compressed = false; // Stored block-compressed (DXT).
    std::vector<float> rgb;
};

// How far a texel may move, in levels of 255. A compressed picture: half a
// step of its 5-bit red and blue and a little for the two colours between
// (colour), half a step of its 6-bit green (brightness). One stored whole: the
// half level its 8 bits round by.
constexpr float kSkyColourReach = 5.0f;
constexpr float kSkyLightReach = 2.0f;
constexpr float kSkyWholeReach = 0.5f;
// What a texel is drawn toward: the mean of the (2 radius + 1)^2 texels round
// it, so many times over. The colour from farther, since the squares are four
// texels a side and lie in clumps; the brightness from next door.
constexpr int kSkyColourRadius = 3, kSkyColourPasses = 8;
constexpr int kSkyLightRadius = 1, kSkyLightPasses = 4;
// Brightness of an encoded colour, as video weighs it.
constexpr std::array<float, 3> kSkyLuma = {0.299f, 0.587f, 0.114f};

// The direction through the point (x, y) of a face's picture, in texels (a
// texel k's middle at k + 0.5); the point may lie past the picture's edge.
inline std::array<float, 3> sky_direction(std::size_t face, float x, float y, float size) {
    const SkyFace& f = kSkyFaces[face];
    const float s = 2.0f * x / size - 1.0f, t = 1.0f - 2.0f * y / size;
    return {f.dir[0] + f.right[0] * s + f.up[0] * t, f.dir[1] + f.right[1] * s + f.up[1] * t,
            f.dir[2] + f.right[2] * s + f.up[2] * t};
}

// The face a direction falls on and the point of its picture, as above.
struct SkyPoint {
    std::size_t face = 0;
    float x = 0, y = 0;
};
inline SkyPoint sky_point(const std::array<float, 3>& d, float size) {
    auto dot = [&](const std::array<float, 3>& a) { return a[0] * d[0] + a[1] * d[1] + a[2] * d[2]; };
    SkyPoint p;
    float most = dot(kSkyFaces[0].dir);
    for (std::size_t f = 1; f < 6; ++f) {
        if (const float along = dot(kSkyFaces[f].dir); along > most) {
            most = along;
            p.face = f;
        }
    }
    const SkyFace& f = kSkyFaces[p.face];
    p.x = (dot(f.right) / most + 1.0f) * 0.5f * size;
    p.y = (1.0f - dot(f.up) / most) * 0.5f * size;
    return p;
}

// An encoded colour from its brightness and its colour (red and blue less the
// brightness): the brightness kept, and the colour drawn in toward grey as far
// as it takes for no channel to leave 0 to 255.
inline std::array<float, 3> sky_colour(float light, float red_less, float blue_less) {
    light = std::clamp(light, 0.0f, 255.0f);
    const float green_less = -(kSkyLuma[0] * red_less + kSkyLuma[2] * blue_less) / kSkyLuma[1];
    float keep = 1.0f;
    for (const float c : {red_less, green_less, blue_less}) {
        if (c < 0.0f) {
            keep = std::min(keep, light / -c);
        } else if (c > 0.0f) {
            keep = std::min(keep, (255.0f - light) / c);
        }
    }
    return {light + keep * red_less, light + keep * green_less, light + keep * blue_less};
}

namespace detail {

// A texel past a face's edge: where it lies in the bordered picture, and the
// four texels of the face there that it is read from.
struct SkyTap {
    std::uint32_t at = 0;
    std::uint32_t face = 0;
    std::array<std::uint32_t, 4> texel{};
    std::array<float, 4> weight{};
};

// The taps of each face's border, `pad` texels wide: a border texel is read
// where the line from the cube's middle through it meets another face.
inline std::array<std::vector<SkyTap>, 6> sky_taps(std::uint32_t size, std::uint32_t pad) {
    std::array<std::vector<SkyTap>, 6> taps;
    const auto n = static_cast<std::int32_t>(size), p = static_cast<std::int32_t>(pad);
    const std::int32_t whole = n + 2 * p;
    for (std::size_t f = 0; f < 6; ++f) {
        taps[f].reserve(static_cast<std::size_t>(whole) * whole - static_cast<std::size_t>(n) * n);
        for (std::int32_t y = -p; y < n + p; ++y) {
            for (std::int32_t x = -p; x < n + p; ++x) {
                if (x >= 0 && x < n && y >= 0 && y < n) {
                    continue;
                }
                const SkyPoint from = sky_point(
                    sky_direction(f, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(n)),
                    static_cast<float>(n));
                const float fx = std::clamp(from.x - 0.5f, 0.0f, static_cast<float>(n - 1));
                const float fy = std::clamp(from.y - 0.5f, 0.0f, static_cast<float>(n - 1));
                const auto x0 = static_cast<std::int32_t>(fx), y0 = static_cast<std::int32_t>(fy);
                const std::int32_t x1 = std::min(x0 + 1, n - 1), y1 = std::min(y0 + 1, n - 1);
                const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
                SkyTap tap;
                tap.at = static_cast<std::uint32_t>((y + p) * whole + (x + p));
                tap.face = static_cast<std::uint32_t>(from.face);
                tap.texel = {static_cast<std::uint32_t>(y0 * n + x0), static_cast<std::uint32_t>(y0 * n + x1),
                             static_cast<std::uint32_t>(y1 * n + x0), static_cast<std::uint32_t>(y1 * n + x1)};
                tap.weight = {(1.0f - tx) * (1.0f - ty), tx * (1.0f - ty), (1.0f - tx) * ty, tx * ty};
                taps[f].push_back(tap);
            }
        }
    }
    return taps;
}

// One value a texel, a face each.
using SkyPlanes = std::array<std::vector<float>, 6>;

// `count` values of `from` added to `to`, the two apart. Everything through
// pointers and counts of its own, here and below, and these two said not to
// overlap: without that the compiler did not vectorise the loops.
#if defined(_MSC_VER)
#define OPENBL_SKY_APART __restrict
#else
#define OPENBL_SKY_APART __restrict__
#endif
inline void sky_add(float* OPENBL_SKY_APART to, const float* OPENBL_SKY_APART from, std::size_t count) {
    for (std::size_t x = 0; x < count; ++x) {
        to[x] += from[x];
    }
}

// A face of `n` texels a side into the middle of its bordered picture.
inline void sky_bordered(const float* face, std::size_t n, std::size_t pad, float* bordered) {
    const std::size_t whole = n + 2 * pad;
    for (std::size_t y = 0; y < n; ++y) {
        std::copy_n(face + y * n, n, bordered + (y + pad) * whole + pad);
    }
}

// The mean of the (2 pad + 1)^2 texels round each texel of a face, from its
// bordered picture, kept within `reach` of `was`. `rows` holds
// (n + 2 pad) * n values and `sum` n.
inline void sky_means(const float* OPENBL_SKY_APART bordered, std::size_t n, std::size_t pad, float reach,
                      const float* OPENBL_SKY_APART was, float* OPENBL_SKY_APART out, float* OPENBL_SKY_APART rows,
                      float* OPENBL_SKY_APART sum) {
    const std::size_t whole = n + 2 * pad, span = 2 * pad + 1;
    // Along the rows, then down the columns.
    for (std::size_t y = 0; y < whole; ++y) {
        const float* from = bordered + y * whole;
        float* row = rows + y * n;
        std::copy_n(from, n, row);
        for (std::size_t k = 1; k < span; ++k) {
            sky_add(row, from + k, n);
        }
    }
    const float scale = 1.0f / static_cast<float>(span * span);
    for (std::size_t y = 0; y < n; ++y) {
        std::copy_n(rows + y * n, n, sum);
        for (std::size_t k = 1; k < span; ++k) {
            sky_add(sum, rows + (y + k) * n, n);
        }
        const float* stored = was + y * n;
        float* to = out + y * n;
        for (std::size_t x = 0; x < n; ++x) {
            const float mean = sum[x] * scale;
            const float low = stored[x] - reach, high = stored[x] + reach;
            to[x] = mean < low ? low : mean > high ? high : mean;
        }
    }
}
#undef OPENBL_SKY_APART

// `passes` times over: every texel of every face of each of the `planes`
// becomes the mean of the (2 radius + 1)^2 texels round it, those past its
// face's edge read from the faces there, and is kept within its face's
// `reach` of what is `stored`. `each(count, body)` calls body(i) for every i
// under count, in any order or at once: a face's work touches only that
// face's results.
template <class Each>
void sky_smooth(std::span<SkyPlanes* const> planes, std::span<const SkyPlanes* const> stored, std::uint32_t size,
                int radius, int passes, const std::array<float, 6>& reach, Each&& each) {
    const auto pad = static_cast<std::uint32_t>(radius);
    const auto taps = sky_taps(size, pad);
    const std::size_t n = size, whole = n + 2 * pad, count = planes.size() * 6;
    std::vector<std::vector<float>> bordered(count), rows(count), sums(count);
    each(count, [&](std::size_t i) {
        bordered[i].resize(whole * whole);
        rows[i].resize(whole * n);
        sums[i].resize(n);
    });
    for (int pass = 0; pass < passes; ++pass) {
        // Every face's borders first, from the faces as they are now.
        each(count, [&](std::size_t i) {
            const SkyPlanes& plane = *planes[i / 6];
            const std::size_t f = i % 6;
            float* out = bordered[i].data();
            sky_bordered(plane[f].data(), n, pad, out);
            for (const SkyTap& tap : taps[f]) {
                const float* from = plane[tap.face].data();
                out[tap.at] = from[tap.texel[0]] * tap.weight[0] + from[tap.texel[1]] * tap.weight[1] +
                              from[tap.texel[2]] * tap.weight[2] + from[tap.texel[3]] * tap.weight[3];
            }
        });
        each(count, [&](std::size_t i) {
            const std::size_t f = i % 6;
            sky_means(bordered[i].data(), n, pad, reach[f], (*stored[i / 6])[f].data(), (*planes[i / 6])[f].data(),
                      rows[i].data(), sums[i].data());
        });
    }
}

} // namespace detail

// What a repair did: how far the texels' channels moved, in levels of 255.
struct SkyRepairStats {
    float mean_move = 0.0f;
    float max_move = 0.0f;
};

// Repairs the six pictures in place, as the top of this file says. False,
// and nothing done, unless the six are of one size. `each` as sky_smooth's.
template <class Each>
bool sky_repair(std::array<SkyPicture, 6>& faces, Each&& each, SkyRepairStats* stats = nullptr) {
    const std::uint32_t size = faces[0].size;
    const std::size_t texels = std::size_t{size} * size;
    for (const SkyPicture& face : faces) {
        if (face.size != size || size < 2 || face.rgb.size() != texels * 3) {
            return false;
        }
    }
    detail::SkyPlanes light, red, blue, stored_light, stored_red, stored_blue;
    std::array<float, 6> colour_reach{}, light_reach{};
    each(std::size_t{6}, [&](std::size_t f) {
        colour_reach[f] = faces[f].compressed ? kSkyColourReach : kSkyWholeReach;
        light_reach[f] = faces[f].compressed ? kSkyLightReach : kSkyWholeReach;
        light[f].resize(texels);
        red[f].resize(texels);
        blue[f].resize(texels);
        const float* c = faces[f].rgb.data();
        float* l = light[f].data();
        float* r = red[f].data();
        float* b = blue[f].data();
        for (std::size_t i = 0; i < texels; ++i, c += 3) {
            const float y = kSkyLuma[0] * c[0] + kSkyLuma[1] * c[1] + kSkyLuma[2] * c[2];
            l[i] = y;
            r[i] = c[0] - y;
            b[i] = c[2] - y;
        }
        stored_light[f] = light[f];
        stored_red[f] = red[f];
        stored_blue[f] = blue[f];
    });
    {
        detail::SkyPlanes* const colours[] = {&red, &blue};
        const detail::SkyPlanes* const stored[] = {&stored_red, &stored_blue};
        detail::sky_smooth(colours, stored, size, kSkyColourRadius, kSkyColourPasses, colour_reach, each);
    }
    {
        detail::SkyPlanes* const lights[] = {&light};
        const detail::SkyPlanes* const stored[] = {&stored_light};
        detail::sky_smooth(lights, stored, size, kSkyLightRadius, kSkyLightPasses, light_reach, each);
    }
    std::array<double, 6> moved{};
    std::array<float, 6> most{};
    each(std::size_t{6}, [&](std::size_t f) {
        // No channel farther than the colour's reach, whatever the two moves add up to.
        const float reach = colour_reach[f];
        const float* l = light[f].data();
        const float* r = red[f].data();
        const float* b = blue[f].data();
        float* out = faces[f].rgb.data();
        double sum = 0.0;
        float far = 0.0f;
        for (std::size_t i = 0; i < texels; ++i, out += 3) {
            const std::array<float, 3> c = sky_colour(l[i], r[i], b[i]);
            for (std::size_t k = 0; k < 3; ++k) {
                const float to =
                    std::clamp(c[k], std::max(out[k] - reach, 0.0f), std::min(out[k] + reach, 255.0f));
                const float move = std::abs(to - out[k]);
                sum += move;
                far = std::max(far, move);
                out[k] = to;
            }
        }
        moved[f] = sum;
        most[f] = far;
    });
    if (stats) {
        double sum = 0.0;
        for (const double m : moved) {
            sum += m;
        }
        stats->mean_move = static_cast<float>(sum / static_cast<double>(texels * 18));
        stats->max_move = *std::max_element(most.begin(), most.end());
    }
    return true;
}

// The same, one face after another on the calling thread.
inline bool sky_repair(std::array<SkyPicture, 6>& faces, SkyRepairStats* stats = nullptr) {
    return sky_repair(
        faces,
        [](std::size_t count, const auto& body) {
            for (std::size_t i = 0; i < count; ++i) {
                body(i);
            }
        },
        stats);
}

// A face's picture for the cubic filter (shaders/sky.hlsl), which reads two
// texels past a pixel's own: with a ring of `ring` texels round it, read from
// the faces there. (size + 2 ring)^2 texels, rows from the top, four floats a
// texel: the colour as 0 to 1, and 1.
inline std::vector<float> sky_ringed(const std::array<SkyPicture, 6>& faces, std::size_t face, std::uint32_t ring,
                                     const std::vector<detail::SkyTap>& taps) {
    const std::size_t n = faces[face].size, whole = n + 2 * ring;
    std::vector<float> out(whole * whole * 4, 1.0f);
    constexpr float kLevel = 1.0f / 255.0f;
    for (std::size_t y = 0; y < n; ++y) {
        for (std::size_t x = 0; x < n; ++x) {
            const float* c = faces[face].rgb.data() + (y * n + x) * 3;
            float* o = out.data() + ((y + ring) * whole + x + ring) * 4;
            o[0] = c[0] * kLevel;
            o[1] = c[1] * kLevel;
            o[2] = c[2] * kLevel;
        }
    }
    for (const detail::SkyTap& tap : taps) {
        const std::vector<float>& from = faces[tap.face].rgb;
        float* o = out.data() + std::size_t{tap.at} * 4;
        for (std::size_t k = 0; k < 3; ++k) {
            o[k] = (from[std::size_t{tap.texel[0]} * 3 + k] * tap.weight[0] +
                    from[std::size_t{tap.texel[1]} * 3 + k] * tap.weight[1] +
                    from[std::size_t{tap.texel[2]} * 3 + k] * tap.weight[2] +
                    from[std::size_t{tap.texel[3]} * 3 + k] * tap.weight[3]) *
                   kLevel;
        }
    }
    return out;
}

// The ring the cubic filter needs.
constexpr std::uint32_t kSkyRing = 2;

// ---- The sky's lightning (Sky Flashes, with the repaired pictures) ----

// How much of a flash's light a place in the sky takes, by its own
// brightness against the brightness of the sky above the horizon: a cloud
// twice as bright as the sky's mean lights up 1.55 times as much as the mean
// does, the dark between clouds 0.45 times, nothing more than 1.8 times. The
// mean of it over the sky is about 1, so over a bare sky a flash is as strong
// as the flat one it stands in for; what a map draws over its sky (the three
// maps with lightning have a layer of dark clouds there) takes none of it and
// hides its share. shaders/sky.hlsl has the same.
inline constexpr float kSkyFlashLeast = 0.45f;
inline constexpr float kSkyFlashMost = 1.8f;
inline float sky_flash_share(float light, float mean_light) {
    if (mean_light <= 0.0f) {
        return 1.0f;
    }
    return std::min(kSkyFlashLeast + (1.0f - kSkyFlashLeast) * light / mean_light, kSkyFlashMost);
}

// The brightness of the sky above the horizon, in levels of 255: the face
// overhead and the upper halves of the four round it.
inline float sky_mean_light(const std::array<SkyPicture, 6>& faces) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t f = 0; f < 5; ++f) {
        const std::size_t n = faces[f].size;
        const std::size_t rows = f == 4 ? n : n / 2;
        for (std::size_t i = 0; i < rows * n; ++i) {
            const float* c = faces[f].rgb.data() + i * 3;
            sum += kSkyLuma[0] * c[0] + kSkyLuma[1] * c[1] + kSkyLuma[2] * c[2];
        }
        count += rows * n;
    }
    return count ? static_cast<float>(sum / static_cast<double>(count)) : 0.0f;
}

} // namespace openbl::render
