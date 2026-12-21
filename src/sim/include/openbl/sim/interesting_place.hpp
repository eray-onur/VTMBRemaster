#pragma once

// intersting_place (the maps' spelling; docs/scripting/interesting_places.md):
// a spot NPCs with use_interesting walk to and act at a while, as
// vampire.dll's CAI_InterestingPlace has it. The place keeps who may come
// (its group and rating, whether it is enabled, how many it holds) and who
// is there; what an NPC does there is its type's (game::PlaceTypes), and the
// going there game::NpcPlaces'.
//
// intersting_place_conversation (CAI_InterestingPlaceConverstation): the
// NPCs at a set of places talk, one of them the talker and the rest
// listening, the part passed on every so often.

#include "openbl/sim/entity.hpp"
#include "openbl/sim/sound.hpp"

#include <cstdint>
#include <optional>
#include <random>
#include <string_view>
#include <vector>

namespace openbl::sim {

// "1 10 32" as a mask, bit n-1 for each number from 1 to 32 (an NPC's
// interesting_place_groups; 0x10298910). A place's group_id is one such
// bit, the first for a number out of range (0x102d9d13).
std::uint32_t place_groups(std::string_view list);

// A place's part in its conversation (m_Mode): which of its type's lists
// the NPC there plays from (Activities, Talker_Activities,
// Listener_Activities).
enum class TalkMode : std::uint8_t { None, Talker, Listener };

class InterestingPlace final : public Entity {
public:
    InterestingPlace(EntityId id, formats::BspEntityPairs kv);

    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    std::string_view type() const { return value("type"); }
    std::uint32_t group() const { return group_; }
    int rating() const { return rating_; } // 0 to 5; the best rated places are gone to first.
    // Disabled, no one comes, and whoever is there leaves (0x102db440).
    bool enabled() const { return enabled_; }
    void set_enabled(World& world, bool enabled);
    int capacity() const { return capacity_; } // max_npcs.
    float min_stay() const { return min_stay_; }
    float max_stay() const { return max_stay_; }
    bool match_orientation() const { return match_orientation_; }
    bool holster_weapon() const { return holster_; }
    const std::vector<EntityId>& visitors() const { return visitors_; }
    // The NPCs that have got there.
    const std::vector<EntityId>& arrivals() const { return arrived_; }

    // The conversation it is a place of (kNoEntity: none), and its part in it.
    EntityId conversation() const { return conversation_; }
    void set_conversation(EntityId conversation) { conversation_ = conversation; }
    TalkMode talk_mode() const { return mode_; }
    void set_talk_mode(TalkMode mode) { mode_ = mode; }

    // Whether an NPC of these groups standing at `from` may come
    // (0x102dad60): the place enabled, room left, a group in common, and
    // within 10,000 units.
    bool open_to(std::uint32_t groups, const formats::Vec3& from) const;
    // A spot for `npc` (0x102da0d0, 0x102d9fa0): within the place's bounds
    // less the body's width (a 16-unit hull grown by one), by two numbers
    // from 0 to 1. Nothing if there is no room. The NPC counts as a visitor
    // from now on.
    std::optional<formats::Vec3> reserve(EntityId npc, float u, float v);
    // It has got there: OnNPCArrived.
    void arrive(World& world, EntityId npc);
    // It leaves, or gives the place up on its way (0x102da600): OnNPCLeft
    // if it had arrived.
    void release(World& world, EntityId npc);
    bool arrived(EntityId npc) const;
    // An NPC on its patrol that stops here (TASK_DO_PATROL_INTEREST_ACTIVITY:
    // 0x102da7c0 and 0x102da600 called uncounted): OnNPCArrived as it
    // stops, OnNPCLeft as it goes on. It takes no slot: the place's
    // max_npcs, whether it is enabled, and its conversation pay it no heed.
    void pass_by(World& world, EntityId npc, bool arriving);

private:
    std::uint32_t group_ = 1;
    int rating_ = 3, capacity_ = 1;
    bool enabled_ = true, match_orientation_ = true, holster_ = false;
    float min_stay_ = 0, max_stay_ = 0;
    formats::Vec3 mins_{}, maxs_{};
    std::vector<EntityId> visitors_, arrived_;
    EntityId conversation_ = kNoEntity;
    TalkMode mode_ = TalkMode::None;
};

// intersting_place_conversation: the places named by `interesting_places`
// (each of one slot) are a conversation's. While two or more of them hold
// an NPC that has arrived it runs: one place is the talker's and the rest
// listen, another picked every min_time to max_time seconds; its sounds
// play (sound_loop, and sound_once when told to PlayOneOffSound: the lines
// the player overhears). The player within player_dist ends it and switches
// its places off, until they are 120 units further away again.
class PlaceConversation final : public Entity {
public:
    PlaceConversation(EntityId id, formats::BspEntityPairs kv);

    void spawn(World& world) override;
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void think(World& world) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    bool enabled() const { return enabled_; }
    bool talking() const { return talking_; }
    // The listeners turn their bodies to the talker.
    bool turn_towards_talker() const { return turn_; }
    // Its places were switched off as the player came too close.
    bool places_off() const { return places_off_; }
    const std::vector<EntityId>& places() const { return places_; }
    // The NPC talking now (0x102dcc20); kNoEntity: no one.
    EntityId talker(const World& world) const;
    // What it plays now (0: nothing), and whether that is the one-off.
    SoundId sound() const { return sound_; }
    bool playing_once() const { return once_done_ != 0; }

    static constexpr double kWaitStep = 0.5, kTalkStep = 0.1; // WaitThink's and TalkThink's.
    static constexpr float kLeftRadius = 120.0f; // Past player_dist before its places are back.

private:
    void gather(World& world);
    bool ready(World& world);
    void new_talker(World& world);
    void start(World& world);
    void end(World& world);
    void wait(World& world);
    void play(World& world, bool once);
    void stop_sound(World& world);
    void switch_places(World& world, bool on);

    bool enabled_ = true, turn_ = true;
    float player_dist_ = 0, audible_dist_ = 0, min_time_ = 0, max_time_ = 0;
    std::vector<EntityId> places_;
    bool gathered_ = false, talking_ = false, places_off_ = false, play_once_ = false;
    int occupied_ = 0; // Places with an NPC there, as last counted.
    int talker_ = 0;   // Index into places_.
    double talk_until_ = 0, once_done_ = 0;
    SoundId sound_ = 0;
    std::mt19937 rng_;
};

} // namespace openbl::sim
