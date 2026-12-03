#include "openbl/formats/camera_shot.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cstdlib>

namespace openbl::formats {
namespace {

float number(std::string_view text, float fallback) {
    const std::string s(text);
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    return end == s.c_str() ? fallback : v;
}

// "[40, 0, 65]" (or without brackets); missing components keep the fallback's.
Vec3 vector(std::string_view text, Vec3 v) {
    std::size_t i = 0;
    for (float& c : v) {
        while (i < text.size() && (text[i] == '[' || text[i] == ',' || text[i] == ' ' || text[i] == '\t')) {
            ++i;
        }
        if (i >= text.size() || text[i] == ']') {
            break;
        }
        const std::size_t from = i;
        while (i < text.size() && text[i] != ',' && text[i] != ']' && text[i] != ' ' && text[i] != '\t') {
            ++i;
        }
        c = number(text.substr(from, i - from), c);
    }
    return v;
}

ShotPoint point(const KvNode& block) {
    ShotPoint p;
    for (const KvNode& kv : block.children) {
        if (kv.is_block) {
            continue;
        }
        if (iequals(kv.key, "Position")) {
            p.anchor = shot_anchor(kv.value).value_or(p.anchor);
        } else if (iequals(kv.key, "AttachPos")) {
            p.attach_pos = kv.value;
        } else if (iequals(kv.key, "AttachType")) {
            p.attach = shot_attach(kv.value).value_or(p.attach);
        } else if (iequals(kv.key, "OffsetOrigin") || iequals(kv.key, "OffsetOrig")) {
            p.offset = vector(kv.value, p.offset);
        }
    }
    return p;
}

// npcfollowmove.txt writes its vectors bare ([-60, 0, 72]), which KeyValues
// would split at the spaces: quote every bracketed run outside quotes.
std::string quote_vectors(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '/' && !quoted && i + 1 < text.size() && text[i + 1] == '/') {
            const std::size_t eol = text.find('\n', i);
            const std::size_t to = eol == std::string_view::npos ? text.size() : eol;
            out.append(text.substr(i, to - i));
            i = to - 1;
            continue;
        }
        if (c == '"') {
            quoted = !quoted;
        } else if (c == '[' && !quoted) {
            const std::size_t close = text.find(']', i);
            const std::size_t eol = text.find('\n', i);
            if (close != std::string_view::npos && (eol == std::string_view::npos || close < eol)) {
                out += '"';
                out.append(text.substr(i, close + 1 - i));
                out += '"';
                i = close;
                continue;
            }
        }
        out += c;
    }
    return out;
}

} // namespace

std::optional<ShotAnchor> shot_anchor(std::string_view name) {
    static constexpr std::pair<std::string_view, ShotAnchor> names[] = {
        {"Player", ShotAnchor::Player},
        {"DialogTarget", ShotAnchor::DialogTarget},
        {"GrappleTarget", ShotAnchor::GrappleTarget},
        {"GrappleAttacker", ShotAnchor::GrappleAttacker},
        {"GrappleVictim", ShotAnchor::GrappleVictim},
        {"World", ShotAnchor::World},
        {"Named", ShotAnchor::Named},
    };
    for (const auto& [n, a] : names) {
        if (iequals(n, name)) {
            return a;
        }
    }
    return std::nullopt;
}

std::optional<ShotAttach> shot_attach(std::string_view name) {
    static constexpr std::pair<std::string_view, ShotAttach> names[] = {
        {"Follow", ShotAttach::Follow},
        {"FollowNoAngles", ShotAttach::FollowNoAngles},
        {"None", ShotAttach::None},
        {"FollowEntAngles", ShotAttach::FollowEntAngles},
    };
    for (const auto& [n, a] : names) {
        if (iequals(n, name)) {
            return a;
        }
    }
    return std::nullopt;
}

std::vector<CameraShot> parse_camera_shots(std::string_view text) {
    const KvDocument doc = parse_keyvalues(quote_vectors(text));
    std::vector<CameraShot> shots;
    for (const KvNode& table : doc.roots) {
        if (!table.is_block) {
            continue;
        }
        for (const KvNode& block : table.children) {
            if (!block.is_block) {
                continue;
            }
            CameraShot shot;
            shot.name = block.key;
            for (const KvNode& part : block.children) {
                if (!part.is_block) {
                    continue;
                }
                if (iequals(part.key, "Start")) {
                    shot.start = point(part);
                } else if (iequals(part.key, "End")) {
                    shot.end = point(part);
                } else if (iequals(part.key, "Target")) {
                    for (const KvNode& p : part.children) {
                        if (p.is_block) {
                            shot.targets.push_back(point(p));
                        }
                    }
                } else if (iequals(part.key, "CameraConstraints")) {
                    for (const KvNode& kv : part.children) {
                        const std::string_view k = kv.key;
                        const std::string_view v = kv.value;
                        if (iequals(k, "MoveSpeed")) {
                            shot.move_speed = number(v, shot.move_speed);
                        } else if (iequals(k, "MoveAccel")) {
                            shot.move_accel = number(v, shot.move_accel);
                        } else if (iequals(k, "TurnAccel")) {
                            shot.turn_accel = number(v, shot.turn_accel);
                        } else if (iequals(k, "MaxTurnRate")) {
                            shot.max_turn_rate = vector(v, shot.max_turn_rate);
                        } else if (iequals(k, "DistanceTolerance")) {
                            shot.distance_tolerance = number(v, shot.distance_tolerance);
                        } else if (iequals(k, "AngularTolerance")) {
                            shot.angular_tolerance = vector(v, shot.angular_tolerance);
                        } else if (iequals(k, "FieldOfView")) {
                            shot.fov = std::clamp(number(v, shot.fov), 20.0f, 120.0f);
                        } else if (iequals(k, "DialogPOV")) {
                            shot.dialog_pov = number(v, 0.0f) != 0.0f;
                        } else if (iequals(k, "AutoPositionFromTarget")) {
                            shot.auto_position = number(v, 0.0f) != 0.0f;
                        } else if (iequals(k, "ShowHud")) {
                            shot.show_hud = number(v, 0.0f) != 0.0f;
                        } else if (iequals(k, "DrawViewmodel")) {
                            shot.draw_viewmodel = number(v, 0.0f) != 0.0f;
                        } else if (iequals(k, "SnapOnShotChange")) {
                            shot.snap_on_shot_change = number(v, 0.0f) != 0.0f;
                        } else if (iequals(k, "SyncRotateOnMove")) {
                            shot.sync_rotate_on_move = number(v, 0.0f) != 0.0f;
                        }
                    }
                }
            }
            shots.push_back(std::move(shot));
        }
    }
    return shots;
}

} // namespace openbl::formats
