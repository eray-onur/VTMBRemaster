#pragma once

// The flamethrower's fire (docs/scripting/melee.md#the-flamethrower):
// CWeaponRanged_FlameThrower (vampire.dll 0x103e1340 to 0x103e3d80). It
// shoots no bullets: while it fires it gives off burning links, which slow,
// rise and end where they meet something or after a second.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/entity.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string_view>
#include <vector>

namespace openbl::game {

// Whether `item` is one.
bool is_flamethrower(std::string_view item);

class Flamethrower {
public:
    static constexpr float kLinkSpeed = 800.0f;   // ft_link_velocity.
    static constexpr float kLinkLifetime = 1.0f;  // ft_link_lifetime (0x10539978).
    static constexpr float kLinkDrag = 0.1f;      // ft_link_drag: what a second leaves of its speed.
    static constexpr float kLinkGravity = -100.0f; // ft_link_gravity: below 0, they rise.
    static constexpr float kNodeRadius = 12.0f;   // ft_node_dmg_radius: how near a link burns.
    static constexpr std::size_t kLinks = 50;     // At most in the air.
    static constexpr float kLeastFire = 0.75f;    // A press fires at least this long (0x104629b8).
    static constexpr float kBurnEvery = 0.5f;     // Somebody it burnt is burnt again after this.
    // Burning wood (the original's flame_cluster).
    static constexpr float kWoodSeconds = 3.0f;
    static constexpr float kWoodEvery = 0.5f;
    static constexpr float kWoodRadius = 24.0f;
    // *OpenBL's:* the original gives off a link and takes a round every
    // frame, so its fire lasts by the frame rate. Links as many as its list
    // holds; rounds as at 30 frames a second.
    static constexpr float kLinksPerSecond = 50.0f;
    static constexpr float kRoundsPerSecond = 30.0f;
    // *OpenBL's:* fires on wood nearer one another than this are one.
    static constexpr float kWoodApart = 12.0f;

    struct Link {
        std::uint32_t number = 0;
        float age = 0.0f;
        formats::Vec3 position{}, velocity{};
        float first = -1.0f; // Its first step, shorter than the others; below 0: taken.
    };
    // What an update of the trigger brought.
    struct Beat {
        bool lit = false;   // The fire begins: Activate.wav.
        bool out = false;   // It is let go or runs dry: Deactivate.wav.
        bool empty = false; // Nothing in it: Empty.wav, once a press.
        int rounds = 0;     // To take from the magazine.
        int links = 0;      // To give off (add).
        float late = 0.0f;  // How long ago the last of them was due; each before it, 1 / kLinksPerSecond more.
    };

    void clear();
    // `held`: the attack held, `rounds` in the magazine, `now` the world's
    // clock, `dt` the time passed as the shooter feels it.
    Beat trigger(bool held, int rounds, float now, float dt);
    // Put away: no more fire, what flies flies on. Whether it had been lit.
    bool put_away();
    bool firing() const { return firing_; }

    // A link from `at` along `direction` (a unit vector), with the
    // shooter's own velocity; the next fly takes it `first` seconds on.
    void add(const formats::Vec3& at, const formats::Vec3& direction, const formats::Vec3& carried, float first);
    // The links' flight over `dt`. `meets`: whether one going from the first
    // point to the second meets something; it is gone then (struck()).
    using Meets = std::function<bool(const Link&, const formats::Vec3&, const formats::Vec3&)>;
    void fly(float dt, const Meets& meets);
    const std::vector<Link>& links() const { return links_; }
    // The links ended by what they met since last asked: their flames go at
    // once; one that burnt out leaves its to finish.
    std::vector<std::uint32_t> take_struck();
    // Whether a link is within kNodeRadius of the box.
    const Link* near(const formats::Vec3& mins, const formats::Vec3& maxs) const;
    // Whether the fire burns `id` now: not again for kBurnEvery.
    bool burns(sim::EntityId id, float now);

    // Wood set alight at `at`, for kWoodSeconds. Whether a fire is to be
    // shown there: one new, or still burning as its last dies down.
    bool light_wood(const formats::Vec3& at, float now);
    // Whether what stands in burning wood is burnt now (every kWoodEvery).
    bool wood_due(float now);
    // How many of the fires on wood are within kWoodRadius of `at`: a point each.
    int wood_at(const formats::Vec3& at) const;

private:
    struct Wood {
        formats::Vec3 at{};
        float until = 0.0f, shown = 0.0f;
    };
    std::vector<Link> links_;
    std::vector<std::uint32_t> struck_;
    std::vector<Wood> wood_;
    std::map<sim::EntityId, float> burnt_;
    std::uint32_t number_ = 0;
    bool firing_ = false;    // m_bIsFiring (+0x1518).
    bool pressed_ = false;   // The trigger on (+0x1519).
    bool was_held_ = false;
    float least_until_ = 0.0f; // +0x151c.
    float link_due_ = 0.0f, round_due_ = 0.0f;
    float wood_next_ = 0.0f;
};

} // namespace openbl::game
