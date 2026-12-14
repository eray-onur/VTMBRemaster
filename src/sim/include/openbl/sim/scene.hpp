#pragma once

// logic_choreographed_scene (docs/scripting/choreographed_scenes.md):
// vampire.dll's CSceneEntity (vtable 0x1044f05c) playing a .vcd scene on
// the actors it names. The scene's clock, its speech and its triggers, the
// characters it hides and where it puts its actors are the simulation's;
// the actors' sequences, gestures and faces are the game's
// (game::ChoreoScenes), read from playing(), time_in() and the scene.

#include "openbl/formats/vcd.hpp"
#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace openbl::sim {

class SceneEntity final : public Entity {
public:
    using Entity::Entity;

    void activate(World& world) override;
    // Start (0x100829e0), Pause, Resume, Cancel (0x10082b80), and Kill
    // (cancelled first, 0x10080a80).
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;
    void think(World& world) override;
    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;

    // The scene file, read as the map starts (null: none, or unreadable).
    const formats::VcdScene* scene() const { return scene_.get(); }
    bool playing() const { return playing_; }
    bool paused() const { return paused_; }
    // Seconds since Start (the original's wall clock: a pause does not
    // hold it, and what fell due meanwhile happens at Resume).
    double time_in(const World& world) const;
    // The world's clock at Start.
    double started() const { return start_; }
    // Each Start a new number.
    std::uint32_t play_count() const { return plays_; }
    // The entity each of the scene's actors is (by the .vcd's order), as
    // Start found them: "Player"/"!player" the player, "!playercontroller"
    // the player's controller NPC, else the first of that name.
    const std::vector<EntityId>& actors() const { return actors_; }
    // position_start 1: the actors stand on the scene, their AI off.
    bool places_actors() const { return number("position_start") == 1; }
    // When the scene ends: its last event's end.
    float end_time() const { return end_; }
    // Its last play ran to its end (not cancelled).
    bool completed() const { return completed_; }
    // speak's lead (snd_mixahead): speech starts this much early.
    static constexpr float kSpeechLead = 0.1f;

    // Plays it as an NPC's own scene (vampire.dll's instanced scripted
    // scene, 0x102c0520, which the newscaster plays its stories with): every
    // actor of the .vcd is `owner`, whatever the name. OpenBL removes it
    // when it ends or is cancelled; nothing else refers to it.
    void play_on(World& world, EntityId owner);

private:
    EntityId find_actor(World& world, std::string_view name) const;
    void start(World& world);
    void finish(World& world);
    void cancel(World& world);
    void unhide(World& world);
    // The events due between `from` (exclusive) and `to` (inclusive):
    // speech, triggers.
    void fire(World& world, double from, double to);

    std::shared_ptr<const formats::VcdScene> scene_;
    float end_ = 0;
    bool playing_ = false, paused_ = false, completed_ = false;
    double start_ = 0, last_ = -1;
    std::uint32_t plays_ = 0;
    std::vector<EntityId> actors_;
    struct Pose {
        EntityId actor = kNoEntity;
        formats::Vec3 at{};
        float yaw = 0;
    };
    std::vector<Pose> saved_;    // Where the actors stood at Start.
    std::vector<EntityId> hid_;  // hide_ents: the characters it hid.
    EntityId owner_ = kNoEntity; // play_on's: every actor.
};

} // namespace openbl::sim
