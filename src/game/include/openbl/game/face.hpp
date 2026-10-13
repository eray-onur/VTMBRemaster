#pragma once

// A character's face over time: the expression its disposition gives it
// (vdata/system/dispositiontable.txt), the expressions it pulls on the loud
// stretches of a voice line (the line's .vcd "loud" events), and the
// lip-sync of what it says. See docs/ANIMATION.md#faces.

#include "openbl/anim/lipsync.hpp"
#include "openbl/formats/expressions.hpp"
#include "openbl/formats/lip.hpp"
#include "openbl/formats/vdata.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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
    float loud_intensity = 0.25f;
    std::vector<std::string> loud_expressions;
    float min_blink = 2.5f, max_blink = 6.0f;
};

// The disposition `name` at `level` (npc.SetDisposition("Anger", 3)): the
// first entry of that name and level, else its level 1, else the first
// whose animation name it is ("Flirt" is Flirtatious's), else Neutral. Each
// starts from Neutral's values, then those of the entry its CopyDataFrom
// names. Without a talking expression of its own, it talks with its
// resting one.
DispositionFace disposition_face(const std::vector<formats::Disposition>& table, std::string_view name, int level);

// Adds an expression to controller values the way Source layers flex
// settings: each key it sets moves from its value v to
// v (1 - min(1, scale * weight)) + scale * value. Unknown names add nothing.
void add_expression(std::map<std::string, float>& controllers, const formats::ExpressionSet& set,
                    std::string_view name, float scale);

class Face {
public:
    // `expressions`: the character's expressions/<model>_expressions.vfe.
    Face(std::optional<formats::ExpressionSet> expressions, std::optional<formats::ExpressionSet> phonemes,
         std::optional<formats::ExpressionSet> own_phonemes, float filter_min, float filter_max,
         std::uint32_t seed);

    void set_disposition(DispositionFace d) { disposition_ = std::move(d); }
    const DispositionFace& disposition() const { return disposition_; }

    // A voice line starts: its phonemes and loud stretches ([start, end] in
    // seconds into the line).
    void speak(formats::LipFile lip, std::vector<std::pair<float, float>> loud);
    // It stopped (ended or cut short).
    void stop() { speaking_ = false; }

    // Controller values at `now` (any clock), the voice `voice_time`
    // seconds in while it plays.
    std::map<std::string, float> controllers(float now, std::optional<float> voice_time);

private:
    float random();

    std::optional<formats::ExpressionSet> expressions_, phonemes_, own_phonemes_;
    float filter_min_, filter_max_;
    std::uint32_t seed_;
    DispositionFace disposition_;
    bool speaking_ = false;
    formats::LipFile lip_;
    std::vector<std::pair<float, float>> loud_;
    std::size_t next_loud_ = 0;
    // The loud expression being pulled.
    struct Loud {
        std::string expression;
        float start = 0.0f, hold = 0.0f;
    };
    std::optional<Loud> loud_layer_;
};

} // namespace openbl::game
