#include "openbl/sim/render_fx.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/entity.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace openbl::sim {

namespace {

struct Keys {
    int mode = 0, fx = 0, amount = 255;
    std::array<int, 3> color{255, 255, 255};
};

Keys keys_of(const Entity& e) {
    Keys k;
    k.mode = static_cast<int>(e.number("rendermode"));
    k.fx = static_cast<int>(e.number("renderfx"));
    if (!e.value("renderamt").empty()) {
        k.amount = std::clamp(static_cast<int>(e.number("renderamt")), 0, 255);
    }
    if (const std::string_view c = e.value("rendercolor"); !c.empty()) {
        std::sscanf(std::string(c).c_str(), "%d %d %d", &k.color[0], &k.color[1], &k.color[2]);
        for (int& v : k.color) {
            v = std::clamp(v, 0, 255);
        }
    }
    return k;
}

} // namespace

int fx_blend(int mode, int fx, int amount, double time, int index) {
    const double offset = index * 363.0;
    const auto pulse = [&](double rate, double size) {
        return static_cast<int>(amount + size * std::sin(time * rate + offset));
    };
    // (20 times the wave, cut to a whole number: on from -0.05 up.)
    const auto on = [&](double wave) { return static_cast<int>(wave * 20.0) < 0 ? 0 : amount; };
    // The first asking has stepped once already.
    const int steps = static_cast<int>(std::clamp(time, 0.0, 10.0) * 60.0) + 1;
    int blend = 0;
    switch (fx) {
    case 1: blend = pulse(2.0, 16.0); break;
    case 2: blend = pulse(8.0, 16.0); break;
    case 3: blend = pulse(2.0, 64.0); break;
    case 4: blend = pulse(8.0, 64.0); break;
    case 5: blend = amount - steps; break;
    case 6: blend = amount - 4 * steps; break;
    case 7: blend = amount + steps; break;
    case 8: blend = amount + 4 * steps; break;
    case 9: blend = on(std::sin(time * 4.0 + offset)); break;
    case 10: blend = on(std::sin(time * 16.0 + offset)); break;
    case 11: blend = on(std::sin(time * 36.0 + offset)); break;
    case 12: blend = on(std::sin(time * 2.0) + std::sin(time * 17.0 + offset)); break;
    case 13: blend = on(std::sin(time * 16.0) + std::sin(time * 23.0 + offset)); break;
    case 28: blend = static_cast<int>(std::abs(std::sin(time * 12.0 + offset)) * 255.0); break;
    default: blend = mode != 0 ? amount : 255; break;
    }
    return std::clamp(blend, 0, 255);
}

ModelLook model_look(int mode, int fx, int amount, const std::array<int, 3>& color, double time, int index) {
    ModelLook look;
    const int blend = fx_blend(mode, fx, amount, time, index);
    if (mode == 0) {
        look.drawn = blend >= 255;
    } else {
        look.drawn = blend > 0;
        look.alpha = static_cast<float>(blend) / 255.0f;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        look.color[i] = static_cast<float>(std::clamp(color[i], 0, 255)) / 255.0f;
    }
    return look;
}

bool has_render_keys(const Entity& e) {
    const std::string_view model = e.value("model");
    if (model.starts_with('*')) {
        const Keys k = keys_of(e);
        return k.mode != 0 || k.fx != 0;
    }
    if (model.size() < 4 || !formats::iequals(model.substr(model.size() - 4), ".mdl")) {
        return false;
    }
    const Keys k = keys_of(e);
    return k.mode != 0 || k.fx != 0 || k.color != std::array<int, 3>{255, 255, 255};
}

ModelLook model_look(const Entity& e, double time) {
    const Keys k = keys_of(e);
    return model_look(k.mode, k.fx, k.amount, k.color, time, static_cast<int>(e.id()));
}

} // namespace openbl::sim
