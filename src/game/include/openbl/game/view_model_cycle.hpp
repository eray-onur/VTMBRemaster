#pragma once

// vdebug_wpn_anims_cycle (docs/UI.md#the-games-commands): while it is on,
// the weapon in first person plays a list of animations one after another in
// place of its idle (CWeaponRanged's WeaponIdle, vampire.dll 0x10239350).
// Mods play their own with it (the Unofficial Patch's casting hands).

#include <cstddef>
#include <string>
#include <vector>

namespace openbl::game {

class ViewModelCycle {
public:
    ViewModelCycle() { reset(); }

    // Its commands: the list emptied (_clear, 0x10237c30), the shipped one
    // back (_reset, 0x10237ce0), and one added, 20 at most (_add, 0x10237e90).
    void clear() {
        list_.clear();
        at_ = 0;
    }
    void reset() {
        list_ = {"ACT_VM_DRAW",       "ACT_VM_IDLE",     "ACT_VM_FIDGET",  "ACT_VM_PRIMARYATTACK", "ACT_VM_EMPTIED",
                 "ACT_VM_IDLE_EMPTY", "ACT_VM_DRYFIRE",  "ACT_VM_RELOAD",  "ACT_VM_TOPRIMARY2",    "ACT_VM_LOWER",
                 "ACT_VM_DRAW2",      "ACT_VM_IDLE2",    "ACT_VM_FIDGET2", "ACT_VM_FIRE2",         "ACT_VM_EMPTIED2",
                 "ACT_VM_IDLE2_EMPTY", "ACT_VM_DRYFIRE2", "ACT_VM_RELOAD2", "ACT_VM_TOPRIMARY1",    "ACT_VM_LOWER2"};
        at_ = 0;
    }
    void add(std::string activity) {
        if (list_.size() < 20) {
            list_.push_back(std::move(activity));
        }
    }
    const std::vector<std::string>& list() const { return list_; }

    // The next to play; empty for an empty list. The place moves on first,
    // so a new list starts at its second (the patch's scripts put one there
    // to be passed over). *OpenBL's:* past the last it starts again at once;
    // the original reads one more, whatever is there.
    std::string next() {
        if (list_.empty()) {
            return {};
        }
        at_ = at_ + 1 < list_.size() ? at_ + 1 : 0;
        return list_[at_];
    }

private:
    std::vector<std::string> list_;
    std::size_t at_ = 0;
};

} // namespace openbl::game
