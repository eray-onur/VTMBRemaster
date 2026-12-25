#include "openbl/formats/bsp_lumps.hpp"

#include "binary_reader.hpp"
#include "openbl/formats/error.hpp"

#include <algorithm>
#include <cstring>
#include <numeric>

namespace openbl::formats {

namespace {

constexpr std::size_t kEntries = 8;                               // Behind "VBSP" and the version.
constexpr std::size_t kHeader = kEntries + 16 * bsp_lump::Count + 4; // The lumps' entries and the map's revision.

void put_u16(std::vector<std::byte>& out, std::uint16_t v) {
    out.push_back(static_cast<std::byte>(v & 0xff));
    out.push_back(static_cast<std::byte>(v >> 8));
}

void put_u32(std::vector<std::byte>& out, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) {
        out.push_back(static_cast<std::byte>((v >> (8 * k)) & 0xff));
    }
}

void set_u32(std::vector<std::byte>& out, std::size_t at, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) {
        out[at + static_cast<std::size_t>(k)] = static_cast<std::byte>((v >> (8 * k)) & 0xff);
    }
}

// The game lump's parts, if they lie in it one behind the other after its
// directory, as the compiler wrote them.
bool take_game_lump(std::span<const std::byte> file, std::size_t at, std::size_t size, std::vector<BspLumps::GamePart>& out) {
    if (size < 4) {
        return false;
    }
    const std::uint32_t count = detail::load_u32(file.data() + at);
    if (count > (size - 4) / 16) {
        return false;
    }
    std::size_t next = at + 4 + 16 * static_cast<std::size_t>(count);
    std::vector<BspLumps::GamePart> parts;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::byte* e = file.data() + at + 4 + 16 * static_cast<std::size_t>(i);
        BspLumps::GamePart part;
        part.id = detail::load_u32(e);
        part.flags = detail::load_u16(e + 4);
        part.version = detail::load_u16(e + 6);
        const std::size_t offset = detail::load_u32(e + 8), length = detail::load_u32(e + 12);
        if (offset != next || length > at + size - offset) {
            return false;
        }
        part.bytes.assign(file.begin() + static_cast<std::ptrdiff_t>(offset), file.begin() + static_cast<std::ptrdiff_t>(offset + length));
        next = offset + length;
        parts.push_back(std::move(part));
    }
    if (next != at + size) {
        return false;
    }
    out = std::move(parts);
    return true;
}

} // namespace

BspLumps::GamePart* BspLumps::game_part(std::uint32_t id) {
    const auto it = std::find_if(game.begin(), game.end(), [&](const GamePart& p) { return p.id == id; });
    return it == game.end() ? nullptr : &*it;
}

const BspLumps::GamePart* BspLumps::game_part(std::uint32_t id) const {
    const auto it = std::find_if(game.begin(), game.end(), [&](const GamePart& p) { return p.id == id; });
    return it == game.end() ? nullptr : &*it;
}

BspLumps::GamePart& BspLumps::make_game_part(std::uint32_t id, std::uint16_t part_version) {
    if (GamePart* part = game_part(id)) {
        return *part;
    }
    game.push_back({id, 0, part_version, {}});
    return game.back();
}

void BspLumps::remove_game_part(std::uint32_t id) {
    std::erase_if(game, [&](const GamePart& p) { return p.id == id; });
}

BspLumps read_bsp_lumps(std::span<const std::byte> bsp) {
    if (bsp.size() < kHeader || std::memcmp(bsp.data(), "VBSP", 4) != 0) {
        throw FormatError("BSP: not a map");
    }
    BspLumps out;
    out.version = static_cast<std::int32_t>(detail::load_u32(bsp.data() + 4));
    if (out.version != kBspVersion) {
        throw FormatError("BSP: unsupported version " + std::to_string(out.version));
    }
    out.map_revision = static_cast<std::int32_t>(detail::load_u32(bsp.data() + kHeader - 4));
    // In the file's order, to know what stands between them.
    std::array<std::size_t, bsp_lump::Count> order{};
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::array<std::size_t, bsp_lump::Count> sizes{};
    for (std::size_t i = 0; i < bsp_lump::Count; ++i) {
        const std::byte* e = bsp.data() + kEntries + 16 * i;
        BspLumps::Lump& lump = out.lumps[i];
        lump.offset = detail::load_u32(e);
        sizes[i] = detail::load_u32(e + 4);
        lump.version = detail::load_u32(e + 8);
        std::memcpy(lump.ident.data(), e + 12, 4);
        if (lump.offset > bsp.size() || sizes[i] > bsp.size() - lump.offset) {
            throw FormatError("BSP: lump out of range");
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return out.lumps[a].offset != out.lumps[b].offset ? out.lumps[a].offset < out.lumps[b].offset : sizes[a] < sizes[b];
    });
    std::size_t at = kHeader;
    for (const std::size_t i : order) {
        BspLumps::Lump& lump = out.lumps[i];
        if (lump.offset == 0) {
            continue; // It has no place.
        }
        if (lump.offset < at) {
            throw FormatError("BSP: lumps lie over each other");
        }
        if (sizes[i] == 0) {
            continue; // Only its place: what fills up to there is the next one's.
        }
        lump.before.assign(bsp.begin() + static_cast<std::ptrdiff_t>(at), bsp.begin() + static_cast<std::ptrdiff_t>(lump.offset));
        if (i != bsp_lump::GameLump || !take_game_lump(bsp, lump.offset, sizes[i], out.game)) {
            lump.bytes.assign(bsp.begin() + static_cast<std::ptrdiff_t>(lump.offset),
                              bsp.begin() + static_cast<std::ptrdiff_t>(lump.offset + sizes[i]));
        }
        at = std::max(at, lump.offset + sizes[i]);
    }
    out.after.assign(bsp.begin() + static_cast<std::ptrdiff_t>(at), bsp.end());
    return out;
}

std::vector<std::byte> write_bsp_lumps(const BspLumps& lumps) {
    // The game lump as it will stand: its parts' places are the file's, set below.
    std::vector<std::byte> game;
    const bool parts = lumps.lumps[bsp_lump::GameLump].bytes.empty() && !lumps.game.empty();
    if (parts) {
        put_u32(game, static_cast<std::uint32_t>(lumps.game.size()));
        std::size_t at = 4 + 16 * lumps.game.size();
        for (const BspLumps::GamePart& part : lumps.game) {
            put_u32(game, part.id);
            put_u16(game, part.flags);
            put_u16(game, part.version);
            put_u32(game, static_cast<std::uint32_t>(at)); // From the lump's start, until that is known.
            put_u32(game, static_cast<std::uint32_t>(part.bytes.size()));
            at += part.bytes.size();
        }
        for (const BspLumps::GamePart& part : lumps.game) {
            game.insert(game.end(), part.bytes.begin(), part.bytes.end());
        }
    }
    const auto bytes_of = [&](std::size_t i) -> const std::vector<std::byte>& {
        return i == bsp_lump::GameLump && parts ? game : lumps.lumps[i].bytes;
    };

    // Those with a place in its order (an empty one before the one that
    // took the place it stood at), then the new ones.
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < bsp_lump::Count; ++i) {
        if (lumps.lumps[i].offset != 0) {
            order.push_back(i);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const auto& x = lumps.lumps[a];
        const auto& y = lumps.lumps[b];
        return x.offset != y.offset ? x.offset < y.offset : bytes_of(a).empty() && !bytes_of(b).empty();
    });
    for (std::size_t i = 0; i < bsp_lump::Count; ++i) {
        if (lumps.lumps[i].offset == 0 && !bytes_of(i).empty()) {
            order.push_back(i);
        }
    }

    std::vector<std::byte> out(kHeader, std::byte{0});
    std::memcpy(out.data(), "VBSP", 4);
    set_u32(out, 4, static_cast<std::uint32_t>(lumps.version));
    set_u32(out, kHeader - 4, static_cast<std::uint32_t>(lumps.map_revision));
    for (std::size_t i = 0; i < bsp_lump::Count; ++i) {
        set_u32(out, kEntries + 16 * i + 8, lumps.lumps[i].version);
        std::memcpy(out.data() + kEntries + 16 * i + 12, lumps.lumps[i].ident.data(), 4);
    }
    const auto fill = [&](const std::vector<std::byte>& with) {
        const std::size_t need = (4 - out.size() % 4) % 4;
        if (with.size() == need) {
            out.insert(out.end(), with.begin(), with.end());
        } else {
            out.resize(out.size() + need, std::byte{0});
        }
    };
    for (const std::size_t i : order) {
        const std::vector<std::byte>& bytes = bytes_of(i);
        if (bytes.empty()) {
            // Where the next one will stand.
            set_u32(out, kEntries + 16 * i, static_cast<std::uint32_t>((out.size() + 3) / 4 * 4));
            continue;
        }
        fill(lumps.lumps[i].before);
        set_u32(out, kEntries + 16 * i, static_cast<std::uint32_t>(out.size()));
        set_u32(out, kEntries + 16 * i + 4, static_cast<std::uint32_t>(bytes.size()));
        const std::size_t start = out.size();
        out.insert(out.end(), bytes.begin(), bytes.end());
        if (i == bsp_lump::GameLump && parts) {
            for (std::size_t p = 0; p < lumps.game.size(); ++p) {
                const std::size_t entry = start + 4 + 16 * p + 8;
                set_u32(out, entry, detail::load_u32(out.data() + entry) + static_cast<std::uint32_t>(start));
            }
        }
    }
    fill(lumps.after);
    return out;
}

} // namespace openbl::formats
