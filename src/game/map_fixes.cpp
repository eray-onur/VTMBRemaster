#include "openbl/game/map_fixes.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <string>

namespace openbl::game {
namespace {

using Pairs = formats::BspEntityPairs;

std::string_view value_of(const Pairs& e, std::string_view key) {
    for (const auto& [k, v] : e) {
        if (formats::iequals(k, key)) {
            return v;
        }
    }
    return {};
}

void set_value(Pairs& e, std::string_view key, std::string_view value) {
    for (auto& [k, v] : e) {
        if (formats::iequals(k, key)) {
            v = std::string(value);
            return;
        }
    }
    e.emplace_back(std::string(key), std::string(value));
}

// The entity of `classname` named `name` (and, if given, with `key` set to
// `value`); null if none.
Pairs* find(std::vector<Pairs>& entities, std::string_view classname, std::string_view name,
            std::string_view key = {}, std::string_view value = {}) {
    for (Pairs& e : entities) {
        if (formats::iequals(value_of(e, "classname"), classname) && formats::iequals(value_of(e, "targetname"), name) &&
            (key.empty() || value_of(e, key) == value)) {
            return &e;
        }
    }
    return nullptr;
}

// Replaces the `nth` (0 first) output `output` whose value is `from` with `to`.
bool replace_output(Pairs& e, std::string_view output, std::string_view from, std::string_view to, int nth) {
    int seen = 0;
    for (auto& [k, v] : e) {
        if (formats::iequals(k, output) && v == from) {
            if (seen++ == nth) {
                v = std::string(to);
                return true;
            }
        }
    }
    return false;
}

int observatory(std::vector<Pairs>& entities) {
    int made = 0;
    // The crush stops one telescope door twice and the other never:
    // OnBeginCrushAnimation sends rotdoor1 StopMoving twice; the second was
    // meant for rotdoor2.
    if (Pairs* wolf = find(entities, "npc_VWerewolf", "werewolf")) {
        made += replace_output(*wolf, "OnBeginCrushAnimation", "rotdoor1,StopMoving,,2.5,-1,,",
                               "rotdoor2,StopMoving,,2.5,-1,,", 1)
                    ? 1
                    : 0;
        // The cutscene queues tram_to_station 210 s ahead for the countdown's
        // end, and nothing cancels it: on the crush's route it could reverse
        // the car with the player riding out (a soft-lock). The crush calls
        // the car itself, then switches the relay off a second later, so the
        // queued call does nothing.
        const std::string disable = "tram_to_station,Disable,,1,-1,,";
        bool has = false;
        for (const auto& [k, v] : *wolf) {
            has = has || (formats::iequals(k, "OnBeginCrushAnimation") && v == disable);
        }
        if (!has && find(entities, "logic_relay", "tram_to_station")) {
            wolf->emplace_back("OnBeginCrushAnimation", disable);
            ++made;
        }
        // The fight's music never ends: the cutscene's end fades in Scheme
        // Werewolf, whose music is the combat track with or without a
        // fight, and nothing brings Scheme Outdoors back. It comes back with
        // the werewolf dead (both its deaths send this output).
        bool quiet = !find(entities, "ambient_soundscheme", "Scheme Outdoors");
        for (const auto& [k, v] : *wolf) {
            quiet = quiet || v.starts_with("Scheme Outdoors,FadeIn");
        }
        if (!quiet) {
            wolf->emplace_back("OnFinishCrushAnimation", "Scheme Outdoors,FadeIn,4,0,-1,,");
            ++made;
        }
    }
    // Both skylights' broken models are named skylight_damaged, so breaking
    // either shows both: each gets its own name (by the skylight it sits
    // in), and each skylight's relay shows its own.
    struct Skylight {
        const char* origin;
        const char* relay;
        const char* name;
    };
    for (const Skylight& s : {Skylight{"-232 -259.753 328", "skylight_1_relay", "skylight_1_damaged"},
                              Skylight{"-812 320.247 328", "skylight_2_relay", "skylight_2_damaged"}}) {
        Pairs* model = find(entities, "prop_dynamic", "skylight_damaged", "origin", s.origin);
        Pairs* relay = find(entities, "logic_relay", s.relay);
        if (!model || !relay) {
            continue;
        }
        set_value(*model, "targetname", s.name);
        if (replace_output(*relay, "OnTrigger", "skylight_damaged,ScriptUnhide,,0,-1,,",
                           std::string(s.name) + ",ScriptUnhide,,0,-1,,", 0)) {
            ++made;
        }
    }
    // The countdown is never hidden on its own route: tram_timer_complete
    // (pause, then Hide 5 s later, which fades it out) is only triggered by
    // the crush. The timer's end now triggers it too.
    if (Pairs* timer = find(entities, "hud_timer", "tram_timer");
        timer && find(entities, "logic_relay", "tram_timer_complete")) {
        const std::string complete = "tram_timer_complete,Trigger,,0,-1,,";
        bool has = false;
        for (const auto& [k, v] : *timer) {
            has = has || (formats::iequals(k, "OnTimerComplete") && v == complete);
        }
        if (!has) {
            timer->emplace_back("OnTimerComplete", complete);
            ++made;
        }
    }
    // The stairs (docs/scripting/werewolf.md#the-stairs): their damage
    // filter names npc_VWerwolf, a class that does not exist, so no blow
    // could break them.
    if (Pairs* filter = find(entities, "filter_activator_class", "filter_werewolf_class");
        filter && value_of(*filter, "filterclass") == "npc_VWerwolf") {
        set_value(*filter, "filterclass", "npc_VWerewolf");
        ++made;
    }
    // The first stairs' zone makes them undamageable as the player steps on
    // them (the others: as the player steps off).
    if (Pairs* zone = find(entities, "trigger_werewolf_zone", "breakable_stairs_trigger_1")) {
        for (auto& [k, v] : *zone) {
            if (formats::iequals(k, "OnStartTouch") && v == "breakable_stairs_brush_1,SetDamageable,0,0,-1,,") {
                k = "OnEndTouch";
                ++made;
            }
        }
    }
    // The third stairs' hint aims at the first stairs' end point.
    if (Pairs* hint = find(entities, "info_node_werewolf_hint", "breakable_stairs_hint_3");
        hint && value_of(*hint, "target_name") == "breakable_stairs_endpoint_1") {
        set_value(*hint, "target_name", "breakable_stairs_endpoint_3");
        ++made;
    }
    // The third stairs breaking leaves their zone, which goes on telling the
    // werewolf the player is on breakable stairs (the others' kill theirs).
    if (Pairs* brush = find(entities, "func_breakable", "breakable_stairs_brush_3");
        brush && find(entities, "trigger_werewolf_zone", "breakable_stairs_trigger_3")) {
        const std::string kill = "breakable_stairs_trigger_3,Kill,,0,-1,,";
        bool has = false;
        for (const auto& [k, v] : *brush) {
            has = has || (formats::iequals(k, "OnBreak") && v == kill);
        }
        if (!has) {
            brush->emplace_back("OnBreak", kill);
            ++made;
        }
    }
    return made;
}

int theatre(std::vector<Pairs>& entities) {
    int made = 0;
    // The Embrace's stake goes missing as it strikes the player: the stake
    // in the Tremere's hand (pc_pre) and the one in the player's chest
    // (pc_post) are one animation, the hand's ending at the frame the
    // chest's begins (Cin_Stake.mdl, frame 1657). The trigger starts the
    // hand's at 1.1 s, but stake_player, also tested at 1.1 s, starts the
    // chest's 1.1 s later still, so for 1.1 s there is no stake at all and
    // the chest's comes as the screen fades. Both now start together.
    if (Pairs* check = find(entities, "logic_pythoncheck", "stake_player")) {
        made += replace_output(*check, "OnTrue", "pc_post,SetAnimation,pc_post,1.1,-1,,", "pc_post,SetAnimation,pc_post,0,-1,,", 0)
                    ? 1
                    : 0;
        made += replace_output(*check, "OnFalse", "pc_post,SetAnimation,pc_post_female,1.1,-1,,",
                               "pc_post,SetAnimation,pc_post_female,0,-1,,", 0)
                    ? 1
                    : 0;
    }
    return made;
}

int endings_b(std::vector<Pairs>& entities) {
    int made = 0;
    // The Kuei-jin's ending (docs/scripting/camera_tracks.md#playing): its
    // animation keeps Ming Xiao under the floor from 97.67 to 100.03 s
    // (frames 2931 to 3001), behind the shot of the player's face, which the
    // tracks' 2% (CameraKey::kRate) bring on from 96.1 to 100.0 s by the
    // shipped 6 s of the way before it. The Unofficial Patch gives that way
    // 5 s, for a game whose tracks do not run fast, and the next shot came a
    // second before her. A tenth over the shipped time: she is there.
    for (const char* name : {"kueijin_camera_y", "kueijin_target_y"}) {
        Pairs* key = find(entities, "camera_keyframe", name);
        if (key && (value_of(*key, "MoveTime") == "5" || value_of(*key, "MoveTime") == "6")) {
            set_value(*key, "MoveTime", "6.1");
            ++made;
        }
    }
    return made;
}

} // namespace

int apply_map_fixes(std::string_view map, formats::BspFile& bsp) {
    int made = 0;
    if (formats::iequals(map, "sp_observatory_2")) {
        made = observatory(bsp.entity_pairs);
    } else if (formats::iequals(map, "sp_theatre")) {
        made = theatre(bsp.entity_pairs);
    } else if (formats::iequals(map, "sp_endsequences_b")) {
        made = endings_b(bsp.entity_pairs);
    }
    if (made > 0) {
        bsp.set_entities(std::move(bsp.entity_pairs)); // The last-value-per-key list too.
    }
    return made;
}

} // namespace openbl::game
