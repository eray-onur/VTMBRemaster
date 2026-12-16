#pragma once

// func_breakable_surf, breakable glass (vampire.dll's CBreakableSurface;
// docs/scripting/props.md#func_breakable_surf): what the client needs to
// draw one, its panes.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <bitset>
#include <cstdint>
#include <optional>

namespace openbl::sim {

class World;

// A breakable surface's panes as the client's C_BreakableSurface keeps
// them (the server's messages 0 to 3 and its networked corner, normal,
// counts and panel sizes). Before it breaks, the brush is drawn as it is;
// broken, the panes left are drawn instead.
struct GlassPanes {
    bool broken = false;
    int wide = 0, high = 0;           // Panes across and up (at most 16 each).
    formats::Vec3 corner{};           // Pane (0, 0)'s corner.
    formats::Vec3 right{}, up{};      // Unit steps across and up (from the normal's angles).
    formats::Vec3 normal{};           // Toward the side it was broken from.
    float panel_width = 0, panel_height = 0;
    int surface_type = 0;             // 0 glass, 1 tile.
    std::bitset<256> solid;           // Pane (w, h) at w * 16 + h: still there.
    std::uint32_t revision = 0;       // Changes whenever any of this does.
    bool pane(int w, int h) const {
        // Out of range counts as there (the client's IsPanelSolid).
        return w < 0 || h < 0 || w >= wide || h >= high || solid[static_cast<std::size_t>(w * 16 + h)];
    }
};

// The panes of func_breakable_surf `id`; nullopt for anything else.
std::optional<GlassPanes> glass_panes(const World& world, EntityId id);

} // namespace openbl::sim
