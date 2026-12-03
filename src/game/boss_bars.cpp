#include "openbl/game/boss_bars.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/damage.hpp"

#include <algorithm>

namespace openbl::game {
namespace {

// m_bIsBossMonster: the map's key, or the SetBossMonster input (which
// OpenBL keeps as that key).
bool flagged(const sim::Entity& e) {
    return e.number("is_bossmonster") != 0;
}

std::string template_name(const sim::World& world, const sim::Entity& e) {
    const sim::Rules* rules = world.rules();
    if (!rules) {
        return {};
    }
    for (const formats::CharTemplate& t : rules->templates) {
        if (formats::iequals(t.template_name, e.value("stattemplate"))) {
            return t.name;
        }
    }
    return {};
}

} // namespace

void BossBars::update(sim::World& world, double time, const std::function<bool(sim::EntityId)>& fighting) {
    // Those gone, no longer flagged, or dead for long enough leave; the rest move up.
    std::erase_if(listed_, [&](const Listed& l) {
        const sim::Entity* e = world.entity(l.bar.npc);
        return !e || e->removed() || !flagged(*e) || (l.died >= 0 && time - l.died >= kDeadSeconds);
    });
    for (sim::EntityId id = 0; id < world.entity_count() && listed_.size() < kMost; ++id) {
        const sim::Entity* e = world.entity(id);
        if (!e || e->removed() || e->hidden() || !sim::npc_character_class(e->classname()) || !flagged(*e)) {
            continue;
        }
        if (std::any_of(listed_.begin(), listed_.end(), [&](const Listed& l) { return l.bar.npc == id; })) {
            continue;
        }
        const sim::Character* c = world.character(id);
        if (!c || sim::dead(*c) || !fighting || !fighting(id)) {
            continue; // Listed as it enters combat, not before.
        }
        Listed l;
        l.bar.npc = id;
        l.bar.name = template_name(world, *e);
        listed_.push_back(std::move(l));
    }
    for (Listed& l : listed_) {
        const sim::Character* c = world.character(l.bar.npc);
        // HealthToPercent (0x1032fe60): the health left over the whole, in
        // hundredths, rounded down.
        const int whole = c ? c->current("Max_Health") : 0;
        l.bar.percent = whole > 0 ? std::clamp(sim::hit_points(*c) * 100 / whole, 0, 100) : 0;
        if (l.bar.percent <= 0 && l.died < 0) {
            l.died = time;
        }
    }
}

std::vector<BossBars::Bar> BossBars::bars() const {
    std::vector<Bar> out;
    bool any = false;
    for (const Listed& l : listed_) {
        out.push_back(l.bar);
        any = any || l.bar.percent > 0;
    }
    if (!any) {
        out.clear(); // Every one at nothing: the client hides the element.
    }
    return out;
}

} // namespace openbl::game
