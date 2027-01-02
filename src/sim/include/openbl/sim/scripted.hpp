#pragma once

// scripted_sequence and aiscripted_sequence (docs/scripting/scripted_sequences.md):
// a mark in the map that takes hold of an NPC, has it come to the mark,
// wait in a pre-idle, play an action, and idle after; chained, they make
// the maps' routes and scenes. VTMB's are Half-Life's CCineMonster kept as
// CCineNPC (vampire.dll, vtable 0x104771e4), with a queue an NPC and a few
// flags of Troika's. Who is taken, when, and in what order is the
// simulation's; walking and playing are the game's (game::ScriptedSequences),
// which reports back through arrived(), begin_action(), action_done() and
// post_idle_done().

#include "openbl/sim/npc.hpp"

#include <cstdint>
#include <string_view>

namespace openbl::sim {

namespace script_flags {
constexpr int Repeatable = 4;      // Else removed 0.1 s after it finishes.
constexpr int StartOnSpawn = 16;
constexpr int NoInterrupt = 32;
constexpr int OverrideState = 64;  // Takes an NPC whatever it is doing.
constexpr int LoopPostIdle = 256;
constexpr int Priority = 512;      // Cannot be put out of an NPC's queue.
// Its NPC is stopped by no NPC nor by the player on its way to the mark
// (PossessEntity, 0x101a7ce3 and 0x101a91f9, sets its flag NAV_IGNORE_NPC).
constexpr int ThroughOthers = 0x1000;
constexpr int MoveToBody = 0x2000; // Its end puts the NPC where the action took its body (Bip01).
} // namespace script_flags

class ScriptedSequence final : public Entity {
public:
    using Entity::Entity;

    // Unnamed, or with StartOnSpawn: it takes its NPC a second after the map
    // starts. A named one then holds it in the pre-idle until BeginSequence
    // (but a walk or run to the mark starts the action on arrival).
    void spawn(World& world) override;
    // m_iszNextScript: the script that takes the NPC over when this ends.
    void activate(World& world) override;
    void think(World& world) override;
    // BeginSequence: the action starts 0.05 s on; without an NPC yet it
    // finds one (m_iszEntity: a targetname within m_flRadius of the mark,
    // else a classname; 0: anywhere) that can play, trying again every
    // second. One already in a script queues this as that script's next,
    // unless its next is its own m_iszNextScript or has Priority.
    // MoveToPosition: the same, held before the action. CancelSequence (and
    // Kill): every script of this name lets its NPC go, no OnEndSequence.
    // A script for !playercontroller takes the player's controller NPC
    // (World::player_controller), which the player follows; with none it
    // finds nobody, as one for !player does.
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;

    // The NPC it has (kNoEntity: none).
    EntityId npc() const { return npc_; }
    // m_fMoveTo: 0 wait where it stands, 1 walk, 2 run, 3 custom move, 4
    // placed on the mark at once, 5 turn to the mark's facing.
    int move_to() const { return static_cast<int>(number("m_fMoveTo", 0.0f)); }
    std::string_view pre_idle() const { return value("m_iszIdle"); }
    std::string_view action() const { return value("m_iszPlay"); }
    std::string_view post_idle() const { return value("m_iszPostIdle"); }
    // It turns its NPC and plays nothing (m_fMoveTo 5, no sequence): what a
    // line of Mitnick's and one of Imalia's do to their own speaker.
    bool only_turns() const { return move_to() == 5 && pre_idle().empty() && action().empty() && post_idle().empty(); }
    std::string_view custom_move() const { return value("m_iszCustomMove"); }
    bool has(int flag) const { return (static_cast<int>(number("spawnflags", 0.0f)) & flag) != 0; }
    bool interruptible() const { return !has(script_flags::NoInterrupt); }

    // The game's reports. The NPC is on the mark, facing as it faces: with
    // every script of this name arrived too, their actions start 0.05 s on.
    void arrived(World& world);
    // The action may start: everyone has arrived and its time has come.
    bool ready(const World& world) const;
    // The action starts: OnBeginSequence.
    void begin_action(World& world);
    // The action is over: OnEndSequence. True: the post-idle follows; false:
    // there is none, or a script waits its turn, and post_idle_done() was
    // called.
    bool action_done(World& world);
    // Another script waits for the NPC (queued, or chained by the map).
    bool next_queued() const { return next_ != kNoEntity; }
    // The post-idle is over (or was none): the NPC is let go, or handed to
    // the next script; this one is removed 0.1 s on unless Repeatable.
    void post_idle_done(World& world);
    // Every script of this name lets its NPC go, with no OnEndSequence
    // (CancelSequence; a conversation or a fight taking the NPC away).
    void cancel(World& world);
    // This one lets its NPC go, likewise (the NPC died, or is gone).
    void release(World& world);

    void save_state(formats::KvNode& out) const override;
    void load_state(World& world, const formats::KvNode& in) override;
    // Its NPC made oblivious again, when it held it so.
    void loaded(World& world) override;

private:
    bool aiscripted() const;
    // Its hold on its NPC's obliviousness, let go.
    void unhold(World& world);
    // 0: cannot play; 1: can; 2: can wait its turn behind the script it is in.
    int can_play(World& world, EntityId npc) const;
    bool find_and_possess(World& world);
    void possess(World& world, EntityId npc);
    // Every script of this name (itself alone when unnamed).
    template <typename Fn> void each_named(World& world, Fn&& fn);
    // DelayStart: one more NPC of this name's scripts on its way, or one
    // arrived; with the last, all their actions start 0.05 s on.
    void delay_start(World& world, bool on_its_way);

    EntityId npc_ = kNoEntity;
    EntityId next_ = kNoEntity;    // Takes the NPC over when this ends.
    EntityId chained_ = kNoEntity; // m_iszNextScript's.
    EntityId activator_ = kNoEntity;
    double start_ = 0;             // The action's earliest time.
    int delay_ = 0;                // NPCs of this name's scripts still on their way.
    bool searching_ = false;       // No NPC yet: looked for every second.
    bool removing_ = false;        // Finished, not repeatable: its think removes it.
    bool oblivious_ = false;       // It made npc_ oblivious (it cannot be interrupted).
};

} // namespace openbl::sim
