#pragma once

// The pieces a func_breakable throws as it breaks (sim::World::BreakModel),
// as the client's temporary entities have them: made by CTempEnts::BreakModel
// (client.dll 0x1003bca0), moved by C_LocalTempEntity::Frame (0x1003ab80),
// faded by its die check (0x1003aa00). docs/scripting/props.md#func_breakable.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/world.hpp"

#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace openbl::game {

class BreakShards {
public:
    struct Hit {
        float fraction = 1.0f;
        formats::Vec3 normal{};
    };
    // What a piece is stopped by (the tempents' point trace, mask 0x200400b:
    // solid brushes, windows, grates, moveables and characters).
    using Trace = std::function<Hit(const formats::Vec3& start, const formats::Vec3& end)>;

    // A piece to draw: its model's `body` (Source's m_nBody) at `at`, turned
    // by `angles` (pitch, yaw, roll), `alpha` opaque (0 to 1). `model`
    // stays good until the next add().
    struct Piece {
        const std::string* model = nullptr;
        int body = 0;
        formats::Vec3 at{}, angles{};
        float alpha = 1.0f;
    };

    explicit BreakShards(std::uint32_t seed = 1) : rng_(seed) {}

    // Throws a break's pieces at `now` (seconds, the client's clock).
    void add(const sim::World::BreakModel& b, double now);
    // Moves them on `dt` seconds to `now` under `gravity` (sv_gravity);
    // those faded out are gone.
    void step(float dt, double now, float gravity, const Trace& trace);
    std::vector<Piece> pieces() const;
    std::size_t size() const { return shards_.size(); }
    void clear() { shards_.clear(); }

    // How many a break with no count makes: its box's faces over 432 (three
    // 12-unit squares), at most 100.
    static int count_for(const formats::Vec3& size);

    // The temp entity's flags (FTENT_*).
    static constexpr int kGravity = 2, kRotate = 4, kSlowGravity = 8, kSmokeTrail = 0x10, kCollideWorld = 0x20,
                         kFadeOut = 0x80;
    // Its fade after its life (fadeSpeed, TempEntAlloc 0x1003a815): over 2 s.
    static constexpr float kFadeSpeed = 0.5f;

private:
    struct Shard {
        std::size_t model = 0; // Into models_.
        int body = 0;
        int flags = 0;
        formats::Vec3 at{}, velocity{}, angles{}, spin{};
        float renderamt = 255.0f; // m_clrRender's alpha as made: 128 for glass.
        float alpha = 255.0f;
        double die = 0;
    };
    std::vector<Shard> shards_;
    std::vector<std::string> models_;
    std::mt19937 rng_;
};

} // namespace openbl::game
