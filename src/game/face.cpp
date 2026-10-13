#include "openbl/game/face.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace openbl::game {
namespace {

float number(std::string_view text, float fallback) {
    if (text.empty()) {
        return fallback;
    }
    const std::string s(text);
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    return end == s.c_str() ? fallback : v;
}

// Takes what an entry sets over `face`.
void apply(DispositionFace& face, const formats::Disposition& d) {
    const auto& e = d.default_expression;
    if (const auto name = formats::vdata_field(e, "Expression Name"); !name.empty()) {
        face.expression = std::string(name);
        const auto talking = formats::vdata_field(e, "Talking Expression");
        face.talking_expression = std::string(talking.empty() ? name : talking);
    } else if (const auto talking = formats::vdata_field(e, "Talking Expression"); !talking.empty()) {
        face.talking_expression = std::string(talking);
    }
    face.intensity = number(formats::vdata_field(e, "intensity"), face.intensity);
    const auto& l = d.loud_expressions;
    face.loud_fade_in = number(formats::vdata_field(l, "fade in time"), face.loud_fade_in);
    face.loud_fade_out = number(formats::vdata_field(l, "fade out time"), face.loud_fade_out);
    face.loud_min_hold = number(formats::vdata_field(l, "min hold time"), face.loud_min_hold);
    face.loud_max_hold = number(formats::vdata_field(l, "max hold time"), face.loud_max_hold);
    face.loud_intensity = number(formats::vdata_field(l, "intensity"), face.loud_intensity);
    std::vector<std::string> loud;
    for (int i = 0; i < 4; ++i) {
        if (const auto x = formats::vdata_field(l, "Expression" + std::to_string(i)); !x.empty()) {
            loud.emplace_back(x);
        }
    }
    if (!loud.empty()) {
        face.loud_expressions = std::move(loud);
    }
    face.min_blink = number(formats::vdata_field(d.fields, "Min Blink Interval"), face.min_blink);
    face.max_blink = number(formats::vdata_field(d.fields, "Max Blink Interval"), face.max_blink);
}

int level(const formats::Disposition& d) {
    return static_cast<int>(number(formats::vdata_field(d.fields, "DispositionLevel"), 1.0f));
}

const formats::Disposition* first(const std::vector<formats::Disposition>& table, std::string_view name) {
    for (const auto& d : table) {
        if (formats::iequals(d.name, name)) {
            return &d;
        }
    }
    return nullptr;
}

} // namespace

DispositionFace disposition_face(const std::vector<formats::Disposition>& table, std::string_view name, int lvl) {
    DispositionFace face;
    const formats::Disposition* neutral = first(table, "Neutral");
    if (neutral) {
        apply(face, *neutral);
    }
    const formats::Disposition* found = nullptr;
    for (const int want : {lvl, 1}) {
        for (const auto& d : table) {
            if (!found && formats::iequals(d.name, name) && level(d) == want) {
                found = &d;
            }
        }
    }
    for (const auto& d : table) {
        if (!found && formats::iequals(formats::vdata_field(d.fields, "Animation Name"), name)) {
            found = &d;
        }
    }
    if (!found || found == neutral) {
        return face;
    }
    if (const auto from = formats::vdata_field(found->fields, "CopyDataFrom"); !from.empty()) {
        if (const formats::Disposition* source = first(table, from)) {
            apply(face, *source);
        }
    }
    apply(face, *found);
    return face;
}

void add_expression(std::map<std::string, float>& controllers, const formats::ExpressionSet& set,
                    std::string_view name, float scale) {
    for (const formats::Expression& e : set.expressions) {
        if (!formats::iequals(e.name, name)) {
            continue;
        }
        for (std::size_t k = 0; k < set.keys.size() && k < e.values.size(); ++k) {
            const float weight = k < e.weights.size() ? e.weights[k] : 1.0f;
            if (e.values[k] == 0.0f && weight == 0.0f) {
                continue;
            }
            std::string key = set.keys[k];
            std::transform(key.begin(), key.end(), key.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            float& v = controllers[key];
            v = v * (1.0f - std::clamp(scale * weight, 0.0f, 1.0f)) + scale * e.values[k];
        }
        return;
    }
}

Face::Face(std::optional<formats::ExpressionSet> expressions, std::optional<formats::ExpressionSet> phonemes,
           std::optional<formats::ExpressionSet> own_phonemes, float filter_min, float filter_max, std::uint32_t seed)
    : expressions_(std::move(expressions)), phonemes_(std::move(phonemes)), own_phonemes_(std::move(own_phonemes)),
      filter_min_(filter_min), filter_max_(filter_max), seed_(seed) {}

float Face::random() {
    seed_ = seed_ * 1664525u + 1013904223u;
    return static_cast<float>(seed_ >> 8) / static_cast<float>(1u << 24);
}

void Face::speak(formats::LipFile lip, std::vector<std::pair<float, float>> loud) {
    lip_ = std::move(lip);
    loud_ = std::move(loud);
    std::sort(loud_.begin(), loud_.end());
    next_loud_ = 0;
    speaking_ = true;
}

std::map<std::string, float> Face::controllers(float now, std::optional<float> voice_time) {
    std::map<std::string, float> out;
    const bool talking = speaking_ && voice_time;
    if (expressions_) {
        add_expression(out, *expressions_, talking ? disposition_.talking_expression : disposition_.expression,
                       disposition_.intensity);
    }
    // A loud stretch reached: a loud expression, unless one is on already.
    if (talking) {
        while (next_loud_ < loud_.size() && loud_[next_loud_].first <= *voice_time) {
            const auto [start, end] = loud_[next_loud_++];
            const bool on = loud_layer_ && now < loud_layer_->start + loud_layer_->hold + disposition_.loud_fade_out;
            if (!on && !disposition_.loud_expressions.empty()) {
                const auto pick = std::min(static_cast<std::size_t>(random() * disposition_.loud_expressions.size()),
                                           disposition_.loud_expressions.size() - 1);
                loud_layer_ = Loud{disposition_.loud_expressions[pick], now,
                                   std::clamp(end - start, disposition_.loud_min_hold, disposition_.loud_max_hold)};
            }
        }
    }
    if (loud_layer_ && expressions_) {
        // Faded in, held, faded out.
        const float t = now - loud_layer_->start;
        const float in = disposition_.loud_fade_in > 0.0f ? t / disposition_.loud_fade_in : 1.0f;
        const float out_of = disposition_.loud_fade_out > 0.0f
                                 ? 1.0f - (t - loud_layer_->hold) / disposition_.loud_fade_out
                                 : (t < loud_layer_->hold ? 1.0f : 0.0f);
        const float w = std::clamp(std::min(in, out_of), 0.0f, 1.0f);
        if (t >= loud_layer_->hold + disposition_.loud_fade_out || t < 0.0f) {
            loud_layer_.reset();
        } else if (w > 0.0f) {
            add_expression(out, *expressions_, loud_layer_->expression, disposition_.loud_intensity * w);
        }
    }
    if (talking && phonemes_) {
        for (const auto& [key, value] : anim::lip_sync(lip_, {&*phonemes_, own_phonemes_ ? &*own_phonemes_ : nullptr},
                                                       *voice_time, filter_min_, filter_max_)) {
            out[key] += value;
        }
    }
    return out;
}

} // namespace openbl::game
