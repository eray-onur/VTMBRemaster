#pragma once

// Lip-sync: a voice line's phonemes (.lip) turned into facial flex
// controller values, as the original's client does each frame. See
// docs/ANIMATION.md#lip-sync.

#include "openbl/formats/expressions.hpp"
#include "openbl/formats/lip.hpp"

#include <map>
#include <string>

namespace openbl::anim {

// The phoneme sets a character speaks with: `defaults`
// (expressions/phonemes.vfe, phonemes_male.vfe for men) finds each phoneme
// by code; `own` (expressions/<model>_phonemes.vfe), if any, replaces the
// setting of the same name.
struct PhonemeSets {
    const formats::ExpressionSet* defaults = nullptr;
    const formats::ExpressionSet* own = nullptr;
};

// Flex controller values by key name, `t` seconds into the voice. Each
// phoneme counts for the part of [t, t + w] it covers, w being its own
// length held between the model's phoneme filter limits
// (MdlFile::phoneme_filter_min, _max); its setting's values are added at
// that scale.
std::map<std::string, float> lip_sync(const formats::LipFile& lip, const PhonemeSets& sets, float t, float filter_min,
                                      float filter_max);

} // namespace openbl::anim
