#include "openbl/particles/particle_system.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace openbl::particles {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kForever = std::numeric_limits<float>::infinity();
constexpr float kMaxStep = 1.0f / 30.0f;

constexpr std::array<const char*, static_cast<std::size_t>(Key::Count)> kKeyNames{
    "size", "width", "height", "rotation", "color", "red", "green", "blue", "mask", "movealign",
    "x_speed", "y_speed", "z_speed", "elevation_speed", "radius_speed", "theta_speed", "phi_speed", "parent_speed",
    "refract"};
constexpr std::array<const char*, static_cast<std::size_t>(SpawnKey::Count)> kSpawnKeyNames{
    "x", "y", "z", "elevation", "radius", "theta", "phi", "red", "green", "blue", "color", "mask", "size", "width",
    "height", "rotation", "timescale", "rate", "burst"};

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

const std::string* text_ptr(const formats::ParticleBlock& b, std::string_view key) {
    for (const auto& [k, v] : b.values) {
        if (formats::iequals(k, key)) {
            return &v;
        }
    }
    return nullptr;
}

float at0(const Curve& c, float fallback, float pick = 0.5f) {
    return c ? c->at(0.0f, 1.0f, pick) : fallback;
}

// Whether every key's time lies in the particle's `frames`. The original's
// parser refuses a curve with one that does not, whole (engine.dll
// 0x200c9736), and the property keeps its default: two shipped curves,
// flameblur's and flametrailup2's `z_speed` with a key at frame 70 of 60, so
// those flames do not rise.
bool keys_fit(const formats::ParticleCurve& curve, float frames) {
    for (const formats::ParticleKey& key : curve.keys) {
        if (key.time) {
            const float t = *key.time / frames;
            if (t > 1.0f || t < -1.0f) {
                return false;
            }
        }
    }
    return true;
}

// Where a particle is in its curves: keys without times are spread over
// `frames`, and a looping particle goes through them again and again.
template <typename P>
float curve_age(const P& p) {
    return p.loop ? std::fmod(p.age, p.key_frames) : p.age;
}

// What a particle reads one of its curves with: a seed of the particle, the
// property and, for a curve of several keys in a looping particle, the pass.
// A curve of one key is drawn at birth and not again (the original keeps
// those apart and starts a new pass past them, engine.dll 0x200ce415).
template <typename P>
formats::ParticleDraws draws(const P& p, const formats::ParticleCurve& curve, std::uint32_t property, bool angle) {
    formats::ParticleDraws d;
    const std::uint32_t pass =
        p.loop && curve.keys.size() > 1 ? static_cast<std::uint32_t>(p.age / std::max(p.key_frames, 1e-6f)) : 0;
    d.seed = static_cast<std::uint32_t>(p.id) * 0x9e3779b1u ^ (property + 1) * 0x85ebca6bu ^ (pass + 1) * 0xc2b2ae35u;
    d.loops = p.loop;
    d.angle = angle;
    return d;
}

} // namespace

std::string ParticleLibrary::path_of(std::string_view name) {
    // Some definitions quote names with cp1252 curly quotes (0x93, 0x94),
    // which the parser keeps as part of the name.
    while (!name.empty() && static_cast<unsigned char>(name.front()) >= 0x80) {
        name.remove_prefix(1);
    }
    while (!name.empty() && static_cast<unsigned char>(name.back()) >= 0x80) {
        name.remove_suffix(1);
    }
    std::string n = lower(name);
    std::replace(n.begin(), n.end(), '\\', '/');
    if (n.starts_with("particles/")) {
        n.erase(0, 10);
    }
    if (n.ends_with(".txt")) {
        n.resize(n.size() - 4);
    }
    return "particles/" + n + ".txt";
}

void ParticleLibrary::define(std::string_view name, std::string text) {
    defined_.try_emplace(path_of(name), std::move(text));
}

const Definition* ParticleLibrary::find(std::string_view name) {
    const std::string path = path_of(name);
    if (auto it = entries_.find(path); it != entries_.end()) {
        return it->second.definition.get();
    }
    // Insert first, so definitions that spawn themselves resolve to this entry.
    Entry& entry = entries_[path];
    const auto made = defined_.find(path);
    auto text = made != defined_.end() ? std::optional<std::string>(made->second) : reader_(path);
    if (!text) {
        return nullptr;
    }
    entry.file = std::make_unique<formats::ParticleFile>(formats::parse_particle(*text));
    entry.definition = std::make_unique<Definition>();
    Definition& def = *entry.definition;
    const formats::ParticleBlock& block = entry.file->root;
    def.block = &block;
    for (std::size_t k = 0; k < kKeyNames.size(); ++k) {
        def.curves[k] = block.curve(kKeyNames[k]);
    }
    def.fps = block.curve("fps");
    def.frames = block.curve("frames");
    const float frames = std::max(at0(def.frames, std::max(at0(def.fps, 30.0f), 1.0f)), 1.0f);
    for (Curve& curve : def.curves) {
        if (curve && !keys_fit(*curve, frames)) {
            curve.reset();
        }
    }
    def.min_frames = block.curve("min_frames");
    def.max_frames = block.curve("max_frames");
    def.loop = block.curve("loop");
    def.sprite = text_ptr(block, "sprite");
    def.normal = text_ptr(block, "normal");
    def.precipitation = at0(block.curve("precipitation"), 0.0f) != 0;
    def.depth_offset = at0(block.curve("depth_offset"), 0.0f);
    def.flat = at0(block.curve("flat"), 0.0f) != 0;
    for (const auto& child : block.children) {
        if (!formats::iequals(child.name, "spawn")) {
            continue;
        }
        SpawnDefinition spawn;
        for (std::size_t k = 0; k < kSpawnKeyNames.size(); ++k) {
            spawn.curves[k] = child.curve(kSpawnKeyNames[k]);
            if (spawn.curves[k] && !keys_fit(*spawn.curves[k], frames)) {
                spawn.curves[k].reset();
            }
        }
        def.spawns.push_back(std::move(spawn));
    }
    // Children last (they may refer back to this definition).
    std::size_t s = 0;
    for (const auto& child : block.children) {
        if (formats::iequals(child.name, "spawn")) {
            def.spawns[s++].particle = find(child.text("particle"));
        } else if (formats::iequals(child.name, "collide")) {
            // Its `spawn` and `decal` blocks name the particles started where
            // this one lands. `self` (bounce, friction, gravity) and real
            // decals (vdecal_first/last) are not handled yet.
            def.collides = true;
            for (const auto& c : child.children) {
                // A real decal instead of a particle (one or the other in a
                // declaration: "Can't load a particle and a vdecal in the
                // same decal declaration", 0x200c88a1).
                if (formats::iequals(c.name, "decal")) {
                    const std::string first(c.text("vdecal_first"));
                    if (!first.empty()) {
                        const std::string last(c.text("vdecal_last"));
                        def.collide_vdecals = decal_range(first, last.empty() ? first : last);
                        continue;
                    }
                }
                const std::string_view particle = c.text("particle");
                if (particle.empty()) {
                    continue;
                }
                if (formats::iequals(c.name, "spawn")) {
                    def.collide_spawn = find(particle);
                } else if (formats::iequals(c.name, "decal")) {
                    def.collide_decal = find(particle);
                }
            }
        }
    }
    return &def;
}

ParticleSystem::ParticleSystem(ParticleLibrary& library, std::string_view definition, const Vec3& origin,
                               std::uint32_t seed, const Vec3& angles)
    : library_(library), origin_(origin), rng_(seed) {
    // Source angles: yaw about z, then pitch about y (down positive), then roll about x.
    const float p = angles[0] * kPi / 180.0f, y = angles[1] * kPi / 180.0f, r = angles[2] * kPi / 180.0f;
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(r), cr = std::cos(r);
    axes_[0] = {cp * cy, cp * sy, -sp};
    axes_[1] = {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp};
    axes_[2] = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
    root_ = library_.find(definition);
    if (root_) {
        spawn(*root_, nullptr, nullptr);
    }
}

void ParticleSystem::set_placement(const SystemPlacement& placement, const ParticleWorld* world) {
    placement_ = placement;
    world_ = world;
    if (placement.axes) {
        axes_ = *placement.axes;
    }
    for (Particle& p : particles_) {
        if (p.parent_id == 0) {
            p.size_scale = placement.root_size;
        }
    }
}

void ParticleSystem::stop_emitting() {
    // Each looping node's loop flag (4) becomes the stopped flag (0x200),
    // which keeps it from spawning (0x200cd91c); not looping, it ends at its
    // frames, a second without them (0x200ce380).
    stopped_ = true;
    for (Particle& p : particles_) {
        if (p.loop) {
            p.loop = false;
            p.stopped = true;
            p.lifetime = p.key_frames;
        }
    }
}

Vec3 ParticleSystem::along_segments(float distance) const {
    // As client.dll's spawn callback walks them (0x100b15c0): the last
    // segment takes what is left.
    const auto& segs = placement_.segments;
    for (std::size_t i = 0; i < segs.size(); ++i) {
        const auto& [a, b] = segs[i];
        const float length = std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
        if (distance <= length || i + 1 == segs.size()) {
            const float t = length > 0 ? std::min(distance / length, 1.0f) : 0.0f;
            return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
        }
        distance -= length;
    }
    return origin_;
}

void ParticleSystem::move_to(const Vec3& origin) {
    origin_ = origin;
    for (Particle& p : particles_) {
        if (!p.parent_id) {
            p.anchor = origin;
        }
    }
}

float volume_rate(const std::array<Vec3, 2>& box) {
    const float volume = (box[1][0] - box[0][0]) * (box[1][1] - box[0][1]) * (box[1][2] - box[0][2]);
    return std::clamp(std::abs(volume) / (128.0f * 128.0f * 128.0f), 0.01f, 100.0f);
}

ParticleSystem::Particle* ParticleSystem::spawn(const Definition& def, const Particle* parent,
                                                const SpawnDefinition* spawn) {
    if (particles_.size() >= (placement_.player_box ? kMaxParticlesInPlayerBox : kMaxParticlesPerSystem)) {
        // Full: the oldest that would never end makes room, so what comes and
        // goes keeps coming (Rain_Box_emitter's RainMist loops for ever, and
        // filled the effect until no drop fell). OpenBL's, as the limit is.
        const auto old = std::find_if(particles_.begin(), particles_.end(),
                                      [](const Particle& p) { return p.alive && p.loop && p.parent_id != 0; });
        if (old == particles_.end()) {
            return nullptr;
        }
        old->alive = false;
    }
    // Where the root's children start: anywhere in a func_particle's volume,
    // or, for precipitation, under open sky in a box around the viewer.
    std::optional<Vec3> start;
    std::optional<float> along;
    float floor_z = -std::numeric_limits<float>::infinity();
    if (spawn && parent && parent->parent_id == 0) {
        if (placement_.volume) {
            const auto& [lo, hi] = *placement_.volume;
            start = Vec3{uniform(lo[0], hi[0]), uniform(lo[1], hi[1]), uniform(lo[2], hi[2])};
        } else if (placement_.area) {
            const auto& [corner, u, v] = *placement_.area;
            const float a = uniform(0.0f, 1.0f), b = uniform(0.0f, 1.0f);
            start = Vec3{corner[0] + u[0] * a + v[0] * b, corner[1] + u[1] * a + v[1] * b,
                         corner[2] + u[2] * a + v[2] * b};
        } else if (!placement_.segments.empty()) {
            float total = 0;
            for (const auto& [a, b] : placement_.segments) {
                total += std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
            }
            along = uniform(0.0f, total);
            start = along_segments(*along);
        } else if (placement_.precipitation_bounds > 0 && (def.precipitation || placement_.player_box)) {
            const float b = placement_.precipitation_bounds;
            start = Vec3{viewer_[0] + uniform(-b, b), viewer_[1] + uniform(-b, b),
                         viewer_[2] + uniform(placement_.player_box ? -b : 0.0f, b)};
            if (def.precipitation && world_ && world_->open_sky && !world_->open_sky(*start)) {
                return nullptr;
            }
            if (root_->precipitation && world_ && world_->outdoors && !world_->outdoors(*start)) {
                return nullptr;
            }
            // It falls until the first surface below.
            if (def.precipitation && world_ && world_->trace) {
                if (const auto hit = world_->trace(*start, {(*start)[0], (*start)[1], (*start)[2] - 4096.0f})) {
                    floor_z = hit->point[2];
                }
            }
        }
    }
    std::uniform_real_distribution<float> uniform(0.0f, 1.0f);
    Particle p;
    p.def = &def;
    p.id = next_id_++;
    p.pick = uniform(rng_);
    // Its own `fps`, else 30, never its parent's (engine.dll 0x200c8b10).
    p.fps = 30.0f;
    if (def.fps) {
        p.fps = std::max(def.fps->at(0, 1, p.pick), 1.0f);
    }
    // `frames` sets the span keys are spread over; the lifetime is `frames`, a
    // random length between `min_frames` (or `frames`) and `max_frames`, or
    // for ever when the particle loops. Without `frames` it is a second, the
    // particle's `fps` in frames (engine.dll 0x200c8b65), an effect's root
    // as any other (0x200ce3d3, 0x200cd91c): D_ObfuscateBroke_Emitter gives
    // off its haze for a second. Until 2027-01-02 OpenBL's roots lived on.
    p.loop = at0(def.loop, 0.0f) != 0;
    p.key_frames = def.frames ? std::max(def.frames->at(0, 1, uniform(rng_)), 1.0f) : p.fps;
    p.lifetime = p.key_frames;
    if (def.max_frames) {
        const float min_frames = at0(def.min_frames, -1.0f);
        const float lo = min_frames > 0 ? min_frames : p.key_frames;
        const float hi = std::max(at0(def.max_frames, lo), lo);
        p.lifetime = lo + (hi - lo) * uniform(rng_);
    }
    if (p.loop) {
        p.lifetime = kForever;
    }
    p.anchor = start ? *start : parent ? parent->position : origin_;
    p.along = along;
    p.along_last = p.anchor;
    p.floor_z = floor_z;
    if (parent) {
        p.parent_id = parent->id;
        p.parent_last = parent->position;
        p.outdoors_only = parent->parent_id == 0 && root_->precipitation;
    }
    if (spawn && parent) {
        // Placement around the parent: offsets along the system's axes plus
        // world-up `elevation`, and a spherical position.
        // Each value is drawn for this child between the range's two ends
        // as they are at the parent's age (engine.dll 0x200cdfe0 to
        // 0x200ce09a). Until 2026-12-27 OpenBL read the placement at the
        // parent's birth, so a `radius` of "0,0~50,0" never left 0, and
        // gave every child of one parent the same share of the other ranges.
        auto drawn = [&](SpawnKey key, float fallback) {
            return spawn_value(*parent, *spawn, key, fallback, uniform(rng_));
        };
        const float x = drawn(SpawnKey::X, 0), y = drawn(SpawnKey::Y, 0), z = drawn(SpawnKey::Z, 0);
        const Vec3 xyz = to_world({x, y, z});
        p.offset = {xyz[0], xyz[1], xyz[2] + drawn(SpawnKey::Elevation, 0)};
        p.radius = drawn(SpawnKey::Radius, 0);
        p.theta = drawn(SpawnKey::Theta, 0);
        p.phi = drawn(SpawnKey::Phi, 0);
        // The spawn block modulates its children (values at the parent's age).
        // What the parent itself was given does not reach them (engine.dll
        // 0x200cdfca): the placement scales the root's children only.
        const float red = drawn(SpawnKey::Red, 255), green = drawn(SpawnKey::Green, 255);
        p.rgb_scale = {red / 255, green / 255, drawn(SpawnKey::Blue, 255) / 255};
        p.color_scale = drawn(SpawnKey::Color, 255) / 255;
        if (parent->parent_id == 0) {
            p.color_scale *= placement_.color_scale;
        }
        p.mask_scale = drawn(SpawnKey::Mask, 255) / 255;
        p.size_scale = drawn(SpawnKey::Size, 1);
        if (parent->parent_id == 0) {
            p.mask_scale *= placement_.mask_scale;
            p.size_scale *= placement_.size_scale;
        }
        p.width_scale = drawn(SpawnKey::Width, 1);
        p.height_scale = drawn(SpawnKey::Height, 1);
        p.rotation_add = drawn(SpawnKey::Rotation, 0);
        // `timescale` quickens the children: their frames pass so many times
        // as fast (engine.dll 0x200cdfa0 multiplies the rate a particle ages
        // at, +0x20, by a draw between its ends). The game's own template
        // says the opposite ("2.0 would make them last twice as long"), and
        // until 2026-12-29 OpenBL went by that: a moth's wingbeats, 8 a
        // second at 8, lasted 8 s each and not an eighth of one.
        const float timescale = drawn(SpawnKey::Timescale, 1);
        if (timescale > 0) {
            p.fps *= timescale;
        }
    }
    p.emitters.resize(def.spawns.size());
    p.frame = axes_;
    // Position at spawn.
    const Vec3 dir = spherical(p);
    for (std::size_t k = 0; k < 3; ++k) {
        p.position[k] = p.anchor[k] + p.offset[k] + p.radius * dir[k];
    }
    if (placement_.feet_z && def.flat && parent && parent->parent_id == 0) {
        // Under the bone by this much at least, and so far over or under the
        // feet at most (a crouch brings the spine, and a ring, 20 units down).
        constexpr float kUnder = 20.0f, kOver = 12.0f, kBelow = 30.0f;
        const float z = p.position[2], feet = *placement_.feet_z;
        if (z < parent->position[2] - kUnder && z < feet + kOver && z > feet - kBelow) {
            p.ground_z = feet;
        }
    }
    particles_.push_back(std::move(p));
    return &particles_.back();
}

float ParticleSystem::value(const Particle& p, Key key, float fallback) const {
    const Curve& c = p.def->curve(key);
    if (!c) {
        return fallback;
    }
    return c->at(curve_age(p), p.key_frames, draws(p, *c, static_cast<std::uint32_t>(key), key == Key::Rotation));
}

float ParticleSystem::spawn_value(const Particle& parent, const SpawnDefinition& spawn, SpawnKey key, float fallback,
                                  float share) const {
    const Curve& c = spawn.curves[static_cast<std::size_t>(key)];
    if (!c) {
        return fallback;
    }
    // The spawn block's angles, by the original's table (engine.dll 0x201a84a8).
    const bool angle = key == SpawnKey::Rotation || key == SpawnKey::Theta || key == SpawnKey::Phi;
    return c->between(curve_age(parent), parent.key_frames, share, parent.loop, angle);
}

float ParticleSystem::spawn_rate(const Particle& parent, const SpawnDefinition& spawn, std::size_t index) const {
    const Curve& c = spawn.curves[static_cast<std::size_t>(SpawnKey::Rate)];
    if (!c) {
        return 0.0f;
    }
    // A property number past the particle's own, one for each spawn block.
    const std::uint32_t property = static_cast<std::uint32_t>(Key::Count) + static_cast<std::uint32_t>(index);
    return c->at(curve_age(parent), parent.key_frames, draws(parent, *c, property, false));
}

// The way `theta` (azimuth from forward towards left) and `phi`
// (elevation) point, in the particle's frame: cos(phi) (cos(theta) forward +
// sin(theta) left) + sin(phi) up (engine.dll 0x200cc960). With no angles the
// frame is the world's (the original's flag 0x1000, set by 0x200ceb40).
// OpenBL measured them in world axes until 2026-12-09, so an effect turned
// by its entity's yaw (the Ocean House's steam jets) pointed along world x.
Vec3 ParticleSystem::spherical(const Particle& p) {
    const float t = p.theta * kPi / 180.0f, ph = p.phi * kPi / 180.0f;
    const float f = std::cos(ph) * std::cos(t), l = std::cos(ph) * std::sin(t), u = std::sin(ph);
    Vec3 out{};
    for (std::size_t k = 0; k < 3; ++k) {
        out[k] = p.frame[0][k] * f + p.frame[1][k] * l + p.frame[2][k] * u;
    }
    return out;
}

Vec3 ParticleSystem::to_world(const Vec3& v) const {
    Vec3 out{};
    for (std::size_t k = 0; k < 3; ++k) {
        out[k] = axes_[0][k] * v[0] + axes_[1][k] * v[1] + axes_[2][k] * v[2];
    }
    return out;
}

void ParticleSystem::advance(float dt) {
    while (dt > 0) {
        const float h = std::min(dt, kMaxStep);
        step(h);
        dt -= h;
    }
}

void ParticleSystem::step(float dt) {
    time_ += dt;
    index_.clear();
    for (std::size_t i = 0; i < particles_.size(); ++i) {
        index_[particles_[i].id] = i;
    }
    const std::size_t count = particles_.size(); // Particles spawned this step start next step.
    for (std::size_t i = 0; i < count; ++i) {
        Particle& p = particles_[i];
        p.age += dt * p.fps;
        if (p.age >= p.lifetime) {
            // A root whose time is past gives off nothing more, but is swept
            // only with the last of its children (engine.dll 0x200cd8c8),
            // which follow it till then: the smoke of Cal's cigar.
            if (p.parent_id || std::none_of(particles_.begin(), particles_.end(), [&](const Particle& c) {
                    return c.alive && c.parent_id == p.id;
                })) {
                p.alive = false;
                continue;
            }
            p.over = p.stopped = true;
        }
        // An effect attached to the player follows the viewer.
        if (!p.parent_id && placement_.precipitation_bounds > 0) {
            p.anchor = viewer_;
        }
        // Follow the parent by `parent_speed` of its motion (1 unless
        // given: the engine's key table, engine.dll 0x201a849c, read into
        // each new node at 0x200ce2c1); a child of the root on the segments
        // follows its own point on them instead, whether the root lives or not.
        const Vec3 anchor_before = p.anchor;
        if (p.along && !placement_.segments.empty()) {
            const Vec3 now = along_segments(*p.along);
            const float follow = value(p, Key::ParentSpeed, 1.0f);
            for (std::size_t k = 0; k < 3; ++k) {
                p.anchor[k] += (now[k] - p.along_last[k]) * follow;
            }
            p.along_last = now;
        } else if (p.parent_id) {
            if (auto it = index_.find(p.parent_id); it != index_.end() && particles_[it->second].alive) {
                const Vec3& now = particles_[it->second].position;
                // Not following the root (ModelAttachmentNoFollow).
                // Nor the viewer, in the box round the player; rain does.
                const bool still = (!placement_.children_follow || (placement_.player_box && !p.def->precipitation)) &&
                                   particles_[it->second].parent_id == 0;
                const float follow = still ? 0.0f : value(p, Key::ParentSpeed, 1.0f);
                for (std::size_t k = 0; k < 3; ++k) {
                    p.anchor[k] += (now[k] - p.parent_last[k]) * follow;
                }
                p.parent_last = now;
            }
        }
        if (p.ground_z && placement_.feet_z && feet_last_) {
            *p.ground_z += (*placement_.feet_z - *feet_last_) * value(p, Key::ParentSpeed, 1.0f);
        }
        // Speeds are per second. x/y/z run along the system's axes; elevation is world up.
        const Vec3 v = to_world({value(p, Key::XSpeed, 0), value(p, Key::YSpeed, 0), value(p, Key::ZSpeed, 0)});
        p.offset[0] += v[0] * dt;
        p.offset[1] += v[1] * dt;
        p.offset[2] += (v[2] + value(p, Key::ElevationSpeed, 0)) * dt;
        p.radius += value(p, Key::RadiusSpeed, 0) * dt;
        p.theta += value(p, Key::ThetaSpeed, 0) * dt;
        p.phi += value(p, Key::PhiSpeed, 0) * dt;
        const Vec3 dir = spherical(p);
        Vec3 next{};
        for (std::size_t k = 0; k < 3; ++k) {
            next[k] = p.anchor[k] + p.offset[k] + p.radius * dir[k];
            p.velocity[k] = (next[k] - p.position[k]) / dt;
        }
        if (placement_.player_box && p.parent_id && !p.def->precipitation) {
            // Left behind by the box round the player: in again at its
            // other side.
            const float b = placement_.precipitation_bounds;
            for (std::size_t k = 0; k < 3 && b > 0; ++k) {
                const float over = std::round((next[k] - viewer_[k]) / (2 * b)) * 2 * b;
                next[k] -= over;
                p.anchor[k] -= over;
                p.position[k] -= over;
            }
        }
        if (p.def->precipitation && p.parent_id) {
            // Rain carried along with the viewer it follows (parent_speed)
            // lines up with its own fall, not with how the viewer moves:
            // OpenBL's (the original's movealign was not read). Following
            // a third-person camera as it swung laid the streaks flat.
            for (std::size_t k = 0; k < 3; ++k) {
                p.velocity[k] -= (p.anchor[k] - anchor_before[k]) / dt;
            }
        }
        // Out of the leaves where precipitation may be (indoors, in solid),
        // it ends, as engine.dll 0x200d3f10 kills it there: by the effect's
        // root, so a rain box (Rain_Box_emitter, its root unmarked) rains
        // wherever its brush is, whatever its drops say of themselves.
        if (p.outdoors_only && world_ && world_->outdoors && !world_->outdoors(next)) {
            p.alive = false;
            continue;
        }
        if (next[2] < p.floor_z) {
            p.alive = false;
            continue;
        }
        // Colliding particles end where they meet the world.
        if (p.def->collides && world_ && world_->trace) {
            if (const auto hit = world_->trace(p.position, next)) {
                p.alive = false;
                Particle landed = p; // spawn() may reallocate.
                landed.position = hit->point;
                if (landed.def->collide_spawn) {
                    spawn(*landed.def->collide_spawn, &landed, nullptr);
                }
                if (!landed.def->collide_vdecals.empty() && world_->decal) {
                    const auto& names = landed.def->collide_vdecals;
                    const std::size_t pick = std::uniform_int_distribution<std::size_t>(0, names.size() - 1)(rng_);
                    world_->decal(names[pick], hit->point, hit->normal);
                }
                if (landed.def->collide_decal) {
                    // Lifted off the surface, against z-fighting.
                    for (std::size_t k = 0; k < 3; ++k) {
                        landed.position[k] = hit->point[k] + hit->normal[k] * 0.5f;
                    }
                    if (Particle* decal = spawn(*landed.def->collide_decal, &landed, nullptr)) {
                        decal->flat_normal = hit->normal;
                    }
                }
                continue;
            }
        }
        p.position = next;

        // Children: a burst once, then `rate` per second while this particle lives.
        const Definition& def = *particles_[i].def;
        for (std::size_t e = 0; e < def.spawns.size() && !particles_[i].stopped; ++e) {
            const SpawnDefinition& sd = def.spawns[e];
            if (!sd.particle) {
                continue;
            }
            Emitter& em = particles_[i].emitters[e];
            int n = 0;
            if (!em.burst_done) {
                const Curve& burst = sd.curves[static_cast<std::size_t>(SpawnKey::Burst)];
                if (burst) {
                    const float pick = static_cast<float>((particles_[i].id * 7919 + e) % 1000) / 1000.0f;
                    n += static_cast<int>(std::lround(burst->at(0.0f, 1.0f, pick)));
                }
                em.burst_done = true;
            }
            if (sd.curves[static_cast<std::size_t>(SpawnKey::Rate)]) {
                const float scale =
                    particles_[i].parent_id == 0 ? placement_.rate_scale * placement_.volume_rate : 1.0f;
                em.accumulator += std::max(spawn_rate(particles_[i], sd, e), 0.0f) * scale * dt;
                const int whole = static_cast<int>(em.accumulator);
                em.accumulator -= static_cast<float>(whole);
                n += whole;
            }
            if (n > 0) {
                // spawn() may reallocate; copy what it needs from the parent first.
                const Particle parent = particles_[i];
                for (int k = 0; k < n; ++k) {
                    spawn(*sd.particle, &parent, &sd);
                }
            }
        }
    }
    feet_last_ = placement_.feet_z;
    std::erase_if(particles_, [](const Particle& p) { return !p.alive; });
}

void ParticleSystem::collect(std::vector<ParticleQuad>& out) const {
    for (const Particle& p : particles_) {
        const std::string* sprite = p.def->sprite;
        if (!sprite || sprite->empty() || p.over) {
            continue;
        }
        ParticleQuad q;
        q.position = p.position;
        if (p.ground_z) {
            q.position[2] = *p.ground_z + 1.0f; // Over the floor, clear of it.
        }
        const float size = value(p, Key::Size, 1.0f) * p.size_scale;
        q.width = size * value(p, Key::Width, 1.0f) * p.width_scale;
        q.height = size * value(p, Key::Height, 1.0f) * p.height_scale;
        q.rotation = value(p, Key::Rotation, 0.0f) + p.rotation_add;
        const float strength = value(p, Key::Color, 255.0f) / 255.0f * p.color_scale;
        // The vertex colour is bytes, rounded down and clamped (engine.dll
        // 0x200d0690, 0x200d0759, 0x200d1a7f). Over 255 a particle keeps its
        // brightness as it fades; and the faint sprites of a dense cloud lose
        // enough to the rounding to show.
        const auto byte = [](float v) {
            return std::floor(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.001f) / 255.0f;
        };
        const auto channel = [&](Key key, float scale) {
            return byte(value(p, key, 255.0f) / 255.0f * strength * scale);
        };
        q.color = {channel(Key::Red, p.rgb_scale[0]), channel(Key::Green, p.rgb_scale[1]),
                   channel(Key::Blue, p.rgb_scale[2])};
        q.mask = byte(value(p, Key::Mask, 0.0f) / 255.0f * p.mask_scale);
        q.align = value(p, Key::MoveAlign, 0.0f) != 0.0f;
        q.velocity = p.velocity;
        q.normal = p.flat_normal;
        if (p.def->flat && q.normal == Vec3{}) {
            q.normal = to_world({0.0f, 0.0f, 1.0f});
        }
        q.sprite = sprite;
        // A particle refracts while its `refract` is over 0.01; under that
        // it is an ordinary sprite (engine.dll 0x200cef5c).
        if (p.def->normal && !p.def->normal->empty()) {
            const float refract = value(p, Key::Refract, 1.0f);
            if (std::fabs(refract) > Definition::kRefractLeast) {
                q.normal_map = p.def->normal;
                q.refract = refract;
            }
        }
        q.depth_offset = placement_.at_depth ? 0.0f : p.def->depth_offset;
        q.id = static_cast<std::uint32_t>(p.id);
        out.push_back(q);
    }
}

std::vector<std::string> decal_range(const std::string& first, const std::string& last) {
    if (first.size() == last.size() && !first.empty() &&
        formats::iequals(std::string_view(first).substr(0, first.size() - 1),
                         std::string_view(last).substr(0, last.size() - 1))) {
        const auto lo = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(first.back())));
        const auto hi = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(last.back())));
        if (std::isalpha(lo) && std::isalpha(hi) && lo <= hi) {
            std::vector<std::string> out;
            for (unsigned char c = lo; c <= hi; ++c) {
                out.push_back(first.substr(0, first.size() - 1) + static_cast<char>(c));
            }
            return out;
        }
    }
    if (formats::iequals(first, last)) {
        return {first};
    }
    return {first, last};
}

Vec3 toward_eye(const Vec3& at, const Vec3& eye, float depth_offset) {
    const Vec3 from{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float distance = std::sqrt(from[0] * from[0] + from[1] * from[1] + from[2] * from[2]);
    if (depth_offset == 0 || distance <= 0) {
        return at;
    }
    const float k = depth_offset / distance;
    return {at[0] - from[0] * k, at[1] - from[1] * k, at[2] - from[2] * k};
}

} // namespace openbl::particles
