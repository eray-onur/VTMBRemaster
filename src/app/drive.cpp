#include "drive.hpp"

#include "openbl/game/dialogue.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace openbl::app {

namespace {

constexpr float kDegrees = 57.29577951f;

float number(const std::vector<std::string>& words, std::size_t i, float fallback) {
    return i < words.size() ? static_cast<float>(std::atof(words[i].c_str())) : fallback;
}

void face(Camera& camera, const glm::vec3& at) {
    const glm::vec3 d = at - camera.position;
    camera.yaw = std::atan2(d.y, d.x) * kDegrees;
    camera.pitch = std::atan2(d.z, std::hypot(d.x, d.y)) * kDegrees;
}

} // namespace

Drive::Drive(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) {
        throw std::runtime_error("cannot read " + file.string());
    }
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.pop_back();
        }
        Step s;
        std::istringstream words(line);
        if (!(words >> s.verb) || s.verb[0] == '#') {
            continue;
        }
        std::getline(words >> std::ws, s.rest);
        std::istringstream rest(s.rest);
        for (std::string w; rest >> w;) {
            s.words.push_back(w);
        }
        steps_.push_back(std::move(s));
    }
}

void Drive::next() {
    ++at_;
    stepped_ = 0.0f;
    begun_ = false;
}

void Drive::fail(const std::string& why) {
    std::cout << "DRIVE FAILED " << steps_[at_].verb << " " << steps_[at_].rest << ": " << why << "\n";
    next();
}

// On foot to a place: forward along the graph's way, the use key at whatever
// stops it (a door), then a step aside and the way asked anew.
void Drive::walk(const Step& s, bool first, float dt, sim::World& world, const std::string& map, Camera& camera,
                 platform::Input& input) {
    const sim::Player* player = world.player();
    if (!player) {
        return fail("nobody to walk");
    }
    const formats::Vec3 to{number(s.words, 0, 0), number(s.words, 1, 0), number(s.words, 2, 0)}, at = player->feet();
    const auto off = [&](const formats::Vec3& p) { return std::hypot(p[0] - at[0], p[1] - at[1]); };
    const auto ask = [&] {
        way_ = graph_ ? graph_->path(world, player->id(), at, to) : std::vector<formats::Vec3>{};
        if (way_.empty()) {
            std::cout << "DRIVE walks straight\n";
            way_ = {to};
        }
        way_at_ = 0;
    };
    if (first) {
        if (graph_map_ != map && world.files()) {
            graph_map_ = map;
            graph_ = game::NavGraph::load(*world.files(), graph_map_);
        }
        ask();
        was_at_ = at;
        since_moved_ = 0.0f;
        stuck_ = 0;
    }
    while (way_at_ < way_.size() && off(way_[way_at_]) < 20.0f && std::abs(way_[way_at_][2] - at[2]) < 72.0f) {
        ++way_at_;
    }
    if (way_at_ >= way_.size()) {
        std::cout << "DRIVE walked to " << at[0] << " " << at[1] << " " << at[2] << " in " << stepped_ << " s\n";
        return next();
    }
    if (stepped_ > number(s.words, 3, 40.0f)) {
        std::cout << "DRIVE at " << at[0] << " " << at[1] << " " << at[2] << "\n";
        return fail("not there");
    }
    const formats::Vec3& p = way_[way_at_];
    camera.yaw = std::atan2(p[1] - at[1], p[0] - at[0]) * kDegrees;
    camera.pitch = 0.0f;
    if (std::hypot(at[0] - was_at_[0], at[1] - was_at_[1]) > 12.0f || std::abs(at[2] - was_at_[2]) > 12.0f) {
        was_at_ = at;
        since_moved_ = 0.0f;
    }
    const float before = since_moved_;
    since_moved_ += dt;
    if (before < 0.5f && since_moved_ >= 0.5f) {
        input.press(platform::Key::E);
        return;
    }
    if (since_moved_ > 2.5f) {
        ++stuck_;
        std::cout << "DRIVE stopped at " << at[0] << " " << at[1] << " " << at[2] << "\n";
        since_moved_ = 0.0f;
        ask();
    }
    // (A door that opens towards one wants room.)
    input.hold(since_moved_ > 0.5f && since_moved_ < 1.2f ? std::string_view("S")
               : stuck_ > 0 && since_moved_ < 0.3f        ? std::string_view(stuck_ % 2 ? "A" : "D")
                                                          : std::string_view("W"));
}

// A press every half second: a number cuts a line short, then picks.
void Drive::talk(game::Dialogue& d, float dt, platform::Input& input) {
    if (d.serial() != serial_) {
        serial_ = d.serial();
        said_.clear();
        heard_ = 0;
        click_ = 0.8f;
    }
    if (d.said() != heard_) {
        heard_ = d.said();
        std::cout << "DRIVE said: " << d.npc_text().substr(0, 90) << "\n";
    }
    if ((click_ -= dt) > 0.0f) {
        return;
    }
    click_ = 0.5f;
    std::size_t pick = 0;
    if (!d.waits()) {
        const auto& replies = d.replies();
        // One asked for, then one not yet given, else the last (it leaves).
        pick = replies.size();
        for (std::size_t i = 0; i < replies.size() && pick == replies.size(); ++i) {
            const auto line = d.line_number(replies[i].record);
            if (line && picks_.contains(*line)) {
                pick = i;
            }
        }
        for (std::size_t i = 0; i < replies.size() && pick == replies.size(); ++i) {
            if (!said_.contains(replies[i].text)) {
                pick = i;
            }
        }
        pick = std::min(pick, replies.size() - 1);
    }
    input.press(static_cast<platform::Key>(static_cast<int>(platform::Key::Num1) + static_cast<int>(pick)));
    given_ = d.waits() ? std::string{} : d.replies()[pick].text;
}

void Drive::update(float dt, game::Session* session, Camera& camera, platform::Input& input, const Hooks& hooks) {
    clock_ += dt;
    if (session && hooks.sign_open) {
        if ((click_ -= dt) <= 0.0f) {
            click_ = 0.5f;
            input.press(platform::MouseButton::Left);
        }
        return; // The game waits.
    }
    game::Dialogue* d = session ? session->dialogue() : nullptr;
    if (d && d->picks() != picked_ && !given_.empty()) {
        said_.insert(given_);
        std::cout << "DRIVE reply: " << given_.substr(0, 90) << "\n";
        given_.clear();
    }
    picked_ = d ? d->picks() : 0;
    if (d) {
        // The step waiting for a conversation begun is over with it.
        if (!done() && steps_[at_].verb == "picks") {
            begun_ = false;
        }
        talking_ = true;
        talk(*d, dt, input);
        return;
    }
    if (done()) {
        return;
    }
    const Step& s = steps_[at_];
    if (!begun_ && stepped_ == 0.0f) {
        std::cout << "DRIVE " << clock_ << " " << (session ? session->map() : std::string("-")) << ": " << s.verb << " "
                  << s.rest << "\n";
    }
    const bool first = !begun_;
    begun_ = true;
    stepped_ += dt;
    if (s.verb == "wait") {
        if (stepped_ >= number(s.words, 0, 1.0f)) {
            next();
        }
        return;
    }
    if (s.verb == "console") {
        hooks.console(s.rest);
        return next();
    }
    if (s.verb == "accept") {
        if (hooks.creating) {
            hooks.accept(s.rest);
            return next();
        }
        if (stepped_ > 10.0f) {
            fail("no character sheet");
        }
        return;
    }
    if (s.verb == "picks") {
        picks_.clear();
        for (const std::string& w : s.words) {
            picks_.insert(std::atoi(w.c_str()));
        }
        return next();
    }
    if (s.verb == "snap") {
        hooks.snapshot();
        return next();
    }
    if (s.verb == "map") {
        if (session && !s.words.empty() && session->map() == s.words[0]) {
            return next();
        }
        if (stepped_ > number(s.words, 1, 30.0f)) {
            fail("on " + (session ? session->map() : std::string("no map")));
        }
        return;
    }
    if (s.verb == "press" || s.verb == "use") {
        s.verb == "use" ? input.press(platform::Key::E)
        : s.rest == "ESCAPE" ? input.press(platform::Key::Escape)
        : s.rest == "ENTER"  ? input.press(platform::Key::Enter)
                             : input.press(std::string_view(s.rest));
        return next();
    }
    if (s.verb == "type") {
        input.type(s.rest); // A computer waits for its screen's words, then takes a line whole.
        return next();
    }
    if (s.verb == "hold") {
        // (Several at once: "hold A+MOUSE1 0.1".)
        std::string_view keys = s.words.at(0);
        while (!keys.empty()) {
            const std::size_t end = std::min(keys.find('+'), keys.size());
            const std::string_view key = keys.substr(0, end);
            if (first) {
                input.press(key);
            } else {
                input.hold(key);
            }
            keys.remove_prefix(std::min(end + 1, keys.size()));
        }
        if (stepped_ >= number(s.words, 1, 1.0f)) {
            next();
        }
        return;
    }
    if (s.verb == "turn") {
        // By the mouse, so whatever holds the view still holds it here too.
        const float seconds = std::max(number(s.words, 1, 0.5f), dt), part = std::min(dt, seconds - stepped_ + dt) / seconds;
        if (stepped_ - dt < seconds) {
            input.move(-number(s.words, 0, 0.0f) * part / camera.degrees_per_pixel,
                       -number(s.words, 2, 0.0f) * part / camera.degrees_per_pixel);
        } else {
            next();
        }
        return;
    }
    if (!session) {
        return fail("no game runs");
    }
    if (s.verb == "py") {
        if (!session->scripts().exec(s.rest)) {
            std::cout << "DRIVE FAILED py " << s.rest << "\n";
        }
        return next();
    }
    if (s.verb == "say") {
        std::cout << "DRIVE = " << s.rest << " -> " << session->scripts().eval(s.rest).value_or("(raised)") << "\n";
        return next();
    }
    if (s.verb == "until") {
        const auto space = s.rest.find(' ');
        if (session->scripts().test(s.rest.substr(space + 1)).value_or(false)) {
            return next();
        }
        if (stepped_ > number(s.words, 0, 10.0f)) {
            fail("never");
        }
        return;
    }
    const auto put = [&](const glm::vec3& feet) {
        std::ostringstream py;
        py << "FindPlayer().SetOrigin((" << feet.x << "," << feet.y << "," << feet.z << "))";
        session->scripts().exec(py.str());
    };
    if (s.verb == "go") {
        if (first) {
            put({number(s.words, 0, 0), number(s.words, 1, 0), number(s.words, 2, 0)});
            camera.yaw = number(s.words, 3, camera.yaw);
            camera.pitch = number(s.words, 4, 0.0f);
        } else if (stepped_ > 0.3f) {
            next();
        }
        return;
    }
    if (s.verb == "walk") {
        return walk(s, first, dt, session->world(), session->map(), camera, input);
    }
    if (s.verb == "look" || s.verb == "near" || s.verb == "talk" || s.verb == "take") {
        sim::World& world = session->world();
        const auto found = s.words.empty() ? std::vector<sim::EntityId>{} : world.find_by_name(s.words[0]);
        if (found.empty()) {
            if (s.verb == "take" && !first) {
                return next(); // Taken.
            }
            return fail("no such entity");
        }
        const sim::Entity* e = world.entity(found.front());
        // Where it is now: its use point is its map place's (an NPC that has
        // walked, the bat in flight), carried with it.
        const formats::Vec3 o = e->position(), was = e->origin(), u = e->use_point();
        const formats::Vec3 p{u[0] + o[0] - was[0], u[1] + o[1] - was[1], u[2] + o[2] - was[2]};
        if (s.verb == "talk") {
            if (talking_ && !first) {
                return next();
            }
            if (first) {
                talking_ = false;
                picks_.clear();
                for (std::size_t i = 1; i < s.words.size(); ++i) {
                    picks_.insert(std::atoi(s.words[i].c_str()));
                }
            }
            if (stepped_ > 12.0f) {
                return fail("no conversation");
            }
        } else if (s.verb == "take" && stepped_ > 12.0f) {
            return fail("still there");
        }
        // Talking and taking try from each side in turn, every second and a half.
        const bool tries = s.verb == "talk" || s.verb == "take";
        const float turned = tries ? 45.0f * std::floor(stepped_ / 1.5f) : 0.0f;
        if (s.verb != "look" && (first || (tries && std::fmod(stepped_, 1.5f) < std::fmod(stepped_ - dt, 1.5f)))) {
            const float yaw = number(s.verb == "near" ? s.words : std::vector<std::string>{}, 2, e->yaw()) + turned;
            const float away = s.verb == "near" ? number(s.words, 1, 48.0f) : s.verb == "take" ? 32.0f : 56.0f;
            put({o[0] + away * std::cos(yaw / kDegrees), o[1] + away * std::sin(yaw / kDegrees), o[2] + 4.0f});
        }
        face(camera, {p[0], p[1], p[2]});
        if (tries) {
            if (std::fmod(stepped_, 1.5f) > 0.3f && std::fmod(stepped_ - dt, 1.5f) <= 0.3f) {
                input.press(platform::Key::E);
            }
        } else if (stepped_ > 0.5f) {
            next();
        }
        return;
    }
    fail("no such step");
}

} // namespace openbl::app
