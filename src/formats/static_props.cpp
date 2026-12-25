#include "openbl/formats/static_props.hpp"

#include "binary_reader.hpp"
#include "openbl/formats/bsp_lumps.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/path.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace openbl::formats {

namespace {

constexpr std::size_t kNameSize = 128, kPropSize = 56;
constexpr std::uint8_t kFades = 0x1, kLightingOrigin = 0x2, kNoShadow = 0x10;
constexpr std::uint8_t kKeyFlags = kFades | kLightingOrigin | kNoShadow; // Those the keys say.

void put_u16(std::vector<std::byte>& out, std::uint16_t v) {
    out.push_back(static_cast<std::byte>(v & 0xff));
    out.push_back(static_cast<std::byte>(v >> 8));
}

void put_u32(std::vector<std::byte>& out, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) {
        out.push_back(static_cast<std::byte>((v >> (8 * k)) & 0xff));
    }
}

void put_f32(std::vector<std::byte>& out, float v) { put_u32(out, std::bit_cast<std::uint32_t>(v)); }

void put_vec3(std::vector<std::byte>& out, const Vec3& v) {
    for (const float f : v) {
        put_f32(out, f);
    }
}

Vec3 vec3(detail::BinaryReader& r) {
    Vec3 v;
    for (float& f : v) {
        f = r.f32();
    }
    return v;
}

std::string vec3_text(const Vec3& v) { return number_text(v[0]) + " " + number_text(v[1]) + " " + number_text(v[2]); }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
    return s;
}

bool read_float(std::string_view s, float& out) {
    s = trimmed(s);
    if (!s.empty() && s.front() == '+') {
        s.remove_prefix(1);
    }
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), out);
    return error == std::errc() && end == s.data() + s.size() && std::isfinite(out);
}

bool read_int(std::string_view s, int& out) {
    s = trimmed(s);
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), out);
    return error == std::errc() && end == s.data() + s.size();
}

bool read_vec3(std::string_view s, Vec3& out) {
    std::size_t n = 0;
    s = trimmed(s);
    while (!s.empty()) {
        const std::size_t end = s.find_first_of(" \t");
        if (n == 3 || !read_float(s.substr(0, end), out[n])) {
            return false;
        }
        ++n;
        s = end == std::string_view::npos ? std::string_view() : trimmed(s.substr(end));
    }
    return n == 3;
}

std::string block_text(const BspEntityPairs& pairs) {
    std::string out = "{\n";
    for (const auto& [key, value] : pairs) {
        out += "\"" + key + "\" \"" + value + "\"\n";
    }
    return out + "}\n";
}

// The list's places: a prop of the lump's, or none where one was removed.
struct Place {
    std::optional<std::size_t> prop;
    std::string name; // "<mod>/<name>" of one a mod added.
};

std::vector<Place> places_of(std::size_t props, const BspLumps::GamePart* part) {
    std::set<std::size_t> gone;
    std::map<std::size_t, std::string> names;
    if (part) {
        std::string_view text(reinterpret_cast<const char*>(part->bytes.data()), part->bytes.size());
        while (!text.empty()) {
            const std::size_t end = text.find('\n');
            const std::string_view line = text.substr(0, end);
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            const std::size_t space = line.find(' ');
            if (space == std::string_view::npos) {
                continue;
            }
            const std::string_view word = line.substr(0, space);
            std::string_view rest = line.substr(space + 1);
            const std::size_t second = rest.find(' ');
            int place = 0;
            if (!read_int(rest.substr(0, second), place) || place < 0) {
                continue;
            }
            if (word == "gone") {
                gone.insert(static_cast<std::size_t>(place));
            } else if (word == "name" && second != std::string_view::npos) {
                names[static_cast<std::size_t>(place)] = std::string(rest.substr(second + 1));
            }
        }
    }
    std::vector<Place> out;
    std::size_t next = 0;
    for (std::size_t place = 0; next < props || (!gone.empty() && place <= *gone.rbegin()); ++place) {
        Place p;
        // (A place past the last prop that is not gone either: nothing is there.)
        if (!gone.contains(place) && next < props) {
            p.prop = next++;
            if (const auto it = names.find(place); it != names.end()) {
                p.name = it->second;
            }
        }
        out.push_back(std::move(p));
    }
    return out;
}

std::string_view value_of(const BspEntityPairs& pairs, std::string_view key) {
    std::string_view found;
    for (const auto& [k, v] : pairs) {
        if (iequals(k, key)) {
            found = v;
        }
    }
    return found;
}

// A list's block made a prop. `prop` comes as the one that stood there (or a
// new one) and keeps what no key says. Returns what is wrong, if anything.
std::optional<std::string> read_prop(const BspEntityPairs& pairs, BspStaticProp& prop, std::string& model) {
    BspStaticProp p = prop;
    p.skin = 0;
    p.solid = 6;
    p.fade_min = p.fade_max = 0;
    p.angles = {};
    p.flags = static_cast<std::uint8_t>(p.flags & ~kKeyFlags);
    bool placed = false;
    std::string path;
    for (const auto& [key, value] : pairs) {
        int n = 0;
        if (iequals(key, kEntityIdKey)) {
            continue;
        } else if (iequals(key, "classname")) {
            if (!iequals(value, kStaticPropClass)) {
                return "it is a " + value + ", not a prop_static";
            }
        } else if (iequals(key, "model")) {
            path = value;
        } else if (iequals(key, "origin")) {
            if (!read_vec3(value, p.origin)) {
                return "its origin \"" + value + "\" is not three numbers";
            }
            placed = true;
        } else if (iequals(key, "angles")) {
            if (!read_vec3(value, p.angles)) {
                return "its angles \"" + value + "\" are not three numbers";
            }
        } else if (iequals(key, "skin")) {
            if (!read_int(value, n) || n < 0) {
                return "its skin \"" + value + "\" is not a number from 0";
            }
            p.skin = n;
        } else if (iequals(key, "solid")) {
            if (!read_int(value, n) || (n != 0 && n != 2 && n != 3 && n != 6)) {
                return "its solid \"" + value + "\" is not 0 (nothing meets it), 2 (its box) or 6 (its collision model)";
            }
            p.solid = static_cast<std::uint8_t>(n);
        } else if (iequals(key, "disableshadows")) {
            if (!read_int(value, n) || (n != 0 && n != 1)) {
                return "its disableshadows \"" + value + "\" is not 0 or 1";
            }
            p.flags = static_cast<std::uint8_t>(p.flags | (n ? kNoShadow : 0));
        } else if (iequals(key, "fademindist")) {
            if (!read_float(value, p.fade_min)) {
                return "its fademindist \"" + value + "\" is not a number";
            }
        } else if (iequals(key, "fademaxdist")) {
            if (!read_float(value, p.fade_max)) {
                return "its fademaxdist \"" + value + "\" is not a number";
            }
        } else if (iequals(key, "lightingorigin")) {
            if (!read_vec3(value, p.lighting_origin)) {
                return "its lightingorigin \"" + value + "\" is not three numbers";
            }
            p.flags = static_cast<std::uint8_t>(p.flags | kLightingOrigin);
        } else {
            return "a static prop has no key \"" + key + "\"";
        }
    }
    if (path.empty()) {
        return "it has no model";
    }
    if (path.size() >= kNameSize) {
        return "its model's name is longer than 127 letters";
    }
    if (!placed) {
        return "it has no origin";
    }
    if (p.fade_max > 0) {
        p.flags = static_cast<std::uint8_t>(p.flags | kFades);
    }
    prop = p;
    model = std::move(path);
    return std::nullopt;
}

bool same_prop(const BspStaticProp& a, const BspStaticProp& b) {
    const auto bits = [](const Vec3& v) {
        return std::array{std::bit_cast<std::uint32_t>(v[0]), std::bit_cast<std::uint32_t>(v[1]), std::bit_cast<std::uint32_t>(v[2])};
    };
    return bits(a.origin) == bits(b.origin) && bits(a.angles) == bits(b.angles) && a.solid == b.solid && a.flags == b.flags &&
           a.skin == b.skin && std::bit_cast<std::uint32_t>(a.fade_min) == std::bit_cast<std::uint32_t>(b.fade_min) &&
           std::bit_cast<std::uint32_t>(a.fade_max) == std::bit_cast<std::uint32_t>(b.fade_max) &&
           bits(a.lighting_origin) == bits(b.lighting_origin);
}

std::string place_name(std::size_t place, const BspEntityPairs& pairs) {
    const std::string_view id = value_of(pairs, kEntityIdKey);
    return "static prop " + (id.empty() ? std::to_string(place) : std::string(id));
}

// The box a model's takes in the map, turned by Source's angles (pitch, yaw, roll).
std::array<Vec3, 2> world_box(const std::array<Vec3, 2>& box, const Vec3& origin, const Vec3& angles) {
    constexpr float kRadians = 3.14159265358979f / 180.0f;
    const float p = angles[0] * kRadians, y = angles[1] * kRadians, r = angles[2] * kRadians;
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(r), cr = std::cos(r);
    const Vec3 forward{cp * cy, cp * sy, -sp};
    const Vec3 left{sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp};
    const Vec3 up{cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
    std::array<Vec3, 2> out{Vec3{1e30f, 1e30f, 1e30f}, Vec3{-1e30f, -1e30f, -1e30f}};
    for (int c = 0; c < 8; ++c) {
        const float x = box[c & 1][0], yy = box[(c >> 1) & 1][1], z = box[(c >> 2) & 1][2];
        for (std::size_t k = 0; k < 3; ++k) {
            const float w = origin[k] + forward[k] * x + left[k] * yy + up[k] * z;
            out[0][k] = std::min(out[0][k], w);
            out[1][k] = std::max(out[1][k], w);
        }
    }
    return out;
}

} // namespace

std::string number_text(float value) {
    if (value == 0) {
        return std::signbit(value) ? "-0" : "0";
    }
    char buffer[32];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed);
    std::string fixed(buffer, end);
    // Very large and very small ones the short way.
    if (fixed.size() > 12) {
        const auto [end2, error2] = std::to_chars(buffer, buffer + sizeof buffer, value);
        return {buffer, end2};
    }
    return fixed;
}

BspStaticPropLump parse_static_prop_lump(std::span<const std::byte> part) {
    detail::BinaryReader r(part, "BSP static props");
    BspStaticPropLump out;
    const std::int32_t names = r.i32();
    if (names < 0 || static_cast<std::uint64_t>(names) * kNameSize > r.remaining()) {
        r.fail("model count out of range");
    }
    for (std::int32_t n = 0; n < names; ++n) {
        const auto raw = r.bytes(kNameSize);
        std::string name;
        for (const std::byte b : raw) {
            if (b == std::byte{0}) {
                break;
            }
            name.push_back(static_cast<char>(b));
        }
        out.models.push_back(std::move(name));
    }
    const std::int32_t leaves = r.i32();
    if (leaves < 0 || static_cast<std::uint64_t>(leaves) * 2 > r.remaining()) {
        r.fail("leaf count out of range");
    }
    for (std::int32_t n = 0; n < leaves; ++n) {
        out.leaves.push_back(r.u16());
    }
    const std::int32_t props = r.i32();
    if (props < 0 || static_cast<std::uint64_t>(props) * kPropSize > r.remaining()) {
        r.fail("static prop count out of range");
    }
    for (std::int32_t p = 0; p < props; ++p) {
        BspStaticProp s;
        s.origin = vec3(r);
        s.angles = vec3(r);
        s.model = r.u16();
        s.first_leaf = r.u16();
        s.leaf_count = r.u16();
        s.solid = r.u8();
        s.flags = r.u8();
        s.skin = r.i32();
        s.fade_min = r.f32();
        s.fade_max = r.f32();
        s.lighting_origin = vec3(r);
        if (s.model >= out.models.size()) {
            r.fail("static prop references missing model");
        }
        out.props.push_back(s);
    }
    return out;
}

std::vector<std::byte> write_static_prop_lump(const BspStaticPropLump& lump) {
    std::vector<std::byte> out;
    put_u32(out, static_cast<std::uint32_t>(lump.models.size()));
    for (const std::string& name : lump.models) {
        const std::size_t at = out.size();
        out.resize(at + kNameSize, std::byte{0});
        std::memcpy(out.data() + at, name.data(), std::min(name.size(), kNameSize - 1));
    }
    put_u32(out, static_cast<std::uint32_t>(lump.leaves.size()));
    for (const std::uint16_t leaf : lump.leaves) {
        put_u16(out, leaf);
    }
    put_u32(out, static_cast<std::uint32_t>(lump.props.size()));
    for (const BspStaticProp& s : lump.props) {
        put_vec3(out, s.origin);
        put_vec3(out, s.angles);
        put_u16(out, s.model);
        put_u16(out, s.first_leaf);
        put_u16(out, s.leaf_count);
        out.push_back(static_cast<std::byte>(s.solid));
        out.push_back(static_cast<std::byte>(s.flags));
        put_u32(out, static_cast<std::uint32_t>(s.skin));
        put_f32(out, s.fade_min);
        put_f32(out, s.fade_max);
        put_vec3(out, s.lighting_origin);
    }
    return out;
}

BspEntityPairs static_prop_pairs(const BspStaticProp& prop, std::string_view model) {
    BspEntityPairs out;
    out.emplace_back("classname", std::string(kStaticPropClass));
    out.emplace_back("model", std::string(model));
    out.emplace_back("origin", vec3_text(prop.origin));
    out.emplace_back("angles", vec3_text(prop.angles));
    out.emplace_back("skin", std::to_string(prop.skin));
    out.emplace_back("solid", std::to_string(prop.solid));
    out.emplace_back("disableshadows", prop.flags & kNoShadow ? "1" : "0");
    out.emplace_back("fademindist", number_text(prop.fade_min));
    out.emplace_back("fademaxdist", number_text(prop.fade_max));
    if (prop.flags & kLightingOrigin) {
        out.emplace_back("lightingorigin", vec3_text(prop.lighting_origin));
    }
    return out;
}

std::string bsp_static_prop_text(std::span<const std::byte> bsp) {
    const BspLumps lumps = read_bsp_lumps(bsp);
    const BspLumps::GamePart* part = lumps.game_part(kStaticPropPart);
    if (!part) {
        return {};
    }
    if (part->version != 4) {
        throw FormatError("BSP: unsupported static prop version " + std::to_string(part->version));
    }
    const BspStaticPropLump lump = parse_static_prop_lump(part->bytes);
    std::string out;
    for (const Place& place : places_of(lump.props.size(), lumps.game_part(kStaticPlacesPart))) {
        if (!place.prop) {
            out += "{\n}\n";
            continue;
        }
        const BspStaticProp& prop = lump.props[*place.prop];
        BspEntityPairs pairs = static_prop_pairs(prop, lump.models[prop.model]);
        if (!place.name.empty()) {
            pairs.emplace_back(std::string(kEntityIdKey), place.name);
        }
        out += block_text(pairs);
    }
    return out;
}

std::vector<std::string> static_prop_problems(std::string_view text) {
    std::vector<std::string> out;
    const std::vector<BspEntityPairs> blocks = parse_bsp_entity_pairs(text);
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (blocks[i].empty()) {
            continue;
        }
        BspStaticProp prop;
        std::string model;
        if (const auto problem = read_prop(blocks[i], prop, model)) {
            out.push_back(place_name(i, blocks[i]) + ": " + *problem);
        }
    }
    return out;
}

StaticPropsWritten with_bsp_static_props(std::span<const std::byte> bsp, std::string_view text, const ModelBox& box) {
    StaticPropsWritten out;
    BspLumps lumps = read_bsp_lumps(bsp);
    if (!lumps.lumps[bsp_lump::GameLump].bytes.empty()) {
        throw FormatError("BSP: its game lump cannot be taken apart");
    }
    BspStaticPropLump old;
    if (const BspLumps::GamePart* part = lumps.game_part(kStaticPropPart)) {
        if (part->version != 4) {
            throw FormatError("BSP: unsupported static prop version " + std::to_string(part->version));
        }
        old = parse_static_prop_lump(part->bytes);
    }
    const std::vector<Place> places = places_of(old.props.size(), lumps.game_part(kStaticPlacesPart));
    const std::vector<BspEntityPairs> blocks = parse_bsp_entity_pairs(text);

    BspStaticPropLump now;
    now.models = old.models;
    std::vector<std::string> keys; // The models' names as they are compared.
    for (const std::string& m : now.models) {
        keys.push_back(normalize_game_path(m));
    }
    const auto model_of = [&](const std::string& name) -> std::optional<std::uint16_t> {
        const std::string key = normalize_game_path(name);
        if (const auto it = std::find(keys.begin(), keys.end(), key); it != keys.end()) {
            return static_cast<std::uint16_t>(it - keys.begin());
        }
        if (now.models.size() >= 0xffff) {
            return std::nullopt;
        }
        now.models.push_back(name);
        keys.push_back(key);
        return static_cast<std::uint16_t>(now.models.size() - 1);
    };
    // The map itself, for the leaves of those that are not where they were.
    std::optional<BspFile> parsed;
    std::map<std::string, std::optional<std::array<Vec3, 2>>> boxes;
    const auto box_of = [&](const BspStaticProp& prop, const std::string& model) {
        auto [it, fresh] = boxes.try_emplace(normalize_game_path(model));
        if (fresh && box) {
            it->second = box(it->first);
        }
        return world_box(it->second.value_or(std::array{Vec3{-16, -16, -16}, Vec3{16, 16, 16}}), prop.origin, prop.angles);
    };
    std::vector<std::array<Vec3, 2>> changes;
    std::string places_text;
    bool places_changed = false;

    const std::size_t count = std::max(places.size(), blocks.size());
    for (std::size_t place = 0; place < count; ++place) {
        const BspStaticProp* was = place < places.size() && places[place].prop ? &old.props[*places[place].prop] : nullptr;
        const std::string was_name = place < places.size() ? places[place].name : std::string();
        static const BspEntityPairs kNone;
        const BspEntityPairs& block = place < blocks.size() ? blocks[place] : kNone;
        const auto keep = [&](const BspStaticProp& kept, const std::string& name) {
            BspStaticProp prop = kept;
            const std::size_t first = now.leaves.size();
            now.leaves.insert(now.leaves.end(), old.leaves.begin() + std::min<std::size_t>(kept.first_leaf, old.leaves.size()),
                              old.leaves.begin() + std::min<std::size_t>(std::size_t{kept.first_leaf} + kept.leaf_count, old.leaves.size()));
            prop.first_leaf = static_cast<std::uint16_t>(first);
            prop.leaf_count = static_cast<std::uint16_t>(now.leaves.size() - first);
            now.props.push_back(prop);
            if (!name.empty()) {
                places_text += "name " + std::to_string(place) + " " + name + "\n";
            }
        };
        const auto gone = [&] {
            places_text += "gone " + std::to_string(place) + "\n";
            places_changed = places_changed || was != nullptr;
        };
        if (block.empty()) {
            if (was) {
                ++out.removed;
                if (was->solid != 0) {
                    changes.push_back(box_of(*was, old.models[was->model]));
                }
            }
            gone();
            continue;
        }
        const std::string name(value_of(block, kEntityIdKey));
        places_changed = places_changed || name != was_name;
        BspStaticProp prop = was ? *was : BspStaticProp{};
        std::string model;
        if (read_prop(block, prop, model)) {
            // It cannot be made: as it was, or not there.
            if (was) {
                keep(*was, was_name);
            } else {
                gone();
            }
            continue;
        }
        // (Its own entry if it still names that: a map's list may name a model twice.)
        const auto index = was && normalize_game_path(model) == keys[was->model] ? std::optional(was->model) : model_of(model);
        if (!index) {
            if (was) {
                keep(*was, was_name);
            } else {
                gone();
            }
            continue;
        }
        prop.model = *index;
        if (was && prop.model == was->model && same_prop(prop, *was)) {
            keep(*was, name);
            continue;
        }
        ++(was ? out.changed : out.added);
        // What is solid there is not as it was.
        const bool moved = !was || prop.model != was->model || prop.solid != was->solid || prop.origin != was->origin ||
                           prop.angles != was->angles;
        const std::array<Vec3, 2> where = box_of(prop, model);
        if (moved) {
            if (was && was->solid != 0) {
                changes.push_back(box_of(*was, old.models[was->model]));
            }
            if (prop.solid != 0) {
                changes.push_back(where);
            }
        }
        if (was && !moved) {
            keep(prop, name); // Where it was: its leaves are those it had.
            continue;
        }
        if (!parsed) {
            parsed = parse_bsp(bsp);
        }
        const std::size_t first = now.leaves.size();
        if (!parsed->models.empty() && !parsed->nodes.empty() && !parsed->leafs.empty()) {
            for (const std::uint32_t leaf : leaves_in_box(*parsed, where[0], where[1])) {
                if (now.leaves.size() < 0xffff && leaf <= 0xffff) {
                    now.leaves.push_back(static_cast<std::uint16_t>(leaf));
                }
            }
        }
        prop.first_leaf = static_cast<std::uint16_t>(first);
        prop.leaf_count = static_cast<std::uint16_t>(now.leaves.size() - first);
        now.props.push_back(prop);
        if (!name.empty()) {
            places_text += "name " + std::to_string(place) + " " + name + "\n";
        }
    }

    if (out.changed == 0 && out.added == 0 && out.removed == 0 && !places_changed) {
        out.bsp.assign(bsp.begin(), bsp.end());
        return out;
    }
    lumps.make_game_part(kStaticPropPart, 4).bytes = write_static_prop_lump(now);
    if (places_text.empty()) {
        lumps.remove_game_part(kStaticPlacesPart);
    } else {
        const auto* bytes = reinterpret_cast<const std::byte*>(places_text.data());
        lumps.make_game_part(kStaticPlacesPart, 1).bytes.assign(bytes, bytes + places_text.size());
    }
    if (!changes.empty()) {
        // Behind those the file has already (another's changes, made before).
        std::vector<std::byte>& part = lumps.make_game_part(kMapChangesPart, 1).bytes;
        const std::uint32_t had = part.size() >= 4 ? detail::load_u32(part.data()) : 0;
        std::vector<std::byte> boxes_now(part.begin() + std::min<std::size_t>(part.size(), 4), part.end());
        boxes_now.resize(std::min<std::size_t>(boxes_now.size(), std::size_t{had} * 24));
        for (const auto& b : changes) {
            put_vec3(boxes_now, b[0]);
            put_vec3(boxes_now, b[1]);
        }
        part.clear();
        put_u32(part, static_cast<std::uint32_t>(boxes_now.size() / 24));
        part.insert(part.end(), boxes_now.begin(), boxes_now.end());
    }
    out.bsp = write_bsp_lumps(lumps);
    return out;
}

} // namespace openbl::formats
