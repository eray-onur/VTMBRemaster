#pragma once

// What a computer remembers of its terminal between uses, as vampire.dll's
// CPropHacking keeps it (and saves it): the menus whose password was given
// (m_bSubdirUnlocked), its email's (m_bEmailUnlocked), and each email's
// flags (m_EmailFlags: read, deleted). A computer with "global_email" (the
// havens' PCs) shares its email's flags with every computer of its name,
// through the player's (CBasePlayer::m_GlobalEmailFlags). See
// docs/scripting/computers.md#kept-between-uses.

#include <vector>

namespace openbl::sim {

struct TerminalState {
    std::vector<bool> unlocked; // By menu, in the terminal file's order.
    bool email_unlocked = false;
    std::vector<int> email_flags; // By email: kRead | kDeleted.
    bool solved = false; // A keypad's code given (CPropKeypad's m_bIsUnlocked): done with.
    static constexpr int kRead = 1, kDeleted = 2;
};

} // namespace openbl::sim
