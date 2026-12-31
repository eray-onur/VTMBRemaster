#pragma once

// The options menu (docs/UI.md#options): gameui.dll's COptionsDialog over
// the main menu, a tab per page (Keyboard, Mouse, Audio, Video, Visual,
// Gameplay) laid out by resource/OptionsSub*.res, then OK and Cancel.
// OpenBL's: a seventh page, Remaster, with OpenBL's own visual options and
// the Original Look box that draws the game without them; and an eighth,
// Mods, while a mod with settings is played (docs/MODS.md#settings). The
// pages' check boxes, sliders and drop-down lists edit a copy of the
// settings, and the Keyboard page a copy of the key bindings (Set New Key,
// Clear Key, Use Defaults), which OK keeps and Cancel drops.

#include "openbl/formats/localization.hpp"
#include "openbl/game/options.hpp"
#include "openbl/render/ui_renderer.hpp"
#include "openbl/vfs/mod_settings.hpp"

#include <optional>
#include <string>
#include <vector>

namespace openbl::ui {

class OptionsDialog {
public:
    // `resolutions`: the Video page's screen sizes ("1280 x 720");
    // `defaults`: cfg/default.cfg's bindings (Use Defaults).
    OptionsDialog(render::UiRenderer& ui, const formats::Localization& strings, game::KeyTable keys,
                  game::Bindings defaults, std::vector<std::string> resolutions);

    enum class Tab { Keyboard, Mouse, Audio, Video, Visual, Gameplay, Remaster, Mods };
    void open(const game::Settings& settings, const game::Bindings& bindings, const vfs::ModSettings& mods,
              Tab tab = Tab::Keyboard);
    const game::Settings& settings() const { return edited_; }
    const game::Bindings& bindings() const { return bindings_; }
    const vfs::ModSettings& mod_settings() const { return mods_; }
    Tab tab() const { return tab_; }
    // Set New Key was clicked: the next key or button pressed (by its name,
    // platform::Input's) is bound to the selected action; Escape gives up.
    bool capturing() const { return capturing_ || mod_capture_; }
    void key(std::string_view name);

    enum class Action { None, Ok, Cancel };
    // The mouse at (x, y), the left button `held` (a slider follows it).
    void point(float x, float y, bool held);
    Action click(float x, float y);
    void scroll(int rows);

    void draw();

private:
    // A control of a page, at its .res place (units from the page's corner).
    struct Control {
        enum class Kind { Check, Slider, Combo, Note } kind;
        float x, y, w, h;
        std::string label;
        bool* check = nullptr;
        bool inverted = false; // Ticked when *check is false.
        bool dimmed = false;   // Drawn dim, and takes no click (under Original Look, or without what it works on).
        float* value = nullptr;
        float lo = 0, hi = 1;
        std::string lo_label, hi_label;
        int* choice = nullptr;
        std::vector<std::string> choices;
    };
    std::vector<Control> controls();
    std::string text(const char* token, const char* fallback) const;
    // 1280x720 coordinates (measured on footage) and page units to the screen.
    render::UiRect px(float x, float y, float w, float h) const;
    render::UiRect page(float x, float y, float w, float h) const;
    render::UiRect slider_track(const Control& c) const;
    render::UiRect combo_box(const Control& c) const;
    render::UiRect tab_box(std::size_t i) const;
    std::size_t tabs() const; // Without the Mods page if there is nothing to set.
    void draw_keyboard();
    // A line of the Mods page: a mod's name, or one of its settings.
    struct ModRow {
        const vfs::ModSettings::Group* group;
        const vfs::ModSetting* setting;
    };
    std::vector<ModRow> mod_rows() const;
    render::UiRect mod_row(std::size_t shown) const;
    std::optional<std::size_t> mod_row_at(float x, float y) const;
    void scroll_mods(int rows);
    void click_mods(float x, float y);
    void draw_mods();
    void draw_check(const render::UiRect& box, bool ticked, bool dimmed);

    render::UiRenderer& ui_;
    const formats::Localization& strings_;
    game::KeyTable table_;
    game::Bindings defaults_, bindings_;
    std::vector<game::KeyBinding> keys_; // The rows, from bindings_.
    std::vector<std::string> resolutions_;
    game::Settings edited_;
    vfs::ModSettings mods_;
    std::size_t mod_first_ = 0;
    std::optional<std::size_t> mod_hover_; // The row pointed at.
    // The Frame rate limit's choices (game::kFrameRateLimits, with the
    // settings' own fps_max if it is not one of them) and the one chosen.
    std::vector<float> fps_values_;
    int fps_choice_ = 0;
    bool capturing_ = false;
    std::optional<std::size_t> mod_capture_; // The row of the Mods page whose key is asked for.
    Tab tab_ = Tab::Keyboard;
    std::optional<std::size_t> dragging_; // A slider, by its index in controls().
    std::optional<std::size_t> dropped_;  // An open drop-down list.
    std::optional<std::size_t> key_selected_;
    std::size_t key_first_ = 0;
};

} // namespace openbl::ui
