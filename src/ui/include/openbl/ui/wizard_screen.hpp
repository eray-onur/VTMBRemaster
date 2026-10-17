#pragma once

// The character creation wizard's pop-ups (docs/UI.md#character-creation):
// each one's background (Interface/Pop_Ups/Pop_Up_N, stretched over the
// screen: the frame of its text and, for the help, the part of the sheet it
// is about), its text in its region, and its answers or buttons, all in
// charcreatewizard.txt's 1024x768 units.

#include "openbl/game/wizard.hpp"
#include "openbl/render/ui_renderer.hpp"

#include <optional>
#include <vector>

namespace openbl::ui {

class WizardScreen {
public:
    explicit WizardScreen(render::UiRenderer& ui) : ui_(ui) {}

    void draw(const game::Wizard& wizard);
    // A click: the answer to choose, if it was on one (a check box is
    // ticked or cleared instead).
    std::optional<std::size_t> click(const game::Wizard& wizard, float x, float y);
    // A number key (1-9): the answer it picks.
    std::optional<std::size_t> key(const game::Wizard& wizard, int number) const;
    // The current pop-up's ticked check boxes; cleared for the next.
    const std::vector<std::size_t>& ticked() const { return ticked_; }
    void next() { ticked_.clear(); }

private:
    render::UiRect rect(const game::Wizard::Rect& r) const;

    render::UiRenderer& ui_;
    std::vector<std::size_t> ticked_;
};

} // namespace openbl::ui
