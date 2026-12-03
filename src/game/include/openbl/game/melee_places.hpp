#pragma once

// The places in a melee (docs/scripting/melee.md#places): vampire.dll's
// melee manager. It makes three, "Normal", "Player" and "Boss", of two
// places each (0x1025d880), and every NPC is given "Normal" as it spawns
// (0x10298c57; nothing asks for another), so a map has two places: two NPCs
// fight hand to hand and the rest wait their turn, circling and cheering.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace openbl::game {

class MeleePlaces {
public:
    static constexpr std::size_t kPlaces = 2;
    // How far a member is from its enemy (m_flEnemyDist).
    using Distance = std::function<float(sim::EntityId)>;

    bool member(sim::EntityId id) const { return std::find(members_.begin(), members_.end(), id) != members_.end(); }
    bool has_room() const { return members_.size() < kPlaces; }
    const std::vector<sim::EntityId>& members() const { return members_; }
    void clear() { members_.clear(); }
    void remove(sim::EntityId id) { members_.erase(std::remove(members_.begin(), members_.end(), id), members_.end()); }

    // A place for `id` (0x1025db70): its own if it has one, a free one, else
    // the place of the member farthest from its enemy, if that one is
    // farther than `id` is.
    bool add(sim::EntityId id, const Distance& distance) {
        if (member(id)) {
            return true;
        }
        if (has_room()) {
            members_.push_back(id);
            return true;
        }
        return take(id, true, distance);
    }
    // The farthest member's place (0x1025dca0): of those farther from their
    // enemy than `id` (`nearer`), or of them all.
    bool take(sim::EntityId id, bool nearer, const Distance& distance) {
        if (has_room()) {
            return add(id, distance);
        }
        float far = nearer ? distance(id) : 0.0f;
        const sim::EntityId* out = nullptr;
        for (const sim::EntityId& m : members_) {
            if (const float d = distance(m); d > far) {
                far = d;
                out = &m;
            }
        }
        if (!out) {
            return false;
        }
        remove(*out);
        members_.push_back(id);
        return true;
    }
    // Which way round its enemy a member moves to keep clear of the others
    // (0x1025df40): by the member nearest it in angle about the enemy, 1
    // when `id` is anticlockwise of that one, -1 when clockwise; 0 with no
    // other member.
    int spread(sim::EntityId id, const formats::Vec3& enemy,
               const std::function<formats::Vec3(sim::EntityId)>& where) const {
        if (members_.size() <= 1) {
            return 0;
        }
        const auto angle = [&](sim::EntityId m) {
            const formats::Vec3 at = where(m);
            return std::atan2(at[1] - enemy[1], at[0] - enemy[0]) * 57.29578f;
        };
        const float mine = angle(id);
        float best = 360.0f;
        for (const sim::EntityId m : members_) {
            if (m == id) {
                continue;
            }
            const float diff = std::remainder(mine - angle(m), 360.0f);
            if (std::abs(diff) < std::abs(best)) {
                best = diff;
            }
        }
        return best > 0.0f ? 1 : -1;
    }

private:
    std::vector<sim::EntityId> members_;
};

} // namespace openbl::game
