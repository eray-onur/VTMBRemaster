#pragma once

// An NPC's body in its disposition's stances, as vampire.dll's
// CAI_BaseNPCTroika plays them: in a conversation (TASK_RUN_DIALOG) and,
// idle, all the while (SCHED_TROIKA_IDLE_DISPOSITION). See
// docs/ANIMATION.md#conversation-stances.

#include "openbl/formats/vdata.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// One entry of vdata/system/dispositiontable.txt as vampire.dll reads it
// (CDispositionTable 0x100eba00). Each entry begins as a copy of a built-in
// template (these defaults), which the Neutral entry replaces once read, so
// the entries after Neutral inherit its values; CopyDataFrom copies another
// entry first.
struct DispositionParams {
    std::string name = "Default";
    int level = 1;
    std::string animation = "neutral"; // Animation Name, lowercased.
    // Stance changes: a pause in a line longer than talking_threshold
    // seconds changes stance with talking_chance percent; waiting for the
    // player, standing_threshold seconds after the last change, with
    // standing_chance; fidget_chance picks a fidget while waiting.
    float talking_threshold = 35.0f;
    int talking_chance = 20;
    float standing_threshold = 10.0f;
    int standing_chance = 10;
    int fidget_chance = 20;
    // The eyes (EyeTarget): how fast they follow their target (a fraction
    // per update), where they rest (a keypad direction; 0: the target), the
    // directions a glance steps through (-1: none; all -1: one at random),
    // seconds between glances and each one held, and how fast a glance turns.
    float eye_turn_rate = 0.95f;
    int default_direction = 0;
    std::array<int, 3> fidget_points{-1, -1, -1};
    float min_interval = 8.0f, max_interval = 16.0f;
    float hold_min = 0.5f, hold_max = 2.0f;
    float fidget_turn_rate = 0.5f;
};

std::vector<DispositionParams> resolve_dispositions(const std::vector<formats::Disposition>& table);

// vampire.dll's lookup (0x100ec530): from `level` down to 1, the first entry
// at that level whose name begins with `name` (case-insensitive), so "Flirt"
// finds "Flirtatious". Not found: Neutral at level 1, as SetDisposition
// falls back; the table's first entry when it has no Neutral either.
std::size_t find_disposition(const std::vector<DispositionParams>& table, std::string_view name, int level);

// A sequence of the NPC's model: its label, seconds per pass, and whether it loops.
struct StanceSequence {
    std::string label;
    float duration = 0;
    bool looping = true;
};

// One disposition's stances on one model (vampire.dll 0x100ec640): the
// sequences stance_<animation>_idle_<k>, _fidget_<k> and _trans_<k>_<j>,
// k and j 1 to 3. A missing idle_1 is the model's heaviest ACT_IDLE
// sequence; a missing idle_2 or idle_3 is idle_1; a missing fidget is its
// stance's idle, a missing transition the idle it leads to.
struct StanceSet {
    std::array<StanceSequence, 3> idle, fidget;
    std::array<std::array<StanceSequence, 3>, 3> trans;
};

class ConversationBody {
public:
    // `find`: the NPC's model's sequence by label (case-insensitive), null
    // if it has none; `heaviest`: its heaviest ACT_IDLE sequence.
    using Find = std::function<std::optional<StanceSequence>(std::string_view label)>;
    ConversationBody(Find find, std::function<std::optional<StanceSequence>()> heaviest, std::uint32_t seed);

    // The stances `animation` names on this model, read once.
    const StanceSet& stances(const std::string& animation);

    // The NPC's disposition (npc.SetDisposition). A change switches its body
    // at once (vampire.dll 0x102c0f70): to stance_trans_<from>_<k>_<to>_<k>,
    // else stance_trans_<from>_1_<to>_1, else the new disposition's idle in
    // the same stance k. The first only sets it.
    void set_disposition(const DispositionParams& d, float now);
    // The stance's idle from `now` (a conversation starts, or the NPC is
    // first seen idle), `phase` (0 to 1) of the way through its cycle, so
    // crowds do not move together. (The original lets the sequence playing
    // finish first, and starts at 0; OpenBL crossfades at once.)
    void begin(float now, float phase = 0.0f);
    // To `now`: where the sequence shown has finished, the next. Speaking
    // (`talking`), its stance's idle. Otherwise, back to the idle after a
    // fidget or a change; else a fidget with fidget_chance, else,
    // standing_threshold seconds after the last change, another stance with
    // standing_chance; else the idle. `Twice`: outside conversations the
    // original picks twice in the same think and shows the second
    // (SetActivity, then MaintainActivity: 0x10272684, 0x102728a1), so a
    // first pick's change shows without its transition, its fidget not at
    // all, and stances change about twice as often.
    enum class Picks { Once, Twice };
    void update(float now, bool talking, Picks picks = Picks::Once);
    // The next update picks at once (an NPC back from something else).
    void expire(float now) { ends_ = std::min(ends_, now); }
    // A pause of `seconds` in the line (a .vcd silence event) begins: longer
    // than talking_threshold, another stance with talking_chance, at once.
    void silence(float seconds, float now);
    // A .vcd sequence event: `label` from `now` at its own pace, then the
    // stance. False if the model has no such sequence.
    bool sequence(std::string_view label, float now);
    // The line was cut short: a sequence event still playing gives way to
    // the stance (vampire.dll's StopDialog snaps; OpenBL crossfades).
    void interrupt(float now);

    // What to show: a sequence's label; a new number starts it over.
    const std::string& label() const { return shown_.label; }
    std::uint32_t number() const { return number_; }
    // Where in its cycle the sequence shown started (begin's phase; else 0).
    float start_cycle() const { return start_cycle_; }
    int stance() const { return stance_; }
    bool has_disposition() const { return disposition_.has_value(); }

private:
    void show(const StanceSequence& s, float now);
    StanceSequence pick(float now, bool talking);
    StanceSequence change_stance(float now);
    int roll(); // 1 to 100, as RandomInt(1, 100).

    Find find_;
    std::function<std::optional<StanceSequence>()> heaviest_;
    std::map<std::string, StanceSet> sets_;
    std::optional<DispositionParams> disposition_;
    const StanceSet* set_ = nullptr;
    int stance_ = 0;           // m_CurrStance, 0 to 2.
    float stance_time_ = 0;    // m_flStanceTime: when the stance last changed.
    bool fidgeting_ = false;   // m_bInDispositionFidget.
    bool changing_ = false;    // m_bInStanceChange.
    bool scripted_ = false;    // Showing a .vcd sequence event.
    StanceSequence shown_;
    float ends_ = 0; // When the shown sequence finishes.
    float start_cycle_ = 0;
    std::uint32_t number_ = 0;
    std::uint32_t seed_;
};

} // namespace openbl::game
