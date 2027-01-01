#include "openbl/sim/entity.hpp"

#include "openbl/formats/path.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace openbl::sim {

bool iequals_same_length(std::string_view a, std::string_view b) {
    // ASCII's letters only, as the game's names are: the C library's
    // tolower goes through the locale, and names are compared for every
    // key read and every entity looked up.
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i] && lower(a[i]) != lower(b[i])) {
            return false;
        }
    }
    return true;
}

namespace {

// A key's tag: its length and its first and last letter, without case. Two
// keys that iequals calls the same have the same.
std::uint16_t key_tag(std::string_view key) {
    if (key.empty()) {
        return 0;
    }
    // (Bit 0x20 is a letter's case.)
    const auto letter = [](char c) { return static_cast<unsigned>(static_cast<unsigned char>(c) & 0x1f); };
    return static_cast<std::uint16_t>((key.size() & 0x3f) | letter(key.front()) << 6 | letter(key.back()) << 11);
}

} // namespace

Entity::Entity(EntityId id, formats::BspEntityPairs keyvalues) : id_(id), keyvalues_(std::move(keyvalues)) {
    key_tags_.reserve(keyvalues_.size());
    for (const auto& pair : keyvalues_) {
        key_tags_.push_back(key_tag(pair.first));
    }
    classname_ = std::string(value("classname"));
    targetname_ = std::string(value("targetname"));
    // StartHidden runs ScriptHide (0x100aafc8), and so does a func_brush's
    // StartDisabled (CFuncBrush::Spawn, 0x1013dea0, calls TurnOff, whose
    // worker is ScriptHide's, 0x100a8710).
    hidden_ = value("StartHidden") == "1" || (classname_ == "func_brush" && number("StartDisabled") != 0);
    script_hidden_ = hidden_;
    const std::string_view model = value("model");
    if (model.size() > 4 && iequals(model.substr(model.size() - 4), ".mdl")) {
        skin_ = static_cast<std::int32_t>(number("skin"));
        body_ = static_cast<std::int32_t>(number("body"));
    }
    for (const auto& [key, val] : keyvalues_) {
        // Outputs are named On...; math_counter's OutValue is the one that is not.
        if ((key.size() > 2 && (key[0] == 'O' || key[0] == 'o') && (key[1] == 'n' || key[1] == 'N')) ||
            iequals(key, "OutValue")) {
            if (auto output = formats::parse_entity_output(val)) {
                outputs_.push_back({key, std::move(*output)});
            }
        }
    }
}

std::string_view Entity::value(std::string_view key) const {
    const std::uint16_t tag = key_tag(key);
    for (std::size_t i = key_tags_.size(); i-- > 0;) {
        if (key_tags_[i] == tag && iequals(keyvalues_[i].first, key)) {
            return keyvalues_[i].second;
        }
    }
    return {};
}

void Entity::add_pair(std::string key, std::string value) {
    key_tags_.push_back(key_tag(key));
    keyvalues_.emplace_back(std::move(key), std::move(value));
}

void Entity::clear_pairs() {
    key_tags_.clear();
    keyvalues_.clear();
}

void Entity::set_value(std::string_view key, std::string value) {
    keyvalues_changed_ = true;
    origin_.reset();
    think_disabled_.reset();
    note_pose();
    if (iequals(key, "targetname")) {
        targetname_ = value;
    }
    for (auto it = keyvalues_.rbegin(); it != keyvalues_.rend(); ++it) {
        if (iequals(it->first, key)) {
            it->second = std::move(value);
            return;
        }
    }
    add_pair(std::string(key), std::move(value));
}

float Entity::number(std::string_view key, float fallback) const {
    const std::string text(value(key));
    if (text.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const float v = std::strtof(text.c_str(), &end);
    return end == text.c_str() ? fallback : v;
}

formats::Vec3 Entity::use_point() const {
    formats::Vec3 o = origin();
    if (talks()) {
        o[2] += 48.0f;
    }
    return o;
}

formats::Vec3 Entity::origin() const {
    // Read once (traces ask every solid entity for it).
    if (!origin_) {
        formats::Vec3 o{};
        const std::string text(value("origin"));
        std::sscanf(text.c_str(), "%f %f %f", &o[0], &o[1], &o[2]);
        origin_ = o;
    }
    return *origin_;
}

float Entity::yaw() const {
    formats::Vec3 angles{};
    const std::string text(value("angles"));
    std::sscanf(text.c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    if (!motion_) {
        return angles[1];
    }
    const auto& r = motion_->rotation;
    return angles[1] + std::atan2(r[3], r[0]) * 57.29577951308232f;
}

formats::Vec3 Entity::position() const {
    return motion_ ? motion_->apply(origin()) : origin();
}

void Entity::face(World& world, float yaw) {
    place(world, position(), yaw);
}

void Entity::place(World& world, const formats::Vec3& p, float yaw) {
    formats::Vec3 angles{};
    const std::string text(value("angles"));
    std::sscanf(text.c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    // The turn from the map's yaw, about the map origin, then carried to
    // where it is to stand.
    const float turn = (yaw - angles[1]) / 57.29577951308232f;
    const float c = std::cos(turn);
    const float s = std::sin(turn);
    const formats::Vec3 o = origin();
    Transform t;
    t.rotation = {c, -s, 0, s, c, 0, 0, 0, 1};
    t.translation = {p[0] - (c * o[0] - s * o[1]), p[1] - (s * o[0] + c * o[1]), p[2] - o[2]};
    set_motion(world, t);
    world.note_moved(id_); // An NPC moved may touch a trigger.
}

void Entity::set_motion(World& world, std::optional<Transform> motion) {
    motion_ = std::move(motion);
    note_pose();
    world.touch();
}

SavedFields saved_fields(const formats::SaveEntity& saved) {
    SavedFields out;
    for (const formats::SaveStruct& s : saved.data) {
        for (const formats::SaveRecord& r : s.fields) {
            out.emplace(r.name, &r);
        }
    }
    return out;
}

int saved_int(const SavedFields& fields, std::string_view name, int fallback) {
    const auto it = fields.find(name);
    if (it == fields.end()) {
        return fallback;
    }
    // Booleans are one byte.
    if (it->second->data.size() == 1) {
        return static_cast<int>(it->second->data[0]);
    }
    return it->second->as_int().value_or(fallback);
}

std::optional<formats::Vec3> saved_vec3(const SavedFields& fields, std::string_view name) {
    const auto it = fields.find(name);
    return it == fields.end() ? std::nullopt : it->second->as_vec3();
}

float saved_float(const SavedFields& fields, std::string_view name) {
    const auto it = fields.find(name);
    return it == fields.end() ? 0.0f : it->second->as_float().value_or(0.0f);
}

std::optional<float> saved_output_value(const SavedFields& fields, std::string_view name) {
    const auto it = fields.find(name);
    if (it == fields.end()) {
        return std::nullopt;
    }
    const std::vector<std::byte>& d = it->second->data;
    const auto u16 = [&](std::size_t at) {
        return static_cast<std::size_t>(std::to_integer<unsigned>(d[at]) | (std::to_integer<unsigned>(d[at + 1]) << 8));
    };
    const auto i32 = [&](std::size_t at) {
        std::uint32_t v = 0;
        for (int k = 3; k >= 0; --k) {
            v = (v << 8) | std::to_integer<std::uint32_t>(d[at + static_cast<std::size_t>(k)]);
        }
        return v;
    };
    // i32 count; {u16 4, u16 token, i32 type}; {u16 12, u16 token, i32, {u16 4, u16 token, value}}.
    if (d.size() < 32 || u16(4) != 4 || u16(12) != 12 || u16(20) != 4) {
        return std::nullopt;
    }
    const std::uint32_t type = i32(8), bits = i32(24);
    if (type == 5) {
        return static_cast<float>(static_cast<std::int32_t>(bits));
    }
    if (type != 1) {
        return std::nullopt;
    }
    float f = 0;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

namespace {

// Source's angles (pitch, yaw, roll) as a rotation, row-major: its columns
// are the forward, left and up axes (AngleMatrix).
std::array<float, 9> angle_matrix(const formats::Vec3& a) {
    const float k = 3.14159265358979f / 180.0f;
    const float sp = std::sin(a[0] * k), cp = std::cos(a[0] * k);
    const float sy = std::sin(a[1] * k), cy = std::cos(a[1] * k);
    const float sr = std::sin(a[2] * k), cr = std::cos(a[2] * k);
    return {cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy,
            cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy,
            -sp,     sr * cp,                cr * cp};
}

} // namespace

void Entity::restore(World& world, const SavedFields& saved) {
    // Where it is, as a motion from its map pose, unless a parent carries it.
    const auto at = saved_vec3(saved, "m_vecAbsOrigin");
    const auto turned = saved_vec3(saved, "m_angAbsRotation");
    if (at && saved_int(saved, "m_pMoveParent", -1) < 0) {
        formats::Vec3 map_angles{};
        const std::string text(value("angles"));
        if (text.empty()) {
            map_angles[1] = number("angle");
        } else {
            std::sscanf(text.c_str(), "%f %f %f", &map_angles[0], &map_angles[1], &map_angles[2]);
        }
        const formats::Vec3 o = origin();
        const formats::Vec3 a = turned.value_or(map_angles);
        float moved = 0;
        for (int k = 0; k < 3; ++k) {
            moved = std::max({moved, std::abs((*at)[k] - o[k]), std::abs(std::remainder(a[k] - map_angles[k], 360.0f))});
        }
        if (moved > 0.05f) {
            const auto now = angle_matrix(a);
            const auto then = angle_matrix(map_angles);
            Transform t;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    // now * then^T
                    t.rotation[i * 3 + j] = now[i * 3] * then[j * 3] + now[i * 3 + 1] * then[j * 3 + 1] +
                                            now[i * 3 + 2] * then[j * 3 + 2];
                }
            }
            const formats::Vec3 ro = Transform{t.rotation, {}}.apply(o);
            t.translation = {(*at)[0] - ro[0], (*at)[1] - ro[1], (*at)[2] - ro[2]};
            set_motion(world, t);
        }
    }
    if (const auto it = saved.find("m_iName"); it != saved.end()) {
        if (const std::string name = it->second->as_string(); !iequals(name, targetname())) {
            set_value("targetname", name);
        }
    }
    const bool hidden = saved_int(saved, "m_bScriptHidden") != 0;
    script_hidden_ = hidden;
    if (hidden != hidden_) {
        set_hidden(hidden);
        world.touch();
    }
    // Its sounds (CBaseEntity's datadesc, 0x100a22f0): unheard, and the name
    // of what they come from (the handle beside it is found again by it).
    fake_silence_ = saved_int(saved, "m_bFakeSilence") != 0;
    if (const auto it = saved.find("m_iszScriptedSoundOverrideEnt"); it != saved.end()) {
        sound_override_ = it->second->as_string();
    }
}

namespace {

// A connection's fields, joined by unit separators (the file encodes them).
constexpr char kSep = '\x1f';

std::string join_output(const std::string& output, const formats::EntityOutput& o) {
    char numbers[64];
    std::snprintf(numbers, sizeof(numbers), "%.9g%c%d", o.delay, kSep, o.times);
    return output + kSep + o.target + kSep + o.input + kSep + o.parameter + kSep + numbers + kSep + o.python;
}

std::vector<std::string> split(std::string_view text, char sep) {
    std::vector<std::string> out(1);
    for (const char c : text) {
        if (c == sep) {
            out.emplace_back();
        } else {
            out.back() += c;
        }
    }
    return out;
}

} // namespace

void Entity::show(World& world, bool shown, bool script) {
    if (shown) {
        ++unhides_;
        script_hidden_ = false;
    } else if (script) {
        script_hidden_ = true;
    }
    if (hidden_ == shown) {
        hidden_ = !shown;
        world.touch();
        if (shown) {
            world.note_moved(id_); // Shown, an NPC touches what it stands in.
            world.settle_item(id_); // And an item high in the air falls.
        }
    }
}

void Entity::save_state(formats::KvNode& out) const {
    if (hidden_ != initial_hidden_) {
        formats::add_value(out, "hidden", hidden_ ? "1" : "0");
    }
    if (script_hidden_ != initial_script_hidden_) {
        formats::add_value(out, "script_hidden", script_hidden_ ? "1" : "0");
    }
    if (removed_) {
        formats::add_value(out, "removed", "1");
    }
    if (fake_silence_) {
        formats::add_value(out, "fake_silence", "1");
    }
    if (!sound_override_.empty()) {
        formats::add_value(out, "sound_override", sound_override_);
    }
    if (!spawned_) {
        formats::add_value(out, "unspawned", "1");
    }
    if (skin_ != initial_skin_) {
        formats::add_number(out, "skin", skin_);
    }
    if (body_ != initial_body_) {
        formats::add_number(out, "body", body_);
    }
    if (motion_) {
        std::string text;
        for (const float f : motion_->rotation) {
            char n[24];
            std::snprintf(n, sizeof(n), "%.9g ", f);
            text += n;
        }
        for (const float f : motion_->translation) {
            char n[24];
            std::snprintf(n, sizeof(n), "%.9g ", f);
            text += n;
        }
        text.pop_back();
        formats::add_value(out, "motion", text);
    }
    if (next_think_) {
        formats::add_number(out, "next_think", *next_think_);
    }
    if (animation_) {
        formats::KvNode& a = formats::add_block(out, "animation");
        formats::add_value(a, "sequence", animation_->sequence);
        formats::add_number(a, "started", animation_->started);
        formats::add_number(a, "seconds", animation_->seconds);
        formats::add_value(a, "then", animation_->then);
        if (animation_->loops) {
            formats::add_value(a, "loops", "1");
        }
        if (animation_->held >= 0) {
            formats::add_number(a, "held", animation_->held);
        }
    }
    if (keyvalues_changed_) {
        formats::KvNode& kv = formats::add_block(out, "keyvalues");
        for (const auto& [key, val] : keyvalues_) {
            formats::add_value(kv, key, val);
        }
    }
    if (outputs_changed_) {
        formats::KvNode& outputs = formats::add_block(out, "outputs");
        for (const Connection& c : outputs_) {
            formats::add_value(outputs, "connection", join_output(c.output, c.target));
        }
    }
}

void Entity::load_state(World& world, const formats::KvNode& in) {
    if (const formats::KvNode* kv = formats::block_of(in, "keyvalues")) {
        clear_pairs();
        for (const formats::KvNode& pair : kv->children) {
            add_pair(pair.key, pair.value);
        }
        targetname_ = std::string(value("targetname"));
        keyvalues_changed_ = true;
        origin_.reset();
        think_disabled_.reset();
        note_pose();
    }
    if (const formats::KvNode* outputs = formats::block_of(in, "outputs")) {
        outputs_.clear();
        for (const formats::KvNode& c : outputs->children) {
            const auto f = split(c.value, kSep);
            if (f.size() < 7) {
                continue;
            }
            formats::EntityOutput o;
            o.target = f[1];
            o.input = f[2];
            o.parameter = f[3];
            o.delay = std::strtof(f[4].c_str(), nullptr);
            o.times = static_cast<int>(std::strtol(f[5].c_str(), nullptr, 10));
            o.python = f[6];
            outputs_.push_back({f[0], std::move(o)});
        }
        outputs_changed_ = true;
    }
    if (const std::string_view hidden = formats::value_of(in, "hidden"); !hidden.empty()) {
        hidden_ = hidden == "1";
    }
    if (const std::string_view hidden = formats::value_of(in, "script_hidden"); !hidden.empty()) {
        script_hidden_ = hidden == "1";
    }
    script_hidden_ = script_hidden_ && hidden_; // Saves made before it was kept: shown, not refusing.
    fake_silence_ = formats::value_of(in, "fake_silence") == "1";
    sound_override_ = std::string(formats::value_of(in, "sound_override"));
    skin_ = static_cast<std::int32_t>(formats::number_of(in, "skin", skin_));
    body_ = static_cast<std::int32_t>(formats::number_of(in, "body", body_));
    motion_.reset();
    if (const std::string text(formats::value_of(in, "motion")); !text.empty()) {
        Transform t;
        std::array<float, 12> v{};
        std::sscanf(text.c_str(), "%f %f %f %f %f %f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                    &v[6], &v[7], &v[8], &v[9], &v[10], &v[11]);
        std::copy(v.begin(), v.begin() + 9, t.rotation.begin());
        t.translation = {v[9], v[10], v[11]};
        motion_ = t;
    }
    note_pose();
    next_think_.reset();
    if (!formats::value_of(in, "next_think").empty()) {
        next_think_ = formats::number_of(in, "next_think");
    }
    animation_.reset();
    if (const formats::KvNode* a = formats::block_of(in, "animation")) {
        animation_ = Animation{std::string(formats::value_of(*a, "sequence")),
                               formats::number_of(*a, "started"),
                               static_cast<float>(formats::number_of(*a, "seconds")),
                               std::string(formats::value_of(*a, "then")),
                               formats::value_of(*a, "loops") == "1",
                               formats::number_of(*a, "held", -1)};
    }
    if (formats::value_of(in, "removed") == "1") {
        world.remove(id_);
    }
    world.touch();
}

void Entity::set_skin(World& world, std::int32_t skin) {
    if (skin != skin_) {
        skin_ = skin;
        world.touch();
    }
}

void Entity::set_body(World& world, std::int32_t body) {
    if (body != body_) {
        body_ = body;
        world.touch();
    }
}

void Entity::set_animation(World& world, Animation animation) {
    animation_ = std::move(animation);
    world.touch();
}

void Entity::spawn(World&) {}

void Entity::activate(World&) {}

bool Entity::input(World&, std::string_view, std::string_view, EntityId, EntityId) {
    return false;
}

bool Entity::use(World&, EntityId) {
    return false;
}

void Entity::think(World&) {
    next_think_.reset();
}

bool Entity::common_input(World& world, std::string_view name, std::string_view parameter, EntityId activator) {
    if (iequals(name, "SetRelationship")) {
        // "player D_HT 5": how it feels about the player from now on, kept as
        // its player_reaction (docs/scripting/reactions.md#relationships).
        // Another NPC's name: whether it hates each of that name there is
        // now (D_HT; any other disposition ends it).
        const std::size_t space = parameter.find(' ');
        const std::string_view target = parameter.substr(0, space);
        if (iequals(target, "player") || iequals(target, "!player")) {
            std::string_view rest = space == std::string_view::npos ? std::string_view() : parameter.substr(space + 1);
            while (!rest.empty() && rest.front() == ' ') {
                rest.remove_prefix(1);
            }
            if (!rest.empty()) {
                set_value("player_reaction", std::string(rest));
            }
        } else if (auto* npc = dynamic_cast<Npc*>(this); npc && space != std::string_view::npos) {
            const std::size_t at = parameter.find_first_not_of(' ', space);
            const bool hate = at != std::string_view::npos && iequals(parameter.substr(at, 4), "D_HT");
            for (const EntityId other : world.find_by_name(target)) {
                if (const Entity* o = world.entity(other); o && npc_character_class(o->classname())) {
                    npc->set_hates(other, hate);
                }
            }
        }
        return true;
    }
    if (iequals(name, "Break") && (classname() == "keyframe_rope" || classname() == "move_rope")) {
        // CRopeKeyframe::Break (0x1019ee40): its own rope's start is let go
        // (DetachPoint(0)), and the end of every rope whose NextKey names it
        // (DetachPoint(1)). Kept as bits of "_rope_free" (1: start, 2: end),
        // which the client draws by (docs/RENDERING.md#ropes-and-cables).
        const auto let_go = [&](Entity& rope, int bit) {
            rope.set_value("_rope_free", std::to_string(static_cast<int>(rope.number("_rope_free", 0.0f)) | bit));
        };
        let_go(*this, 1);
        if (!targetname().empty()) {
            for (EntityId id = 0; id < static_cast<EntityId>(world.entity_count()); ++id) {
                Entity* other = world.entity(id);
                if (other && !other->removed() &&
                    (other->classname() == "keyframe_rope" || other->classname() == "move_rope") &&
                    iequals(other->value("NextKey"), targetname())) {
                    let_go(*other, 2);
                }
            }
        }
        world.touch();
        return true;
    }
    if (iequals(name, "Kill") || iequals(name, "KillHierarchy")) {
        world.remove(id_);
        return true;
    }
    if (iequals(name, "WillTalk")) {
        // CBaseCombatCharacter::InputWillTalk (vampire.dll 0x103418f0): talked
        // to again for a number other than 0, silenced otherwise.
        set_value("will_talk", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        return true;
    }
    if (iequals(name, "StartPlayerDialog") || iequals(name, "StartPlayerDialogRemote") ||
        iequals(name, "StartPlayerDialogUnforced")) {
        // The NPC starts a conversation with the player (0x1029ef80), if it
        // would talk now: first walking up to within the parameter's
        // distance (a float; none is 0: as close as it gets), but for the
        // Remote one (game::Session::approach). Unforced waits out the
        // player's last 10 s of combat in the original; OpenBL has no such
        // timers yet.
        //
        // A hidden one starts none: it never gets the input
        // (CBaseEntity::AcceptInput drops all but ScriptUnhide for the
        // hidden; World::fire_input). hw_luckystar_1's
        // Skelter-force_dialog_trigger, on the motel's upper floor, sends
        // it to Damsel on every visit, and she stays hidden until the
        // endgame. Kept for calls that skip that check
        // (docs/formats/dialogue.md#talkers-inputs-and-outputs).
        if (talks() && !hidden()) {
            world.request_dialogue(id_, static_cast<float>(std::atof(std::string(parameter).c_str())),
                                   !iequals(name, "StartPlayerDialogRemote"));
        }
        return true;
    }
    if (iequals(name, "PlayDialogFile")) {
        // An NPC voicing a line outside a conversation (InputPlayDialogFile,
        // 0x102c2890, into the NPC's speech, 0x102c0520): the file on its
        // voice, cutting short what it was saying, heard from its eyes
        // (OpenBL's: 64 units up) at 80 dB, its speech volume (1;
        // SetSpeechVolume changes it, which nothing shipped sends) and pitch
        // 100. A path under "sound/" or "*sound/" loses that. (A .vcd plays
        // as a scripted_scene with the NPC its actor instead, 0x102c0572;
        // no shipped script, map or dialogue gives one, and OpenBL makes
        // none.)
        std::string path(parameter);
        for (const std::string_view prefix : {std::string_view("sound/"), std::string_view("*sound/")}) {
            if (path.starts_with(prefix)) {
                path.erase(0, prefix.size());
            }
        }
        if (!path.empty() && !formats::normalize_game_path(path).ends_with(".vcd")) {
            Sound sound;
            sound.path = std::move(path);
            sound.soundlevel = 80;
            sound.height = 64.0f;
            world.say_line(id_, std::move(sound)); // Talking meanwhile (m_bIsTalking): no talk to the player.
        }
        return true;
    }
    if (iequals(name, "SetDontFacePlayerInDialog")) {
        // Spawnflag 8: it stays as it faces when a conversation starts (0x102c34b0).
        const int flags = static_cast<int>(number("spawnflags", 0.0f));
        const bool on = std::atoi(std::string(parameter).c_str()) != 0;
        set_value("spawnflags", std::to_string(on ? flags | 8 : flags & ~8));
        return true;
    }
    if (iequals(name, "AllowKickHintUse")) {
        // m_bAllowKickHintUse (allow_kick_hint_use): kicking props and kick hints.
        set_value("allow_kick_hint_use", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        return true;
    }
    if (iequals(name, "SetBossMonster")) {
        // m_bIsBossMonster (0x102c3500): its health shows on the HUD once it fights.
        set_value("is_bossmonster", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        return true;
    }
    if (iequals(name, "AllowOpenDoors") && world.character(id_)) {
        // 0x102c3540: its capabilities gain or lose 0xd00 (using things,
        // doors that open by themselves, doors it opens), without all of
        // which no door opens for it (0x1027f550). Nadia in the Giovanni
        // crypts (docs/scripting/reactions.md#schedules-from-scripts).
        set_value("allow_open_doors", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        return true;
    }
    if (iequals(name, "SetFallToGround") && world.character(id_)) {
        // 0x102c3470 sets or clears the NPC flag DONT_FALL_TO_GROUND, whose
        // one reader (0x10293311) calls a function that does nothing
        // (0x102bfdf0): taken, to no effect.
        return true;
    }
    if (iequals(name, "StayEntrenched")) {
        // m_bStayEntrenched (stay_entrenched, 0x102c2bd0): it keeps to its cover.
        set_value("stay_entrenched", std::atoi(std::string(parameter).c_str()) != 0 ? "1" : "0");
        return true;
    }
    if (iequals(name, "DisableCover") && iequals(classname(), "npc_VLasombra")) {
        // CNPC_VLasombra's (0x103893f0): it seeks no cover for so many
        // seconds and lets go of the hint it has; 0 lets it again
        // (la_bradbury_2's, while they go from shadow to shadow).
        set_value("cover_off_until", std::to_string(world.time() + std::atof(std::string(parameter).c_str())));
        return true;
    }
    if (iequals(name, "SetMovementMultiplier") && world.character(id_)) {
        // 0x102c3580, SetPlaybackAndSpeedScalar (0x1008d230): how fast it
        // plays its animations and moves by them. Below 0 it is 1 again; 0
        // is a thousandth.
        const float scale = static_cast<float>(std::atof(std::string(parameter).c_str()));
        set_value("movement_multiplier", std::to_string(scale < 0 ? 1.0f : std::max(scale, 0.001f)));
        return true;
    }
    if ((iequals(name, "FleeAndDie") || iequals(name, "ChangeSchedule") || iequals(name, "Faint")) &&
        world.character(id_)) {
        // FleeAndDie (0x1029f210): away until the player cannot see it, and
        // gone. Faint (0x1029f250): schedule 250, SCHED_TROIKA_KNOCKOUT.
        // ChangeSchedule (0x102c33f0): the schedule of that name at
        // once; a name starting with '-' none. The game's loop carries them
        // out (docs/scripting/reactions.md#schedules-from-scripts).
        const std::string schedule = iequals(name, "FleeAndDie") ? "SCHED_TROIKA_FLEE_AND_DIE"
                                     : iequals(name, "Faint")    ? "SCHED_TROIKA_KNOCKOUT"
                                                                 : std::string(parameter);
        if (!schedule.empty() && schedule.front() != '-') {
            world.change_schedule(id_, schedule);
        }
        return true;
    }
    if (iequals(name, "SpawnTempParticle")) {
        // 0x1008d8b0, 0x100fce70: the params_particle of that name played on
        // it once.
        for (const EntityId params : world.find(parameter)) {
            const Entity* p = world.entity(params);
            if (p && !p->removed() && iequals(p->classname(), "params_particle")) {
                if (const std::string_view effect = p->value("particle_definition"); !effect.empty()) {
                    world.attach_particle(id_, std::string(effect));
                }
                break;
            }
        }
        return true;
    }
    if (iequals(name, "SetMoney") && classname().starts_with("item_m_")) {
        set_value("starting_money", std::to_string(std::atoi(std::string(parameter).c_str()))); // 0x103f5820.
        return true;
    }
    if (iequals(name, "SetDefaultDialogCamera")) {
        set_value("default_camera", std::string(parameter)); // 0x102c2910.
        return true;
    }
    if (iequals(name, "SetFakeSilence")) {
        // 0x100a9120: an integer, not 0 silent.
        fake_silence_ = std::atoi(std::string(parameter).c_str()) != 0;
        return true;
    }
    if (iequals(name, "SetSoundOverrideEnt")) {
        // 0x100a8e00: the name kept, the entity found by it when heard
        // (World::sound_position); a name nothing has, none.
        sound_override_ = std::string(parameter);
        return true;
    }
    if (iequals(name, "ScriptHide") || iequals(name, "ScriptUnhide")) {
        show(world, iequals(name, "ScriptUnhide"));
        return true;
    }
    for (int n = 1; n <= 4; ++n) {
        if (iequals(name, "FireUser" + std::to_string(n))) {
            fire_output(world, "OnUser" + std::to_string(n), activator, parameter);
            return true;
        }
    }
    // func_brush (CFuncBrush, 0x1013e3a0 to 0x1013e450): Disable hides it
    // as ScriptHide does (the same worker), and Toggle one that shows.
    // Enable shows one that is off; but off is hidden, and a hidden entity
    // takes no input but ScriptUnhide (World::send_input), so Enable never
    // brings one back: sm_warehouse_1's three broken windows, which start
    // disabled and are sent Enable by the explosion, are never seen in the
    // original either (docs/ORIGINAL_ISSUES.md).
    if (classname_ == "func_brush" &&
        (iequals(name, "Enable") || iequals(name, "Disable") || iequals(name, "Toggle"))) {
        if (!iequals(name, "Enable") && !hidden_) {
            show(world, false);
        }
        return true;
    }
    // FadeToSkin (CBaseAnimating, 0x1008d520, 0x1008d6d0): the model's skin,
    // which the original's client fades to over the SetSkinFadeTime
    // (0x1008d5f0; 0 at least). OpenBL's: the skin changes at once.
    if (iequals(name, "FadeToSkin") && skin_ >= 0) {
        const auto skin = static_cast<std::int32_t>(std::strtol(std::string(parameter).c_str(), nullptr, 10));
        if (skin != skin_ && skin >= 0) {
            skin_ = skin;
            world.touch();
        }
        return true;
    }
    if (iequals(name, "SetSkinFadeTime") && skin_ >= 0) {
        return true;
    }
    if ((iequals(name, "Skin") || iequals(name, "SetSkin")) && skin_ >= 0) { // (SetSkin 0x10190810.)
        const auto skin = static_cast<std::int32_t>(std::strtol(std::string(parameter).c_str(), nullptr, 10));
        if (skin != skin_ && skin >= 0) {
            skin_ = skin;
            world.touch();
        }
        return true;
    }
    if (iequals(name, "AddOutput")) {
        // "key value" sets a keyvalue; "OnOutput target:input:param:delay:times"
        // adds a connection (Source's form, with ':' between the fields).
        const std::size_t space = parameter.find(' ');
        if (space == std::string_view::npos) {
            return true;
        }
        const std::string key(parameter.substr(0, space));
        std::string rest(parameter.substr(space + 1));
        if (key.size() > 2 && (key[0] == 'O' || key[0] == 'o') && rest.find(':') != std::string::npos) {
            std::replace(rest.begin(), rest.end(), ':', ',');
            if (auto output = formats::parse_entity_output(rest)) {
                outputs_.push_back({key, std::move(*output)});
                outputs_changed_ = true;
            }
        } else {
            add_pair(key, rest);
            keyvalues_changed_ = true;
            origin_.reset();
            think_disabled_.reset();
            note_pose();
        }
        return true;
    }
    return false;
}

std::size_t Entity::output_connections(std::string_view name) const {
    std::size_t n = 0;
    for (const Connection& c : outputs_) {
        n += iequals(c.output, name) && c.target.times != 0 ? 1 : 0;
    }
    return n;
}

bool Entity::output_sends(std::string_view name, std::string_view input) const {
    return std::any_of(outputs_.begin(), outputs_.end(), [&](const Connection& c) {
        return iequals(c.output, name) && c.target.times != 0 && iequals(c.target.input, input);
    });
}

void Entity::read_outputs(std::initializer_list<std::string_view> names) {
    for (const auto& [key, val] : keyvalues_) {
        if (std::any_of(names.begin(), names.end(), [&](std::string_view n) { return iequals(key, n); })) {
            if (auto output = formats::parse_entity_output(val)) {
                outputs_.push_back({key, std::move(*output)});
            }
        }
    }
}

void Entity::fire_output(World& world, std::string_view name, EntityId activator, std::string_view parameter,
                         const std::function<bool(std::string_view target)>& wanted) {
    // The last the map lists first: the original puts each at the head of its
    // list as it reads the map (AddEventAction, vampire.dll 0x100cd6d0), and
    // goes through that list (FireOutput, 0x100cd300); the queue keeps those
    // of one time in the order they came (0x100ce210). So la_ventruetower_3's
    // logic_makehole, which lists the explosion before the pieces' unhiding,
    // shows them and then blows them out (docs/scripting/triggers.md#outputs).
    for (auto it = outputs_.rbegin(); it != outputs_.rend(); ++it) {
        Connection& c = *it;
        if (!iequals(c.output, name) || c.target.times == 0) {
            continue;
        }
        if (c.target.times > 0) {
            --c.target.times;
            outputs_changed_ = true;
        }
        if (!c.target.input.empty() && (!wanted || wanted(c.target.target))) {
            const std::string_view param = c.target.parameter.empty() ? parameter : std::string_view(c.target.parameter);
            world.queue_input(c.target.target, c.target.input, param, c.target.delay, activator, id_);
        }
        if (!c.target.python.empty()) {
            world.queue_script(c.target.python, c.target.delay, {id_, activator});
        }
    }
    std::erase_if(outputs_, [](const Connection& c) { return c.target.times == 0; });
}

} // namespace openbl::sim
