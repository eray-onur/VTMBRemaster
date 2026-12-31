#include "openbl/ui/mod_elements.hpp"

namespace openbl::ui {

void draw_mod_elements(render::UiRenderer& ui, std::span<const game::InterfaceDraw> draws) {
    using Kind = game::InterfaceDraw::Kind;
    for (const game::InterfaceDraw& d : draws) {
        const render::UiRect at{d.at.x, d.at.y, d.at.w, d.at.h}, part{d.part.x, d.part.y, d.part.w, d.part.h};
        const render::UiColor colour{d.colour.r, d.colour.g, d.colour.b, d.colour.a};
        ui.set_clip(d.clip ? std::optional(render::UiRect{d.clip->x, d.clip->y, d.clip->w, d.clip->h}) : std::nullopt);
        switch (d.kind) {
        case Kind::Fill:
            ui.fill(at, colour);
            break;
        case Kind::Text:
            if (const render::UiFont* font = ui.font_file(d.name, d.scale)) {
                ui.text(*font, d.at.x, d.at.y, d.text, colour);
            }
            break;
        case Kind::Picture:
            if (d.mod) {
                ui.image_own(*d.mod, std::string(game::kModPictures) + d.name, at, colour, part, d.turned);
            } else if (d.turned != 0) {
                ui.image_rotated(d.name, at, d.turned, colour);
            } else {
                ui.image(d.name, at, colour, part);
            }
            break;
        }
    }
    ui.set_clip(std::nullopt);
}

} // namespace openbl::ui
