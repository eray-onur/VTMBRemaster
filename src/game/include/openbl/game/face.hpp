#pragma once

// A character's face over time, as vampire.dll's CBaseCombatCharacter keeps
// it (UpdateExpressions, 0x10106050): the expressions its line's
// choreography pulls (.vcd "expression" events), the loud expressions of
// the line's loud stretches, its disposition's expression filling in the
// rest (vdata/system/dispositiontable.txt), and the lip-sync of what it
// says on top. See docs/ANIMATION.md#faces.

#include "openbl/anim/lipsync.hpp"
#include "openbl/formats/expressions.hpp"
#include "openbl/formats/lip.hpp"
#include "openbl/formats/vcd.hpp"
#include "openbl/formats/vdata.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace openbl::game {

// What a disposition does to a face.
struct DispositionFace {
    std::string expression = "Neutral";         // At rest.
    std::string talking_expression = "Neutral"; // While talking.
    float intensity = 1.0f;
    // LoudExpressions: one of these, picked at random, on a loud stretch.
    float loud_fade_in = 0.45f, loud_fade_out = 0.5f;
    float loud_min_hold = 4.0f, loud_max_hold = 10.0f;
    float loud_intensity = 0.25f; // Read by the DLL, never used: loud expressions pull at full strength.
    std::vector<std::string> loud_expressions;
    // How many slots a loud pick draws from: vampire.dll counts the
    // expressions again for every entry that inherits them (0x100ebdc3), so
    // a pick past loud_expressions finds nothing (Neutral 5, most others 9).
    int loud_slots = 4;
    float min_blink = 2.5f, max_blink = 6.0f;
};

// The disposition `name` at `level` (npc.SetDisposition("Anger", 3)): the
// first entry of that name and level, else its level 1, else the first
// whose animation name it is ("Flirt" is Flirtatious's), else Neutral. Each
// starts from Neutral's values, then those of the entry its CopyDataFrom
// names. Without a talking expression of its own, it talks with its
// resting one.
DispositionFace disposition_face(const std::vector<formats::Disposition>& table, std::string_view name, int level);

// The AI states that set an NPC's face over its disposition's
// (docs/ANIMATION.md#faces): vampire.dll's state change (OnStateChange,
// 0x102ae140, then 0x102adfe0) sets the resting and talking expressions and
// the weight by NPC_STATE: COMBAT; HUNTING; ALERT and CRIMINAL_SUSPICION;
// FLEEING and COWERING. Every other state takes the disposition's.
enum class NpcFaceState { Idle, Combat, Hunting, Alert, Fleeing };
// `d` with the state's face: "Anger" (talking "Anger_No Deform") at 1 in
// combat and at 0.5 hunting or alert, "Fear" ("Fear_NoDeform") at 1 fleeing.
DispositionFace state_face(DispositionFace d, NpcFaceState state);
// Whether an NPC of this class has a face the server moves
// (bits_CAP_ANIMATEDFACE, 0x800000, which CAI_BaseNPCTroika::Spawn adds,
// 0x10298df7): every npc_V* class but the security cameras.
bool animated_face_class(std::string_view classname);

// A .vcd expression event: an expression (the event's param2; its set name,
// param, is not used) from `start` to `end` seconds into the line, weighted
// along `ramp`.
struct ExpressionEvent {
    std::string name;
    float start = 0, end = 0;
    std::vector<formats::VcdRampPoint> ramp;
};

// An expression event's weight `scene_time` seconds into its line (HL2's
// CChoreoEvent::GetIntensity, 0x10076280): 0 outside the event and in its
// first millisecond; 1 throughout without ramp points; else a normalised
// Catmull-Rom spline (Catmull_Rom_Spline_Normalize) through the points,
// (0, 0) before the first and (duration, 0) after the last, clamped to 0-1.
float expression_intensity(const ExpressionEvent& e, float scene_time);

class Face {
public:
    // `expressions`: the character's expressions/<model>_expressions.vfe;
    // `shared`: expressions/expressions.vfe, for the names its own lacks.
    Face(std::optional<formats::ExpressionSet> expressions, std::optional<formats::ExpressionSet> shared,
         std::optional<formats::ExpressionSet> phonemes, std::optional<formats::ExpressionSet> own_phonemes,
         float filter_min, float filter_max, std::uint32_t seed);

    void set_disposition(DispositionFace d) { disposition_ = std::move(d); }
    const DispositionFace& disposition() const { return disposition_; }

    // A voice line starts at `now`: its phonemes, loud stretches ([start,
    // end] in seconds into the line) and expression events. Whatever the
    // last line still pulled ends (FadeoutExpressions, 0x101063a0); events
    // naming an expression the character has neither in its own set nor the
    // shared one are dropped, as the DLL drops them.
    void speak(float now, formats::LipFile lip, std::vector<std::pair<float, float>> loud,
               std::vector<ExpressionEvent> expressions);
    // The line was cut short: its expressions and loud expressions end.
    void cut();
    // A choreographed scene began at `start` (the steady clock): its
    // expression events and loud stretches on the scene's own clock, not a
    // voice's; each line said in it gives its phonemes alone (scene_lip).
    // end_scene: over.
    void scene(float start, std::vector<std::pair<float, float>> loud, std::vector<ExpressionEvent> expressions);
    void scene_lip(formats::LipFile lip) { lip_ = std::move(lip); }
    void end_scene() {
        cut();
        scene_clock_ = false;
    }

    // Controller values at `now` (seconds on a steady clock), the voice
    // `voice_time` seconds in while it plays (nullopt: not speaking). Every
    // controller the character's expressions name is given a value.
    std::map<std::string, float> controllers(float now, std::optional<float> voice_time);
    // Nothing pulls it but its disposition, nor will until a new line, scene
    // or voice: while it does not speak, controllers() gives the same again.
    bool still() const {
        return entries_.empty() &&
               (!line_ || (next_event_ >= events_.size() && (!scene_clock_ || next_loud_ >= loud_.size())));
    }

    // Whether the character has an expression of that name (own or shared;
    // trimmed, any case).
    bool has_expression(std::string_view name) const;

private:
    // An expression as a whole face (MakeFlexweightsFromExpression,
    // 0x10105e20): its values above 0 by controller (indices into keys_);
    // every other controller 0. The .vfe weight column is not used.
    using Target = std::vector<std::pair<std::size_t, float>>;
    const Target* target(std::string_view name) const;
    float random();

    std::vector<std::string> keys_; // Controller names, lowercase.
    std::unordered_map<std::string, Target> targets_;
    std::optional<formats::ExpressionSet> phonemes_, own_phonemes_;
    float filter_min_, filter_max_;
    std::uint32_t seed_;
    DispositionFace disposition_;

    // The line: its clock, events, phonemes and loud stretches.
    bool line_ = false;
    float line_start_ = 0; // On the steady clock; from the voice while it plays.
    bool scene_clock_ = false; // A scene's: its clock is its own, not the voice's.
    struct Event {
        ExpressionEvent event;
        const Target* target = nullptr;
    };
    std::vector<Event> events_; // By start.
    std::size_t next_event_ = 0;
    formats::LipFile lip_;
    std::vector<std::pair<float, float>> loud_;
    std::size_t next_loud_ = 0;
    float loud_allowed_ = -1e30f; // m_flLoudExpressionTime: no loud expression until after it.
    // What pulls the face now, in the order it began.
    struct Entry {
        const Target* target = nullptr;
        std::size_t event = 0; // A scene entry: index into events_.
        bool loud = false;     // A loud expression: from `start` on the steady clock.
        float start = 0, hold = 0;
    };
    std::vector<Entry> entries_;
    std::vector<float> face_; // The last face, held while nothing moves it.
};

} // namespace openbl::game
