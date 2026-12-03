#pragma once

// Facial flexes: controller values -> flex weights (the model's flex rules)
// -> per-mesh morph scales (each mesh flex's ramp). See docs/ANIMATION.md.

#include "openbl/formats/mdl.hpp"

#include <array>
#include <span>
#include <string_view>
#include <vector>

namespace openbl::anim {

// Controller values in MdlFile::flex_controllers order, all 0 (each clamped
// into its controller's range).
std::vector<float> default_flex_controllers(const formats::MdlFile& file);

// Sets a controller by name (case-insensitive), clamped into its range.
// Returns false if the model has no such controller.
bool set_flex_controller(const formats::MdlFile& file, std::vector<float>& controllers, std::string_view name, float value);

// Weight of every flex (MdlFile::flex_names order). Rules run in file order,
// so a rule can read flexes computed before it; flexes without a rule weigh 0,
// except the eyelids (apply_eyelids, given `gaze_up`).
// Division by zero gives 0.
std::vector<float> evaluate_flex_rules(const formats::MdlFile& file, std::span<const float> controllers,
                                       std::span<const std::array<float, 3>> gaze_up = {});

// Sets each eyelid flex (MdlEyeball::upper_lid_flex, lower_lid_flex) to its
// lid's height from the weights of its lowerer, neutral and raiser flexes;
// evaluate_flex_rules ends with it. `gaze_up`: for each eyeball (in body
// part, model and eyeball order), the up of the eye as it looks, in its
// bone's space; the lids follow it as Source's R_StudioEyelidFACS has them
// (missing: the eyeball's own up, looking ahead).
void apply_eyelids(const formats::MdlFile& file, std::span<float> weights,
                   std::span<const std::array<float, 3>> gaze_up = {});

// The "blink" controller `since` seconds into a blink, as the original's
// client drives it: 2 sqrt(cos x), folded back below 1, x running from pi/2
// down to 0 over the blink's 0.3 seconds. 0 outside it.
constexpr float kBlinkSeconds = 0.3f;
float blink_weight(float since);

// How much of a mesh flex applies at a flex weight: ramps up from targets[0]
// to targets[1], holds until targets[2], ramps down to targets[3].
float mesh_flex_scale(const std::array<float, 4>& targets, float weight);

} // namespace openbl::anim
