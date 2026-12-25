#pragma once

// A dialogue as a tree, and changes to it that keep it one the game reads as
// meant (docs/MOD_EDITOR.md#dialogue). Which replies are a line's is told by
// the numbers alone (docs/formats/dialogue.md): those after it, as far as the
// next line of the NPC's or starting condition.

#include "openbl/formats/dlg.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace openbl::modding {

using DialogueLines = std::vector<formats::DlgLine>;

// Places in the DialogueLines it was made from.
struct DialogueTree {
    struct Npc {
        std::size_t line = 0;
        int number = 0;
        std::vector<std::size_t> replies;
        std::vector<std::size_t> from; // Replies and starting conditions that lead to it.
    };
    std::vector<Npc> npc;            // The NPC's lines, by number.
    std::vector<std::size_t> starts; // The starting conditions, in the order they are tried.

    const Npc* find(int number) const;
    // The NPC's line that is `line` or that it replies to; null for a start.
    const Npc* around(std::size_t line) const;
};
DialogueTree tree_of(const DialogueLines& lines);

int number_of(const formats::DlgLine& line);
// The number a reply or starting condition leads to, as the game reads it: 0 ends.
int link_of(const formats::DlgLine& line);

// Each gives the new line's place, with a text to start from. A reply is added
// behind the line's others, whose numbers close up if there is none free
// behind them. Throws std::runtime_error if the NPC's next line leaves none.
std::size_t add_npc_line(DialogueLines& lines);
std::size_t add_reply(DialogueLines& lines, int npc);
std::size_t add_start(DialogueLines& lines);
// An NPC's line goes with its replies, which would be the line's before it else.
void remove_line(DialogueLines& lines, std::size_t line);
// Changes places with the reply or starting condition before or behind it.
// Gives its new place; the same if there is none.
std::size_t move_line(DialogueLines& lines, std::size_t line, bool up);
// Puts a line back under its own number, in place of a row without a text.
std::size_t put_line(DialogueLines& lines, const formats::DlgLine& line);

// Where the recordings of an NPC's line are: 'e', or 'f' for a woman's text of
// its own, 'n' for a Malkavian's.
std::string voice_path(const std::string& dialogue, int number, char column);

} // namespace openbl::modding
