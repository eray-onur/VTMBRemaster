#include "openbl/game/voice_levels.hpp"

#include "openbl/audio/loudness.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/formats/path.hpp"

#include <algorithm>
#include <optional>

namespace openbl::game {
namespace {

constexpr std::string_view kLines = "sound/character/dlg/";

// The file's normalised path, from sound/.
std::string full(std::string_view path) {
    std::string p = formats::normalize_game_path(path);
    return p.starts_with("sound/") ? p : "sound/" + p;
}

} // namespace

bool VoiceLevels::is_line(std::string_view path) {
    const std::string p = full(path);
    return p.starts_with(kLines) && p.ends_with(".mp3");
}

float VoiceLevels::decibels(std::string_view path) {
    if (!is_line(path)) {
        return 0.0f;
    }
    std::string folder = full(path);
    folder.resize(folder.rfind('/'));
    std::promise<float> promise;
    std::shared_future<float> known;
    bool ours = false;
    {
        std::lock_guard lock(mutex_);
        const auto it = folders_.find(folder);
        if (it != folders_.end()) {
            known = it->second;
        } else {
            known = promise.get_future().share();
            folders_.emplace(folder, known);
            ours = true;
        }
    }
    if (ours) {
        float db = 0.0f;
        try {
            db = measure(folder);
        } catch (const std::exception&) {
            // Left as it is.
        }
        promise.set_value(db);
    }
    return known.get();
}

float VoiceLevels::measure(const std::string& folder) {
    std::vector<std::string> all;
    {
        std::lock_guard lock(mutex_);
        if (!listed_) {
            for (std::string& p : files_.list_files()) {
                if (p.starts_with(kLines) && p.ends_with(".mp3")) {
                    lines_[p.substr(0, p.rfind('/'))].push_back(std::move(p));
                }
            }
            listed_ = true;
        }
        if (const auto it = lines_.find(folder); it != lines_.end()) {
            all = it->second;
        }
    }
    const std::size_t n = std::min(all.size(), kSampled);
    std::vector<std::future<std::optional<float>>> asked;
    for (std::size_t i = 0; i < n; ++i) {
        asked.push_back(std::async(std::launch::async, [this, path = all[i * all.size() / n]]() -> std::optional<float> {
            const auto data = files_.read(path);
            if (!data) {
                return std::nullopt;
            }
            try {
                return audio::loudness(formats::decode_mp3(*data));
            } catch (const formats::FormatError&) {
                return std::nullopt;
            }
        }));
    }
    std::vector<float> levels;
    for (auto& a : asked) {
        if (const auto l = a.get()) {
            levels.push_back(*l);
        }
    }
    if (levels.empty()) {
        return 0.0f;
    }
    std::sort(levels.begin(), levels.end());
    const float middle = (levels[levels.size() / 2] + levels[(levels.size() - 1) / 2]) * 0.5f;
    return std::clamp(kTarget - middle, -kMost, kMost);
}

} // namespace openbl::game
