#pragma once

// --drive FILE: plays a run from a script, step after step, over map changes
// and through conversations, with the keys a player would press (for playing
// a quest chain through unattended: docs/MODS.md#playing-a-mod-through). A
// step a line; '#' starts a comment. Signs that open are clicked away, and a
// conversation nobody asked for is talked through (its first reply), as they
// come up.
//
//   wait SECONDS            map NAME [SECONDS]     until that map runs
//   go X Y Z [YAW [PITCH]]  put the player there   look NAME   face an entity
//   walk X Y Z [SECONDS]    go there on foot, by the map's graph; the use key at what stops it
//   near NAME [DISTANCE [YAW]]   stand before it, on the side it faces (or YAW), facing it
//   press KEY               a key or mouse button, by the original's name
//   hold KEY[+KEY] SECONDS        use        press the use button
//   turn YAW [SECONDS [PITCH]]    the mouse moved to turn the view so far, degrees (left, up)
//   type TEXT               typed at a computer (then press ENTER)
//   take NAME               use it from close by until it is gone
//   talk NAME [LINE ...]    talk to it, picking replies with these line numbers where offered
//   picks LINE ...          the same for conversations that start by themselves
//   py STATEMENT            until SECONDS EXPRESSION     say EXPRESSION
//   snap                    a snapshot (the user folder's screenshots)
//   console LINE            accept NAME: the character sheet, as it is
//
// A step that does not come about in its time prints "DRIVE FAILED" and the
// run goes on.

#include "camera.hpp"

#include "openbl/game/nav.hpp"
#include "openbl/game/session.hpp"
#include "openbl/platform/window.hpp"

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace openbl::app {

class Drive {
public:
    struct Hooks {
        bool sign_open = false; // A sign waits for a click.
        bool creating = false;  // The character sheet or its wizard is up.
        std::function<void(const std::string&)> console;
        std::function<void(const std::string&)> accept;
        std::function<void()> snapshot;
    };

    explicit Drive(const std::filesystem::path& file);

    // Once a frame, before the input is read: gives this frame's keys.
    void update(float dt, game::Session* session, Camera& camera, platform::Input& input, const Hooks& hooks);
    bool done() const { return at_ >= steps_.size(); }

private:
    struct Step {
        std::string verb, rest;
        std::vector<std::string> words; // Of rest.
    };

    void next();
    void fail(const std::string& why);
    void walk(const Step& s, bool first, float dt, sim::World& world, const std::string& map, Camera& camera, platform::Input& input);
    void talk(game::Dialogue& d, float dt, platform::Input& input);

    std::vector<Step> steps_;
    std::size_t at_ = 0;
    float clock_ = 0.0f;   // Since the start.
    float stepped_ = 0.0f; // Since the step began.
    bool begun_ = false;   // The step's start is done.
    float click_ = 0.0f;   // Until the next click at a sign or press in a conversation.
    std::set<int> picks_;
    std::set<std::string> said_; // Replies given in this conversation.
    std::uint64_t serial_ = 0;
    std::uint64_t heard_ = 0;
    std::uint64_t picked_ = 0;
    std::string given_;     // The reply pressed for, until the conversation takes it.
    bool talking_ = false;  // A conversation has been since the last talk step.
    // The walk step: the map's graph, the way, and where it was a moment ago.
    std::optional<game::NavGraph> graph_;
    std::string graph_map_;
    std::vector<formats::Vec3> way_;
    std::size_t way_at_ = 0;
    formats::Vec3 was_at_{};
    float since_moved_ = 0.0f;
    int stuck_ = 0;
};

} // namespace openbl::app
