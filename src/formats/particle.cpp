#include "openbl/formats/particle.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace openbl::formats {
namespace {

bool parse_number(std::string_view& s, float& out) {
    // std::from_chars rejects a leading '+' and ".5"-style values are fine.
    const char* begin = s.data();
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(begin, end, out);
    if (r.ec != std::errc()) {
        return false;
    }
    s.remove_prefix(static_cast<std::size_t>(r.ptr - begin));
    return true;
}

void trim(std::string_view& s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
}

ParticleBlock convert(const KvNode& node, std::vector<TextDiagnostic>& diagnostics) {
    ParticleBlock b;
    b.name = node.key;
    for (const KvNode& c : node.children) {
        if (c.is_block) {
            b.children.push_back(convert(c, diagnostics));
            continue;
        }
        b.values.emplace_back(c.key, c.value);
        // Names (sprites, particles, decals) are text; anything that starts
        // like a number must parse as a curve.
        const char f = c.value.empty() ? 'x' : c.value.front();
        if ((f == '-' || f == '.' || (f >= '0' && f <= '9')) && !parse_particle_curve(c.value)) {
            diagnostics.push_back({c.line, "malformed value for \"" + c.key + "\": " + c.value});
        }
    }
    return b;
}

} // namespace

std::optional<ParticleCurve> parse_particle_curve(std::string_view text) {
    ParticleCurve curve;
    trim(text);
    if (!text.empty() && text.back() == ',') {
        text.remove_suffix(1); // A trailing comma occurs in the shipped files.
    }
    while (true) {
        trim(text);
        ParticleKey key;
        if (!parse_number(text, key.min)) {
            return std::nullopt;
        }
        key.max = key.min;
        if (!text.empty() && text.front() == '~') {
            text.remove_prefix(1);
            if (!parse_number(text, key.max)) {
                return std::nullopt;
            }
        }
        if (!text.empty() && text.front() == '(') {
            text.remove_prefix(1);
            float t = 0.0f;
            if (!parse_number(text, t) || text.empty() || text.front() != ')') {
                return std::nullopt;
            }
            text.remove_prefix(1);
            key.time = t;
        }
        if (!text.empty() && text.front() == '!') {
            text.remove_prefix(1);
            key.hold = true;
        }
        curve.keys.push_back(key);
        trim(text);
        if (text.empty()) {
            return curve;
        }
        if (text.front() != ',') {
            return std::nullopt;
        }
        text.remove_prefix(1);
    }
}

float ParticleDraws::draw(std::size_t key) const {
    if (pick) {
        return *pick;
    }
    // An integer hash of the seed and the key.
    std::uint32_t x = seed ^ (static_cast<std::uint32_t>(key) * 0x9e3779b9u + 0x7f4a7c15u);
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
}

float ParticleCurve::at(float frame, float lifetime, const ParticleDraws& draws) const {
    if (keys.empty()) {
        return 0.0f;
    }
    const std::size_t stored = keys.size();
    // Key `i`'s value; the key past the stored ones is the first again.
    auto value = [&](std::size_t i) {
        const ParticleKey& k = keys[i < stored ? i : 0];
        return k.min + (k.max - k.min) * draws.draw(i);
    };
    if (stored == 1) {
        return value(0);
    }
    const float span = lifetime > 0.0f ? lifetime : 1.0f;
    // A key's own time as a share of the span.
    auto given = [&](std::size_t i) -> std::optional<float> {
        if (i >= stored) {
            return 1.0f;
        }
        if (!keys[i].time) {
            return std::nullopt;
        }
        const float t = *keys[i].time / span;
        return std::clamp(t < 0.0f ? t + 1.0f : t, 0.0f, 1.0f);
    };
    const std::size_t count = stored + (draws.loops && given(stored - 1) != 1.0f ? 1 : 0);
    const float now = std::max(frame / span, 0.0f);
    // Where a blend to `target` starts from and how far it goes.
    struct Turn {
        float from, by;
    };
    auto turn = [&](float from, float target) {
        if (!draws.angle) {
            return Turn{from, target - from};
        }
        const float whole = from - 360.0f * std::floor(from / 360.0f);
        const float by = target - whole + 180.0f;
        return Turn{whole, by - 360.0f * std::floor(by / 360.0f) - 180.0f};
    };
    float current = value(0); // The first key, at the start.
    float before = 0.0f;      // The time of the key before.
    for (std::size_t i = 1; i < count;) {
        // The next key with a time of its own; the last has the end.
        std::size_t next = i;
        std::optional<float> own = given(next);
        while (!own && next + 1 < count) {
            own = given(++next);
        }
        const float to = std::max(own.value_or(1.0f), before);
        const float from = before;
        const float step = (to - from) / static_cast<float>(next - i + 1);
        for (std::size_t k = i; k <= next; ++k) {
            const float time = k == next ? to : from + step * static_cast<float>(k - i + 1);
            const bool stepped = k < stored && keys[k].hold;
            if (now < time) {
                if (stepped) {
                    return current;
                }
                const Turn t = turn(current, value(k));
                return t.from + t.by * (now - before) / (time - before);
            }
            if (stepped || time <= before) {
                current = value(k);
            } else {
                const Turn t = turn(current, value(k));
                current = t.from + t.by;
            }
            before = time;
        }
        i = next + 1;
    }
    return current;
}

float ParticleCurve::at(float frame, float lifetime, float pick) const {
    ParticleDraws draws;
    draws.pick = pick;
    return at(frame, lifetime, draws);
}

float ParticleCurve::between(float frame, float lifetime, float share, bool loops, bool angle) const {
    ParticleDraws draws;
    draws.loops = loops;
    draws.angle = angle;
    draws.pick = 0.0f;
    const float low = at(frame, lifetime, draws);
    draws.pick = 1.0f;
    const float high = at(frame, lifetime, draws);
    return low + (high - low) * share;
}

std::string_view ParticleBlock::text(std::string_view key) const {
    for (const auto& [k, v] : values) {
        if (iequals(k, key)) {
            return v;
        }
    }
    return {};
}

std::optional<ParticleCurve> ParticleBlock::curve(std::string_view key) const {
    const auto t = text(key);
    return t.empty() ? std::nullopt : parse_particle_curve(t);
}

const ParticleBlock* ParticleBlock::child(std::string_view block) const {
    for (const auto& c : children) {
        if (iequals(c.name, block)) {
            return &c;
        }
    }
    return nullptr;
}

ParticleFile parse_particle(std::string_view text) {
    const KvDocument doc = parse_keyvalues(text);
    ParticleFile file;
    file.diagnostics = doc.diagnostics;
    bool first = true;
    for (const KvNode& n : doc.roots) {
        if (!n.is_block) {
            continue;
        }
        (first ? file.root : file.extra.emplace_back()) = convert(n, file.diagnostics);
        first = false;
    }
    return file;
}

} // namespace openbl::formats
