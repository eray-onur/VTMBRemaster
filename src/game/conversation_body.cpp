#include "openbl/game/conversation_body.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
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

int integer(std::string_view text, int fallback) {
    return static_cast<int>(number(text, static_cast<float>(fallback)));
}

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool starts_with_nocase(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && formats::iequals(text.substr(0, prefix.size()), prefix);
}

// Takes what an entry sets over `p`.
void apply(DispositionParams& p, const formats::Disposition& d) {
    const auto f = [&](std::string_view key) { return formats::vdata_field(d.fields, key); };
    p.level = integer(f("DispositionLevel"), p.level);
    if (const auto a = f("Animation Name"); !a.empty()) {
        p.animation = lower(a);
    }
    p.talking_threshold = number(f("Talking Stance Change Threshold"), p.talking_threshold);
    p.talking_chance = integer(f("Talking Stance Change Chance"), p.talking_chance);
    p.standing_threshold = number(f("Standing Stance Change Threshold"), p.standing_threshold);
    // vampire.dll defaults the chance to the threshold read just before
    // (0x100ebefa); OpenBL inherits it like every other field. Every entry
    // that leaves it out leaves the threshold out too.
    p.standing_chance = integer(f("Standing Stance Change Chance"), p.standing_chance);
    p.fidget_chance = integer(f("Standing Fidget Chance"), p.fidget_chance);
    p.eye_turn_rate = number(f("Eye Turn Rate"), p.eye_turn_rate);
    const auto e = [&](std::string_view key) { return formats::vdata_field(d.eye_target, key); };
    p.default_direction = integer(e("Default Direction"), p.default_direction);
    if (const auto points = e("Fidget Points"); !points.empty()) {
        // "[-1,-1,-1]": a vector, each clamped to -1..9.
        std::string text(points);
        std::replace_if(text.begin(), text.end(), [](char c) { return c == '[' || c == ']' || c == ','; }, ' ');
        float v[3] = {-1.0f, -1.0f, -1.0f};
        std::sscanf(text.c_str(), "%f %f %f", &v[0], &v[1], &v[2]);
        for (int i = 0; i < 3; ++i) {
            p.fidget_points[static_cast<std::size_t>(i)] = static_cast<int>(std::clamp(v[i], -1.0f, 9.0f));
        }
    }
    p.min_interval = number(e("Min Interval"), p.min_interval);
    p.max_interval = number(e("Max Interval"), p.max_interval);
    p.hold_min = number(e("Hold Min"), p.hold_min);
    p.hold_max = number(e("Hold Max"), p.hold_max);
    p.fidget_turn_rate = number(e("Eye Turn Rate"), p.fidget_turn_rate);
}

constexpr float kShortest = 0.05f; // Seconds a one-frame sequence is shown.

} // namespace

std::vector<DispositionParams> resolve_dispositions(const std::vector<formats::Disposition>& table) {
    std::vector<DispositionParams> out;
    DispositionParams base;
    for (const formats::Disposition& d : table) {
        DispositionParams p = base;
        if (const auto from = formats::vdata_field(d.fields, "CopyDataFrom"); !from.empty()) {
            for (const DispositionParams& o : out) {
                if (formats::iequals(o.name, from)) {
                    p = o;
                    break;
                }
            }
        }
        p.name = d.name;
        apply(p, d);
        if (formats::iequals(d.name, "Neutral")) {
            base = p;
        }
        out.push_back(std::move(p));
    }
    return out;
}

std::size_t find_disposition(const std::vector<DispositionParams>& table, std::string_view name, int level) {
    for (const std::string_view n : {name, std::string_view("Neutral")}) {
        for (int l = n == name ? level : 1; l >= 1; --l) {
            for (std::size_t i = 0; i < table.size(); ++i) {
                if (table[i].level == l && starts_with_nocase(table[i].name, n)) {
                    return i;
                }
            }
        }
    }
    return 0;
}

ConversationBody::ConversationBody(Find find, std::function<std::optional<StanceSequence>()> heaviest,
                                   std::uint32_t seed)
    : find_(std::move(find)), heaviest_(std::move(heaviest)), seed_(seed) {}

const StanceSet& ConversationBody::stances(const std::string& animation) {
    if (const auto it = sets_.find(animation); it != sets_.end()) {
        return it->second;
    }
    StanceSet set;
    const std::string stem = "stance_" + animation + "_";
    for (int k = 0; k < 3; ++k) {
        const auto idle = find_(stem + "idle_" + std::to_string(k + 1));
        if (idle) {
            set.idle[static_cast<std::size_t>(k)] = *idle;
        } else if (k == 0) {
            if (const auto heaviest = heaviest_ ? heaviest_() : std::nullopt) {
                set.idle[0] = *heaviest;
            }
        } else {
            set.idle[static_cast<std::size_t>(k)] = set.idle[0];
        }
    }
    for (std::size_t k = 0; k < 3; ++k) {
        const auto fidget = find_(stem + "fidget_" + std::to_string(k + 1));
        set.fidget[k] = fidget ? *fidget : set.idle[k];
        for (std::size_t j = 0; j < 3; ++j) {
            const auto trans = find_(stem + "trans_" + std::to_string(k + 1) + "_" + std::to_string(j + 1));
            set.trans[k][j] = trans ? *trans : set.idle[j];
        }
    }
    return sets_.emplace(animation, std::move(set)).first->second;
}

void ConversationBody::set_disposition(const DispositionParams& d, float now) {
    if (disposition_ && formats::iequals(disposition_->name, d.name) && disposition_->level == d.level) {
        return;
    }
    const std::optional<std::string> from =
        disposition_ ? std::optional<std::string>(disposition_->animation) : std::nullopt;
    disposition_ = d;
    set_ = &stances(d.animation);
    if (!from) {
        return;
    }
    StanceSequence next = set_->idle[static_cast<std::size_t>(stance_)];
    for (const int k : {stance_ + 1, 1}) {
        const std::string trans = "stance_trans_" + *from + "_" + std::to_string(k) + "_" + d.animation + "_" +
                                  std::to_string(k);
        if (const auto t = find_(trans)) {
            next = *t;
            break;
        }
    }
    scripted_ = false;
    show(next, now);
}

void ConversationBody::begin(float now, float phase) {
    if (!set_) {
        return;
    }
    fidgeting_ = changing_ = scripted_ = false;
    const StanceSequence& idle = set_->idle[static_cast<std::size_t>(stance_)];
    show(idle, now);
    start_cycle_ = std::clamp(phase, 0.0f, 0.999f);
    ends_ = now + (1.0f - start_cycle_) * std::max(idle.duration, kShortest);
}

StanceSequence ConversationBody::pick(float now, bool talking) {
    // vampire.dll's GetDispositionSequence (0x102c12a0).
    const auto k = static_cast<std::size_t>(stance_);
    StanceSequence next = set_->idle[k];
    if (talking || fidgeting_ || changing_) {
        fidgeting_ = changing_ = false;
    } else if (set_->fidget[k].label != set_->idle[k].label && disposition_->fidget_chance > roll()) {
        next = set_->fidget[k];
        fidgeting_ = true;
    } else if (now - stance_time_ > disposition_->standing_threshold && disposition_->standing_chance > roll()) {
        next = change_stance(now);
        changing_ = true;
    }
    return next;
}

void ConversationBody::update(float now, bool talking, Picks picks) {
    if (!set_ || now < ends_) {
        return;
    }
    StanceSequence next = pick(now, talking);
    if (picks == Picks::Twice && !talking) {
        next = pick(now, talking);
    }
    if (!scripted_ && next.label == shown_.label && next.looping && shown_.looping) {
        // The same loop: it plays on (the original starts it over at its end).
        const float d = std::max(next.duration, kShortest);
        while (ends_ <= now) {
            ends_ += d;
        }
        return;
    }
    scripted_ = false;
    show(next, now);
}

void ConversationBody::silence(float seconds, float now) {
    // vampire.dll 0x102c1680, a silence event (type 13).
    if (!set_ || !(seconds > disposition_->talking_threshold) || !(disposition_->talking_chance > roll())) {
        return;
    }
    const StanceSequence next = change_stance(now);
    fidgeting_ = false;
    changing_ = true;
    scripted_ = false;
    show(next, now);
}

bool ConversationBody::sequence(std::string_view label, float now) {
    const auto s = find_(label);
    if (!s) {
        return false;
    }
    fidgeting_ = changing_ = false;
    show(*s, now);
    scripted_ = true;
    return true;
}

void ConversationBody::interrupt(float now) {
    if (scripted_ && set_) {
        scripted_ = false;
        show(set_->idle[static_cast<std::size_t>(stance_)], now);
    }
}

void ConversationBody::show(const StanceSequence& s, float now) {
    start_cycle_ = 0.0f;
    shown_ = s;
    ends_ = now + std::max(s.duration, kShortest);
    ++number_;
}

StanceSequence ConversationBody::change_stance(float now) {
    // vampire.dll 0x102c1230: one of the other two stances, at random.
    int next = stance_;
    while (next == stance_) {
        seed_ = seed_ * 1664525u + 1013904223u;
        next = static_cast<int>((seed_ >> 8) % 3u);
    }
    const StanceSequence s = set_->trans[static_cast<std::size_t>(stance_)][static_cast<std::size_t>(next)];
    stance_ = next;
    stance_time_ = now;
    return s;
}

int ConversationBody::roll() {
    seed_ = seed_ * 1664525u + 1013904223u;
    return 1 + static_cast<int>((seed_ >> 8) % 100u);
}

} // namespace openbl::game
