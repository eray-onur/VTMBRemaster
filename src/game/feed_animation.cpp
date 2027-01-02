#include "openbl/game/feed_animation.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/feeding.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;

// The feeder's animation events (CBaseCombatCharacter::HandleAnimEvent,
// 0x1032e330): the teeth in (FeedBegin), and let go (FeedInterrupt).
constexpr std::int32_t kEventBite = 4007, kEventLetGo = 4006;

float angle_diff(float a, float b) {
    float d = std::fmod(a - b, 360.0f);
    if (d > 180.0f) {
        d -= 360.0f;
    } else if (d < -180.0f) {
        d += 360.0f;
    }
    return d;
}

} // namespace

namespace {

// client.dll's circling camera (0x100fe7f0): the camfeed_ angles, drawn back
// from the eyes by `base` x t ^ `power`.
CameraView circling_view(const formats::Vec3& eye, float start_yaw, float t, float base, float power) {
    t = std::max(t, 0.0f);
    CameraView v;
    v.yaw = start_yaw + 50.0f * t;
    // Source's pitch (down positive); CameraView's is up positive.
    const float down = std::min(80.0f - 80.0f * std::pow(2.0f, -0.35f * t), 60.0f);
    v.pitch = -down;
    const float p = down / kDegrees, y = v.yaw / kDegrees;
    const formats::Vec3 forward{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
    const float distance = base * std::pow(t, power);
    v.position = {eye[0] + forward[0] * distance, eye[1] + forward[1] * distance, eye[2] + forward[2] * distance};
    return v;
}

} // namespace

CameraView feeding_view(const formats::Vec3& eye, float start_yaw, float t) {
    return circling_view(eye, start_yaw, t, -50.0f, 0.5f);
}

CameraView seduction_view(const formats::Vec3& eye, float start_yaw, float t) {
    t = std::max(t, 0.0f);
    CameraView v;
    v.yaw = start_yaw - 58.0f * std::pow(t, 1.2f);
    const float down = std::min(10.0f * std::max(t - 8.0f, 0.0f), 60.0f); // Source's pitch, down positive.
    v.pitch = -down;
    const float p = down / kDegrees, y = v.yaw / kDegrees;
    const formats::Vec3 forward{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
    const float distance = -40.0f * std::sqrt(std::max(t - 7.0f, 1.0f));
    v.position = {eye[0] + forward[0] * distance, eye[1] + forward[1] * distance, eye[2] + forward[2] * distance};
    return v;
}

CameraView death_view(const formats::Vec3& eye, float start_yaw, float t) {
    return circling_view(eye, start_yaw, t, -50.0f, 1.0f);
}

namespace {

// Pitch (Source's, down positive) and yaw of a direction; its length.
struct Polar {
    float pitch = 0, yaw = 0, length = 0;
};

Polar polar(const formats::Vec3& v, const CameraView& fallback) {
    Polar p;
    p.length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (p.length < 1.0f) {
        // At the eyes: the way back from the view.
        p.pitch = fallback.pitch; // Up positive, the reverse of the view's down.
        p.yaw = fallback.yaw + 180.0f;
        return p;
    }
    p.yaw = std::atan2(v[1], v[0]) * kDegrees;
    p.pitch = -std::asin(std::clamp(v[2] / p.length, -1.0f, 1.0f)) * kDegrees;
    return p;
}

float lerp_angle(float a, float b, float s) {
    return a + angle_diff(b, a) * s;
}

} // namespace

CameraView blend_views(const formats::Vec3& eye, const CameraView& from, const CameraView& to, float f) {
    f = std::clamp(f, 0.0f, 1.0f);
    const float s = (3.0f - 2.0f * f) * f * f;
    const Polar a = polar({from.position[0] - eye[0], from.position[1] - eye[1], from.position[2] - eye[2]}, from);
    const Polar b = polar({to.position[0] - eye[0], to.position[1] - eye[1], to.position[2] - eye[2]}, to);
    const float pitch = (a.pitch + (b.pitch - a.pitch) * s) / kDegrees;
    const float yaw = lerp_angle(a.yaw, b.yaw, s) / kDegrees;
    const float length = a.length + (b.length - a.length) * s;
    CameraView v = to;
    v.position = {eye[0] + std::cos(pitch) * std::cos(yaw) * length, eye[1] + std::cos(pitch) * std::sin(yaw) * length,
                  eye[2] - std::sin(pitch) * length};
    v.pitch = from.pitch + (to.pitch - from.pitch) * s;
    v.yaw = lerp_angle(from.yaw, to.yaw, s);
    return v;
}

CameraView CircleRoom::hold(const formats::Vec3& eye, CameraView view, const std::function<formats::Vec3(float)>& later,
                            float seconds, const CameraTrace& trace) {
    constexpr float kRadius = 6.0f, kFree = 1.0e6f;
    constexpr int kSteps = 8;
    // How far out there is room towards `to`: any distance with nothing in
    // the way.
    const auto room = [&](const formats::Vec3& to) {
        const float length = std::hypot(to[0] - eye[0], to[1] - eye[1], to[2] - eye[2]);
        if (length < 1.0f) {
            return kFree;
        }
        const float fraction = trace(eye, to, kRadius).fraction;
        return fraction >= 1.0f ? kFree : fraction * length;
    };
    const float length =
        std::hypot(view.position[0] - eye[0], view.position[1] - eye[1], view.position[2] - eye[2]);
    float most = room(view.position);
    for (int i = 1; i <= kSteps; ++i) {
        const float s = kAhead * static_cast<float>(i) / kSteps;
        most = std::min(most, room(later(s)) + kSpeed * s);
    }
    room_ = room_ ? std::min(most, *room_ + kSpeed * seconds) : most;
    if (*room_ < length && length > 0.0f) {
        const float share = std::max(*room_, 0.0f) / length;
        for (std::size_t k = 0; k < 3; ++k) {
            view.position[k] = eye[k] + (view.position[k] - eye[k]) * share;
        }
    }
    return view;
}

std::optional<FeedAnimation::Found> FeedAnimation::find(const std::string& model, const std::string& activity) {
    // Depth first through the includes, as the renderer finds sequences.
    std::vector<std::string> stack{formats::normalize_game_path(model)}, seen;
    while (!stack.empty() && seen.size() < 64) {
        const std::string path = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        const auto file = models_.model(path);
        if (!file) {
            continue;
        }
        for (std::size_t i = 0; i < file->sequences.size(); ++i) {
            const formats::MdlSequence& s = file->sequences[i];
            if (!activity.empty() && s.animation >= 0 && formats::iequals(s.activity_name, activity)) {
                return Found{s.label, anim::sequence_duration(*file, s), file, i};
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(formats::normalize_game_path(*it));
        }
    }
    return std::nullopt;
}

namespace {

// The zombie grab's phases whose activity numbers put the VICTIM side first
// (0xfcb, 0xfdd, 0xfe6...): there the grapple's first role, the player, plays it.
bool victim_first(std::string_view phase) {
    return phase == "ENGAGE" || phase == "BITE" || phase == "FEED_LOOP" || phase == "IDLE";
}

} // namespace

// The player's activity, and its partner's: each named by the other's size
// (the translation, 0x10328380: the phase's number + 1, + 1 for a tall
// partner, + 2 for the second role, + 4 from behind).
std::string FeedAnimation::attacker(std::string_view phase) const {
    if (zombie_ && victim_first(phase)) {
        return "ACT_" + prefix_ + "_" + std::string(phase) + "_VICTIM_" + (partner_male_ ? "TALL" : "SHORT") +
               "ATTACKER_" + side_;
    }
    return "ACT_" + prefix_ + "_" + std::string(phase) + "_ATTACKER_" + attacker_size_ + "_" + side_;
}

std::string FeedAnimation::victim_activity(std::string_view phase) const {
    if (zombie_ && victim_first(phase)) {
        return "ACT_" + prefix_ + "_" + std::string(phase) + "_ATTACKER_" + (player_male_ ? "TALL" : "SHORT") +
               "VICTIM_" + side_;
    }
    return "ACT_" + prefix_ + "_" + std::string(phase) + "_VICTIM_" + victim_size_ + "_" + side_;
}

bool FeedAnimation::start_zombie(sim::World& world, NpcActions& actions, sim::Player& player,
                                 const std::string& player_model, sim::EntityId zombie, float time) {
    zombie_ = true;
    if (start(world, actions, player, player_model, zombie, time, false)) {
        return true;
    }
    zombie_ = false;
    return false;
}

bool FeedAnimation::start(sim::World& world, NpcActions& actions, sim::Player& player, const std::string& player_model,
                          sim::EntityId victim, float time, bool seductive) {
    sim::Entity* e = world.entity(victim);
    const sim::Character* them = world.character(victim);
    const sim::Character* me = player.character();
    if (!e || !them || !me) {
        return false;
    }
    player_model_ = player_model;
    victim_model_ = std::string(e->value("model"));
    rat_ = !zombie_ && sim::rat_victim(world, victim);
    seductive_ = seductive && !rat_ && !zombie_;
    prefix_ = zombie_ ? "ZOMBIE_FEEDING" : seductive_ ? "SEDUCTIVE" : rat_ ? "RAT_FEED" : "FEEDING";
    thrown_ = false;
    partner_male_ = them->male();
    player_male_ = me->male();
    // A man is the tall one, a woman the short one.
    attacker_size_ = them->male() ? "TALLVICTIM" : "SHORTVICTIM";
    victim_size_ = me->male() ? "TALLATTACKER" : "SHORTATTACKER";
    // The player turns to the victim; behind it if the two face within 90
    // degrees of each other, else in front; the other side if the models
    // lack this one's.
    const formats::Vec3 at = e->position(), feet = player.feet();
    const float yaw = std::atan2(at[1] - feet[1], at[0] - feet[0]) * kDegrees;
    const bool behind = std::abs(angle_diff(e->yaw(), yaw)) <= 90.0f;
    std::optional<Found> victim_engage;
    for (const bool back : {behind, !behind}) {
        side_ = back ? "BACK" : "FRONT";
        if (find(player_model_, attacker("ENGAGE")) && (victim_engage = find(victim_model_, victim_activity("ENGAGE")))) {
            break;
        }
    }
    if (!victim_engage) {
        return false;
    }
    yaw_ = yaw;
    const float victim_yaw = side_ == "BACK" ? yaw : yaw + 180.0f;
    // One origin for both: the victim's, less its first frame's Bip01
    // offset turned to the player's facing.
    float bx = 0, by = 0;
    const formats::MdlFile& file = *victim_engage->file;
    for (std::size_t b = 0; b < file.bones.size(); ++b) {
        if (formats::iequals(file.bones[b].name, "Bip01")) {
            try {
                const auto pose = anim::sample_sequence(file, victim_engage->index, 0.0f, {});
                bx = pose[b].position[0];
                by = pose[b].position[1];
            } catch (const formats::FormatError&) {
            }
            break;
        }
    }
    const float c = std::cos(yaw / kDegrees), s = std::sin(yaw / kDegrees);
    const formats::Vec3 origin{at[0] - (c * bx - s * by), at[1] - (s * bx + c * by), at[2]};
    e->place(world, origin, victim_yaw);
    stood_ = feet;
    player.enter_grapple(world, origin);
    victim_ = victim;
    begin("ENGAGE", world, actions, time, false);
    return true;
}

void FeedAnimation::release(std::string_view plain, bool dead, sim::World& world, NpcActions& actions, float time) {
    // The victim stumbles off by its release's motion, or throws the player
    // off when its back is to a wall (not a rat: it has no such sequence).
    // One that is dry plays it too, until the event that lets go of it kills
    // it (fire_events). Dead already (killed by someone else), it has fallen.
    phase_ = Phase::Release;
    const sim::Player* player = world.player();
    thrown_ = !dead && !rat_ && !seductive_ && player && sim::thrown_back(world, victim_, player->id()) &&
              find(player_model_, attacker("RELEASE_PC_FLYBACK")) &&
              find(victim_model_, victim_activity("RELEASE_PC_FLYBACK"));
    begin(thrown_ ? "RELEASE_PC_FLYBACK" : plain, world, actions, time, false, !dead, true);
}

void FeedAnimation::fire_events(sim::World& world, float time) {
    sim::Player* player = world.player();
    if (!player || zombie_) {
        return; // (A zombie's feed on the player drinks no blood: its own clock, sim::Player's.)
    }
    if (bite_at_ && time >= *bite_at_) {
        bite_at_.reset();
        player->bite(world);
    }
    if (let_go_at_ && time >= *let_go_at_) {
        let_go_at_.reset();
        player->stop_feeding(world); // (Dry, the victim dies here, and falls limp from the player's hands.)
    }
}

void FeedAnimation::land(sim::World& world) {
    sim::Player* player = world.player();
    if (!player || !body_found_) {
        return;
    }
    const formats::MdlFile& file = *body_found_->file;
    for (std::size_t b = 0; b < file.bones.size(); ++b) {
        if (!formats::iequals(file.bones[b].name, "Bip01")) {
            continue;
        }
        try {
            const auto first = anim::sample_sequence(file, body_found_->index, 0.0f, {});
            const auto last = anim::sample_sequence(file, body_found_->index, 1.0f, {});
            const float dx = last[b].position[0] - first[b].position[0];
            const float dy = last[b].position[1] - first[b].position[1];
            const float c = std::cos(yaw_ / kDegrees), s = std::sin(yaw_ / kDegrees);
            const formats::Vec3 feet = player->feet();
            const formats::Vec3 there{feet[0] + c * dx - s * dy, feet[1] + s * dx + c * dy, feet[2]};
            const sim::Trace t = world.trace(feet, there, player->mins(), player->maxs(),
                                             sim::contents::Solid | sim::contents::Moveable | sim::contents::Window);
            if (t.fraction >= 1.0f && !t.start_solid) {
                player->teleport(world, there);
            }
        } catch (const formats::FormatError&) {
        }
        break;
    }
}

void FeedAnimation::begin(std::string_view phase, sim::World& world, NpcActions& actions, float time, bool loop,
                          bool victim, bool moving) {
    const auto mine = find(player_model_, attacker(phase));
    phase_start_ = time;
    phase_length_ = mine ? mine->duration : 0.0f;
    body_ = {mine ? mine->label : std::string(), ++number_};
    body_found_ = mine;
    bite_at_.reset();
    let_go_at_.reset();
    if (mine) {
        for (const formats::MdlEvent& e : mine->file->sequences[mine->index].events) {
            if (e.id == kEventBite && !bite_at_) {
                bite_at_ = time + e.cycle * mine->duration;
            } else if (e.id == kEventLetGo && !let_go_at_) {
                let_go_at_ = time + e.cycle * mine->duration;
            }
        }
    }
    // A model whose sequences lack the events (OpenBL's: the shipped ones
    // have them): the teeth are in once it drinks, and out as it lets go.
    if (loop && !bite_at_) {
        bite_at_ = time;
    }
    if (!victim) {
        return;
    }
    const std::string theirs = victim_activity(phase);
    if (loop) {
        actions.loop(world, victim_, theirs, time);
    } else {
        actions.play(world, victim_, {theirs}, time, std::nullopt, moving);
    }
}

std::optional<FeedAnimation::Body> FeedAnimation::update(sim::World& world, NpcActions& actions, bool feeding,
                                                         float time) {
    if (!active()) {
        return std::nullopt;
    }
    fire_events(world, time);
    const sim::Character* them = world.character(victim_);
    const bool dead = !them || sim::dead(*them);
    if (dead && phase_ != Phase::Release && !zombie_) {
        // Killed in the player's arms by someone else: nothing left to hold.
        release(seductive_ || rat_ || phase_ == Phase::Engage ? "RELEASE" : "FEED_RELEASE", true, world, actions, time);
        return body_;
    }
    if (time < phase_start_ + phase_length_) {
        return body_;
    }
    const bool feeds = feeding && !dead;
    // CanFeed: some blood left.
    const bool drinks = feeds && (zombie_ || them->current("BloodPool") > 0);
    advance(world, actions, feeds, drinks, dead, time);
    fire_events(world, time); // (The front bite's teeth are in at its start.)
    return active() ? std::optional(body_) : std::nullopt;
}

void FeedAnimation::advance(sim::World& world, NpcActions& actions, bool feeds, bool drinks, bool dead, float time) {
    // vampire.dll's grapple update (0x101655b0): the next phase as a
    // sequence ends. The grab ends in the bite while the player feeds,
    // else a plain release; the bite and each round of the feed loop in
    // the loop again, else the feed release. A rat: the grab in the loop,
    // the loop in the release.
    // The seductive embrace's (0x10165ae0): the grab ends in the loop while
    // the player feeds, the loop in itself; else the release, to the
    // mesmerized stance with blood left in the victim (GetCurrent of its
    // stat 12, BloodPool), plain without.
    if (seductive_ && phase_ != Phase::Release) {
        const sim::Character* them = world.character(victim_);
        const bool blood = !dead && them->current("BloodPool") > 0;
        if (drinks) {
            if (phase_ == Phase::Loop) {
                phase_start_ += phase_length_; // Another round of the loop.
            } else {
                phase_ = Phase::Loop;
                begin("LOOP", world, actions, time, true);
            }
        } else {
            release(blood ? "RELEASE_TO_MEZ" : "RELEASE", dead, world, actions, time);
        }
        return;
    }
    switch (phase_) {
    case Phase::Engage:
        if (feeds && rat_) {
            phase_ = Phase::Loop;
            begin("LOOP", world, actions, time, true);
        } else if (feeds) {
            phase_ = Phase::Bite;
            begin("BITE", world, actions, time, false);
        } else {
            release("RELEASE", dead, world, actions, time);
        }
        break;
    case Phase::Bite:
    case Phase::Loop:
        if (drinks) {
            if (phase_ == Phase::Loop) {
                phase_start_ += phase_length_; // Another round of the loop.
            } else {
                phase_ = Phase::Loop;
                begin("FEED_LOOP", world, actions, time, true);
            }
        } else {
            release(rat_ ? "RELEASE" : "FEED_RELEASE", dead, world, actions, time);
        }
        break;
    case Phase::Release:
        if (thrown_) {
            land(world);
        }
        if (sim::Player* player = world.player(); player && !zombie_ && player->feeding() == victim_) {
            player->stop_feeding(world); // (No event let go of it.)
        }
        if (sim::Player* player = world.player()) {
            player->leave_grapple(world, stood_, victim_); // Not left in a wall the victim stood against.
        }
        victim_ = sim::kNoEntity;
        phase_ = Phase::Engage;
        zombie_ = false;
        bite_at_.reset();
        let_go_at_.reset();
        break;
    }
}

} // namespace openbl::game
