#include "openbl/game/ming_xiao.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/npc.hpp"

namespace openbl::game {

void MingXiao::reset() {
    changes_.clear();
    effects_.clear();
    log_.clear();
}

void MingXiao::update(sim::World& world) {
    const std::vector<sim::EntityId>& npcs = world.ids_of<sim::Npc>();
    for (std::size_t i = 0; i < npcs.size(); ++i) {
        const auto* npc = static_cast<const sim::Npc*>(world.entity(npcs[i]));
        if (npc->removed() || npc->transform_double() ||
            !formats::iequals(npc->classname(), "npc_VMingXiao")) {
            continue;
        }
        // Her change's start (0x1039a750) plays two effects on her, through
        // the troika's particle call (0x102c4310: the effect, her, 1 or 0,
        // -1, 0; the third read as the attach type). Neither definition is
        // in the shipped particles/, so the original shows nothing.
        const double start = npc->transform_start();
        if (start < 0) {
            continue;
        }
        if (auto [it, fresh] = changes_.try_emplace(npc->id(), start); fresh || it->second != start) {
            it->second = start;
            effects_.push_back({"Ming_xiao_transform_emitter", npc->id(), true});
            effects_.push_back({"Ming_xiao_transform_emitter2", npc->id(), false});
            log_.push_back(std::string(npc->targetname().empty() ? npc->classname() : npc->targetname()) +
                           " changes into the monster");
        }
    }
}

} // namespace openbl::game
