#include "openbl/game/mod_events.hpp"

#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <utility>

namespace openbl::game {

namespace {

constexpr ModEvent kEvents[] = {
    {"on_new_game", "", 0},
    {"on_character", "", 0},
    {"on_loaded", "version", 1},
    {"on_map", "map, first", 2},
    {"on_map_left", "map", 1},
    {"on_settings", "", 0},
    {"on_npc_made", "npc", 1},
    {"on_hurt", "victim, attacker, amount, kind", 4},
    {"on_npc_died", "npc, killer, kind", 3},
    {"on_player_died", "killer, kind", 2},
    {"on_fight_began", "", 0},
    {"on_fight_ended", "", 0},
    {"on_bite", "victim", 1},
    {"on_fed", "victim, blood", 2},
    {"on_discipline", "name, level, target", 3},
    {"on_frenzy", "begins", 1},
    {"on_item_gained", "item, count", 2},
    {"on_item_lost", "item, count", 2},
    {"on_quest", "quest, state", 2},
    {"on_humanity", "now, change", 2},
    {"on_masquerade", "now, change", 2},
    {"on_experience", "now, change", 2},
    {"on_used", "entity", 1},
    {"on_talk", "npc", 1},
    {"on_talk_ended", "npc", 1},
    {"on_opened", "window", 1},
    {"on_closed", "window", 1},
    {"on_pressed", "window, button, value", 3},
    {"may_use", "entity", 1, true},
    {"change_damage", "victim, attacker, amount, kind", 4, true},
};

constexpr int kRaisesAllowed = 10;    // Running, of one function.
constexpr int kStopsAllowed = 2;      // For having run too long, in all.
constexpr double kFightSeconds = 5;   // After the last blow or pursuit, a fight is over.
constexpr std::size_t kTimers = 1000; // Of all mods.

} // namespace

std::span<const ModEvent> mod_events() { return kEvents; }

const ModEvent* mod_event(std::string_view name) {
    const auto it = std::find_if(std::begin(kEvents), std::end(kEvents), [&](const ModEvent& e) { return e.name == name; });
    return it == std::end(kEvents) ? nullptr : it;
}

std::string_view damage_word(int bits) {
    using namespace sim::damage_bits;
    static constexpr std::pair<int, std::string_view> kWords[] = {
        {Sunlight, "sunlight"}, {Faith, "faith"}, {Burn, "fire"},  {SuperClawBite | ClawBite, "claws"},
        {Blast, "blast"},       {Fall, "fall"},   {Bullet | Buckshot, "bullet"}, {Slash, "blade"},
        {Club | Crush, "blunt"},
    };
    for (const auto& [mask, word] : kWords) {
        if (bits & mask) {
            return word;
        }
    }
    return "other";
}

ModEvents::ModEvents(const vfs::GameFileSystem& files, script::PythonHost& scripts, script::OutputSink output)
    : files_(files), scripts_(scripts), output_(std::move(output)) {
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < files.mods().size(); ++i) {
        ids.push_back(files.mods()[i].id);
        if (files.read_own(i, kModScript)) {
            Mod mod;
            mod.index = i;
            mod.id = files.mods()[i].id;
            mod.version = files.mods()[i].version;
            mods_.push_back(std::move(mod));
        }
    }
    std::vector<vfs::ModFileProblem> problems;
    interface_ = ModInterface(files, &problems);
    for (const auto& p : problems) {
        print("mods: " + ids[p.mod] + ": " + p.path + (p.line > 0 ? ", line " + std::to_string(p.line) : "") + ": " + p.message + "\n");
    }
    for (const Mod& mod : mods_) {
        scripts_.set_mod_elements(mod.id, interface_.names(mod.id));
    }
    scripts_.set_mods_played(std::move(ids));
}

void ModEvents::print(const std::string& text) const {
    if (output_) {
        output_(text);
    } else {
        std::fputs(text.c_str(), stdout);
    }
}

void ModEvents::take_settings(Mod& mod, const vfs::ModSettings& settings) {
    mod.settings.clear();
    for (const auto& group : settings.groups()) {
        if (group.mod == mod.id) {
            for (const auto& s : group.settings) {
                mod.settings.emplace_back(s.key, settings.value(mod.id, s.key).value_or(s.standard));
            }
        }
    }
}

void ModEvents::load_scripts(const vfs::ModSettings& settings) {
    (void)scripts_.take_mod_timers();
    (void)scripts_.take_mod_shows();
    interface_.reset();
    interface_.set_settings(settings);
    timers_.clear();
    queue_.clear();
    kept_.clear();
    for (Mod& mod : mods_) {
        mod.functions.clear();
        mod.raised.clear();
        mod.too_long.clear();
        mod.off.clear();
        take_settings(mod, settings);
        const auto data = files_.read_own(mod.index, kModScript);
        const std::string_view source = data ? std::string_view(reinterpret_cast<const char*>(data->data()), data->size())
                                             : std::string_view{};
        mod.runs = scripts_.load_mod(mod.id, source, mod.id + "/" + std::string(kModScript), mod.settings);
        if (!mod.runs) {
            continue;
        }
        for (auto& f : scripts_.mod_functions(mod.id)) {
            const ModEvent* event = mod_event(f.name);
            if (!event) {
                if (f.name.starts_with("on_")) {
                    print("mods: " + mod.id + ": there is no event " + f.name + "\n");
                }
            } else if (f.least > event->count) {
                print("mods: " + mod.id + ": " + f.name + " is told (" + std::string(event->parameters) + "), not " +
                      std::to_string(f.least) + " values\n");
            } else {
                const std::string name = f.name;
                mod.functions.emplace(name, std::move(f));
            }
        }
    }
}

bool ModEvents::wants(std::string_view event) const {
    return std::any_of(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.functions.contains(std::string(event)); });
}

void ModEvents::call(Mod& mod, const std::string& function, const std::function<script::PythonHost::ModCall()>& run) {
    using ModCall = script::PythonHost::ModCall;
    if (!mod.runs || mod.off.contains(function)) {
        return;
    }
    std::string why;
    switch (run()) {
    case ModCall::Fine:
        mod.raised[function] = 0;
        break;
    case ModCall::Raised:
        if (++mod.raised[function] >= kRaisesAllowed) {
            why = "it failed " + std::to_string(kRaisesAllowed) + " times running";
        }
        break;
    case ModCall::TooLong:
        if (++mod.too_long[function] >= kStopsAllowed) {
            why = "it ran too long " + std::to_string(kStopsAllowed) + " times";
        }
        break;
    }
    if (!why.empty()) {
        mod.off.insert(function);
        print("mods: " + mod.id + "'s " + function + " is not called again until the next load: " + why + "\n");
    }
    take_timers();
}

std::optional<ModEvents::Value> ModEvents::ask(Mod& mod, const std::string& function, const Values& values) {
    const auto f = mod.functions.find(function);
    if (f == mod.functions.end() || mod.off.contains(function)) {
        return std::nullopt;
    }
    const auto most = static_cast<std::size_t>(std::max(f->second.most, 0));
    const Values given(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(std::min(values.size(), most)));
    std::optional<Value> out;
    call(mod, function, [&] {
        auto answer = scripts_.ask_mod(mod.id, function, given);
        if (answer.call == script::PythonHost::ModCall::Fine && !std::holds_alternative<std::monostate>(answer.value)) {
            out = std::move(answer.value);
        }
        return answer.call;
    });
    return out;
}

bool ModEvents::may_use(sim::World& world, sim::EntityId target) {
    for (Mod& mod : mods_) {
        const auto answer = ask(mod, "may_use", {script::PythonHost::ModEntity{target}});
        if (!answer) {
            continue;
        }
        if (const auto* why = std::get_if<std::string>(&*answer)) {
            if (!why->empty()) {
                world.notice(*why);
            }
            return false;
        }
        const auto* i = std::get_if<long>(&*answer);
        const auto* d = std::get_if<double>(&*answer);
        if ((i && *i == 0) || (d && *d == 0)) {
            return false;
        }
    }
    return true;
}

float ModEvents::change_damage(sim::EntityId victim, sim::EntityId attacker, float points, int bits) {
    using Entity = script::PythonHost::ModEntity;
    constexpr double kMost = 100000; // More than anybody has.
    for (Mod& mod : mods_) {
        const auto answer = ask(mod, "change_damage", {Entity{victim}, Entity{attacker}, static_cast<double>(points),
                                                       std::string(damage_word(bits))});
        if (!answer) {
            continue;
        }
        const auto* i = std::get_if<long>(&*answer);
        const auto* d = std::get_if<double>(&*answer);
        if (const double now = i ? static_cast<double>(*i) : d ? *d : static_cast<double>(points); now == now) {
            points = static_cast<float>(std::clamp(now, 0.0, kMost));
        }
        if (points <= 0) {
            break; // Nothing is left of it to change.
        }
    }
    return points;
}

void ModEvents::rest() {
    interface_.reset();
    for (Mod& mod : mods_) {
        mod.functions.clear();
    }
}

void ModEvents::take_timers() {
    for (auto& t : scripts_.take_mod_timers()) {
        if (timers_.size() >= kTimers) {
            print("mods: " + t.mod + ": too many calls wait (after): " + t.function + " is left out\n");
            continue;
        }
        const double at = now_ + t.seconds;
        timers_.push_back({at, std::move(t)});
    }
    for (const auto& s : scripts_.take_mod_shows()) {
        if (s.on) {
            interface_.show(s.mod, s.element, s.values);
        } else {
            interface_.hide(s.mod, s.element);
        }
    }
}

void ModEvents::tell(std::string_view event, const Values& values, int only) {
    const std::string name(event);
    for (std::size_t i = 0; i < mods_.size(); ++i) {
        Mod& mod = mods_[i];
        const auto f = mod.functions.find(name);
        if (f == mod.functions.end() || (only >= 0 && static_cast<std::size_t>(only) != i)) {
            continue;
        }
        const auto most = static_cast<std::size_t>(std::max(f->second.most, 0));
        const Values given(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(std::min(values.size(), most)));
        call(mod, name, [&] { return scripts_.call_mod(mod.id, name, given); });
    }
}

ModEvents::Seen ModEvents::look(const sim::World& world) {
    Seen s;
    const sim::Player* p = world.player();
    const sim::Character* c = p ? p->character() : nullptr;
    if (!c) {
        return s;
    }
    s.known = true;
    s.dead = p->dead();
    s.frenzy = world.frenzy().frenzying();
    s.fighting = world.last_combat() && world.time() - *world.last_combat() < kFightSeconds;
    s.humanity = c->current("Humanity");
    s.masquerade = c->current("Masquerade");
    s.experience = c->current("Experience");
    s.items = c->items;
    s.quests = c->quests;
    if (p->feeding_bitten()) {
        s.victim = p->feeding();
        s.drunk = p->feeding_drunk();
    }
    return s;
}

void ModEvents::watch(sim::World& world, const std::vector<sim::World::Happening>& happened) {
    using Kind = sim::World::Happening::Kind;
    using Entity = script::PythonHost::ModEntity;
    const Seen was = std::exchange(seen_, look(world));
    const Seen now = seen_;
    const sim::EntityId me = world.player() ? world.player()->id() : sim::kNoEntity;
    // The last blow a character had in the step: what they died of, if they did.
    // (An item picked up, a runner blown apart: nothing is left to look at.)
    const auto there = [&](sim::EntityId id) {
        const sim::Entity* e = world.entity(id);
        return e && !e->removed();
    };
    const auto last_blow = [&](sim::EntityId who) -> const sim::World::Happening* {
        const auto it = std::find_if(happened.rbegin(), happened.rend(),
                                     [&](const auto& h) { return h.kind == Kind::Hurt && h.who == who; });
        return it == happened.rend() ? nullptr : &*it;
    };
    if (now.fighting && !was.fighting) {
        tell("on_fight_began", {});
    }
    for (const auto& h : happened) {
        switch (h.kind) {
        case Kind::Made:
            if (there(h.who)) {
                tell("on_npc_made", {Entity{h.who}});
            }
            break;
        case Kind::Hurt:
            tell("on_hurt", {Entity{h.who}, Entity{h.by}, static_cast<double>(h.amount), std::string(damage_word(h.bits))});
            break;
        case Kind::Died: {
            const auto* blow = last_blow(h.who);
            const bool drained = !blow && h.by == me && me != sim::kNoEntity && (h.who == was.victim || h.who == now.victim);
            tell("on_npc_died", {Entity{h.who}, Entity{h.by},
                                 std::string(blow ? damage_word(blow->bits) : drained ? "feeding" : "other")});
            break;
        }
        case Kind::Used:
            if (there(h.who)) {
                tell("on_used", {Entity{h.who}});
            }
            break;
        case Kind::Power:
            tell("on_discipline", {h.name, static_cast<long>(h.amount), Entity{h.who}});
            break;
        }
    }
    if (!was.known || !now.known) {
        return;
    }
    if (now.victim != was.victim) {
        if (was.victim != sim::kNoEntity) {
            tell("on_fed", {Entity{was.victim}, static_cast<long>(was.drunk)});
        }
        if (now.victim != sim::kNoEntity) {
            tell("on_bite", {Entity{now.victim}});
        }
    }
    if (now.frenzy != was.frenzy) {
        tell("on_frenzy", {static_cast<long>(now.frenzy)});
    }
    const auto items = [&](std::string_view event, const auto& more, const auto& less) {
        if (!wants(event)) {
            return;
        }
        for (const auto& [item, count] : more) {
            const auto it = less.find(item);
            if (const int change = count - (it == less.end() ? 0 : it->second); change > 0) {
                tell(event, {item, static_cast<long>(change)});
            }
        }
    };
    items("on_item_lost", was.items, now.items);
    items("on_item_gained", now.items, was.items);
    for (const auto& [quest, state] : now.quests) {
        const auto it = was.quests.find(quest);
        if (it == was.quests.end() || it->second != state) {
            tell("on_quest", {quest, static_cast<long>(state)});
        }
    }
    const auto number = [&](std::string_view event, int before, int after) {
        if (before != after) {
            tell(event, {static_cast<long>(after), static_cast<long>(after - before)});
        }
    };
    number("on_humanity", was.humanity, now.humanity);
    number("on_masquerade", was.masquerade, now.masquerade);
    number("on_experience", was.experience, now.experience);
    if (now.dead && !was.dead) {
        const auto* blow = last_blow(me);
        tell("on_player_died", {Entity{blow ? blow->by : sim::kNoEntity}, std::string(blow ? damage_word(blow->bits) : "other")});
    }
    if (was.fighting && !now.fighting) {
        tell("on_fight_ended", {});
    }
}

void ModEvents::deliver(sim::World& world, double now) {
    now_ = now;
    if (!any()) {
        return;
    }
    take_timers(); // Asked for as a script was read, or by one the game's own scripts called.
    for (const Told& t : std::exchange(queue_, {})) {
        tell(t.event, t.values, t.mod);
    }
    // (What the scripts do now is told with the next step.)
    watch(world, world.take_happenings());
    // The calls whose time has come, the earliest first; those they ask for
    // wait for the next step, however soon.
    std::vector<Timer> due;
    std::erase_if(timers_, [&](Timer& t) {
        if (t.at > now) {
            return false;
        }
        due.push_back(std::move(t));
        return true;
    });
    std::stable_sort(due.begin(), due.end(), [](const Timer& a, const Timer& b) { return a.at < b.at; });
    for (const Timer& t : due) {
        const auto mod = std::find_if(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.id == t.call.mod; });
        if (mod != mods_.end()) {
            call(*mod, t.call.function, [&] { return scripts_.call_mod_timer(t.call); });
        }
    }
}

void ModEvents::deliver_windows(double now) {
    using Did = ModInterface::Told::Kind;
    now_ = now;
    // What a script does of it may open or close one again: so that it is seen
    // in the same frame, but no two scripts go on for ever.
    for (int round = 0; round < 4; ++round) {
        const auto told = interface_.take_told();
        if (told.empty()) {
            break;
        }
        for (const auto& t : told) {
            const auto mod = std::find_if(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.id == t.mod; });
            if (mod == mods_.end()) {
                continue;
            }
            const int only = static_cast<int>(mod - mods_.begin());
            if (t.kind != Did::Pressed) {
                tell(t.kind == Did::Opened ? "on_opened" : "on_closed", {t.window}, only);
                continue;
            }
            // A number is one again, unless it was written otherwise ("007").
            Value value = t.value;
            char* end = nullptr;
            const double v = std::strtod(t.value.c_str(), &end);
            char written[40];
            std::snprintf(written, sizeof(written), "%.6g", v);
            if (!t.value.empty() && *end == '\0' && t.value == written && std::abs(v) < 1e9) {
                value = v == std::floor(v) ? Value(static_cast<long>(v)) : Value(v);
            }
            tell("on_pressed", {t.window, t.button, value}, only);
        }
    }
}

void ModEvents::character_made() {
    if (any()) {
        queue_.push_back({"on_character", {}, -1});
    }
}

void ModEvents::talk(sim::EntityId npc, bool begins) {
    if (any()) {
        queue_.push_back({begins ? "on_talk" : "on_talk_ended", {script::PythonHost::ModEntity{npc}}, -1});
    }
}

void ModEvents::set_settings(const vfs::ModSettings& settings) {
    interface_.set_settings(settings);
    for (std::size_t i = 0; i < mods_.size(); ++i) {
        const auto before = mods_[i].settings;
        take_settings(mods_[i], settings);
        if (mods_[i].settings != before && mods_[i].runs) {
            scripts_.set_mod_values(mods_[i].id, mods_[i].settings);
            queue_.push_back({"on_settings", {}, static_cast<int>(i)});
        }
    }
}

void ModEvents::start_game(sim::World& world, const std::string& map, const vfs::ModSettings& settings, bool with_character) {
    now_ = 0;
    scripts_.set_map_name(map);
    load_scripts(settings);
    if (!any()) {
        return;
    }
    seen_ = look(world);
    tell("on_new_game", {});
    if (with_character) {
        tell("on_character", {});
    }
    tell("on_map", {map, 1L});
}

void ModEvents::load_game(sim::World& world, const std::string& map, const vfs::ModSettings& settings,
                          const formats::KvNode* save) {
    now_ = save ? formats::number_of(*save, "play_time") : 0;
    scripts_.set_map_name(map);
    load_scripts(settings);
    const formats::KvNode* blocks = save ? formats::block_of(*save, "mod_data") : nullptr;
    const formats::KvNode* played = save ? formats::block_of(*save, "mods") : nullptr;
    std::vector<std::string> versions(mods_.size());
    // "0" for a mod that was there and does not say its version.
    const auto told = [](std::string_view version) { return version.empty() ? std::string("0") : std::string(version); };
    if (played) {
        for (const formats::KvNode& v : played->children) {
            for (std::size_t i = 0; i < mods_.size(); ++i) {
                if (mods_[i].id == v.key) {
                    versions[i] = told(v.value);
                }
            }
        }
    }
    if (blocks) {
        for (const formats::KvNode& b : blocks->children) {
            const auto mod = std::find_if(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.id == b.key; });
            if (mod == mods_.end() || !mod->runs) {
                kept_.push_back(b);
                continue;
            }
            versions[static_cast<std::size_t>(mod - mods_.begin())] = told(formats::value_of(b, "version"));
            std::vector<std::string> entries;
            if (const formats::KvNode* data = formats::block_of(b, "data")) {
                for (const formats::KvNode& e : data->children) {
                    entries.push_back(e.value);
                }
            }
            scripts_.set_mod_data(mod->id, entries);
            for (const formats::KvNode& t : b.children) {
                if (t.is_block && t.key == "timer") {
                    timers_.push_back({now_ + formats::number_of(t, "in"),
                                       {mod->id, 0, std::string(formats::value_of(t, "function")),
                                        std::string(formats::value_of(t, "arguments"))}});
                }
            }
        }
    }
    if (!any()) {
        return;
    }
    // Loading made and changed nothing that a mod should hear of.
    (void)world.take_happenings();
    seen_ = look(world);
    for (std::size_t i = 0; i < mods_.size(); ++i) {
        tell("on_loaded", {versions[i]}, static_cast<int>(i));
    }
}

void ModEvents::save(formats::KvNode& root) const {
    std::vector<formats::KvNode> blocks;
    for (const Mod& mod : mods_) {
        if (!mod.runs) {
            continue; // What it had is in kept_.
        }
        formats::KvNode b;
        b.key = mod.id;
        b.is_block = true;
        const auto entries = scripts_.mod_data(mod.id);
        formats::add_value(b, "version", mod.version);
        if (!entries.empty()) {
            formats::KvNode& data = formats::add_block(b, "data");
            for (const std::string& e : entries) {
                formats::add_value(data, "entry", e);
            }
        }
        bool any_timer = false;
        for (const Timer& t : timers_) {
            if (t.call.mod == mod.id) {
                formats::KvNode& timer = formats::add_block(b, "timer");
                formats::add_number(timer, "in", std::max(t.at - now_, 0.0));
                formats::add_value(timer, "function", t.call.function);
                formats::add_value(timer, "arguments", t.call.args);
                any_timer = true;
            }
        }
        if (!entries.empty() || any_timer) {
            blocks.push_back(std::move(b));
        }
    }
    blocks.insert(blocks.end(), kept_.begin(), kept_.end());
    if (!blocks.empty()) {
        formats::add_block(root, "mod_data").children = std::move(blocks);
    }
}

void ModEvents::map_left(sim::World& world, double now) {
    if (!any()) {
        return;
    }
    now_ = now;
    for (const Told& t : std::exchange(queue_, {})) {
        tell(t.event, t.values, t.mod);
    }
    watch(world, world.take_happenings());
    tell("on_map_left", {scripts_.map_name()});
}

void ModEvents::map_entered(sim::World& world, const std::string& map, bool first) {
    scripts_.set_map_name(map);
    if (!any()) {
        return;
    }
    (void)world.take_happenings(); // Its people as it starts, and what they had said before.
    tell("on_map", {map, static_cast<long>(first)});
}

} // namespace openbl::game
