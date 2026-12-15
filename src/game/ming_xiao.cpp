#include "openbl/game/ming_xiao.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/npc.hpp"

namespace openbl::game {

namespace {

std::string name_of(const sim::Entity& e) {
    return std::string(e.targetname().empty() ? e.classname() : e.targetname());
}

// Her middle: her place, raised to the middle of her hull.
formats::Vec3 middle_of(const sim::Entity& e) {
    formats::Vec3 at = e.position();
    const sim::NpcHull hull = sim::npc_hull(e);
    for (int k = 0; k < 3; ++k) {
        at[k] += (hull.mins[k] + hull.maxs[k]) * 0.5f;
    }
    return at;
}

} // namespace

formats::Vec3 ming_xiao_severed_spot(const sim::World& world, sim::EntityId ming, const formats::Vec3& bone) {
    // MASK_NPCSOLID_BRUSHONLY (0x2400b): the NPCs' solids but the NPCs.
    constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                   sim::contents::Moveable | sim::contents::MonsterClip;
    const auto clear = [&](const formats::Vec3& at) {
        const sim::Trace t =
            world.trace(at, at, sim::kMingTentacleHullMins, sim::kMingTentacleHullMaxs, kMask, ming);
        return t.fraction >= 1.0f && !t.start_solid && !t.all_solid;
    };
    if (clear(bone)) {
        return bone;
    }
    static constexpr float kWays[8][2] = {{1, 1},   {1, 0},  {1, -1}, {0, -1},
                                          {-1, -1}, {-1, 0}, {-1, 1}, {0, 1}};
    float ring = 20.0f;
    for (int tries = 0, way = 0; tries < 1024; ++tries) {
        const formats::Vec3 at{bone[0] + kWays[way][0] * ring, bone[1] + kWays[way][1] * ring, bone[2]};
        if (clear(at)) {
            return at;
        }
        if (++way > 7) {
            way = 0;
            ring += 20.0f;
        }
    }
    return bone;
}

void MingXiao::reset() {
    changes_.clear();
    effects_.clear();
    log_.clear();
}

void MingXiao::update(sim::World& world, const BonePosition& bone_position) {
    const std::vector<sim::EntityId> npcs = world.ids_of<sim::Npc>();
    for (std::size_t i = 0; i < npcs.size(); ++i) {
        auto* npc = static_cast<sim::Npc*>(world.entity(npcs[i]));
        if (npc->removed() || npc->transform_double() ||
            !formats::iequals(npc->classname(), "npc_VMingXiao")) {
            continue;
        }
        // What her damage did (sim::ming_xiao_take_damage), in its order.
        if (sim::MingXiaoState* state = npc->ming_xiao(); state && !state->events.empty()) {
            const std::vector<sim::MingXiaoState::Event> events = std::exchange(state->events, {});
            for (const sim::MingXiaoState::Event& ev : events) {
                switch (ev.kind) {
                case sim::MingXiaoState::Event::Kind::TentacleStruck:
                    // 0x10395847: at the damage position, with her angles
                    // (the definition throws its children every way).
                    effects_.push_back(
                        {"Ming_xiao_tentacle_damage_emitter", npc->id(), false, 5.0f, {}, ev.at});
                    break;
                case sim::MingXiaoState::Event::Kind::Severed:
                    severed(world, *npc, ev.tentacle, ev.made, bone_position);
                    break;
                case sim::MingXiaoState::Event::Kind::HeadStruck:
                    // SCHED_HIT_IN_HEAD (0x16b) and the drop of the prop she
                    // carries: her schedules and throws, not built yet.
                    log_.push_back(name_of(*npc) + " is struck in the head");
                    break;
                }
            }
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
            log_.push_back(name_of(*npc) + " changes into the monster");
        }
    }
}

void MingXiao::severed(sim::World& world, sim::Npc& ming, int tentacle, bool made,
                       const BonePosition& bone_position) {
    // SCHED_HIT_IN_TENTACLE (0x16c) and the drop of the prop the tentacle
    // carries: her schedules and throws, not built yet. Its burst at its
    // bone (0x102c42a0, attach type 2: the bone as one point).
    const std::string bone(sim::ming_xiao_tentacle_bone(tentacle));
    effects_.push_back({"Ming_xiao_tentacle_burst_emitter", ming.id(), false, 5.0f, bone, std::nullopt});
    // The bone where it is now (0x10398630: GetBonePosition).
    std::optional<formats::Vec3> at = bone_position ? bone_position(ming.id(), bone) : std::nullopt;
    const formats::Vec3 spot = ming_xiao_severed_spot(world, ming.id(), at ? *at : middle_of(ming));
    // TentacleGenerator makes it, forced (0x10310cf0: MakeNPC(true)), put
    // at the spot facing as she does. *OpenBL's:* it stands on the floor
    // under the spot at once, as OpenBL's NPCs put somewhere do (Npc::land);
    // the original's is set falling from there, tossed away from her middle
    // at a tenth of 100 units a second plus -10 to 10 across and 5 to 20 up.
    sim::EntityId child = sim::kNoEntity;
    if (made) {
        for (const sim::EntityId maker : world.find_by_name(sim::kMingTentacleMaker)) {
            child = sim::spawn_from_maker(world, maker, true);
            if (child != sim::kNoEntity) {
                break;
            }
        }
    }
    auto* severed = child != sim::kNoEntity ? dynamic_cast<sim::Npc*>(world.entity(child)) : nullptr;
    if (!severed) {
        log_.push_back(name_of(ming) + "'s tentacle " + std::to_string(tentacle) +
                       " is severed, but nothing is made of it");
        return;
    }
    severed->place(world, spot, ming.yaw());
    severed->land(world);
    // Its tentacle and its Ming, and hers (its enemy handed over with its
    // own life: the severed tentacle and the grub, next).
    if (sim::MingXiaoTentacleState* own = severed->ming_xiao_tentacle()) {
        own->mother = ming.id();
        own->tentacle_id = tentacle;
    }
    if (sim::MingXiaoState* state = ming.ming_xiao()) {
        state->severed[static_cast<std::size_t>(tentacle)] = child;
    }
    log_.push_back(name_of(ming) + "'s tentacle " + std::to_string(tentacle) + " is severed");
}

} // namespace openbl::game
