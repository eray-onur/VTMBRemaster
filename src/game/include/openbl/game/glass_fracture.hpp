#pragma once

// OpenBL's realistic glass, breaking (docs/RENDERING.md#breaking-glass): a
// broken func_breakable_surf's glass cut once into pieces, by cracks running
// out from the hit and others across them, larger farther out. The simulation's grid of panes says
// which are gone; the same pieces are those left in the frame and those
// that fly.

#include "openbl/formats/bsp.hpp"
#include "openbl/sim/breakable_surf.hpp"
#include "openbl/sim/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace openbl::game {

using GlassPoint = std::array<float, 2>; // Units across and up from the glass's corner.

// A convex piece, its corners anticlockwise. sides[i], from corner i to the
// next: the piece beyond it, or kFrame.
struct GlassPolygon {
    static constexpr int kFrame = -1;
    static constexpr int kCut = -2; // Made by clip().
    std::vector<GlassPoint> corners;
    std::vector<int> sides;
    // What of it lies where a x + b y <= c; the new side is `side`.
    void clip(float a, float b, float c, int side);
    float area() const;
    GlassPoint centre() const; // Of its area.
};

// The pieces of a glass `width` by `height` struck at `hit`.
std::vector<GlassPolygon> fracture_glass(float width, float height, const GlassPoint& hit, std::uint32_t seed);

// A piece broken into about `count`, each across its longer way.
std::vector<GlassPolygon> split_glass(const GlassPolygon& piece, int count, std::mt19937& rng);

// A piece as it is drawn in the frame: its corners in the world and, a side,
// how much the crack along it shows (0 to 1), or kOpen where nothing is
// beyond it; and how it leans (small, in the glass's plane).
struct FramedGlass {
    static constexpr float kOpen = 2.0f;
    std::vector<formats::Vec3> corners;
    std::vector<float> sides;
    formats::Vec3 lean{};
};

// A broken surface's pieces, which of them its panes hold, and which have gone.
class BrokenWindow {
public:
    BrokenWindow(const sim::GlassPanes& panes, const GlassPoint& hit, std::uint32_t seed);
    // What is left as `panes` stands: the pieces whose panes are there, and
    // the splinters of those gone that the frame still holds.
    std::vector<FramedGlass> framed(const sim::GlassPanes& panes) const;
    // The pieces that `now` lacks and `before` had (null: all were there).
    std::vector<std::size_t> gone(const sim::GlassPanes* before, const sim::GlassPanes& now) const;
    const std::vector<GlassPolygon>& pieces() const { return pieces_; }

private:
    bool there(const sim::GlassPanes& panes, std::size_t piece) const;
    std::vector<GlassPolygon> pieces_;
    std::vector<GlassPoint> centres_;
    std::vector<std::array<int, 2>> pane_; // The pane each piece goes with.
    GlassPoint hit_{};
    std::uint32_t seed_ = 0;
};

// The pieces broken out, flying, landing and lying where they land.
// The glass of brush model `model` (a func_breakable's: a cabinet's pane, a
// mirror) moved by `offset`, as one whole pane: its largest face of those
// `glass` is true for (by texinfo) and those in the same plane. None: it
// has no glass.
std::optional<sim::GlassPanes> glass_brush(const formats::BspFile& bsp, std::size_t model, const formats::Vec3& offset,
                                           const std::function<bool(std::int32_t)>& glass);

class GlassDebris {
public:
    struct Hit {
        float fraction = 1.0f;
        formats::Vec3 normal{};
        bool inside = false; // It started inside something: a piece goes on through.
    };
    using Trace = std::function<Hit(const formats::Vec3& start, const formats::Vec3& end)>;

    // The pieces thrown at once, as one mesh. A vertex: its place in its
    // piece (3 floats: x and y in its plane, z across it), its normal there
    // (3), its distance from the side it belongs to (1), and which piece (1).
    static constexpr std::size_t kVertexFloats = 8;
    struct Pose {
        std::array<float, 12> rows{}; // Piece to world: 3 rows of 4.
        float fade = 1.0f;
    };
    struct Drawn {
        std::uint32_t id = 0;
        std::shared_ptr<const std::vector<float>> mesh;
        std::vector<Pose> poses;
        formats::Vec3 origin{};
    };

    // Pieces that struck something in the last step(), at over 40 units a second.
    struct Landing {
        formats::Vec3 at{};
        float area = 0, speed = 0; // Square units; units a second into it.
    };
    const std::vector<Landing>& landings() const { return landings_; }

    explicit GlassDebris(std::uint32_t seed = 1) : rng_(seed) {}
    // `which` of the window's pieces, thrown by `shatter`'s force.
    void throw_out(const BrokenWindow& window, const std::vector<std::size_t>& which, const sim::GlassPanes& panes,
             const sim::World::Shatter& shatter);
    // The crumbs a shot or a blow knocks off glass at `at`, `normal` out of it.
    void chip(const formats::Vec3& at, const formats::Vec3& normal, int count);
    void step(float dt, const Trace& trace);
    std::vector<Drawn> drawn() const;
    std::size_t size() const;
    void clear() {
        throws_.clear();
        landings_.clear();
    }

    static constexpr float kGravity = 800.0f;    // sv_gravity.
    static constexpr float kThickness = 0.3f;    // Units.
    static constexpr float kCrumbsLie = 30.0f;   // Seconds a crumb stays,
    static constexpr float kLies = 60.0f;        // Seconds a piece stays,
    // Striking something this fast (units a second, by chance between the
    // two; falls of 16 and 64 units), a large piece breaks, once.
    static constexpr float kHolds = 160.0f, kBreaks = 320.0f;
    static constexpr float kFades = 2.0f;        // and then fades for.
    static constexpr std::size_t kMost = 3000;   // Pieces; the oldest go first.

private:
    struct Piece {
        formats::Vec3 at{}, velocity{}, axis{}; // `axis` unit; `spin` radians a second about it.
        float spin = 0;
        std::array<formats::Vec3, 3> basis{};   // Its x, y and z in the world.
        formats::Vec3 ground{};                 // Lying: the ground's normal.
        bool lies = false;
        float reach = 0;                        // About how far it goes from its middle.
        GlassPolygon shape;                     // About its middle; none: it breaks no more.
        int slips = 0;                          // Times it has slid off an edge.
        float age = 0;
        float life = kLies;
    };
    struct Throw {
        std::uint32_t id = 0;
        std::shared_ptr<const std::vector<float>> mesh;
        std::vector<Piece> pieces;
        formats::Vec3 origin{};
    };
    float random(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng_); }
    // Where most of a piece landed on an edge has nothing under it: the way
    // it slides off (none: it lies).
    formats::Vec3 overhang(const Piece& p, const Trace& trace);
    // `p`, struck, into smaller ones (`into`, `mesh`), flung off `normal`.
    void smash(Piece& p, const formats::Vec3& normal, Throw& into, std::vector<float>& mesh);
    void keep(Throw t, std::shared_ptr<std::vector<float>> mesh);
    std::vector<Throw> throws_;
    std::vector<Landing> landings_;
    std::uint32_t next_ = 1;
    std::mt19937 rng_;
};

} // namespace openbl::game
