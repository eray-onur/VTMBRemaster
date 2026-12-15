#include "openbl/game/hitboxes.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace openbl::game {

std::optional<HitboxHit> trace_hitboxes(const formats::MdlFile& mdl, const std::vector<formats::MdlMatrix>& bones,
                                        const formats::Vec3& start, const formats::Vec3& end) {
    return trace_hitbox_set(mdl, 0, bones, start, end);
}

std::optional<HitboxHit> trace_ming_xiao_hitboxes(const formats::MdlFile& mdl,
                                                  const std::vector<formats::MdlMatrix>& bones,
                                                  const formats::Vec3& start, const formats::Vec3& end,
                                                  std::uint32_t severed) {
    if (auto hit = trace_hitbox_set(mdl, 0, bones, start, end)) {
        return hit;
    }
    for (std::size_t t = 0; t < 6; ++t) {
        if ((severed & (1u << t)) == 0) {
            if (auto hit = trace_hitbox_set(mdl, t + 1, bones, start, end)) {
                return hit;
            }
        }
    }
    return std::nullopt;
}

std::optional<HitboxHit> trace_hitbox_set(const formats::MdlFile& mdl, std::size_t set,
                                          const std::vector<formats::MdlMatrix>& bones,
                                          const formats::Vec3& start, const formats::Vec3& end) {
    if (set >= mdl.hitbox_sets.size() || bones.size() != mdl.bones.size()) {
        return std::nullopt;
    }
    std::optional<HitboxHit> best;
    for (const formats::MdlHitbox& box : mdl.hitbox_sets[set].hitboxes) {
        if (box.bone < 0 || static_cast<std::size_t>(box.bone) >= bones.size()) {
            continue;
        }
        // The line in the bone's space (its rotation is rigid: transposed back).
        const formats::MdlMatrix& m = bones[static_cast<std::size_t>(box.bone)];
        const auto local = [&](const formats::Vec3& p) {
            formats::Vec3 out{};
            for (std::size_t k = 0; k < 3; ++k) {
                for (std::size_t r = 0; r < 3; ++r) {
                    out[k] += m[r][k] * (p[r] - m[r][3]);
                }
            }
            return out;
        };
        const formats::Vec3 a = local(start), b = local(end);
        // The slabs: where the line is inside the box along each axis.
        float enter = 0.0f, leave = 1.0f;
        bool missed = false;
        for (std::size_t k = 0; k < 3 && !missed; ++k) {
            const float d = b[k] - a[k];
            if (std::abs(d) < 1e-9f) {
                missed = a[k] < box.min[k] || a[k] > box.max[k];
                continue;
            }
            float t0 = (box.min[k] - a[k]) / d, t1 = (box.max[k] - a[k]) / d;
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            enter = std::max(enter, t0);
            leave = std::min(leave, t1);
            missed = enter > leave;
        }
        if (!missed && (!best || enter < best->fraction)) {
            best = HitboxHit{enter, box.group, box.bone};
        }
    }
    return best;
}

float npc_hit_group_scale(std::int32_t group) {
    switch (group) {
    case 1:
        return 2.0f; // sk_npc_head
    case 2:          // sk_npc_chest
    case 3:          // sk_npc_stomach
    case 4:          // sk_npc_arm
    case 5:
    case 6: // sk_npc_leg
    case 7:
        return 1.0f;
    case 10:
        return 0.01f; // Gear (and the group taken as generic).
    default:
        return 1.0f;
    }
}

float player_hit_group_scale(std::int32_t group) {
    return group == 1 ? 2.0f : 1.0f; // sk_player_head; the rest 1.
}

} // namespace openbl::game
