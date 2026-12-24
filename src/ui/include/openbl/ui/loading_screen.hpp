#pragma once

// The loading screen (docs/scripting/travel.md#the-loading-screen):
// client.dll's CLoadingDiscPanel, shown as a level loads (the server's
// "vloadtips <map> <story state> ..."): interface/TipInfoScreen/
// Background_Default, a tip from vdata/system/loadingtips.txt in its frame
// (Overlay_Tip, a lightbulb, for "Game" tips; Overlay_Info for "World"
// ones), and the loading bar (LoadingBar_Empty, LoadingBar_Full), laid out
// as the original's (0x101670d0, 0x10167460).

#include "openbl/game/travel.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>

namespace openbl::ui {

class LoadingScreen {
public:
    explicit LoadingScreen(render::UiRenderer& ui) : ui_(ui) {}

    void open(std::optional<game::LoadingTip> tip);
    void close() { open_ = false; }
    // The load is over: the screen fades out over the game, and closes.
    void fade_out() { fading_ = open_; }
    bool is_open() const { return open_; }
    bool fading() const { return open_ && fading_; }
    // How far the load has got, 0 to 1.
    void set_progress(float p) { progress_ = p; }
    // `dt`: seconds since the last frame, for the fade.
    void draw(float dt = 0);

private:
    render::UiRenderer& ui_;
    bool open_ = false;
    bool fading_ = false;
    float shown_ = 1; // Its opacity as it fades.
    std::optional<game::LoadingTip> tip_;
    float progress_ = 0;
};

} // namespace openbl::ui
