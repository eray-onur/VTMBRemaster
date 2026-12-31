#pragma once

// What a character's animation events ask of the game (docs/formats/models.md#events):
// vampire.dll's CBaseCombatCharacter::HandleAnimEvent (0x1032e330: the
// ornaments 4100-4102), the interesting-places task (0x1029b290: the
// sounds 4150-4154), client.dll's particle events (0x100935a0: 5111-5120)
// and CBaseAnimating's (0x10091da0: the physics chains 2070, 2071).

#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// A shell or a clip a weapon throws out (docs/formats/models.md#shells-and-clips):
// the client's events 6001-6004 and 6011-6014 (C_BaseViewModel::FireEvent,
// 0x100ab530), CTempEnts::EjectBrass's models and sounds (0x1003ca30).
struct Ejection {
    std::size_t attachment = 1; // The model's attachment by number (1 its first).
    int type = 1;               // 0 shell, 1 rifle shell, 2 shotgun shell, 3 Uzi clip, 4 Mac-10 clip, 5 super shotgun clip.
    int count = 1;
    bool clip() const { return type >= 3; }
};
// 6001-6004: "type count" (both 1 if not given) at attachment id - 6000;
// 6011-6014: one of type `options` at attachment id - 6010. A type out of
// 0 to 5 throws nothing (EjectBrass refuses it: the Glock's clip, 6).
std::optional<Ejection> ejection(std::int32_t id, std::string_view options);
// Its model (models/weapons/ejection/...), its bounce sounds and their volume.
std::string ejection_model(int type);
std::vector<std::string> ejection_sounds(int type);
float ejection_volume(int type);

struct AnimEventAction {
    enum class Kind {
        None,
        Particles,   // `name` at `bone` of the character (empty: its origin) for `seconds`.
        OrnamentOn,  // `path`: a model bone-merged onto it (a cigarette, a bottle).
        OrnamentOff, // Its ornament goes.
        Sound,       // `path`: a sound from it.
        WeaponPound, // `name` where the weapon in its hands strikes, its model's "slampoint"; none, nothing.
        MuzzleFlash, // A gun fired: its flash at the weapon's attachment number `attachment`, `smoke` with it.
        WeaponFire,  // Its weapon fires a shot (3030-3044).
    } kind = Kind::None;
    std::string name, bone, path;
    std::size_t attachment = 1; // By number, as Source's GetAttachment counts (1 the model's first).
    bool smoke = false;
};

// The action for event `id` with `options`, on a character of `model` (its
// attachments name the bones for 5115 "eyes", 5116 "mouth", 5119 "crotch";
// null: the origin), a woman if `female` (the sex-specific
// ornament models of 4102 and sounds of 4150). `exists`: whether a game
// file is there (the sounds try the sex's folder first).
// - 5111-5119: a particle emitter (particles/<options>.txt); 5118's options
//   are "<bone>;<emitter>".
// - 5120: one at the "slampoint" of the weapon in its hands, not of itself
//   (client.dll 0x10099d63: GetActiveWeapon, LookupAttachment, nothing if it
//   has none): the sledgehammer's head, but not the fire axe, whose moves
//   are the sledgehammer's.
// - 4100: ornament <options>.mdl; 4102: <options>_<male|female>.mdl; 4101: off.
// - 4150, 4151, 4154: Interesting_places/<sex>/<options>.wav, else
//   Interesting_places/<options>.wav. 5005: the sound named.
// - 3030-3044: the weapon in its hands fires (CBaseCombatCharacter::
//   HandleAnimEvent, 0x1032e330, passes 3000-3999 to the weapon; the
//   guns' Operator_HandleAnimEvent, 0x10238160, fires on these): a scripted
//   gunman's shots (the tutorial's raid).
// - 5001, 5011, 5021, 5031 (with smoke), 5003, 5013, 5023, 5033 (without):
//   a gun's muzzle flash at its weapon model's first, second, third or
//   fourth attachment (client.dll 0x1009c970, its table at 0x1009ccd0). The
//   first is the muzzle of every gun, by whatever name ("0", "muzzleflash").
//   The game picks the emitter by the item (muzzleflash_particle...).
//   (Until 2026-12-31 the ids were taken for others' attachments: 5003,
//   most guns' in the characters' hands, for the second, where the shells
//   come out by the hand.)
// Other ids (footsteps 2050-2053, the grapples' 4006 and 4007, the stealth
// kill's 4050 and 4051, weapons' other 3000s, 5000s and 6000s) are the game's
// elsewhere, or not built: None.
template <typename Exists>
AnimEventAction anim_event_action(std::int32_t id, std::string_view options, const formats::MdlFile* model,
                                  bool female, Exists&& exists) {
    AnimEventAction a;
    const auto attachment_bone = [&](std::string_view attachment) -> std::string {
        if (!model) {
            return {};
        }
        for (const formats::MdlAttachment& at : model->attachments) {
            if (formats::iequals(at.name, attachment) && at.bone >= 0 &&
                static_cast<std::size_t>(at.bone) < model->bones.size()) {
                return model->bones[static_cast<std::size_t>(at.bone)].name;
            }
        }
        return {};
    };
    const auto strip_mdl = [](std::string_view s) {
        return s.size() > 4 && formats::iequals(s.substr(s.size() - 4), ".mdl") ? s.substr(0, s.size() - 4) : s;
    };
    switch (id) {
    case 5111:
    case 5112:
    case 5113:
    case 5114:
    case 5117:
        a.kind = AnimEventAction::Kind::Particles;
        a.name = std::string(options);
        break;
    case 5115:
    case 5116:
    case 5119:
        a.kind = AnimEventAction::Kind::Particles;
        a.name = std::string(options);
        a.bone = attachment_bone(id == 5115 ? "eyes" : id == 5116 ? "mouth" : "crotch");
        break;
    case 5120:
        a.kind = AnimEventAction::Kind::WeaponPound;
        a.name = std::string(options);
        break;
    case 5118: {
        a.kind = AnimEventAction::Kind::Particles;
        const std::size_t semi = options.find(';');
        if (semi == std::string_view::npos) {
            a.name = std::string(options);
        } else {
            a.bone = std::string(options.substr(0, semi));
            a.name = std::string(options.substr(semi + 1));
        }
        break;
    }
    case 4100:
        a.kind = AnimEventAction::Kind::OrnamentOn;
        a.path = std::string(strip_mdl(options)) + ".mdl";
        break;
    case 4102:
        a.kind = AnimEventAction::Kind::OrnamentOn;
        a.path = std::string(strip_mdl(options)) + (female ? "_female.mdl" : "_male.mdl");
        break;
    case 4101:
        a.kind = AnimEventAction::Kind::OrnamentOff;
        break;
    case 4150:
    case 4151:
    case 4154: {
        if (options.empty()) {
            break;
        }
        const std::string sexed = std::string("sound/Interesting_places/") + (female ? "female/" : "male/") +
                                  std::string(options) + ".wav";
        a.kind = AnimEventAction::Kind::Sound;
        a.path = exists(sexed) ? sexed.substr(6) : "Interesting_places/" + std::string(options) + ".wav";
        break;
    }
    case 5005:
        if (!options.empty()) {
            a.kind = AnimEventAction::Kind::Sound;
            a.path = std::string(options);
        }
        break;
    case 5001:
    case 5003:
    case 5011:
    case 5013:
    case 5021:
    case 5023:
    case 5031:
    case 5033:
        a.kind = AnimEventAction::Kind::MuzzleFlash;
        a.attachment = static_cast<std::size_t>((id - 5001) / 10 + 1);
        a.smoke = id % 10 == 1;
        break;
    default:
        if (id >= 3030 && id <= 3044) {
            a.kind = AnimEventAction::Kind::WeaponFire;
        }
        break;
    }
    return a;
}

} // namespace openbl::game
