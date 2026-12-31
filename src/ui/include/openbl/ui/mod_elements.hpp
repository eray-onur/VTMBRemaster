#pragma once

// Paints the interface elements of mods' own (docs/MODS.md#interface), which
// game::ModInterface has laid out.

#include "openbl/game/mod_interface.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <span>

namespace openbl::ui {

void draw_mod_elements(render::UiRenderer& ui, std::span<const game::InterfaceDraw> draws);

} // namespace openbl::ui
