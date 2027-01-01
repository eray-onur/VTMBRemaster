#include "openbl/game/payphone_call.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/character.hpp"

#include <algorithm>
#include <vector>

namespace openbl::game {

bool payphone_class(std::string_view classname) {
    return formats::iequals(classname, "npc_payphone");
}

std::string PayphoneCall::mine(std::string_view phase) const {
    return "ACT_PAYPHONE_" + std::string(phase) + "_ATTACKER_" + partner_size_ + "_FRONT";
}

std::string PayphoneCall::theirs(std::string_view phase) const {
    return "ACT_PAYPHONE_" + std::string(phase) + "_VICTIM_" + player_size_ + "_FRONT";
}

std::optional<float> PayphoneCall::length(std::string_view phase) {
    // Depth first through the body's includes, as the renderer finds sequences.
    const std::string activity = mine(phase);
    std::vector<std::string> stack{formats::normalize_game_path(player_model_)}, seen;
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
        for (const formats::MdlSequence& s : file->sequences) {
            if (s.animation >= 0 && formats::iequals(s.activity_name, activity)) {
                return anim::sequence_duration(*file, s);
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(formats::normalize_game_path(*it));
        }
    }
    return std::nullopt;
}

bool PayphoneCall::start(sim::World& world, NpcActions& actions, sim::Player& player, const std::string& player_model,
                         sim::EntityId phone, float time) {
    const sim::Entity* e = world.entity(phone);
    const sim::Character* me = player.character();
    if (!e || !me || active()) {
        return false;
    }
    player_model_ = player_model;
    // GetGrappleSize: a man tall, a woman short. The payphone's own size
    // names the player's side, whose two are the same animation; the
    // receiver's follow the player's.
    player_size_ = me->male() ? "TALLATTACKER" : "SHORTATTACKER";
    if (!length("PICKUP") || !actions.sequence(world, phone, theirs("PICKUP"))) {
        return false;
    }
    phone_ = phone;
    yaw_ = e->yaw();
    player.teleport(world, e->position());
    phase_ = Phase::Pickup;
    begin("PICKUP", world, actions, time, false);
    return true;
}

void PayphoneCall::begin(std::string_view phase, sim::World& world, NpcActions& actions, float time, bool loop) {
    phase_start_ = time;
    phase_length_ = length(phase).value_or(0.0f);
    body_ = {mine(phase), ++number_};
    if (!world.entity(phone_)) {
        return;
    }
    // The receiver is an NPC (npc_payphone), drawn as the characters are:
    // it plays its side as they play theirs, where it stands, and is back
    // at rest on its hook (payphone_idle, its ACT_IDLE) once the hangup is
    // over. Until 2026-12-15 it was given the sequence as a prop's, which
    // nothing drew: it stayed on the hook and the player held nothing.
    if (loop) {
        actions.loop(world, phone_, theirs(phase), time);
    } else {
        // Its last pose kept until the next phase: a frame at rest between
        // the two had it set off for the hook.
        actions.play(world, phone_, {theirs(phase)}, time, 1.0f, false);
    }
}

std::optional<PayphoneCall::Body> PayphoneCall::update(sim::World& world, NpcActions& actions, bool talking,
                                                       float time) {
    if (!active()) {
        return std::nullopt;
    }
    if (!world.entity(phone_)) {
        phone_ = sim::kNoEntity;
        return std::nullopt;
    }
    // The grapple's next phase as a sequence ends: the pickup into the idle
    // while the conversation lasts, the idle round again; else the hangup.
    // A conversation over during the pickup hangs up once it is done.
    if (phase_ == Phase::Idle && !talking) {
        phase_ = Phase::Hangup;
        begin("HANGUP", world, actions, time, false);
        return body_;
    }
    if (time < phase_start_ + phase_length_) {
        return body_;
    }
    switch (phase_) {
    case Phase::Pickup:
        if (talking) {
            phase_ = Phase::Idle;
            begin("IDLE", world, actions, time, true);
        } else {
            phase_ = Phase::Hangup;
            begin("HANGUP", world, actions, time, false);
        }
        break;
    case Phase::Idle:
        phase_start_ += std::max(phase_length_, 0.01f); // Another round.
        break;
    case Phase::Hangup:
        actions.stop(world, phone_);
        phone_ = sim::kNoEntity;
        return std::nullopt;
    }
    return body_;
}

} // namespace openbl::game
