#pragma once

// The loading screen (docs/scripting/travel.md#the-loading-screen):
// client.dll's CLoadingDiscPanel, shown as a level loads (the server's
// "vloadtips <map> <story state> ..."): interface/TipInfoScreen/
// Background_Default, a tip from vdata/system/loadingtips.txt in its frame
// (Overlay_Tip, a lightbulb, for "Game" tips; Overlay_Info for "World"
// ones), and the loading bar (LoadingBar_Empty, LoadingBar_Full). The
// frame's panel and the bar's place are OpenBL's, from the art (not
// measured against the original).

#include "openbl/game/travel.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>

namespace openbl::ui {

class LoadingScreen {
public:
    explicit LoadingScreen(render::UiRenderer& ui) : ui_(ui) {}

    void open(std::optional<game::LoadingTip> tip);
    void close() { open_ = false; }
    bool is_open() const { return open_; }
    // How far the load has got, 0 to 1.
    void set_progress(float p) { progress_ = p; }
    void draw();

private:
    render::UiRenderer& ui_;
    bool open_ = false;
    std::optional<game::LoadingTip> tip_;
    float progress_ = 0;
};

} // namespace openbl::ui
