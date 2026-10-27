#include "openbl/formats/sound_scheme.hpp"

#include <algorithm>
#include <cstdlib>

namespace openbl::formats {
namespace {

// KeyValues' GetFloat and GetInt: the value's leading number, else the default.
float get_float(const KvNode& block, std::string_view key, float fallback) {
    const KvNode* n = block.find(key);
    if (!n || n->is_block || n->value.empty()) {
        return fallback;
    }
    return std::strtof(n->value.c_str(), nullptr);
}

int get_int(const KvNode& block, std::string_view key, int fallback) {
    const KvNode* n = block.find(key);
    if (!n || n->is_block || n->value.empty()) {
        return fallback;
    }
    return std::atoi(n->value.c_str());
}

std::string get_string(const KvNode& block, std::string_view key) {
    const KvNode* n = block.find(key);
    return n && !n->is_block ? n->value.substr(0, 63) : std::string(); // A 64-byte buffer.
}

SchemeTrack track(const KvNode& block) {
    SchemeTrack t;
    t.file = get_string(block, "Filename");
    t.volume = std::clamp(get_float(block, "Volume", 50) * 0.01f, 0.0f, 1.0f);
    t.dry = get_int(block, "Dry", 1) != 0;
    t.no_pause = get_int(block, "NoPause", 0) != 0;
    return t;
}

} // namespace

SoundScheme parse_sound_scheme(const KvDocument& doc) {
    SoundScheme s;
    if (doc.roots.empty()) {
        return s;
    }
    for (const KvNode& block : doc.roots.front().children) {
        if (!block.is_block) {
            continue;
        }
        if (iequals(block.key, "SchemeParams")) {
            s.random_sound_count = std::clamp(get_int(block, "RandomSoundCount", 2), 0, 6);
            s.room_dsp = std::clamp(get_int(block, "RoomDSP", 0), 0, 255);
        } else if (iequals(block.key, "Ambient")) {
            s.ambient = track(block);
        } else if (iequals(block.key, "Music")) {
            s.music = track(block);
        } else if (iequals(block.key, "Combat")) {
            s.combat = track(block);
        } else if (iequals(block.key, "Alert")) {
            s.alert = track(block);
        } else if (iequals(block.key, "RandomSound")) {
            SchemeRandomSound r;
            r.file = get_string(block, "Filename");
            r.volume = std::clamp(get_float(block, "Volume", 20) * 0.01f, 0.0f, 1.0f);
            r.frequency = get_int(block, "Frequency", 10);
            r.pitch_min = get_int(block, "PitchMin", 100);
            r.pitch_max = get_int(block, "PitchMax", 100);
            r.audible_radius = get_float(block, "AudibleRadius", 1600);
            r.dist_max = get_float(block, "DistMax", 1400);
            r.dist_min = get_float(block, "DistMin", 800);
            r.height_max = get_float(block, "HeightMax", 20);
            r.height_min = get_float(block, "HeightMin", 20);
            r.angle_max = get_float(block, "AngleMax", 360);
            r.angle_min = get_float(block, "AngleMin", 0);
            r.dry = get_int(block, "Dry", 0) != 0;
            s.random_sounds.push_back(std::move(r));
        }
    }
    return s;
}

} // namespace openbl::formats
