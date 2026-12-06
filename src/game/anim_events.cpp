#include "openbl/game/anim_events.hpp"

#include <cstdio>
#include <cstdlib>

namespace openbl::game {

std::optional<Ejection> ejection(std::int32_t id, std::string_view options) {
    Ejection e;
    const std::string text(options);
    if (id >= 6001 && id <= 6004) {
        e.attachment = static_cast<std::size_t>(id - 6000);
        int type = 1, count = 1;
        const int read = std::sscanf(text.c_str(), "%d %d", &type, &count);
        e.type = read >= 1 ? type : 1;
        e.count = read >= 2 ? count : 1;
    } else if (id >= 6011 && id <= 6014) {
        e.attachment = static_cast<std::size_t>(id - 6010);
        e.type = std::atoi(text.c_str());
        e.count = 1;
    } else {
        return std::nullopt;
    }
    if (e.type < 0 || e.type > 5 || e.count <= 0) {
        return std::nullopt;
    }
    return e;
}

std::string ejection_model(int type) {
    static constexpr const char* kModels[] = {"shell", "shell_rifle", "shell_shotgun", "clip_uzi", "clip_mac10",
                                              "clip_supershotgun"};
    return type >= 0 && type <= 5 ? std::string("models/weapons/ejection/") + kModels[type] + ".mdl" : std::string();
}

std::vector<std::string> ejection_sounds(int type) {
    const char* stem = type == 2 ? "drop_shotgun_shell" : type >= 3 ? "drop_clip" : "drop_shell";
    std::vector<std::string> out;
    for (int i = 1; i <= 3; ++i) {
        out.push_back(std::string("weapons/ejection/") + stem + "_" + std::to_string(i) + ".wav");
    }
    return out;
}

float ejection_volume(int type) {
    return type == 2 ? 0.5f : 0.8f;
}

} // namespace openbl::game
