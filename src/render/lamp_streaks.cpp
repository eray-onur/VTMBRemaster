#include "openbl/render/lamp_streaks.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>

namespace openbl::render {

bool lamp_glow(std::string_view classname, std::string_view model) {
    if (classname != "env_sprite" && classname != "env_glow") {
        return false;
    }
    std::string m(model);
    std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return m.find("lightning") == std::string::npos &&
           (m.find("glow") != std::string::npos || m.find("streetlight") != std::string::npos);
}

std::vector<LampGlow> lamp_glows(const formats::BspFile& bsp) {
    std::vector<LampGlow> out;
    std::vector<bool> taken(bsp.world_lights.size(), false);
    for (std::size_t i = 0; i < bsp.entities.size(); ++i) {
        const auto& e = bsp.entities[i];
        const auto value = [&](const char* key) {
            const auto it = e.find(key);
            return it == e.end() ? std::string_view() : std::string_view(it->second);
        };
        LampGlow g{0, i, {}};
        if (!lamp_glow(value("classname"), value("model")) ||
            std::sscanf(std::string(value("origin")).c_str(), "%f %f %f", &g.at[0], &g.at[1], &g.at[2]) != 3) {
            continue;
        }
        float best = 0.0f;
        for (std::size_t k = 0; k < bsp.world_lights.size(); ++k) {
            const formats::BspWorldLight& l = bsp.world_lights[k];
            if (l.type != formats::BspLightType::Point && l.type != formats::BspLightType::Spot) {
                continue;
            }
            const float x = l.origin[0] - g.at[0], y = l.origin[1] - g.at[1], z = l.origin[2] - g.at[2];
            const float brightness = l.intensity[0] + l.intensity[1] + l.intensity[2];
            if (x * x + y * y + z * z <= kLampGlowNear * kLampGlowNear && brightness > best) {
                best = brightness;
                g.light = k;
            }
        }
        if (best > 0.0f && !taken[g.light]) {
            taken[g.light] = true;
            out.push_back(g);
        }
    }
    std::sort(out.begin(), out.end(), [](const LampGlow& a, const LampGlow& b) { return a.light < b.light; });
    return out;
}

} // namespace openbl::render
