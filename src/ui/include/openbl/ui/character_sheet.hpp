#pragma once

// The character screen (docs/UI.md#character-sheet): the original's
// "character editor" (key C) with its Sheet, Info and Quest Log tabs (key L
// opens the last). Its layout is in the client's code, not in a data file:
// measured on footage of the original at 1280x720, where it is a 1024x768
// layout stretched to the screen (a 16x16 bubble is drawn 20x15).

#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/character.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::ui {

class CharacterSheet {
public:
    enum class Tab { Sheet, Info, QuestLog };

    explicit CharacterSheet(render::UiRenderer& ui) : ui_(ui) {}

    Tab tab = Tab::Sheet;
    // The name in the header (the original's "name" setting; "unnamed" by
    // default).
    std::string name = "unnamed";
    // The quest log's region: "santamonica", "downtown", "hollywood" or
    // "chinatown" (the one being played is lit).
    std::string region = "santamonica";

    // The tab under a point of the screen, if any (clicking it switches).
    std::optional<Tab> tab_at(float x, float y) const;
    // The mouse is at (x, y) on the screen: a stat under it fills the
    // description box, which keeps the last one pointed at.
    void point(float x, float y);

    void draw(const sim::Character& character);

private:
    void draw_header(const sim::Character& character);
    void draw_sheet(const sim::Character& character);
    void draw_info(const sim::Character& character);
    void draw_quests(const sim::Character& character);
    // A section title over a divider, centred on `cx`, the divider from x0 to x1.
    void title(float cx, float x0, float x1, float y, std::string_view text);
    void bubbles(float x, float y, int count, int filled, int base);
    // A texture at its own size in the 1024x768 layout (x1.25, x0.9375 at
    // 1280x720), its corner at (x, y).
    void art(std::string_view file, float x, float y);

    // Measured 1280x720 coordinates to the screen's.
    float X(float x) const { return x * ui_.width() / 1280.0f; }
    float Y(float y) const { return y * ui_.height() / 720.0f; }
    const render::UiFont* font(std::string_view face, int tall_at_720) const;

    void draw_description(const sim::Character& character);

    render::UiRenderer& ui_;
    // Each stat row as last drawn: where (screen), which stat, which group
    // (0-2 the attributes' columns, 3-5 the abilities', 6 disciplines).
    struct Row {
        float x0, y0, x1, y1;
        std::string stat;
        int group;
    };
    std::vector<Row> rows_;
    std::optional<std::pair<std::string, int>> described_;
};

} // namespace openbl::ui
