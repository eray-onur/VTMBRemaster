#include "openbl/sim/interesting_place.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace openbl::sim {
namespace {

formats::Vec3 vec3_of(std::string_view text) {
    formats::Vec3 out{};
    const std::string s(text);
    const char* p = s.c_str();
    for (int k = 0; k < 3; ++k) {
        char* end = nullptr;
        out[static_cast<std::size_t>(k)] = std::strtof(p, &end);
        if (end == p) {
            break;
        }
        p = end;
    }
    return out;
}

} // namespace

std::uint32_t place_groups(std::string_view list) {
    std::uint32_t mask = 0;
    std::size_t at = 0;
    while (at < list.size()) {
        while (at < list.size() && list[at] == ' ') {
            ++at;
        }
        const std::size_t end = std::min(list.find(' ', at), list.size());
        if (end > at) {
            const int n = std::atoi(std::string(list.substr(at, end - at)).c_str());
            if (n >= 1 && n <= 32) {
                mask |= std::uint32_t{1} << (n - 1);
            }
        }
        at = end;
    }
    return mask;
}

InterestingPlace::InterestingPlace(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    const int group = static_cast<int>(number("group_id", 1));
    group_ = group >= 1 && group <= 32 ? std::uint32_t{1} << (group - 1) : 1;
    rating_ = std::clamp(static_cast<int>(number("rating", 3)), 0, 5);
    capacity_ = std::max(static_cast<int>(number("max_npcs", 1)), 0);
    enabled_ = number("enabled", 1) != 0;
    match_orientation_ = number("match_orientation", 1) != 0;
    holster_ = number("holster_weapon") != 0;
    min_stay_ = number("min_time");
    max_stay_ = number("max_time");
    mins_ = vec3_of(value("min_bounds"));
    maxs_ = vec3_of(value("max_bounds"));
}

bool InterestingPlace::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                             EntityId caller) {
    if (formats::iequals(name, "Enable") || formats::iequals(name, "Disable")) {
        set_enabled(world, formats::iequals(name, "Enable"));
        return true;
    }
    return Entity::input(world, name, parameter, activator, caller);
}

void InterestingPlace::set_enabled(World& world, bool enabled) {
    enabled_ = enabled;
    world.touch();
}

void InterestingPlace::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "enabled", enabled_ ? "1" : "0");
}

void InterestingPlace::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    enabled_ = formats::value_of(in, "enabled") != "0";
}

bool InterestingPlace::open_to(std::uint32_t groups, const formats::Vec3& from) const {
    // (Hidden or not: 84 places start hidden, Doris's among them, and are
    // gone to all the same once enabled.)
    if (!enabled_ || removed() || static_cast<int>(visitors_.size()) >= capacity_ || (group_ & groups) == 0) {
        return false;
    }
    const formats::Vec3 at = position();
    const float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
    return dx * dx + dy * dy + dz * dz <= 1e8f;
}

std::optional<formats::Vec3> InterestingPlace::reserve(EntityId npc, float u, float v) {
    if (!enabled_ || static_cast<int>(visitors_.size()) >= capacity_) {
        return std::nullopt;
    }
    // Between the bounds' edges less the body's: for the usual 32-unit
    // square, within a unit of the middle.
    constexpr float kBody = 17.0f;
    const formats::Vec3 at = position();
    const float lo_x = mins_[0] + kBody, hi_x = maxs_[0] - kBody, lo_y = mins_[1] + kBody, hi_y = maxs_[1] - kBody;
    visitors_.push_back(npc);
    return formats::Vec3{at[0] + lo_x + (hi_x - lo_x) * u, at[1] + lo_y + (hi_y - lo_y) * v, at[2]};
}

void InterestingPlace::arrive(World& world, EntityId npc) {
    if (!arrived(npc)) {
        arrived_.push_back(npc);
        fire_output(world, "OnNPCArrived", npc);
    }
}

void InterestingPlace::release(World& world, EntityId npc) {
    visitors_.erase(std::remove(visitors_.begin(), visitors_.end(), npc), visitors_.end());
    if (arrived(npc)) {
        arrived_.erase(std::remove(arrived_.begin(), arrived_.end(), npc), arrived_.end());
        fire_output(world, "OnNPCLeft", npc);
    }
}

void InterestingPlace::pass_by(World& world, EntityId npc, bool arriving) {
    fire_output(world, arriving ? "OnNPCArrived" : "OnNPCLeft", npc);
}

bool InterestingPlace::arrived(EntityId npc) const {
    return std::find(arrived_.begin(), arrived_.end(), npc) != arrived_.end();
}

// The conversation.

PlaceConversation::PlaceConversation(EntityId id, formats::BspEntityPairs kv)
    : Entity(id, std::move(kv)), rng_(static_cast<std::uint32_t>(id) * 2654435761u + 7u) {
    enabled_ = number("enabled", 1) != 0;
    turn_ = number("turn_towards_talker", 1) != 0;
    player_dist_ = number("player_dist");
    audible_dist_ = number("audible_dist");
    min_time_ = number("min_time");
    max_time_ = number("max_time");
}

void PlaceConversation::spawn(World& world) {
    Entity::spawn(world);
    // Its places are looked up as the map starts (0x102dbde0), and it waits
    // for NPCs at them if it is enabled.
    if (enabled_) {
        wait(world);
    }
}

void PlaceConversation::gather(World& world) {
    gathered_ = true;
    places_.clear();
    for (const EntityId id : world.find_by_name(value("interesting_places"))) {
        // "Must be an intersting_place entity with 1 slot!!"
        auto* place = dynamic_cast<InterestingPlace*>(world.entity(id));
        if (place && place->capacity() == 1) {
            place->set_conversation(this->id());
            places_.push_back(id);
        }
    }
}

EntityId PlaceConversation::talker(const World& world) const {
    if (!talking_ || talker_ < 0 || talker_ >= static_cast<int>(places_.size())) {
        return kNoEntity;
    }
    const auto* place = dynamic_cast<const InterestingPlace*>(world.entity(places_[static_cast<std::size_t>(talker_)]));
    return place && place->talk_mode() == TalkMode::Talker && !place->arrivals().empty() ? place->arrivals().front()
                                                                                         : kNoEntity;
}

bool PlaceConversation::ready(World& world) {
    // 0x102dc8f0: the places that hold an NPC are counted, a place that is
    // no more dropped; with the talker's place or one before it gone, the
    // part is passed on. Two or more: there is a conversation.
    if (places_off_) {
        return false;
    }
    occupied_ = 0;
    bool lost = false;
    for (int i = 0; i < static_cast<int>(places_.size());) {
        const auto* place = dynamic_cast<const InterestingPlace*>(world.entity(places_[static_cast<std::size_t>(i)]));
        if (place && !place->removed()) {
            occupied_ += place->arrivals().size() == 1 ? 1 : 0;
            ++i;
        } else {
            lost = lost || i <= talker_;
            places_.erase(places_.begin() + i);
        }
    }
    if (lost && occupied_ >= 2) {
        talker_ = 0;
        new_talker(world);
    }
    return occupied_ >= 2;
}

void PlaceConversation::new_talker(World& world) {
    // 0x102dca60: all listen, and one of the places that hold an NPC, not
    // the one that talked, is the talker for min_time to max_time.
    std::vector<int> others;
    for (int i = 0; i < static_cast<int>(places_.size()); ++i) {
        if (auto* place = dynamic_cast<InterestingPlace*>(world.entity(places_[static_cast<std::size_t>(i)]))) {
            place->set_talk_mode(TalkMode::Listener);
            if (i != talker_ && place->arrivals().size() == 1) {
                others.push_back(i);
            }
        }
    }
    if (others.empty()) {
        return;
    }
    talker_ = others[std::uniform_int_distribution<std::size_t>(0, others.size() - 1)(rng_)];
    static_cast<InterestingPlace*>(world.entity(places_[static_cast<std::size_t>(talker_)]))
        ->set_talk_mode(TalkMode::Talker);
    fire_output(world, "OnNewTalker", id());
    const float lo = std::min(min_time_, max_time_), hi = std::max(min_time_, max_time_);
    talk_until_ = world.time() + lo + (hi - lo) * std::uniform_real_distribution<float>(0.0f, 1.0f)(rng_);
    world.touch();
}

void PlaceConversation::stop_sound(World& world) {
    if (sound_ != 0) {
        world.stop_sound(sound_);
        sound_ = 0;
    }
}

void PlaceConversation::play(World& world, bool once) {
    // 0x102dc6a0: what played stops; the one-off (the lines overheard) or
    // the loop (a murmur) plays from here, heard audible_dist away.
    stop_sound(world);
    const std::string_view path = value(once ? "sound_once" : "sound_loop");
    if (!path.empty()) {
        Sound s;
        s.path = std::string(path);
        s.source = id();
        s.origin = position();
        s.soundlevel = soundlevel_for_radius(audible_dist_);
        s.loop = !once;
        sound_ = world.start_sound(std::move(s));
    }
    if (once) {
        const auto file = path.empty() ? std::nullopt : world.sound_file(path);
        once_done_ = world.time() + (file ? file->seconds : 0.0f);
        play_once_ = false;
    } else {
        once_done_ = 0;
    }
}

void PlaceConversation::start(World& world) {
    // 0x102dc420.
    play(world, play_once_);
    talking_ = true;
    set_next_think(world.time() + 0.0001);
    fire_output(world, "OnConversationStart", id());
    world.touch();
}

void PlaceConversation::end(World& world) {
    // 0x102dc490: no place has a part, and its sounds stop.
    for (const EntityId p : places_) {
        if (auto* place = dynamic_cast<InterestingPlace*>(world.entity(p))) {
            place->set_talk_mode(TalkMode::None);
        }
    }
    stop_sound(world);
    once_done_ = 0;
    talking_ = false;
    fire_output(world, "OnConversationEnd", id());
    world.touch();
}

void PlaceConversation::wait(World& world) {
    talking_ = false;
    set_next_think(world.time() + kWaitStep);
}

void PlaceConversation::switch_places(World& world, bool on) {
    for (const EntityId p : places_) {
        if (auto* place = dynamic_cast<InterestingPlace*>(world.entity(p))) {
            place->set_enabled(world, on);
        }
    }
    places_off_ = !on;
}

bool PlaceConversation::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                              EntityId caller) {
    if (formats::iequals(name, "Enable")) {
        enabled_ = true;
        wait(world);
        return true;
    }
    if (formats::iequals(name, "Disable")) {
        // 0x102dcce0: over, whether one ran or not, and it looks no more.
        enabled_ = false;
        if (!gathered_) {
            gather(world);
        }
        end(world);
        set_next_think(std::nullopt);
        return true;
    }
    if (formats::iequals(name, "PlayOneOffSound")) {
        play_once_ = true; // At the next step of a conversation, or as one starts.
        return true;
    }
    return Entity::input(world, name, parameter, activator, caller);
}

void PlaceConversation::think(World& world) {
    Entity::think(world);
    if (!enabled_) {
        return;
    }
    if (!gathered_) {
        gather(world);
    }
    const Player* player = world.player();
    const auto player_within = [&](float distance) {
        const formats::Vec3 eye = player->eye(), at = position();
        return std::hypot(eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]) <= distance;
    };
    if (!talking_) {
        // WaitThink (0x102dc180), every half second.
        set_next_think(world.time() + kWaitStep);
        if (!player) {
            return;
        }
        if (ready(world)) {
            start(world);
        } else if (places_off_ && !player_within(player_dist_ + kLeftRadius)) {
            switch_places(world, true);
            fire_output(world, "OnPlayerLeftRadius", player->id());
        }
        return;
    }
    // TalkThink (0x102dbfb0), every tenth.
    set_next_think(world.time() + kTalkStep);
    if (!player) {
        return;
    }
    if (!ready(world)) {
        end(world);
        wait(world);
        return;
    }
    if (player_within(player_dist_)) {
        // The player has come too close: it is over, and its places are
        // off until they are well away again.
        fire_output(world, "OnPlayerTooClose", player->id());
        end(world);
        switch_places(world, false);
        wait(world);
        return;
    }
    if (once_done_ != 0 && once_done_ <= world.time()) {
        fire_output(world, "OnOneOffSoundComplete", id());
        play(world, false);
    }
    if (play_once_) {
        play(world, true);
    }
    if (talk_until_ <= world.time()) {
        new_talker(world);
    }
}

void PlaceConversation::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "enabled", enabled_ ? "1" : "0");
    formats::add_value(out, "places_off", places_off_ ? "1" : "0");
    formats::add_value(out, "play_once", play_once_ ? "1" : "0");
}

void PlaceConversation::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    // A conversation that ran starts again from its wait, its sounds anew.
    enabled_ = formats::value_of(in, "enabled") != "0";
    places_off_ = formats::value_of(in, "places_off") == "1";
    play_once_ = formats::value_of(in, "play_once") == "1";
    talking_ = false;
    sound_ = 0;
    once_done_ = 0;
}

void add_place_classes(EntityClasses& classes) {
    classes["intersting_place"] = make<InterestingPlace>();
    classes["intersting_place_conversation"] = make<PlaceConversation>();
}

} // namespace openbl::sim
