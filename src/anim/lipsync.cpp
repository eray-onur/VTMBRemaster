#include "openbl/anim/lipsync.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>

namespace openbl::anim {
namespace {

const formats::Expression* by_code(const formats::ExpressionSet& set, char32_t code) {
    // The last with that code, as the compiled index keeps.
    for (auto it = set.expressions.rbegin(); it != set.expressions.rend(); ++it) {
        if (it->code == code) {
            return &*it;
        }
    }
    return nullptr;
}

const formats::Expression* by_name(const formats::ExpressionSet& set, std::string_view name) {
    for (const auto& e : set.expressions) {
        if (formats::iequals(e.name, name)) {
            return &e;
        }
    }
    return nullptr;
}

} // namespace

std::map<std::string, float> lip_sync(const formats::LipFile& lip, const PhonemeSets& sets, float t, float filter_min,
                                      float filter_max) {
    std::map<std::string, float> out;
    if (!sets.defaults) {
        return out;
    }
    for (const formats::LipWord& word : lip.words) {
        for (const formats::LipPhoneme& p : word.phonemes) {
            // The window: the phoneme's length, held between the limits (the
            // client's order: above the maximum gives the maximum, else below
            // the minimum gives the minimum).
            float w = p.end - p.start;
            if (filter_max < w) {
                w = filter_max;
            } else if (filter_min > w) {
                w = filter_min;
            }
            if (w <= 0.0f) {
                continue;
            }
            float a = (p.start - t) / w;
            float b = (p.end - t) / w;
            if (!(a < 1.0f) || !(b > 0.0f)) {
                continue;
            }
            b = std::min(b, 1.0f);
            a = std::max(a, 0.0f);
            const float scale = b - a;
            const formats::Expression* setting = by_code(*sets.defaults, p.code);
            if (!setting) {
                continue;
            }
            const formats::ExpressionSet* set = sets.defaults;
            if (sets.own) {
                if (const formats::Expression* own = by_name(*sets.own, setting->name)) {
                    setting = own;
                    set = sets.own;
                }
            }
            for (std::size_t k = 0; k < setting->values.size() && k < set->keys.size(); ++k) {
                if (setting->values[k] != 0.0f) {
                    std::string key = set->keys[k];
                    std::transform(key.begin(), key.end(), key.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    out[key] += scale * setting->values[k];
                }
            }
        }
    }
    return out;
}

} // namespace openbl::anim
