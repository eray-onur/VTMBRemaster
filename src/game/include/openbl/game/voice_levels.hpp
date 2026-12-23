#pragma once

// OpenBL's: how much louder or quieter each character's recorded lines are
// played, to even the characters out (docs/AUDIO.md#even-voices). A
// character's lines keep their differences: a whisper stays one.

#include "openbl/vfs/game_filesystem.hpp"

#include <future>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

class VoiceLevels {
public:
    explicit VoiceLevels(const vfs::GameFileSystem& files) : files_(files) {}

    // Every character's lines are brought to kTarget LUFS (about what the
    // game's own middle character has), by at most kMost dB.
    static constexpr float kTarget = -20.5f, kMost = 6.0f;
    // As many of a character's lines are measured, spread over them all.
    static constexpr std::size_t kSampled = 12;

    // Whether `path` (with or without "sound/") is a character's line: under
    // sound/character/dlg/.
    static bool is_line(std::string_view path);
    // The decibels its character's lines are to be played louder by; 0 for
    // any other file. Measures the character the first time (its sampled
    // lines at once, each on a thread). Safe from any thread.
    float decibels(std::string_view path);

private:
    float measure(const std::string& folder);
    const vfs::GameFileSystem& files_;
    std::mutex mutex_;
    std::map<std::string, std::vector<std::string>> lines_; // By folder.
    bool listed_ = false;
    std::map<std::string, std::shared_future<float>> folders_;
};

} // namespace openbl::game
