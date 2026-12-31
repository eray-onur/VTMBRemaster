#include "openbl/ui/options_dialog.hpp"

#include "openbl/game/wall_cover.hpp"
#include "openbl/ui/vgui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <tuple>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;
using namespace vgui;

// Measured on footage of the original at 1280x720: the frame (centred), the
// title's baseline, the tabs, the page (sheet) and the OK and Cancel buttons.
constexpr UiRect kDialog{141, 171, 1000, 380};
constexpr float kTitleBaseline = 198;
constexpr float kTabX = 147, kTabY = 201, kTabH = 23, kTabsW = 966;
constexpr float kTabTextX = 8, kTabBaseline = 219;
constexpr UiRect kSheet{147, 224, 987, 291};
constexpr UiRect kOk{859, 519, 127, 22}, kCancel{996, 519, 127, 22};
constexpr float kButtonTextX = 8, kButtonBaseline = 18; // From the button's top.
// The pages' .res units: from the sheet's inner corner, 1.25 x 0.9375 pixels at 1280x720.
constexpr float kPageX = 148, kPageY = 225, kUnitX = 1.25f, kUnitY = 0.9375f;

// The keyboard page's list (OptionsSubKeyboard.res) and its parts, in pixels
// at 720 from the list's corner (footage).
constexpr UiRect kKeyList{12, 12, 480, 258};
constexpr float kHeaderH = 17, kHeaderBaseline = 14, kRowsTop = 21, kRowPitch = 20, kRowH = 18, kRowBaseline = 17;
constexpr float kKeyColumns[] = {0, 304, 429};
constexpr float kScrollW = 18;
constexpr UiRect kDefaults{12, 278, 160, 24}, kSetKey{182, 278, 140, 24}, kClearKey{332, 278, 160, 24};

const char* const kTabTokens[][2] = {{"GameUI_Keyboard", "Keyboard"}, {"GameUI_Mouse", "Mouse"},
                                     {"GameUI_Audio", "Audio"},       {"GameUI_Video", "Video"},
                                     {"GameUI_Visual", "Visual"},     {"GameUI_Gameplay", "Gameplay"},
                                     {"", "Remaster"},                {"", "Mods"}}; // The last two are OpenBL's.

// The Mods page (OpenBL's), at 1280x720: its list, a row's parts, the help
// for the row pointed at and Use Defaults.
constexpr UiRect kModList{159, 234, 963, 211}, kModDefaults{159, 487, 160, 22};
constexpr std::size_t kModRows = 10;
constexpr float kModRowH = 21, kModNameX = 24, kModValueX = 640, kModValueW = 280, kModArrowW = 21;
constexpr float kModHelpY = 462, kModHelpPitch = 17;

// The Remaster page (OpenBL's): Original Look and its note on a line of
// their own, then game::kOwnVisualOptions in columns of
// game::kOwnVisualColumns boxes. A box takes clicks to kOwnW units, short of
// the next column.
constexpr float kOwnX = 40, kOwnPitchX = 255, kOwnW = 240;
constexpr float kOwnLookY = 12, kOwnY = 52, kOwnPitchY = 24;

// A frame rate limit as the Video page lists it: "60"; 0 is Unlimited.
std::string fps_label(float fps) {
    if (fps == 0.0f) {
        return "Unlimited";
    }
    char buf[16];
    std::snprintf(buf, sizeof buf, "%g", fps);
    return buf;
}

} // namespace

OptionsDialog::OptionsDialog(render::UiRenderer& ui, const formats::Localization& strings, game::KeyTable keys,
                             game::Bindings defaults, std::vector<std::string> resolutions)
    : ui_(ui), strings_(strings), table_(std::move(keys)), defaults_(std::move(defaults)), bindings_(defaults_),
      keys_(game::key_bindings(table_, bindings_)), resolutions_(std::move(resolutions)) {}

void OptionsDialog::open(const game::Settings& settings, const game::Bindings& bindings, const vfs::ModSettings& mods,
                         Tab tab) {
    edited_ = settings;
    mods_ = mods;
    mod_first_ = 0;
    mod_hover_.reset();
    // The frame rate limits, Unlimited last; a limit set by hand in
    // config.cfg goes among them in its order.
    fps_values_.assign(std::begin(game::kFrameRateLimits), std::end(game::kFrameRateLimits));
    if (std::find(fps_values_.begin(), fps_values_.end(), edited_.fps_max) == fps_values_.end()) {
        fps_values_.insert(std::find_if(fps_values_.begin(), fps_values_.end(),
                                        [&](float v) { return v == 0.0f || v > edited_.fps_max; }),
                           edited_.fps_max);
    }
    fps_choice_ = static_cast<int>(std::find(fps_values_.begin(), fps_values_.end(), edited_.fps_max) - fps_values_.begin());
    bindings_ = bindings;
    keys_ = game::key_bindings(table_, bindings_);
    capturing_ = false;
    tab_ = static_cast<std::size_t>(tab) < tabs() ? tab : Tab::Keyboard;
    dragging_.reset();
    dropped_.reset();
    key_selected_.reset(); // None, until a row is clicked.
    key_first_ = 0;
}

std::string OptionsDialog::text(const char* token, const char* fallback) const {
    const auto it = strings_.tokens.find(token);
    std::string s = it != strings_.tokens.end() ? it->second : fallback;
    std::erase(s, '\r');
    return s;
}

UiRect OptionsDialog::px(float x, float y, float w, float h) const {
    const float sx = ui_.width() / 1280.0f, sy = ui_.height() / 720.0f;
    return {std::floor(x * sx), std::floor(y * sy), std::round(w * sx), std::round(h * sy)};
}

UiRect OptionsDialog::page(float x, float y, float w, float h) const {
    return px(kPageX + x * kUnitX, kPageY + y * kUnitY, w * kUnitX, h * kUnitY);
}

std::vector<OptionsDialog::Control> OptionsDialog::controls() {
    using K = Control::Kind;
    game::Settings& s = edited_;
    auto check = [&](float x, float y, const char* token, const char* fallback, bool& value) {
        Control c{K::Check, x, y, 360, 28, text(token, fallback)};
        c.check = &value;
        return c;
    };
    auto slider = [&](float x, float y, float w, const char* token, const char* fallback, float& value, float lo,
                      float hi, std::string lo_label, std::string hi_label) {
        Control c{K::Slider, x, y, w, 60, text(token, fallback)};
        c.value = &value;
        c.lo = lo;
        c.hi = hi;
        c.lo_label = std::move(lo_label);
        c.hi_label = std::move(hi_label);
        return c;
    };
    auto combo = [&](float x, float y, const char* token, const char* fallback, int& value,
                     std::vector<std::string> choices) {
        Control c{K::Combo, x, y, 180, 68, text(token, fallback)};
        c.choice = &value;
        c.choices = std::move(choices);
        return c;
    };
    auto note = [&](const char* token, const char* fallback) {
        return Control{K::Note, 40, 6, 400, 60, text(token, fallback)};
    };
    switch (tab_) {
    case Tab::Keyboard:
    case Tab::Mods:
        return {};
    case Tab::Mouse:
        return {check(40, 32, "GameUI_ReverseMouse", "Reverse mouse", s.reverse_mouse),
                check(40, 54, "GameUI_MouseLook", "Mouse look", s.mouse_look),
                check(40, 78, "GameUI_MouseFilter", "Mouse filter", s.mouse_filter),
                slider(44, 164, 272, "GameUI_MouseSensitivity", "Mouse sensitivity", s.sensitivity, 1, 20, "", "")};
    case Tab::Audio:
        // The volume slider is made in code, not in OptionsSubAudio.res: its
        // place is the footage's.
        return {slider(40, 35, 180, "GameUI_SoundEffectVolume", "Volume", s.volume, 0, 1, "", ""),
                check(40, 104, "GameUI_EnableCaptions", "View Subtitles", s.subtitles),
                check(40, 128, "GameUI_DSP", "Environmental Effects", s.environmental_effects),
                check(40, 160, "GameUI_HiSound", "High Quality Audio", s.high_quality_audio),
                check(40, 184, "", "Lower Sounds Under Dialogue", s.dialogue_ducking), // OpenBL's.
                check(40, 208, "", "3D Sound", s.sound_3d),                              // OpenBL's.
                check(420, 104, "", "Room Reverb", s.room_reverb),                       // OpenBL's, a second column.
                check(420, 128, "", "Distance Effects", s.distance_effects),             // OpenBL's.
                check(420, 160, "", "Even Voice Levels", s.even_voices),                 // OpenBL's.
                check(420, 184, "", "Headphones", s.headphones),                         // OpenBL's.
                check(420, 208, "", "Storm Sounds", s.storm_sounds),                     // OpenBL's.
                check(40, 232, "", "Balanced Mix", s.balanced_mix),                      // OpenBL's.
                check(420, 232, "", "Restored Sounds", s.restored_sounds),               // OpenBL's.
                check(40, 256, "", "Music on the Beat", s.music_on_beat),                // OpenBL's.
                check(420, 256, "", "Small Sounds", s.small_sounds),                     // OpenBL's.
                check(40, 280, "", "Hunted Music", s.hunted_music),                      // OpenBL's.
                check(420, 280, "", "Hungry Hearts", s.hungry_hearts)};                  // OpenBL's.
    case Tab::Video: {
        // OpenBL's: the whole screen or a window (ticked: not windowed),
        // vertical sync and the field of view, under Bump Mapping;
        // anti-aliasing and the frame rate limit under Resolution (where the
        // .res places the Image Quality slider the footage lacks).
        Control fullscreen = check(340, 100, "", "Fullscreen", s.windowed);
        fullscreen.inverted = true;
        std::vector<std::string> limits;
        for (const float v : fps_values_) {
            limits.push_back(fps_label(v));
        }
        return {note("GameUI_NotifyVideo", "Changes to video settings will take\neffect the next time you launch\nVampire: Bloodlines."),
                combo(40, 76, "GameUI_Resolution", "Resolution", s.resolution, resolutions_),
                check(340, 76, "GameUI_BumpMapping", "Bump Mapping", s.bump_mapping),
                std::move(fullscreen),
                check(340, 124, "", "Vertical sync", s.vsync),
                slider(340, 164, 180, "", "Field of View", s.fov, game::kMinFov, game::kMaxFov,
                       std::to_string(static_cast<int>(game::kMinFov)), std::to_string(static_cast<int>(game::kMaxFov))),
                combo(40, 140, "", "Anti-aliasing", s.antialias, {"Off", "2x", "4x", "8x"}),
                combo(40, 204, "", "Frame rate limit", fps_choice_, std::move(limits))};
    }
    case Tab::Visual:
        return {note("GameUI_NotifyVisual", "Changes to visual settings will take\neffect immediately."),
                combo(40, 76, "GameUI_Shadows", "Shadows", s.shadows,
                      {text("GameUI_Shadow0", "None"), text("GameUI_Shadow1", "Simple"),
                       text("GameUI_Shadow2", "Complex"), text("GameUI_Shadow3", "Soft")}),
                slider(40, 140, 180, "GameUI_GeometricDetail", "Geometric Detail", s.geometric_detail, 0, 5,
                       text("GameUI_GeomDetailLow", "Low"), text("GameUI_GeomDetailHigh", "High")),
                check(340, 160, "GameUI_CombatEffects", "Combat Effects", s.combat_effects),
                slider(40, 216, 180, "GameUI_Gamma", "Gamma", s.gamma, 1, 3, "1.00", "3.00"),
                slider(340, 216, 180, "GameUI_Particles", "Particles", s.particles, 0.2f, 1,
                       text("GameUI_ParticlesMin", "Min"), text("GameUI_ParticlesMax", "Normal"))};
    case Tab::Gameplay:
    {
        std::vector<Control> out{
            check(40, 32, "GameUI_AutoDisc", "Auto Renew Disciplines", s.auto_renew_disciplines),
            check(40, 60, "GameUI_DamageFloaters", "Show Damage Floaters", s.damage_floaters),
            check(40, 88, "", "Aim at the Crosshair in Third Person", s.third_person_crosshair_aim), // OpenBL's.
            check(40, 116, "", "Over-the-Shoulder Camera for Guns", s.shoulder_view),                // OpenBL's.
            check(40, 144, "", "Always Show the Crosshair in Third Person", s.third_person_ring),    // OpenBL's.
            check(40, 172, "", "Alternative Balancing", s.alternative_balancing)};                   // OpenBL's.
        if (game::kWallCover) {
            out.push_back(check(40, 200, "", "Take Cover with Guns", s.wall_cover)); // OpenBL's.
        }
        return out;
    }
    case Tab::Remaster: {
        // OpenBL's own visual options, apart from the original's pages.
        // Original Look first: while it is ticked the others are not drawn
        // in the game, so they show dim here, keep their ticks for when it
        // is cleared, and take no click. So does Smooth Gradients while
        // Tone Mapping is cleared: it works on the view that one draws.
        std::vector<Control> out;
        Control look = check(kOwnX, kOwnLookY, "", "Original Look", s.original_look);
        look.w = kOwnW;
        out.push_back(std::move(look));
        out.push_back(Control{K::Note, kOwnX + kOwnPitchX, kOwnLookY, 480, 28, "Draws the game without the options below."});
        std::size_t column = 0, row = 0;
        for (const game::OwnVisualOption& option : game::kOwnVisualOptions) {
            if (row == game::kOwnVisualColumns[column]) {
                ++column;
                row = 0;
            }
            Control c = check(kOwnX + kOwnPitchX * static_cast<float>(column),
                              kOwnY + kOwnPitchY * static_cast<float>(row++), "", option.label, s.*option.value);
            c.w = kOwnW;
            c.dimmed = s.original_look || (option.value == &game::Settings::smooth_gradients && !s.tone_mapping);
            out.push_back(std::move(c));
        }
        return out;
    }
    }
    return {};
}

UiRect OptionsDialog::slider_track(const Control& c) const {
    // The track runs 3 pixels in from the control's left to 6 short of its
    // right, 32 below its top; the thumb reaches from 25 to 42 below it.
    const UiRect r = page(c.x, c.y, c.w, c.h);
    const UiRect a = px(0, 0, 3, 32), b = px(0, 0, 9, 3);
    return {r.x + a.w, r.y + a.h, r.w - b.w, b.h};
}

UiRect OptionsDialog::combo_box(const Control& c) const {
    const UiRect r = page(c.x, c.y, c.w, c.h);
    const UiRect off = px(0, 0, 1, 17), size = px(0, 0, 5, 18);
    return {r.x + off.w, r.y + off.h, r.w - size.w, size.h};
}

std::size_t OptionsDialog::tabs() const {
    return std::size(kTabTokens) - (mods_.groups().empty() ? 1 : 0);
}

UiRect OptionsDialog::tab_box(std::size_t i) const {
    // The original's six and Remaster were 137 wide; the eight share the same room.
    const float pitch = std::floor(kTabsW / static_cast<float>(tabs()));
    return px(kTabX + pitch * static_cast<float>(i), kTabY, pitch - 1, kTabH);
}

std::vector<OptionsDialog::ModRow> OptionsDialog::mod_rows() const {
    std::vector<ModRow> out;
    for (const vfs::ModSettings::Group& g : mods_.groups()) {
        out.push_back({&g, nullptr});
        for (const vfs::ModSetting& s : g.settings) {
            out.push_back({&g, &s});
        }
    }
    return out;
}

UiRect OptionsDialog::mod_row(std::size_t shown) const {
    return px(kModList.x, kModList.y + kModRowH * static_cast<float>(shown), kModList.w - kScrollW, kModRowH);
}

std::optional<std::size_t> OptionsDialog::mod_row_at(float x, float y) const {
    const std::size_t count = mod_rows().size();
    for (std::size_t i = 0; i < kModRows && mod_first_ + i < count; ++i) {
        if (inside(mod_row(i), x, y)) {
            return mod_first_ + i;
        }
    }
    return std::nullopt;
}

void OptionsDialog::scroll_mods(int rows) {
    const std::size_t count = mod_rows().size(), last = count > kModRows ? count - kModRows : 0;
    mod_first_ = static_cast<std::size_t>(
        std::clamp<long long>(static_cast<long long>(mod_first_) + rows, 0, static_cast<long long>(last)));
}

void OptionsDialog::click_mods(float x, float y) {
    if (inside(px(kModDefaults.x, kModDefaults.y, kModDefaults.w, kModDefaults.h), x, y)) {
        mods_.set_standard();
        return;
    }
    const UiRect list = px(kModList.x, kModList.y, kModList.w, kModList.h), sw = px(0, 0, kScrollW, kScrollW);
    if (inside({list.x + list.w - sw.w, list.y, sw.w, list.h}, x, y)) {
        scroll_mods(y < list.y + list.h / 2 ? -1 : 1);
        return;
    }
    const auto at = mod_row_at(x, y);
    if (!at) {
        return;
    }
    const ModRow row = mod_rows()[*at];
    if (!row.setting) {
        return;
    }
    // A switch anywhere on its line; the others by the arrows round the
    // value, or by its halves.
    const float from = px(kModValueX, 0, 0, 0).x, width = px(0, 0, kModValueW, 0).w;
    const bool on_value = x >= from && x < from + width;
    if (row.setting->kind != vfs::ModSetting::Kind::Switch && !on_value) {
        return;
    }
    if (row.setting->kind == vfs::ModSetting::Kind::Key) {
        mod_capture_ = at;
        return;
    }
    mods_.set(row.group->mod, row.setting->key,
              row.setting->next(mods_.value(row.group->mod, row.setting->key).value_or(""), x < from + width / 2 ? -1 : 1));
}

void OptionsDialog::point(float x, float y, bool held) {
    mod_hover_ = tab_ == Tab::Mods ? mod_row_at(x, y) : std::nullopt;
    if (!held) {
        dragging_.reset();
        return;
    }
    if (dragging_) {
        auto list = controls();
        if (*dragging_ < list.size()) {
            const Control& c = list[*dragging_];
            const UiRect t = slider_track(c);
            const float f = std::clamp((x - t.x) / std::max(t.w, 1.0f), 0.0f, 1.0f);
            *c.value = c.lo + f * (c.hi - c.lo);
        }
    }
    (void)y;
}

void OptionsDialog::scroll(int rows) {
    if (tab_ == Tab::Mods) {
        scroll_mods(rows);
        return;
    }
    if (tab_ != Tab::Keyboard) {
        return;
    }
    const UiRect list = page(kKeyList.x, kKeyList.y, kKeyList.w, kKeyList.h);
    const auto shown = static_cast<std::size_t>((list.h - px(0, 0, 0, kRowsTop).h) / px(0, 0, 0, kRowPitch).h);
    const std::size_t last = keys_.size() > shown ? keys_.size() - shown : 0;
    const long long first = static_cast<long long>(key_first_) + rows;
    key_first_ = static_cast<std::size_t>(std::clamp<long long>(first, 0, static_cast<long long>(last)));
}

void OptionsDialog::key(std::string_view name) {
    if (const auto at = std::exchange(mod_capture_, std::nullopt)) {
        // (The left button is what windows are pressed with.)
        const auto rows = mod_rows();
        if (*at < rows.size() && rows[*at].setting && !name.empty() && name != "ESCAPE" && name != "MOUSE1") {
            mods_.set(rows[*at].group->mod, rows[*at].setting->key, name);
        }
        return;
    }
    if (!capturing_ || name.empty()) {
        return;
    }
    capturing_ = false;
    if (name == "ESCAPE" || !key_selected_ || *key_selected_ >= keys_.size()) {
        return;
    }
    // The key now runs the selected action (taken from any it ran); an
    // action that had two keys keeps the first and the new one (OpenBL's:
    // the list shows two).
    const std::string command = keys_[*key_selected_].command;
    const std::vector<std::string> had = bindings_.keys(command);
    bindings_.unbind(name);
    if (had.size() >= 2 && std::find(had.begin(), had.end(), std::string(name)) == had.end()) {
        bindings_.unbind(keys_[*key_selected_].alternate.empty() ? had.back() : keys_[*key_selected_].alternate);
    }
    bindings_.bind(name, command);
    keys_ = game::key_bindings(table_, bindings_);
}

OptionsDialog::Action OptionsDialog::click(float x, float y) {
    auto list = controls();
    // An open drop-down list takes the click: a choice, or closing it.
    if (dropped_) {
        if (*dropped_ < list.size()) {
            const Control& c = list[*dropped_];
            const UiRect box = combo_box(c);
            for (std::size_t i = 0; i < c.choices.size(); ++i) {
                if (inside({box.x, box.y + box.h * static_cast<float>(i + 1), box.w, box.h}, x, y)) {
                    *c.choice = static_cast<int>(i);
                }
            }
            if (c.choice == &fps_choice_ && static_cast<std::size_t>(fps_choice_) < fps_values_.size()) {
                edited_.fps_max = fps_values_[static_cast<std::size_t>(fps_choice_)];
            }
        }
        dropped_.reset();
        return Action::None;
    }
    for (std::size_t i = 0; i < tabs(); ++i) {
        if (inside(tab_box(i), x, y)) {
            tab_ = static_cast<Tab>(i);
            return Action::None;
        }
    }
    if (inside(px(kOk.x, kOk.y, kOk.w, kOk.h), x, y)) {
        return Action::Ok;
    }
    if (inside(px(kCancel.x, kCancel.y, kCancel.w, kCancel.h), x, y)) {
        return Action::Cancel;
    }
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Control& c = list[i];
        const UiRect r = page(c.x, c.y, c.w, c.h);
        switch (c.kind) {
        case Control::Kind::Check:
            if (inside(r, x, y)) {
                if (!c.dimmed) {
                    *c.check = !*c.check;
                }
                return Action::None;
            }
            break;
        case Control::Kind::Slider: {
            const UiRect t = slider_track(c);
            const UiRect reach = px(0, 0, 0, 7); // The thumb reaches above and below the track.
            if (inside({t.x - reach.h, t.y - reach.h, t.w + 2 * reach.h, t.h + 3 * reach.h}, x, y)) {
                dragging_ = i;
                point(x, y, true);
                return Action::None;
            }
            break;
        }
        case Control::Kind::Combo:
            if (inside(combo_box(c), x, y)) {
                dropped_ = i;
                return Action::None;
            }
            break;
        case Control::Kind::Note:
            break;
        }
    }
    if (tab_ == Tab::Mods) {
        click_mods(x, y);
    }
    if (tab_ == Tab::Keyboard) {
        // Its buttons: the defaults back; the next key for the selected
        // action; the action's keys cleared.
        if (inside(page(kDefaults.x, kDefaults.y, kDefaults.w, kDefaults.h), x, y)) {
            bindings_ = defaults_;
            keys_ = game::key_bindings(table_, bindings_);
            return Action::None;
        }
        if (key_selected_ && *key_selected_ < keys_.size()) {
            if (inside(page(kSetKey.x, kSetKey.y, kSetKey.w, kSetKey.h), x, y)) {
                capturing_ = true;
                return Action::None;
            }
            if (inside(page(kClearKey.x, kClearKey.y, kClearKey.w, kClearKey.h), x, y)) {
                for (const std::string& k : bindings_.keys(keys_[*key_selected_].command)) {
                    bindings_.unbind(k);
                }
                keys_ = game::key_bindings(table_, bindings_);
                return Action::None;
            }
        }
        const UiRect lr = page(kKeyList.x, kKeyList.y, kKeyList.w, kKeyList.h);
        const UiRect scroll_w = px(0, 0, kScrollW, kScrollW);
        if (inside({lr.x + lr.w - scroll_w.w, lr.y, scroll_w.w, scroll_w.h}, x, y)) {
            scroll(-1);
        } else if (inside({lr.x + lr.w - scroll_w.w, lr.y + lr.h - scroll_w.h, scroll_w.w, scroll_w.h}, x, y)) {
            scroll(1);
        } else {
            const UiRect top = px(0, 0, kRowPitch, kRowsTop);
            for (std::size_t i = 0; key_first_ + i < keys_.size(); ++i) {
                const UiRect row{lr.x, lr.y + top.h + top.w * static_cast<float>(i), lr.w - scroll_w.w, top.w};
                if (row.y + row.h > lr.y + lr.h) {
                    break;
                }
                if (inside(row, x, y)) {
                    key_selected_ = key_first_ + i;
                }
            }
        }
    }
    return Action::None;
}

void OptionsDialog::draw_keyboard() {
    const float h = ui_.height();
    auto size = [&](float s) { return static_cast<int>(std::lround(s * h / 720.0f)); };
    const render::UiFont* rows = ui_.face("Tahoma", size(20), 500);
    const render::UiFont* header = ui_.face("Tahoma", size(16), 0);
    const render::UiFont* caps = ui_.face("Vamp_MainFont", size(26));
    const UiRect list = page(kKeyList.x, kKeyList.y, kKeyList.w, kKeyList.h);
    auto at = [&](float dx, float dy) {
        const UiRect d = px(0, 0, dx, dy);
        return std::pair{list.x + d.w, list.y + d.h};
    };
    const UiRect sw = px(0, 0, kScrollW, kScrollW);
    box(ui_, list, kListBg);
    const auto [hx, hy] = at(0, 0);
    const float head_h = px(0, 0, 0, kHeaderH).h;
    ui_.fill({hx + 1, hy + 1, list.w - sw.w - 1, head_h - 1}, kFrame);
    ui_.fill({hx + 1, hy + head_h - 1, list.w - sw.w - 1, 1}, kBorderBright);
    const char* titles[][2] = {{"GameUI_Action", "Action"}, {"GameUI_KeyButton", "Key/Button"}, {"GameUI_Alternate", "Alternate"}};
    for (std::size_t c = 0; c < 3; ++c) {
        const auto [cx, cy] = at(kKeyColumns[c], kHeaderBaseline);
        if (c > 0) {
            ui_.fill({cx, hy + 1, 1, head_h - 2}, kBorderBright);
        }
        if (header) {
            ui_.text(*header, cx + px(0, 0, 3, 0).w, cy, text(titles[c][0], titles[c][1]), kBright);
        }
    }
    for (std::size_t i = 0; key_first_ + i < keys_.size(); ++i) {
        const auto [rx, ry] = at(0, kRowsTop + kRowPitch * static_cast<float>(i));
        const float row_h = px(0, 0, 0, kRowH).h;
        if (ry + row_h > list.y + list.h - 1) {
            break;
        }
        const game::KeyBinding& k = keys_[key_first_ + i];
        const bool selected = key_first_ + i == key_selected_;
        if (selected) {
            ui_.fill({rx + 1, ry, list.w - sw.w - 1, row_h}, kSelected);
        }
        if (!rows) {
            continue;
        }
        // Waiting for its new key: the key column asks for it.
        static const std::string kWaiting = "???";
        const std::string* cells[] = {&k.action, selected && capturing_ ? &kWaiting : &k.key, &k.alternate};
        for (std::size_t c = 0; c < 3; ++c) {
            const auto [cx, cy] = at(kKeyColumns[c] + 3, kRowsTop + kRowPitch * static_cast<float>(i) + kRowBaseline);
            ui_.text(*rows, cx, cy, *cells[c], selected ? kBright : kRowText);
        }
    }
    // The scroll bar.
    ui_.fill({list.x + list.w - sw.w, list.y + 1, sw.w - 1, list.h - 2}, kFrame);
    for (const bool up : {true, false}) {
        const UiRect b{list.x + list.w - sw.w, up ? list.y : list.y + list.h - sw.h, sw.w, sw.h};
        box(ui_, {b.x + 1, b.y + 1, b.w - 2, b.h - 2});
        arrow(ui_, b.x + b.w / 2, b.y + b.h / 2, std::floor(b.w / 4), up, kDim);
    }
    // Its buttons; setting and clearing a key want a row selected.
    auto button = [&](const UiRect& r, const std::string& label, bool enabled) {
        const UiRect b = page(r.x, r.y, r.w, r.h);
        box(ui_, b);
        if (caps) {
            ui_.text(*caps, b.x + px(0, 0, kButtonTextX, 0).w, b.y + px(0, 0, 0, kButtonBaseline).h, label,
                     enabled ? kBright : kDim);
        }
    };
    button(kDefaults, text("GameUI_UseDefaults", "Use Defaults"), true);
    const bool chosen = key_selected_ && *key_selected_ < keys_.size();
    button(kSetKey, text("GameUI_SetNewKey", "Set New Key"), chosen);
    button(kClearKey, text("GameUI_ClearKey", "Clear Key"), chosen);
}

void OptionsDialog::draw_check(const UiRect& cb, bool ticked, bool dimmed) {
    // Light inside, the tick black (footage); a dimmed one's darker
    // (OpenBL's).
    box(ui_, cb, dimmed ? UiColor::rgba8(96, 99, 90) : UiColor::rgba8(160, 166, 150));
    if (ticked) {
        const float u = cb.w / 14.0f;
        for (int k = 0; k < 7; ++k) {
            // Down from the left to the low point, then up to the right.
            const float x = cb.x + (3 + k) * u;
            const float y = k < 3 ? cb.y + (6 + k) * u : cb.y + (8 - (k - 3) * 1.5f) * u;
            ui_.fill({std::floor(x), std::floor(y), std::ceil(u), std::ceil(2 * u)}, UiColor{0, 0, 0, 1});
        }
    }
}

void OptionsDialog::draw_mods() {
    const float h = ui_.height();
    auto size = [&](float s) { return static_cast<int>(std::lround(s * h / 720.0f)); };
    const render::UiFont* font = ui_.face("Tahoma", size(20), 500);
    const render::UiFont* small = ui_.face("Tahoma", size(16), 0);
    const render::UiFont* caps = ui_.face("Vamp_MainFont", size(26));
    // As much of a text as goes into `w`.
    const auto cut = [&](const render::UiFont& f, std::string s, float w) {
        if (ui_.text_width(f, s) <= w) {
            return s;
        }
        while (!s.empty() && ui_.text_width(f, s + "...") > w) {
            while (s.size() > 1 && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
                s.pop_back(); // The rest of a UTF-8 letter.
            }
            s.pop_back();
        }
        return s + "...";
    };
    const UiRect list = px(kModList.x, kModList.y, kModList.w, kModList.h), sw = px(0, 0, kScrollW, kScrollW);
    box(ui_, list, kListBg);
    const auto rows = mod_rows();
    const float base = px(0, 0, 0, 17).h;
    for (std::size_t i = 0; font && i < kModRows && mod_first_ + i < rows.size(); ++i) {
        const ModRow& row = rows[mod_first_ + i];
        const UiRect r = mod_row(i);
        if (!row.setting) {
            ui_.fill({r.x + 1, r.y + 1, r.w - 1, r.h - 1}, kFrame);
            ui_.text(*font, r.x + px(0, 0, 8, 0).w, r.y + base, cut(*font, row.group->name, r.w - px(0, 0, 16, 0).w), kHighlight);
            continue;
        }
        if (mod_hover_ == mod_first_ + i) {
            ui_.fill({r.x + 1, r.y + 1, r.w - 1, r.h - 1}, kSelected);
        }
        const vfs::ModSetting& s = *row.setting;
        const std::string value = mods_.value(row.group->mod, s.key).value_or("");
        const UiRect v{px(kModValueX, 0, 0, 0).x, r.y + 1, px(0, 0, kModValueW, 0).w, r.h - 2};
        const float name_x = r.x + px(0, 0, kModNameX, 0).w;
        ui_.text(*font, name_x, r.y + base, cut(*font, s.name, v.x - name_x - px(0, 0, 12, 0).w), kRowText);
        const std::string shown = s.shown(value);
        if (s.kind == vfs::ModSetting::Kind::Switch) {
            const UiRect b = px(0, 0, 14, 14);
            const UiRect cb{v.x + std::floor((v.w - b.h) / 2), r.y + std::floor((r.h - b.h) / 2), b.h, b.h};
            draw_check(cb, value == "1", false);
            continue;
        }
        if (s.kind == vfs::ModSetting::Kind::Key) {
            const bool asked = mod_capture_ == mod_first_ + i;
            box(ui_, v, asked ? kSelected : kFrame);
            const std::string key = cut(*font, asked ? text("OpenBL_PressKey", "Press a key") : shown, v.w - px(0, 0, 8, 0).w);
            ui_.text(*font, std::floor(v.x + (v.w - ui_.text_width(*font, key)) / 2), r.y + base, key, kBright);
            continue;
        }
        const float arrow_w = px(0, 0, kModArrowW, 0).w;
        const auto side = [&](float x, bool right, bool more) {
            box(ui_, {x, v.y, arrow_w, v.h}, kFrame);
            const float half = std::floor(v.h / 4), cx = x + arrow_w / 2, cy = v.y + v.h / 2;
            for (float k = 0; k < half; ++k) {
                ui_.fill({std::floor(right ? cx + half / 2 - k : cx - half / 2 + k), std::floor(cy - k), 1, 2 * k + 1},
                         more ? kBright : kControlBg);
            }
        };
        side(v.x, false, s.next(value, -1) != value);
        side(v.x + v.w - arrow_w, true, s.next(value, 1) != value);
        const std::string text = cut(*font, shown, v.w - 2 * arrow_w - px(0, 0, 8, 0).w);
        ui_.text(*font, std::floor(v.x + (v.w - ui_.text_width(*font, text)) / 2), r.y + base, text, kBright);
    }
    // The scroll bar.
    ui_.fill({list.x + list.w - sw.w, list.y + 1, sw.w - 1, list.h - 2}, kFrame);
    for (const bool up : {true, false}) {
        const UiRect b{list.x + list.w - sw.w, up ? list.y : list.y + list.h - sw.h, sw.w, sw.h};
        box(ui_, {b.x + 1, b.y + 1, b.w - 2, b.h - 2});
        const bool more = up ? mod_first_ > 0 : mod_first_ + kModRows < rows.size();
        arrow(ui_, b.x + b.w / 2, b.y + b.h / 2, std::floor(b.w / 4), up, more ? kDim : kControlBg);
    }
    // What the setting pointed at does, in two lines at most.
    if (small && mod_hover_ && *mod_hover_ < rows.size() && rows[*mod_hover_].setting) {
        std::istringstream words(rows[*mod_hover_].setting->help);
        std::string word, line;
        std::vector<std::string> lines;
        while (words >> word) {
            const std::string longer = line.empty() ? word : line + " " + word;
            if (lines.empty() && !line.empty() && ui_.text_width(*small, longer) > list.w) {
                lines.push_back(line);
                line = word;
            } else {
                line = longer;
            }
        }
        lines.push_back(line);
        for (std::size_t i = 0; i < lines.size(); ++i) {
            ui_.text(*small, list.x, px(0, kModHelpY + kModHelpPitch * static_cast<float>(i), 0, 0).y,
                     cut(*small, lines[i], list.w), kRowText);
        }
    }
    const UiRect b = px(kModDefaults.x, kModDefaults.y, kModDefaults.w, kModDefaults.h);
    box(ui_, b);
    if (caps) {
        ui_.text(*caps, b.x + px(0, 0, kButtonTextX, 0).w, b.y + px(0, 0, 0, kButtonBaseline).h,
                 text("GameUI_UseDefaults", "Use Defaults"), kBright);
    }
}

void OptionsDialog::draw() {
    const float h = ui_.height();
    auto size = [&](float s) { return static_cast<int>(std::lround(s * h / 720.0f)); };
    const render::UiFont* caps = ui_.face("Vamp_MainFont", size(26));
    const render::UiFont* field = ui_.face("Tahoma", size(20), 0);
    const render::UiFont* small = ui_.face("Tahoma", size(13), 0);

    // The frame, its title and the tabs over the sheet.
    box(ui_, px(kDialog.x, kDialog.y, kDialog.w, kDialog.h), kFrame);
    if (caps) {
        const std::string title = text("GameUI_Options", "Vampire Options");
        const float tw = ui_.text_width(*caps, title);
        ui_.text(*caps, std::floor(ui_.width() / 2 - tw / 2), px(0, kTitleBaseline, 0, 0).y, title, kTitle);
    }
    const UiRect sheet = px(kSheet.x, kSheet.y, kSheet.w, kSheet.h);
    box(ui_, sheet);
    for (std::size_t i = 0; i < tabs(); ++i) {
        const UiRect t = tab_box(i);
        const bool active = static_cast<std::size_t>(tab_) == i;
        // A tab: dark above and to the left, bright to the right; the active
        // one opens onto the sheet, the others are closed off below.
        ui_.fill({t.x, t.y, t.w, t.h + (active ? 1 : 0)}, kFrame);
        ui_.fill({t.x, t.y, t.w, 1}, kBorderDark);
        ui_.fill({t.x, t.y, 1, t.h}, kBorderDark);
        ui_.fill({t.x + t.w - 1, t.y, 1, t.h}, kBorderBright);
        if (!active) {
            ui_.fill({t.x, t.y + t.h - 1, t.w, 1}, kBorderBright);
        }
        if (caps) {
            ui_.text(*caps, t.x + px(0, 0, kTabTextX, 0).w, px(0, kTabBaseline, 0, 0).y,
                     text(kTabTokens[i][0], kTabTokens[i][1]), active ? kHighlight : kBright);
        }
    }

    // The page.
    if (tab_ == Tab::Keyboard) {
        draw_keyboard();
    } else if (tab_ == Tab::Mods) {
        draw_mods();
    }
    const auto list = controls();
    std::optional<std::size_t> drop;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Control& c = list[i];
        const UiRect r = page(c.x, c.y, c.w, c.h);
        auto lines = [&](float x, float y, const std::string& s, UiColor color) {
            std::istringstream in(s);
            std::string line;
            for (float dy = 0; std::getline(in, line); dy += px(0, 0, 0, 23).h) {
                ui_.text(*caps, x, y + dy, line, color);
            }
        };
        switch (c.kind) {
        case Control::Kind::Note:
            if (caps) {
                // Centred on the label's height: lines 23 apart, each
                // baseline 17.4 into its line (footage: two lines on the
                // Visual page, three on the Video page).
                const auto n = static_cast<float>(std::count(c.label.begin(), c.label.end(), '\n') + 1);
                const float top = r.y + r.h / 2 - n * px(0, 0, 0, 23).h / 2;
                lines(r.x, top + px(0, 0, 0, 17.4f).h, c.label, kBright);
            }
            break;
        case Control::Kind::Check: {
            // A 14-pixel box, centred on the control's height, black, with a
            // tick when set; the label after it, lit when set.
            const UiRect b = px(0, 0, 7, 14);
            const UiRect cb{r.x + b.w, r.y + std::floor((r.h - b.h) / 2), b.h, b.h};
            const bool ticked = *c.check != c.inverted;
            draw_check(cb, ticked, c.dimmed);
            if (caps) {
                ui_.text(*caps, r.x + px(0, 0, 33, 0).w, r.y + px(0, 0, 0, 19).h, c.label,
                         c.dimmed ? UiColor::rgba8(112, 108, 96) : ticked ? kHighlight : kBright);
            }
            break;
        }
        case Control::Kind::Slider: {
            if (caps) {
                ui_.text(*caps, r.x + px(0, 0, 5, 0).w, r.y + px(0, 0, 0, 22).h, c.label, kBright);
            }
            const UiRect t = slider_track(c);
            ui_.fill({t.x, t.y, t.w, std::max(1.0f, t.h - 1)}, kField);
            ui_.fill({t.x, t.y + t.h - 1, t.w, 1}, kBorderBright);
            // Eleven ticks under the track.
            const UiRect tick = px(0, 0, 1, 3), below = px(0, 0, 0, 8);
            for (int k = 0; k <= 10; ++k) {
                ui_.fill({std::floor(t.x + t.w * static_cast<float>(k) / 10), t.y + below.h, 1, tick.h}, kDim);
            }
            const float f = (*c.value - c.lo) / (c.hi - c.lo);
            const UiRect thumb = px(0, 0, 11, 17), up = px(0, 0, 0, 7);
            box(ui_, {std::floor(t.x + f * t.w - thumb.w / 2), t.y - up.h, thumb.w, thumb.h}, kFrame);
            if (small) {
                const float base = r.y + px(0, 0, 0, 57).h;
                ui_.text(*small, t.x, base, c.lo_label, kDim);
                ui_.text(*small, t.x + t.w - ui_.text_width(*small, c.hi_label), base, c.hi_label, kDim);
            }
            break;
        }
        case Control::Kind::Combo: {
            if (caps) {
                ui_.text(*caps, r.x + px(0, 0, 3, 0).w, r.y + px(0, 0, 0, 14).h, c.label, kBright);
            }
            const UiRect b = combo_box(c);
            box(ui_, b, kField);
            if (field && *c.choice >= 0 && static_cast<std::size_t>(*c.choice) < c.choices.size()) {
                ui_.text(*field, b.x + px(0, 0, 3, 0).w, b.y + px(0, 0, 0, 15).h,
                         c.choices[static_cast<std::size_t>(*c.choice)], kBright);
            }
            arrow(ui_, b.x + b.w - px(0, 0, 7, 0).w, b.y + b.h / 2, std::floor(b.h / 5), false, kDim);
            if (dropped_ == i) {
                drop = i;
            }
            break;
        }
        }
    }
    // An open drop-down list, over everything: one row per choice.
    if (drop && field) {
        const Control& c = list[*drop];
        const UiRect b = combo_box(c);
        for (std::size_t k = 0; k < c.choices.size(); ++k) {
            const UiRect row{b.x, b.y + b.h * static_cast<float>(k + 1), b.w, b.h};
            ui_.fill(row, static_cast<int>(k) == *c.choice ? kSelected : kField);
            ui_.text(*field, row.x + px(0, 0, 3, 0).w, row.y + px(0, 0, 0, 15).h, c.choices[k], kBright);
        }
        box(ui_, {b.x, b.y + b.h, b.w, b.h * static_cast<float>(c.choices.size())});
    }

    // OK and Cancel.
    for (const auto& [r, token, fallback] : {std::tuple{kOk, "GameUI_OK", "OK"}, std::tuple{kCancel, "GameUI_Cancel", "Cancel"}}) {
        const UiRect b = px(r.x, r.y, r.w, r.h);
        box(ui_, b);
        if (caps) {
            ui_.text(*caps, b.x + px(0, 0, kButtonTextX, 0).w, b.y + px(0, 0, 0, kButtonBaseline).h,
                     text(token, fallback), kBright);
        }
    }
}

} // namespace openbl::ui
