#pragma once

// The actors of the playing logic_choreographed_scenes (sim::SceneEntity;
// docs/scripting/choreographed_scenes.md): their sequences (the scene's
// "sequence" events, as CNPC_VHuman's AddSceneEvent plays them, 0x102c1680),
// held while the scene plays; and what the renderer and the faces are to
// do: the layered gestures, and the scene's expressions and loud stretches.

#include "openbl/game/face.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/sim/world.hpp"

namespace openbl::sim {
class SceneEntity;
}

#include <cstdint>
#include <functional>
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
    // `walks`: whether an NPC is at its own doings (at an interesting place
    // or on its way there, on a patrol, after its boss).
    void update(sim::World& world, NpcActions& actions, float time,
                const std::function<bool(sim::EntityId)>& walks = {});

    // An actor of a playing scene: nothing else moves it.
    bool held(sim::EntityId npc) const { return held_.count(npc) != 0; }
    // But one that was at its own doings, in a scene that gives its body
    // nothing to do (a line, a face, gestures) and does not stand it on its
    // own spot, goes on with them: the original switches an actor's AI off for
    // position_start 1 alone (vampire.dll 0x10081ed0).
    bool walks_on(sim::EntityId npc) const { return walks_on_.count(npc) != 0; }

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
    // An actor's extra animation models while its scene plays (the
    // player's gender's MaleAnim or FemaleAnim, then BaseAnim; game paths)
    // and the prefix its skeleton takes there (its bonerename): for the
    // renderer. Null: none.
    struct Extra {
        std::vector<std::string> models;
        std::string from, to;
    };
    const Extra* extra(sim::EntityId actor) const {
        const auto it = extras_.find(actor);
        return it == extras_.end() ? nullptr : &it->second;
    }

    std::vector<std::string> take_log() { return std::exchange(log_, {}); }

    // Where a root bone has carried its model from the bind pose
    // (MatchOriginAnglesToAnimation, vampire.dll 0x1008eec0), in the model's
    // space: `posed` the root as the animation has it, `bind` the same bone
    // as the actor's own model binds it. The origin is the posed matrix
    // times the bind's inverse's place; the yaw, degrees, that of the
    // model's -y carried the same way, which is where the body looks (a
    // model faces -y as it binds, +x as it is animated).
    struct RootEnd {
        formats::Vec3 origin{};
        float yaw = 0;
    };
    static RootEnd root_end(const formats::MdlMatrix& posed, const formats::MdlMatrix& bind);

private:
    struct Playing {
        std::uint32_t number = 0;
        double last = -1.0; // The scene's time its events were played to.
        std::vector<sim::EntityId> actors;
        std::map<sim::EntityId, std::pair<std::string, float>> sequence; // Each actor's last: name, start.
    };
    // position_end 3 (MatchOriginAnglesToAnimation("bip01"), 0x1008eec0):
    // the actor where its last sequence leaves its skeleton's root.
    void match_root(sim::World& world, NpcActions& actions, const sim::SceneEntity& scene, const Playing& p,
                    sim::EntityId actor);
    std::map<sim::EntityId, Extra> extras_;
    std::vector<sim::EntityId> scenes_;
    std::size_t counted_ = 0;
    std::map<sim::EntityId, Playing> playing_; // By scene.
    std::set<sim::EntityId> held_, walks_on_, faced_;
    std::vector<GestureStart> gestures_;
    std::vector<SceneFace> faces_;
    std::vector<sim::EntityId> ended_;
    std::vector<std::string> log_;
};

} // namespace openbl::game
