#pragma once

// A model entity's render keys (docs/RENDERING.md#render-keys): rendermode,
// renderfx, renderamt and rendercolor, as the original's client draws by
// them. Every renderable is asked its blend each frame (C_BaseEntity's
// GetFxBlend, client.dll 0x100a1400) and its colour (GetColorModulation,
// 0x100a1a20). The opaque pass (CViewRender::DrawOpaqueRenderables,
// 0x10199e1f) leaves out one whose blend is under 255 and draws the rest at
// full strength; the translucent pass (0x1019a223), which has the entities
// whose rendermode is not 0 (IsTransparent, 0x1009fca0), leaves out a blend
// of 0 and draws the rest that strong. Both tint by the colour.

#include <array>

namespace openbl::sim {

class Entity;

struct ModelLook {
    bool drawn = true;                            // Not left out of the frame.
    float alpha = 1.0f;                           // 1 in the normal mode.
    std::array<float, 3> color{1.0f, 1.0f, 1.0f}; // What lights it, times this.
    bool operator==(const ModelLook&) const = default;
};

// GetFxBlend's answer, 0 to 255: `amount` (renderamt) in a rendermode other
// than 0 and 255 in the normal mode, unless `fx` (renderfx) says otherwise:
// 1 to 4 pulse round the amount, 5 and 6 fade out and 7 and 8 in, 9 to 13
// switch between the amount and nothing, 28 (the game's own) beats.
// `index` puts entities out of step with each other (the entity's number).
// OpenBL's: the fades count 60 steps a second from the map's start (the
// original steps once each frame the entity is in a drawn leaf). 15 and 16
// (by the distance to the viewer) and the game's own 30 to 35 are not
// built: as no effect.
int fx_blend(int mode, int fx, int amount, double time, int index);

ModelLook model_look(int mode, int fx, int amount, const std::array<int, 3>& color, double time, int index);

// Whether an entity is a model (its model a .mdl) with a render key that
// changes how it is drawn: a rendermode or renderfx other than 0, or a
// rendercolor other than white. Or a brush entity with a rendermode or
// renderfx: the world renderer leaves out one that is not drawn (the
// Unofficial Patch's slab over the beach house's beach, renderamt 0), and
// draws the others as if they had none.
bool has_render_keys(const Entity& e);
// Its look by its keys now (the Color and Alpha inputs change them).
ModelLook model_look(const Entity& e, double time);

} // namespace openbl::sim
