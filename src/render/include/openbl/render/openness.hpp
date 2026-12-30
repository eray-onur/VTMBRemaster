#pragma once

// OpenBL's contact shade (docs/RENDERING.md#contact-shade): how open a place
// is to the light that comes from all round, and how much of it the
// furniture near it hides. Worked out once, as a map loads: for each vertex
// of the props, from the prop itself, the map's walls and floors and the
// static props near it; and for each luxel of the map's lightmaps, from the
// static props near it alone (the map's compiler has had the walls).
// 1 is open, 0 all hidden by what is close by.

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace openbl::core {
class JobPool;
}

namespace openbl::render {

// How far what hides the light reaches, in units: a surface counts by its
// cosine and by 1 - its distance over this.
constexpr float kOpennessReach = 72.0f;
constexpr std::size_t kOpennessRays = 40;

// A mesh's triangles in a tree, for finding what a ray meets first.
class TriangleTree {
public:
    TriangleTree(std::span<const formats::Vec3> positions, std::span<const std::uint32_t> indices);
    bool empty() const { return triangles_.empty(); }

    struct Hit {
        float distance = 0;
        std::uint32_t triangle = 0; // Of those given: its first index / 3.
    };
    // The first triangle, seen from either side, that the ray from `from`
    // along the unit `direction` meets within `most`; false: none. Those
    // with a corner at `but` (null: none) are passed over.
    bool first(const formats::Vec3& from, const formats::Vec3& direction, float most, Hit& hit,
               const formats::Vec3* but = nullptr) const;

private:
    struct Triangle {
        std::array<float, 3> a{}, ab{}, ac{};
        std::uint32_t index = 0;
    };
    struct Node {
        std::array<float, 3> lo{}, hi{};
        std::uint32_t first = 0; // A leaf's first triangle, else its second child (the first follows it).
        std::uint32_t count = 0; // 0: not a leaf.
    };
    void split(std::uint32_t first, std::uint32_t count);
    std::vector<Triangle> triangles_;
    std::vector<Node> nodes_;
};

// A model's vertices as the shade takes them: those close together (in one
// cell of a 24th of the model's half width, kPointCell units at least and
// kPointCellMost at most) that face the same way are one point, as the
// shade changes little over so short a way.
struct OpennessPoints {
    static constexpr float kPointCell = 2.0f, kPointCellMost = 5.0f;
    std::vector<formats::Vec3> positions, normals;
    // Where each point is looked out from: a little way into the largest
    // face about it that lies as it does. A corner is the darkest place of a
    // face, and one of few corners would be as dark all over.
    static constexpr float kInward = 8.0f; // At most so far; no more than half way to the face's middle.
    std::vector<formats::Vec3> from;
    std::vector<std::uint32_t> of; // Per vertex, its point.
    // Per point: one other end of an edge each (up to 8; the point itself: none).
    std::vector<std::array<std::uint32_t, 8>> edges;
    // Per point and ray: how far off the model itself stops it, in 200ths of
    // the reach; kPast: it does not; kInside: the ray sets off into the
    // model, and does not count.
    static constexpr std::uint8_t kPast = 255, kInside = 254;
    std::vector<std::array<std::uint8_t, kOpennessRays>> own;
};
// `indices`: the triangles drawn; `tree`: of those that hide the light.
OpennessPoints openness_points(std::span<const formats::Vec3> positions, std::span<const formats::Vec3> normals,
                               std::span<const std::uint32_t> indices, const TriangleTree& tree,
                               core::JobPool& pool);

// A model's tree where a prop stands.
struct PlacedTree {
    const TriangleTree* tree = nullptr;
    std::array<float, 16> transform{}; // Column-major, a rotation and a translation.
    formats::Vec3 mins{}, maxs{};      // Its box in the world.
};

// The points' openness by the model itself alone, for a prop that may move.
std::vector<float> own_openness(const OpennessPoints& points);
// Where it stands: by itself, the map's solid parts and `near`. The map is
// left out for a prop most of whose points are in something solid and which
// is seen all the same: some stand in a block the map does not draw.
std::vector<float> placed_openness(const formats::BspFile& bsp, const OpennessPoints& points,
                                   const std::array<float, 16>& transform, std::span<const PlacedTree> near);

// Per face of the map (its first brush model's), its luxels' openness, row
// by row, each a byte; empty where nothing is near it.
std::vector<std::vector<std::uint8_t>> lightmap_openness(const formats::BspFile& bsp, std::span<const PlacedTree> props,
                                                          core::JobPool& pool);

// The distance at which the segment from `from` along `direction` first
// enters something solid of the map, `most` if it does not.
float solid_distance(const formats::BspFile& bsp, const formats::Vec3& from, const formats::Vec3& direction, float most);

// A map's openness as found, kept in a file from one visit to the next (it
// takes up to a second and a half to find). `key`: a number made from all it
// was found from (OpennessKey); of anything else it is not taken.
struct OpennessRecord {
    std::vector<std::vector<std::uint8_t>> models; // Per model, its vertices' by itself.
    std::vector<std::uint8_t> placed;              // The static props' vertices', one prop after another.
    std::vector<std::vector<std::uint8_t>> world;  // lightmap_openness.
};
// Nothing if there is none, it is of another key, or not whole.
std::optional<OpennessRecord> read_openness(const std::filesystem::path& file, std::uint64_t key);
// Through a file beside it, so that what is there is always whole; false if it could not be written.
bool write_openness(const std::filesystem::path& file, std::uint64_t key, const OpennessRecord& record);

class OpennessKey {
public:
    void add(std::span<const std::uint32_t> words) {
        for (const std::uint32_t w : words) {
            key_ = (key_ ^ w) * 1099511628211ull;
            key_ ^= key_ >> 32;
        }
    }
    void add(std::span<const float> floats) {
        add(std::span(reinterpret_cast<const std::uint32_t*>(floats.data()), floats.size()));
    }
    void add(std::span<const formats::Vec3> points) {
        add(std::span(reinterpret_cast<const std::uint32_t*>(points.data()), points.size() * 3));
    }
    void add(const formats::BspFile& bsp); // What of the map the work reads.
    std::uint64_t value() const { return key_; }

private:
    std::uint64_t key_ = 14695981039346656037ull;
};

} // namespace openbl::render
