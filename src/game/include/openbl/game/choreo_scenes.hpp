#pragma once

// The actors of the playing logic_choreographed_scenes (sim::SceneEntity;
// docs/scripting/choreographed_scenes.md): their sequences (the scene's
// "sequence" events, as CNPC_VHuman's AddSceneEvent plays them, 0x102c1680),
// held while the scene plays; and what the renderer and the faces are to
// do: the layered gestures, and the scene's expressions and loud stretches.

#include "openbl/game/face.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/world.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace openbl::game {

class ChoreoScenes {
public:
    // To `time` (the game's clock, NpcActions'): new scenes, their events
    // due, and the scenes over.
    void update(sim::World& world, NpcActions& actions, float time);

    // An actor of a playing scene: nothing else moves it.
    bool held(sim::EntityId npc) const { return held_.count(npc) != 0; }

    // A gesture an actor begins (AddGestureSequence, 0x10099140): layered
    // over its body, one cycle stretched over the event, `into` seconds
    // into it already.
    struct GestureStart {
        sim::EntityId actor = sim::kNoEntity;
        std::string name;
        float into = 0, duration = 0;
    };
    std::vector<GestureStart> take_gestures() { return std::exchange(gestures_, {}); }

    // An actor's face for a scene that began: the scene's expressions and
    // loud stretches on the scene's clock, `ago` seconds since it began.
    struct SceneFace {
        sim::EntityId actor = sim::kNoEntity;
        float ago = 0;
        std::vector<ExpressionEvent> expressions;
        std::vector<std::pair<float, float>> loud;
    };
    std::vector<SceneFace> take_faces() { return std::exchange(faces_, {}); }
    // Actors whose scene is over: their faces their own again.
    std::vector<sim::EntityId> take_ended() { return std::exchange(ended_, {}); }
    // An actor whose face is a scene's now.
    bool scene_face(sim::EntityId actor) const { return faced_.count(actor) != 0; }

    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

private:
    struct Playing {
        std::uint32_t number = 0;
        double last = -1.0; // The scene's time its events were played to.
        std::vector<sim::EntityId> actors;
    };
    std::vector<sim::EntityId> scenes_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Playing> playing_; // By scene.
    std::set<sim::EntityId> held_, faced_;
    std::vector<GestureStart> gestures_;
    std::vector<SceneFace> faces_;
    std::vector<sim::EntityId> ended_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
