#pragma once

// Sound schemes (sound/schemes/*.txt, root "SoundScheme"): an area's music,
// its combat and police-alert music, its ambient loop and the random sounds
// played around the player. ambient_soundscheme entities name one each. The
// defaults and limits are vampire.dll's (CSoundScheme's parser). See
// docs/AUDIO.md#sound-schemes.

#include "openbl/formats/keyvalues.hpp"

#include <optional>
#include <string>
#include <vector>

namespace openbl::formats {

// A looping track: the ambient loop or one of the music tracks.
struct SchemeTrack {
    std::string file;    // Under sound/, as written (backslashes and capitals as the data has them).
    float volume = 0.5f; // "Volume" 0..100 as 0..1 (default 50).
    bool dry = false;      // "Dry": no room effects.
    bool no_pause = false; // "NoPause": goes on playing while the game is paused.
};

// A sound played now and then somewhere around the player.
struct SchemeRandomSound {
    std::string file;
    float volume = 0.2f;   // 0..1 (default 20).
    int frequency = 10;    // Chance per check, in thousandths (soundscheme_randomness 1000).
    int pitch_min = 100, pitch_max = 100; // Percent.
    float audible_radius = 1600; // Heard this far: sound level 20 log10(r / 36) + 40 dB.
    float dist_min = 800, dist_max = 1400;   // From the player, across the ground.
    float height_min = 20, height_max = 20;  // Below and above the scheme entity.
    float angle_min = 0, angle_max = 360;    // World yaw, degrees.
    bool dry = false;
};

struct SoundScheme {
    // SchemeParams.
    int random_sound_count = 2; // Random sounds playing at once at most, 0..6.
    int room_dsp = 0;           // 0..255.
    std::optional<SchemeTrack> ambient, music, combat, alert;
    std::vector<SchemeRandomSound> random_sounds; // In file order.
};

// Reads the blocks under the root (its name is not checked, as the original
// does not); a later block of a kind replaces an earlier one, unknown blocks
// are skipped.
SoundScheme parse_sound_scheme(const KvDocument& doc);

} // namespace openbl::formats
