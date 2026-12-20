#include "openbl/game/face.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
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

// vampire.dll's loud-expression count (ReadEntry 0x100eba00): the
// template's 1, plus one per name of a LoudExpressions block, every slot
// defaulting to the name the entry inherits; so Neutral (four names) has
// 5, and an entry after it with a block of its own 9.
int loud_slots(const formats::Disposition* d, int inherited, std::size_t names) {
    return inherited + (d && !d->loud_expressions.empty() ? static_cast<int>(names) : 0);
}

std::string key_of(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

struct V2 {
    float x = 0, y = 0;
};
V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
V2 operator*(float s, V2 a) { return {s * a.x, s * a.y}; }
float length(V2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }

// HL2's Catmull_Rom_Spline (tension 0.5) between p2 and p3.
V2 catmull_rom(V2 p1, V2 p2, V2 p3, V2 p4, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return 0.5f * ((t3 * (-1.0f * p1 + 3.0f * p2 - 3.0f * p3 + p4)) + (t2 * (2.0f * p1 - 5.0f * p2 + 4.0f * p3 - p4)) +
                   (t * (p3 - p1))) +
           p2;
}

// Catmull_Rom_Spline_Normalize (0x1013bb40): the outer points brought to the
// distance between the inner two (a repeated point stays where it is).
V2 catmull_rom_normalized(V2 p1, V2 p2, V2 p3, V2 p4, float t) {
    const float d = length(p3 - p2);
    const V2 a = p1 - p2, b = p4 - p3;
    const V2 q1 = p2 + (d / (length(a) + FLT_EPSILON)) * a;
    const V2 q4 = p3 + (d / (length(b) + FLT_EPSILON)) * b;
    return catmull_rom(q1, p2, p3, q4, t);
}

// Source's smoothstep weight of a scripted expression (CalcExpressionIntensity, 0x10106e20).
float scripted_weight(float since, float fade_in, float fade_out, float hold) {
    const float total = fade_in + fade_out + hold;
    if (since <= 0.0f || since >= total) {
        return 0.0f;
    }
    float x = 1.0f;
    if (since < fade_in) {
        x = since / fade_in;
    } else if (since > total - fade_out) {
        x = (total - since) / fade_out;
    }
    return 3.0f * x * x - 2.0f * x * x * x;
}

} // namespace

DispositionFace state_face(DispositionFace d, NpcFaceState state) {
    // 0x102adfe0: the state's expressions looked up by name; "Anger_No
    // Deform" is spelt with a space, as the DLL has it.
    switch (state) {
    case NpcFaceState::Combat:
    case NpcFaceState::Hunting:
    case NpcFaceState::Alert:
        d.expression = "Anger";
        d.talking_expression = "Anger_No Deform";
        d.intensity = state == NpcFaceState::Combat ? 1.0f : 0.5f;
        break;
    case NpcFaceState::Fleeing:
        d.expression = "Fear";
        d.talking_expression = "Fear_NoDeform";
        d.intensity = 1.0f;
        break;
    case NpcFaceState::Idle:
        break;
    }
    return d;
}

bool animated_face_class(std::string_view classname) {
    if (classname.size() < 5 || !formats::iequals(classname.substr(0, 5), "npc_V")) {
        return false;
    }
    // CNPC_VCamera and CNPC_VCameraSecurity never reach the Troika Spawn.
    return !formats::iequals(classname, "npc_VCamera") && !formats::iequals(classname, "npc_VCameraSecurity");
}

DispositionFace disposition_face(const std::vector<formats::Disposition>& table, std::string_view name, int lvl) {
    DispositionFace face;
    const formats::Disposition* neutral = first(table, "Neutral");
    if (neutral) {
        apply(face, *neutral);
    }
    // Neutral's slots: the template's one, plus its names (the template's
    // own first slot, "Raised Both", standing in for a name it leaves out).
    const int neutral_slots = 1 + (neutral && !neutral->loud_expressions.empty()
                                       ? static_cast<int>(std::max<std::size_t>(face.loud_expressions.size(), 1))
                                       : 0);
    face.loud_slots = neutral_slots;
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
    int slots = neutral_slots;
    if (const auto from = formats::vdata_field(found->fields, "CopyDataFrom"); !from.empty()) {
        if (const formats::Disposition* source = first(table, from)) {
            apply(face, *source);
            if (source != neutral) {
                slots = loud_slots(source, slots, face.loud_expressions.size());
            }
        }
    }
    apply(face, *found);
    face.loud_slots = loud_slots(found, slots, face.loud_expressions.size());
    return face;
}

float expression_intensity(const ExpressionEvent& e, float t) {
    const float tau = t - e.start;
    if (t < 0.001f || tau < 0.001f || t > e.end || !(e.end > e.start)) {
        return 0.0f;
    }
    const int n = static_cast<int>(e.ramp.size());
    if (n < 1) {
        return 1.0f;
    }
    const float duration = e.end - e.start;
    // The ramp's samples, bounded by (0, 0) before and (duration, 0) after.
    const auto sample = [&](int i) {
        if (i < 0) {
            return V2{0.0f, 0.0f};
        }
        if (i >= n) {
            return V2{duration, 0.0f};
        }
        return V2{e.ramp[static_cast<std::size_t>(i)].time, e.ramp[static_cast<std::size_t>(i)].value};
    };
    int i = -1;
    for (; i < n; ++i) {
        if (sample(i).x <= tau && tau <= sample(i + 1).x) {
            break;
        }
    }
    const V2 p0 = sample(std::max(i - 1, -1)), p1 = sample(std::max(i, -1)), p2 = sample(std::min(i + 1, n)),
             p3 = sample(std::min(i + 2, n));
    const float dt = p2.x - p1.x;
    const float f = dt > 0.0f ? std::clamp((tau - p1.x) / dt, 0.0f, 1.0f) : 0.0f;
    return std::clamp(catmull_rom_normalized(p0, p1, p2, p3, f).y, 0.0f, 1.0f);
}

Face::Face(std::optional<formats::ExpressionSet> expressions, std::optional<formats::ExpressionSet> shared,
           std::optional<formats::ExpressionSet> phonemes, std::optional<formats::ExpressionSet> own_phonemes,
           float filter_min, float filter_max, std::uint32_t seed)
    : phonemes_(std::move(phonemes)), own_phonemes_(std::move(own_phonemes)), filter_min_(filter_min),
      filter_max_(filter_max), seed_(seed) {
    // The character's own expressions first; the shared set only fills the
    // names it lacks (PrecacheCharacter, 0x101053a0). Values above 0 only.
    std::unordered_map<std::string, std::size_t> index;
    const auto add = [&](const formats::ExpressionSet& set) {
        std::vector<std::size_t> slot(set.keys.size());
        for (std::size_t k = 0; k < set.keys.size(); ++k) {
            const std::string key = key_of(set.keys[k]);
            const auto [it, added] = index.emplace(key, keys_.size());
            if (added) {
                keys_.push_back(key);
            }
            slot[k] = it->second;
        }
        for (const formats::Expression& x : set.expressions) {
            const std::string name = key_of(x.name);
            if (targets_.count(name)) {
                continue;
            }
            Target t;
            for (std::size_t k = 0; k < slot.size() && k < x.values.size(); ++k) {
                if (x.values[k] > 0.0f) {
                    t.emplace_back(slot[k], x.values[k]);
                }
            }
            targets_.emplace(name, std::move(t));
        }
    };
    if (expressions) {
        add(*expressions);
    }
    if (shared) {
        add(*shared);
    }
}

float Face::random() {
    seed_ = seed_ * 1664525u + 1013904223u;
    return static_cast<float>(seed_ >> 8) / static_cast<float>(1u << 24);
}

const Face::Target* Face::target(std::string_view name) const {
    const auto it = targets_.find(key_of(name));
    return it == targets_.end() ? nullptr : &it->second;
}

bool Face::has_expression(std::string_view name) const {
    return target(name) != nullptr;
}

void Face::speak(float now, formats::LipFile lip, std::vector<std::pair<float, float>> loud,
                 std::vector<ExpressionEvent> expressions) {
    entries_.clear();
    events_.clear();
    for (ExpressionEvent& e : expressions) {
        if (const Target* t = target(e.name)) {
            events_.push_back({std::move(e), t});
        }
    }
    std::stable_sort(events_.begin(), events_.end(),
                     [](const Event& a, const Event& b) { return a.event.start < b.event.start; });
    next_event_ = 0;
    lip_ = std::move(lip);
    loud_ = std::move(loud);
    std::sort(loud_.begin(), loud_.end());
    next_loud_ = 0;
    line_ = true;
    line_start_ = now;
}

void Face::scene(float start, std::vector<std::pair<float, float>> loud, std::vector<ExpressionEvent> expressions) {
    speak(start, {}, std::move(loud), std::move(expressions));
    scene_clock_ = true;
}

void Face::cut() {
    entries_.clear();
    next_event_ = events_.size();
    next_loud_ = loud_.size();
    line_ = false;
}

std::map<std::string, float> Face::controllers(float now, std::optional<float> voice_time) {
    const bool talking = voice_time.has_value();
    if (talking && line_ && !scene_clock_) {
        line_start_ = now - *voice_time;
    }
    const float scene = now - line_start_;
    // The line's events as its time reaches them, in the order they start.
    while (line_ && next_event_ < events_.size() && events_[next_event_].event.start <= scene) {
        entries_.push_back({events_[next_event_].target, next_event_, false, 0.0f, 0.0f});
        ++next_event_;
    }
    // A loud stretch reached: one of the disposition's loud expressions,
    // unless one was pulled too recently (the loud handler, 0x102c17ff).
    while ((scene_clock_ ? line_ : talking) && next_loud_ < loud_.size() &&
           loud_[next_loud_].first <= (scene_clock_ ? scene : *voice_time)) {
        const auto [start, end] = loud_[next_loud_++];
        if (now <= loud_allowed_) {
            continue;
        }
        const DispositionFace& d = disposition_;
        const float hold = std::clamp(end - start, d.loud_min_hold, d.loud_max_hold);
        loud_allowed_ = now + hold + d.loud_fade_in + d.loud_fade_out + 0.1f;
        const auto slots = static_cast<std::size_t>(std::max(d.loud_slots, 1));
        const auto pick = std::min(static_cast<std::size_t>(random() * static_cast<float>(slots)), slots - 1);
        if (pick < d.loud_expressions.size()) {
            if (const Target* t = target(d.loud_expressions[pick])) {
                entries_.push_back({t, 0, true, now, hold});
            }
        }
    }
    // One update of UpdateExpressions moves every controller f to
    // f a + b: each entry in turn by f (1 - w) + T w, then the disposition's
    // expression by the weight left, d = intensity (1 - sum of w), if any is.
    // The original steps it every 0.03 s and settles within a few steps;
    // OpenBL takes where it settles, b / (1 - a).
    std::vector<float> b(keys_.size(), 0.0f);
    float a = 1.0f, sum = 0.0f;
    const auto pull = [&](const Target* t, float w) {
        w = std::clamp(w, 0.0f, 1.0f);
        for (float& v : b) {
            v *= 1.0f - w;
        }
        if (t) {
            for (const auto& [k, value] : *t) {
                b[k] += w * value;
            }
        }
        a *= 1.0f - w;
    };
    for (auto it = entries_.begin(); it != entries_.end();) {
        float w = 0.0f;
        if (it->loud) {
            const float since = now - it->start;
            if (since >= disposition_.loud_fade_in + disposition_.loud_fade_out + it->hold) {
                it = entries_.erase(it);
                continue;
            }
            w = scripted_weight(since, disposition_.loud_fade_in, disposition_.loud_fade_out, it->hold);
        } else {
            const ExpressionEvent& e = events_[it->event].event;
            if (scene >= e.end) {
                it = entries_.erase(it);
                continue;
            }
            w = expression_intensity(e, scene);
        }
        sum += std::clamp(w, 0.0f, 1.0f);
        pull(it->target, w);
        ++it;
    }
    if (sum < 1.0f) {
        pull(target(talking ? disposition_.talking_expression : disposition_.expression),
             disposition_.intensity * (1.0f - sum));
    }
    if (face_.size() != keys_.size()) {
        face_.assign(keys_.size(), 0.0f);
    }
    if (1.0f - a > 1e-4f) {
        for (std::size_t k = 0; k < b.size(); ++k) {
            face_[k] = b[k] / (1.0f - a);
        }
    }
    std::map<std::string, float> out;
    for (std::size_t k = 0; k < keys_.size(); ++k) {
        out.emplace(keys_[k], face_[k]);
    }
    // Lip-sync on top, as the client adds its visemes (AddViseme).
    if (talking && phonemes_) {
        for (const auto& [key, value] : anim::lip_sync(lip_, {&*phonemes_, own_phonemes_ ? &*own_phonemes_ : nullptr},
                                                       *voice_time, filter_min_, filter_max_)) {
            out[key] += value;
        }
    }
    return out;
}

} // namespace openbl::game
