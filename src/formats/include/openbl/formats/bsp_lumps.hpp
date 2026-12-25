#pragma once

// A map file taken apart into its lumps' bytes and put together again
// (docs/formats/maps.md#writing-a-map): what OpenBL's map builder works on.
// A file read and written with nothing changed is the same file, byte for
// byte; so it is for all the game's maps.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace openbl::formats {

struct BspLumps {
    std::int32_t version = kBspVersion;
    std::int32_t map_revision = 0;

    struct Lump {
        std::vector<std::byte> bytes;
        std::uint32_t version = 0;
        std::array<std::byte, 4> ident{};
        // Where it stood in the file read: lumps are written in the order of
        // these, each at the next multiple of 4, and those without one (new
        // ones) behind the others, by their numbers. An empty lump that had a
        // place keeps one.
        std::uint32_t offset = 0;
        // What filled the file up to it: zeros, but for a few maps.
        std::vector<std::byte> before;
    };
    std::array<Lump, bsp_lump::Count> lumps;

    // The game lump (35) in its parts, whose places in the file its
    // directory holds: written from these. (lumps[35].bytes is used instead
    // where a file's game lump could not be taken apart.)
    struct GamePart {
        std::uint32_t id = 0; // 'sprp' as 0x73707270.
        std::uint16_t flags = 0;
        std::uint16_t version = 0;
        std::vector<std::byte> bytes;
    };
    std::vector<GamePart> game;
    std::vector<std::byte> after; // What filled the file's end up to a multiple of 4.

    GamePart* game_part(std::uint32_t id);
    const GamePart* game_part(std::uint32_t id) const;
    // The part with that id, made (empty, at the end) if there is none.
    GamePart& make_game_part(std::uint32_t id, std::uint16_t part_version);
    void remove_game_part(std::uint32_t id);
};

// Throws FormatError if it is no map.
BspLumps read_bsp_lumps(std::span<const std::byte> bsp);
std::vector<std::byte> write_bsp_lumps(const BspLumps& lumps);

} // namespace openbl::formats
