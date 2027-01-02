// NPC reactions (docs/scripting/reactions.md): vampire.dll's
// CBasePlayer::RegisterCriminalAct (0x1017e150), RegisterSupernaturalAct
// (0x1017df50), their act timers (0x1017deb0, pl_min_act_timer 5) and
// expiry (0x1017e900), CAI_BaseNPCTroika's per-think check of the player's
// acts against its keys (0x1028efc0), its ideal-state choice on the
// conditions (0x102ad340: level 1-2 criminal acts a suspecting NPC confronts,
// NPC_STATE_CRIMINAL_SUSPICION; else combat; flee conditions
// NPC_STATE_FLEEING), and the Masquerade's cost (0x1017f4a0,
// debug_masquerade_timer 300).

#include "openbl/sim/reactions.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace openbl::sim {
namespace {

constexpr double kTick = 0.1;
constexpr float kVisageDistance = 64.0f;
constexpr float kVisageCone = 0.766f; // cos 40 degrees (FInViewCone's argument).
constexpr int kVisageLevel = 2;
constexpr double kVisageAgain = 5.0;         // m_flNosferatuIgnoreTimer.
constexpr float kVisageRadar = 512.0f;       // How far the warning looks,
constexpr double kVisageRadarSeconds = 1.0 / 3; // and how often.
constexpr int kSuspicionLevel = 2;         // Criminal acts up to this get suspicion, not combat.

void raise(int& level, double& until, int& count, std::string& last, double now, int act, double seconds,
           std::string_view name) {
    ++count;
    last = std::string(name);
    if (act <= 0) {
        level = 0;
        until = -1;
        return;
    }
    if (seconds < 0) {
        seconds = PlayerActs::kMinActSeconds;
    }
    if (act >= level) {
        level = act;
        until = now + seconds;
    }
}

} // namespace

void PlayerActs::criminal_act(double now, int level, double seconds, std::string_view name) {
    raise(criminal, criminal_until, criminal_count, last_criminal, now, level, seconds, name);
}

void PlayerActs::supernatural_act(double now, int level, double seconds, std::string_view name) {
    raise(supernatural, supernatural_until, supernatural_count, last_supernatural, now, level, seconds, name);
}

void PlayerActs::expire(double now) {
    if (criminal > 0 && criminal_until >= 0 && now >= criminal_until) {
        criminal = 0;
        criminal_until = -1;
    }
    if (supernatural > 0 && supernatural_until >= 0 && now >= supernatural_until) {
        supernatural = 0;
        supernatural_until = -1;
    }
}

void PlayerActs::clear() {
    *this = PlayerActs{};
}

int reaction_level(const Entity& npc, std::string_view key) {
    const auto v = npc.value(key);
    if (v.empty()) {
        return kNeverReacts;
    }
    const int n = std::atoi(std::string(v).c_str());
    return n < 0 ? kNeverReacts : n;
}

Disposition player_disposition(const Entity& npc) {
    if (npc.wanted()) {
        return Disposition::Hate;
    }
    const std::string_view v = npc.value("player_reaction");
    if (v.starts_with("D_HT")) {
        return Disposition::Hate;
    }
    if (v.starts_with("D_FR")) {
        return Disposition::Fear;
    }
    if (v.starts_with("D_LI")) {
        return Disposition::Like;
    }
    return Disposition::Neutral;
}

namespace {

bool template_flag(const formats::CharTemplate& t, std::string_view key) {
    return std::atoi(std::string(formats::vdata_field(t.general, key)).c_str()) != 0;
}

int safe_area_of(World& world) { return static_cast<int>(area_type(world)); }

// The player's Humanity moved by `delta` (its sign the kind), within
// [0, its Max], with the message; nothing when already there.
void move_humanity(World& world, int delta) {
    Player* p = world.player();
    Character* c = p ? p->character() : nullptr;
    if (!c || delta == 0) {
        return;
    }
    const int cur = c->current("Humanity");
    const formats::StatDef* def = c->rules().stat("Humanity");
    const int max = def ? def->max : 10;
    const int next = std::clamp(cur + delta, 0, max);
    if (next == cur) {
        return;
    }
    c->set("Humanity", next);
    world.infobar(next < cur ? "Humanity_Loss" : "Humanity_Gain");
}

int humanity_step(const Character& c) {
    return c.fx("Fx_Humanity_Mods_Doubled") > 0 ? 2 : 1;
}

} // namespace

namespace {

// CNPC_VAnimal and what is made from it: its constructor (0x1035eba0) sets
// the pointer IsInnocent asks for (+0xac), and only the dogs', the
// scurriers' (rats) and the zombies' call it.
bool animal_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VAnimal") || formats::iequals(classname, "npc_VDog") ||
           scurrying_class(classname) || zombie_class(classname);
}

} // namespace

bool innocent(World& world, EntityId npc) {
    const Entity* e = world.entity(npc);
    if (!e) {
        return false;
    }
    const formats::CharTemplate t = template_of(world, npc);
    // OpenBL's: before AlwaysInnocent, which the Unofficial Patch gives
    // NPCGeneric, the template of some mods' rats.
    if (world.reactions().animals_tell_nobody && animal(*e)) {
        return false;
    }
    if (template_flag(t, "AlwaysInnocent")) {
        return true;
    }
    if (template_flag(t, "NeverInnocent") || template_flag(t, "Kindred") || template_flag(t, "Supernatural") ||
        template_flag(t, "Boss") || animal_class(e->classname())) {
        return false;
    }
    // (Was_Hateful: a cop that has fought the player and let them be since.)
    if (player_disposition(*e) == Disposition::Hate || e->number("was_hateful") != 0 || world.perception().alert(npc)) {
        return false;
    }
    const int area = safe_area_of(world);
    return area == 1 || area == 2;
}

void humanity_toward(World& world, int level) {
    const Player* p = world.player();
    const Character* c = p ? p->character() : nullptr;
    if (!c) {
        return;
    }
    const int cur = c->current("Humanity");
    const int step = humanity_step(*c);
    // Below 7 it pulls down to the level; at 7 or more, up to it (the
    // original subtracts there too, 0x1022db80, and tells a gain: a bug it
    // never meets, no caller asking above 3).
    if (level < 7 && cur > level) {
        move_humanity(world, -std::min(step, cur - level));
    } else if (level >= 7 && cur < level) {
        move_humanity(world, std::min(step, level - cur));
    }
}

void humanity_add(World& world, int delta) {
    const Player* p = world.player();
    const Character* c = p ? p->character() : nullptr;
    if (!c) {
        return;
    }
    move_humanity(world, delta * humanity_step(*c));
}

bool monstrous_visage(const Character& c) {
    const auto nosferatu = clan_number("Nosferatu");
    const int own = nosferatu && c.current("Clan") == *nosferatu ? 1 : 0;
    return own + c.fx("Fx_Monstrous_Visage") > 0;
}

bool visage_matters(World& world) {
    if (safe_area_of(world) != 1) {
        return false;
    }
    const auto spawn = world.find_by_class("worldspawn");
    const Entity* ws = spawn.empty() ? nullptr : world.entity(spawn.front());
    return ws && ws->number("nosferatu_tolerrant") == 0;
}

bool visage_frightens(World& world, EntityId npc) {
    const Entity* e = world.entity(npc);
    const Character* c = e && npc_character_class(e->classname()) ? world.character(npc) : nullptr;
    if (!c || e->hidden() || e->removed() || dead(*c) || !e->value("dialogname").empty()) {
        return false;
    }
    if (const auto* n = dynamic_cast<const Npc*>(e); n && n->oblivious()) {
        return false;
    }
    // OpenBL's: an animal has nobody to tell.
    if (world.reactions().animals_tell_nobody && animal(*e)) {
        return false;
    }
    const int flee = reaction_level(*e, "pl_supernatural_flee"), attack = reaction_level(*e, "pl_supernatural_attack");
    return ((flee >= 0 && flee <= kVisageLevel) || (attack >= 0 && attack <= kVisageLevel)) &&
           !template_flag(template_of(world, npc), "Kindred");
}

bool investigate_mode_allows(int mode, bool player, Disposition toward) {
    switch (mode) {
    case 1:
        return player && toward == Disposition::Hate;
    case 2:
        return player && toward != Disposition::Neutral;
    case 3:
        return player;
    case 4:
        return toward == Disposition::Hate;
    case 5:
        return toward != Disposition::Neutral;
    case 6:
        return true;
    default:
        return false;
    }
}

const Reactions::Witness* Reactions::witness(EntityId npc) const {
    const auto it = witnesses_.find(npc);
    return it == witnesses_.end() ? nullptr : &it->second;
}

void Reactions::advance(World& world, double seconds) {
    accumulated_ += seconds;
    while (accumulated_ >= kTick) {
        accumulated_ -= kTick;
        sense(world);
        check_scared(world);
        find_visage_threat(world);
    }
}

void Reactions::add_scared(EntityId npc, double now) {
    const auto it = std::find_if(scared_.begin(), scared_.end(), [&](const Scared& s) { return s.npc == npc; });
    if (it != scared_.end()) {
        it->at = now;
    } else {
        scared_.push_back({npc, now});
    }
}

void Reactions::check_scared(World& world) {
    if (static_cast<int>(scared_.size()) > scared_count) {
        const auto oldest = std::min_element(scared_.begin(), scared_.end(),
                                             [](const Scared& a, const Scared& b) { return a.at < b.at; });
        const EntityId witness = oldest == scared_.end() ? kNoEntity : oldest->npc;
        scared_.clear();
        if (witness != kNoEntity) {
            world.masquerade_violation(witness);
        }
        return;
    }
    std::erase_if(scared_, [&](const Scared& s) { return s.at + scared_seconds < world.time(); });
}

void Reactions::find_visage_threat(World& world) {
    if (world.time() < visage_clock_ && visage_clock_ - world.time() <= kVisageRadarSeconds) {
        return;
    }
    visage_clock_ = world.time() + kVisageRadarSeconds;
    visage_threat_ = kNoEntity;
    const Player* p = world.player();
    const Character* me = p ? p->character() : nullptr;
    if (!me || p->dead() || !monstrous_visage(*me) || !visage_matters(world)) {
        return;
    }
    // OpenBL's: hidden by Obfuscate, only those who see through it are warned
    // of (the original's asks nothing of it).
    const bool hidden = world.perception().obfuscated(world);
    const formats::Vec3 from = p->feet();
    float nearest = kVisageRadar;
    for (EntityId id = 0; id < world.entity_count(); ++id) {
        const Entity* e = world.entity(id);
        if (!e || !npc_character_class(e->classname())) {
            continue;
        }
        const formats::Vec3 at = e->position();
        const float d = std::hypot(at[0] - from[0], at[1] - from[1], at[2] - from[2]);
        if (d < nearest && visage_frightens(world, id) &&
            (!hidden || world.perception().sees_through(world, id))) {
            nearest = d;
            visage_threat_ = id;
        }
    }
}

void Reactions::add_static_act(StaticAct act) {
    act.id = next_static_++;
    static_acts_.push_back(act);
}

void Reactions::react(World& world, EntityId npc, Witness& w, bool supernatural, int level,
                      const formats::Vec3& where, int flee, int attack, bool face, bool players) {
    const double now = world.time();
    Reaction r;
    r.npc = npc;
    r.level = level;
    r.supernatural = supernatural;
    r.where = where;
    bool witnessed = false;
    if (flee >= 0 && level >= flee) {
        r.kind = ReactionKind::Flee;
        pending_.push_back(r);
        witnessed = true;
    }
    if (attack >= 0 && level >= attack) {
        // 0x102ad340: a small crime before someone that may suspect is a
        // confrontation; anything else is a fight.
        const Entity* e = world.entity(npc);
        const bool suspects = e && iequals(e->classname(), "npc_VCop") && !supernatural && level <= kSuspicionLevel;
        r.kind = suspects ? ReactionKind::Suspicion : ReactionKind::Attack;
        pending_.push_back(r);
        witnessed = true;
    }
    if (!witnessed) {
        return;
    }
    w.where = where;
    const Entity* e = world.entity(npc);
    const bool tells = players && (!animals_tell_nobody || !e || !animal(*e));
    if (supernatural) {
        w.supernatural_level = std::max(w.supernatural_level, level);
        w.supernatural_at = now;
        if (!tells) {
            return;
        }
        if (face) {
            add_scared(npc, now);
        }
        if (!face || (attack >= 0 && level >= attack)) {
            world.masquerade_violation(npc);
        }
    } else {
        w.criminal_level = std::max(w.criminal_level, level);
        w.criminal_at = now;
        // CriminalActWitnessed (0x1017f2a0): the cops hear of it.
        if (tells) {
            world.cops().witnessed(world, level, npc, where);
        }
    }
}

void Reactions::sense(World& world) {
    const Player* p = world.player();
    const Character* me = p ? p->character() : nullptr;
    if (!p || !me || p->dead()) {
        return;
    }
    // A feed nobody noticed begin stays unnoticed (feeds_unnoticed).
    if (p->feeding_unnoticed()) {
        return;
    }
    const PlayerActs& acts = world.acts();
    const double now = world.time();
    // Supernatural acts matter where the Masquerade holds (safearea).
    const bool safe = safe_area_of(world) != 0;
    const bool visage = monstrous_visage(*me) && visage_matters(world);
    const formats::Vec3 feet = p->feet();
    const formats::Vec3 centre{feet[0], feet[1], feet[2] + 36.0f};
    std::erase_if(static_acts_, [&](const StaticAct& s) { return s.until < now; });
    for (EntityId id = 0; id < world.entity_count(); ++id) {
        const Entity* e = world.entity(id);
        const Character* c = e && npc_character_class(e->classname()) ? world.character(id) : nullptr;
        if (!c || e->hidden() || e->removed() || e->think_disabled() || dead(*c)) {
            witnesses_.erase(id);
            continue;
        }
        Witness& w = witnesses_[id];
        if (busy_ && busy_(id)) {
            // Engaged otherwise: the acts meanwhile pass it by (the
            // original's ignore timers set its processed counts likewise).
            w.criminal_processed = world.acts().criminal_count;
            w.supernatural_processed = world.acts().supernatural_count;
            continue;
        }
        const int criminal_flee = reaction_level(*e, "pl_criminal_flee");
        const int criminal_attack = reaction_level(*e, "pl_criminal_attack");
        const int supernatural_flee = reaction_level(*e, "pl_supernatural_flee");
        const int supernatural_attack = reaction_level(*e, "pl_supernatural_attack");
        const int investigate = reaction_level(*e, "pl_investigate");
        // The static acts it sees (the place, not the player), each once;
        // one with no offender is only fled.
        for (const StaticAct& s : static_acts_) {
            if ((s.supernatural && !safe) ||
                std::find(w.static_seen.begin(), w.static_seen.end(), s.id) != w.static_seen.end() ||
                !world.perception().sees_place(world, id, s.where)) {
                continue;
            }
            w.static_seen.push_back(s.id);
            const int attack = s.offender == kNoEntity ? kNeverReacts
                               : s.supernatural            ? supernatural_attack
                                                           : criminal_attack;
            react(world, id, w, s.supernatural, s.level, s.where, s.supernatural ? supernatural_flee : criminal_flee,
                  attack, false, s.players);
        }
        const Awareness* a = world.perception().awareness(id);
        if (!a || !a->sees) {
            continue;
        }
        // A new criminal act since it last looked.
        if (acts.criminal_count > w.criminal_processed) {
            w.criminal_processed = acts.criminal_count;
            if (acts.criminal > 0) {
                react(world, id, w, false, acts.criminal, feet, criminal_flee, criminal_attack);
            }
        }
        if (safe) {
            if (acts.supernatural_count > w.supernatural_processed) {
                w.supernatural_processed = acts.supernatural_count;
                if (acts.supernatural > 0) {
                    react(world, id, w, true, acts.supernatural, feet, supernatural_flee, supernatural_attack);
                }
            }
            // A monstrous visage: close, and in the NPC's view (FInViewCone 0.766).
            if (visage && (w.visage_at < 0 || now - w.visage_at >= kVisageAgain)) {
                const formats::Vec3 at = e->position();
                const float dx = centre[0] - at[0], dy = centre[1] - at[1];
                const float d = std::hypot(dx, dy);
                const float yaw = e->yaw() * 3.14159265f / 180.0f;
                const float facing = d > 0 ? (dx * std::cos(yaw) + dy * std::sin(yaw)) / d : 0;
                if (d <= kVisageDistance && facing >= kVisageCone && visage_frightens(world, id)) {
                    w.visage_at = now;
                    react(world, id, w, true, kVisageLevel, feet, supernatural_flee, supernatural_attack, true);
                }
            }
        }
        if (investigate >= 0 && acts.investigate >= investigate && acts.investigate > 0) {
            Reaction r;
            r.npc = id;
            r.kind = ReactionKind::Investigate;
            r.level = acts.investigate;
            r.where = feet;
            pending_.push_back(r);
        }
    }
}

} // namespace openbl::sim
