#include "openbl/anim/flex.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::anim {

using formats::MdlFlexOp;

std::vector<float> default_flex_controllers(const formats::MdlFile& file) {
    std::vector<float> out;
    out.reserve(file.flex_controllers.size());
    for (const auto& c : file.flex_controllers) {
        out.push_back(std::clamp(0.0f, std::min(c.min, c.max), std::max(c.min, c.max)));
    }
    return out;
}

bool set_flex_controller(const formats::MdlFile& file, std::vector<float>& controllers, std::string_view name, float value) {
    for (std::size_t i = 0; i < file.flex_controllers.size() && i < controllers.size(); ++i) {
        const auto& c = file.flex_controllers[i];
        if (formats::iequals(c.name, name)) {
            controllers[i] = std::clamp(value, std::min(c.min, c.max), std::max(c.min, c.max));
            return true;
        }
    }
    return false;
}

std::vector<float> evaluate_flex_rules(const formats::MdlFile& file, std::span<const float> controllers,
                                       std::span<const std::array<float, 3>> gaze_up) {
    std::vector<float> weights(file.flex_names.size(), 0.0f);
    std::vector<float> stack;
    for (const auto& rule : file.flex_rules) {
        stack.clear();
        for (const MdlFlexOp& op : rule.ops) {
            switch (op.kind) {
            case MdlFlexOp::Const:
                stack.push_back(op.value);
                break;
            case MdlFlexOp::Controller:
                stack.push_back(op.index >= 0 && static_cast<std::size_t>(op.index) < controllers.size()
                                    ? controllers[static_cast<std::size_t>(op.index)]
                                    : 0.0f);
                break;
            case MdlFlexOp::Flex:
                stack.push_back(op.index >= 0 && static_cast<std::size_t>(op.index) < weights.size()
                                    ? weights[static_cast<std::size_t>(op.index)]
                                    : 0.0f);
                break;
            default: {
                if (stack.size() < 2) {
                    break; // Malformed; the shipped rules never do this.
                }
                const float b = stack.back();
                stack.pop_back();
                float& a = stack.back();
                switch (op.kind) {
                case MdlFlexOp::Add: a += b; break;
                case MdlFlexOp::Sub: a -= b; break;
                case MdlFlexOp::Mul: a *= b; break;
                case MdlFlexOp::Div: a = b != 0 ? a / b : 0.0f; break;
                default: break;
                }
            }
            }
        }
        if (!stack.empty() && rule.flex >= 0 && static_cast<std::size_t>(rule.flex) < weights.size()) {
            weights[static_cast<std::size_t>(rule.flex)] = stack.back();
        }
    }
    apply_eyelids(file, weights, gaze_up);
    return weights;
}

void apply_eyelids(const formats::MdlFile& file, std::span<float> weights,
                   std::span<const std::array<float, 3>> gaze_up) {
    const auto at = [&](std::int32_t i) { return i >= 0 && static_cast<std::size_t>(i) < weights.size(); };
    const auto unit = [](const std::array<float, 3>& v) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        return l > 1e-6f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : v;
    };
    std::size_t index = 0;
    for (const auto& part : file.body_parts) {
        for (const auto& model : part.models) {
            for (const formats::MdlEyeball& eye : model.eyeballs) {
                const std::size_t this_eye = index++;
                if (eye.radius <= 0.0f) {
                    continue;
                }
                // Source's eyelids: the posed heights as angles on the eye,
                // mixed by their flexes' weights; each angle a direction in
                // the head (the eyeball's forward points into it), and the
                // lid's height that direction's along the up of the eye as
                // it looks. Looking ahead, radius sin(angle).
                const std::array<float, 3> up = unit(eye.up), forward = unit(eye.forward);
                const std::array<float, 3> looking = this_eye < gaze_up.size() ? unit(gaze_up[this_eye]) : up;
                const auto lid = [&](std::int32_t lid_flex, const std::array<std::int32_t, 3>& flexes,
                                     const std::array<float, 3>& targets) {
                    if (!at(lid_flex)) {
                        return;
                    }
                    float angle = 0.0f;
                    for (std::size_t k = 0; k < 3; ++k) {
                        if (at(flexes[k])) {
                            angle += weights[static_cast<std::size_t>(flexes[k])] *
                                     std::asin(std::clamp(targets[k] / eye.radius, -1.0f, 1.0f));
                        }
                    }
                    const float c = std::cos(angle), s = std::sin(angle);
                    float along = 0.0f;
                    for (std::size_t k = 0; k < 3; ++k) {
                        along += (forward[k] * c + up[k] * s) * looking[k];
                    }
                    weights[static_cast<std::size_t>(lid_flex)] = eye.radius * along;
                };
                lid(eye.upper_lid_flex, eye.upper_flexes, eye.upper_targets);
                lid(eye.lower_lid_flex, eye.lower_flexes, eye.lower_targets);
            }
        }
    }
}

float blink_weight(float since) {
    const float x = (kBlinkSeconds - since) * 3.14159265f / 0.6f;
    if (since < 0.0f || x <= 0.0f) {
        return 0.0f;
    }
    const float c = std::cos(x);
    if (c <= 0.0f) {
        return 0.0f;
    }
    const float b = 2.0f * std::sqrt(c);
    return b > 1.0f ? 2.0f - b : b;
}

float mesh_flex_scale(const std::array<float, 4>& t, float w) {
    if (w <= t[0] || w >= t[3]) {
        return 0.0f;
    }
    if (w < t[1]) {
        return t[1] > t[0] ? (w - t[0]) / (t[1] - t[0]) : 1.0f;
    }
    if (w <= t[2]) {
        return 1.0f;
    }
    return t[3] > t[2] ? (t[3] - w) / (t[3] - t[2]) : 1.0f;
}

} // namespace openbl::anim
