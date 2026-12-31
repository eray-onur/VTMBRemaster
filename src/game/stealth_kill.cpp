#include "openbl/game/stealth_kill.hpp"

#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/npc.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {
namespace {

constexpr float kDegrees = 57.29577951308232f;
constexpr std::int32_t kShotBegins = 4050, kShotEnds = 4051;
constexpr std::int32_t kBlood = 5118; // An emitter at a bone: "Bip01 Neck;stealth_knife_emitter".

} // namespace

std::optional<StealthKillAnimation::Found> StealthKillAnimation::find(const std::string& model,
                                                                       const std::string& activity) {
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
            if (s.animation >= 0 && formats::iequals(s.activity_name, activity)) {
                return Found{s.label, s.activity_name, anim::sequence_duration(*file, s), file, i};
            }
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            stack.push_back(formats::normalize_game_path(*it));
        }
    }
    return std::nullopt;
}

bool StealthKillAnimation::start(sim::World& world, NpcActions& actions, sim::Player& player,
                                 const std::string& player_model, sim::EntityId victim, std::string_view weapon,
                                 float time) {
    sim::Entity* e = world.entity(victim);
    const sim::Character* them = world.character(victim);
    const sim::Character* me = player.character();
    refused_ = false;
    if (!e || !them || !me || active()) {
        return false;
    }
    const std::string victim_model(e->value("model"));
    // A man is the tall one, a woman the short one (GetGrappleSize).
    const std::string attacker_size = them->male() ? "TALLVICTIM" : "SHORTVICTIM";
    const std::string victim_size = me->male() ? "TALLATTACKER" : "SHORTATTACKER";
    std::optional<Found> mine, theirs;
    for (const std::string& w : {std::string(weapon), std::string(weapon) + "S"}) {
        mine = find(player_model, "ACT_SNEAKATTACK_SUCCESS_ATTACKER_" + attacker_size + "_" + w);
        theirs = mine ? find(victim_model, "ACT_SNEAKATTACK_SUCCESS_VICTIM_" + victim_size + "_" + w) : std::nullopt;
        if (mine && theirs) {
            break;
        }
    }
    if (!mine || !theirs) {
        return false;
    }
    // StartGrappleAttack (0x10328df0, type 3): the victim's way in first.
    if (auto* npc = dynamic_cast<sim::Npc*>(e); npc && !npc->enter_grapple(world, player.id())) {
        refused_ = true;
        return false;
    }
    // Both on one origin, the player turned to the victim and the victim
    // facing the same way (the kill is from behind): the victim's origin
    // less its first frame's Bip01 offset turned to that facing, so its
    // body stays where it was (as the embrace, feed_animation.cpp).
    const formats::Vec3 at = e->position(), feet = player.feet();
    const float yaw = std::atan2(at[1] - feet[1], at[0] - feet[0]) * kDegrees;
    float bx = 0, by = 0;
    const formats::MdlFile& file = *theirs->file;
    for (std::size_t b = 0; b < file.bones.size(); ++b) {
        if (formats::iequals(file.bones[b].name, "Bip01")) {
            try {
                const auto pose = anim::sample_sequence(file, theirs->index, 0.0f, {});
                bx = pose[b].position[0];
                by = pose[b].position[1];
            } catch (const formats::FormatError&) {
            }
            break;
        }
    }
    const float c = std::cos(yaw / kDegrees), s = std::sin(yaw / kDegrees);
    const formats::Vec3 origin{at[0] - (c * bx - s * by), at[1] - (s * bx + c * by), at[2]};
    e->place(world, origin, yaw);
    stood_ = feet;
    victim_stood_ = at;
    player.enter_grapple(world, origin); // Stands there, however fast it came (MOVETYPE_NONE in any grapple).
    // The victim's side, held where it ends (it is dead by then).
    actions.play(world, victim, {theirs->activity}, time, 1.0f, false);
    victim_ = victim;
    player.set_stealth_victim(victim);
    victim_sequence_ = theirs->label;
    yaw_ = yaw;
    started_ = time;
    duration_ = mine->duration;
    body_ = {mine->activity, ++number_};
    attacker_sequence_ = mine->label;
    lands_ = duration_ * 0.5f;
    for (const formats::MdlEvent& ev : file.sequences[theirs->index].events) {
        if (ev.id == kBlood) {
            lands_ = ev.cycle * theirs->duration;
            break;
        }
    }
    // The camera shot's span, from the attacker's events (none: no shot).
    shot_from_ = shot_to_ = 0;
    for (const formats::MdlEvent& ev : mine->file->sequences[mine->index].events) {
        if (ev.id == kShotBegins) {
            shot_from_ = ev.cycle * duration_;
        } else if (ev.id == kShotEnds) {
            shot_to_ = ev.cycle * duration_;
        }
    }
    return true;
}

std::optional<StealthKillAnimation::Body> StealthKillAnimation::update(sim::World& world, float time) {
    if (!active()) {
        return std::nullopt;
    }
    if (sim::Player* player = world.player(); player && player->dead()) {
        if (landed(time)) {
            killed_ = victim_;
        } else if (sim::Entity* e = world.entity(victim_)) {
            models_.stop(world, victim_);
            e->place(world, victim_stood_, e->yaw());
        }
        player->set_stealth_victim(sim::kNoEntity);
        victim_ = sim::kNoEntity;
        return std::nullopt;
    }
    if (time >= started_ + duration_) {
        // The attacker's sequence over: the victim dies, the hold ends
        // (CBasePlayer 0x10165d90, then EndGrapple).
        killed_ = victim_;
        if (sim::Player* player = world.player()) {
            player->leave_grapple(world, stood_, victim_);
            player->set_stealth_victim(sim::kNoEntity);
        }
        victim_ = sim::kNoEntity;
        return std::nullopt;
    }
    return body_;
}

} // namespace openbl::game
