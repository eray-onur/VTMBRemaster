#include "openbl/modding/dialogue.hpp"

#include "openbl/game/dialogue.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

namespace openbl::modding {

namespace {

using formats::DlgLine;
using Row = game::Dialogue::Row;

Row row(const DlgLine& l) { return game::Dialogue::row_of(l); }

// The lines there are, by number.
std::vector<std::size_t> in_order(const DialogueLines& lines) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (row(lines[i]) != Row::None) {
            out.push_back(i);
        }
    }
    std::stable_sort(out.begin(), out.end(), [&](std::size_t a, std::size_t b) { return number_of(lines[a]) < number_of(lines[b]); });
    return out;
}

// The first number past every line, `tens` further on.
int past_all(const DialogueLines& lines, int tens) {
    int last = 0;
    for (const DlgLine& l : lines) {
        last = std::max(last, number_of(l));
    }
    return last == 0 ? 1 : (last / 10 + tens) * 10 + 1;
}

void swap_words(DlgLine& a, DlgLine& b) {
    std::swap(a, b);
    std::swap(a.index, b.index);
    std::swap(a.source_line, b.source_line);
}

} // namespace

int number_of(const DlgLine& line) { return std::atoi(line.index.c_str()); }
int link_of(const DlgLine& line) { return std::atoi(game::Dialogue::field(line.next).c_str()); }

const DialogueTree::Npc* DialogueTree::find(int number) const {
    const auto it = std::lower_bound(npc.begin(), npc.end(), number, [](const Npc& n, int v) { return n.number < v; });
    return it != npc.end() && it->number == number ? &*it : nullptr;
}

const DialogueTree::Npc* DialogueTree::around(std::size_t line) const {
    for (const Npc& n : npc) {
        if (n.line == line || std::find(n.replies.begin(), n.replies.end(), line) != n.replies.end()) {
            return &n;
        }
    }
    return nullptr;
}

DialogueTree tree_of(const DialogueLines& lines) {
    DialogueTree out;
    bool replies = false; // Of the line before them.
    for (const std::size_t i : in_order(lines)) {
        switch (row(lines[i])) {
        case Row::Npc:
            out.npc.push_back({i, number_of(lines[i]), {}, {}});
            replies = true;
            break;
        case Row::Start:
            out.starts.push_back(i);
            replies = false;
            break;
        default:
            if (replies) {
                out.npc.back().replies.push_back(i);
            }
        }
    }
    const auto lead = [&](std::size_t from) {
        const int to = link_of(lines[from]);
        const auto it = std::find_if(out.npc.begin(), out.npc.end(), [&](const auto& n) { return n.number == to; });
        if (to != 0 && it != out.npc.end()) {
            it->from.push_back(from);
        }
    };
    for (const std::size_t s : out.starts) {
        lead(s);
    }
    for (std::size_t n = 0; n < out.npc.size(); ++n) {
        for (const std::size_t r : out.npc[n].replies) {
            if (row(lines[r]) != Row::AutoEnd) { // Its link is never followed.
                lead(r);
            }
        }
    }
    return out;
}

std::size_t put_line(DialogueLines& lines, const DlgLine& line) {
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].index == line.index && row(lines[i]) == Row::None) {
            lines[i] = line;
            return i;
        }
    }
    lines.push_back(line);
    return lines.size() - 1;
}

std::size_t add_npc_line(DialogueLines& lines) {
    DlgLine l;
    l.index = std::to_string(past_all(lines, 1));
    l.male_text = l.female_text = "New line.";
    l.next = "#";
    return put_line(lines, l);
}

std::size_t add_reply(DialogueLines& lines, int npc) {
    const DialogueTree tree = tree_of(lines);
    const DialogueTree::Npc* of = tree.find(npc);
    if (!of) {
        throw std::runtime_error("there is no line " + std::to_string(npc) + " of the NPC's");
    }
    int next = std::numeric_limits<int>::max(); // The line after its replies.
    for (const std::size_t i : in_order(lines)) {
        const int number = number_of(lines[i]);
        const Row kind = row(lines[i]);
        if (number > npc && (kind == Row::Npc || kind == Row::Start)) {
            next = number;
            break;
        }
    }
    int number = of->replies.empty() ? npc + 1 : number_of(lines[of->replies.back()]) + 1;
    if (number >= next) {
        if (npc + static_cast<int>(of->replies.size()) + 1 >= next) {
            throw std::runtime_error("there is no number free for another reply: line " + std::to_string(npc) + " has all up to line " +
                                     std::to_string(next) + ". Change one of its replies, or lead on to a new line that has more.");
        }
        // Rows without a text that have the numbers needed go: they are no lines.
        number = npc;
        std::vector<std::size_t> replies = of->replies;
        std::vector<std::string> wanted;
        for (const std::size_t r : replies) {
            wanted.push_back(std::to_string(++number));
            lines[r].index = wanted.back();
        }
        std::erase_if(lines, [&](const DlgLine& l) {
            return row(l) == Row::None && std::find(wanted.begin(), wanted.end(), l.index) != wanted.end();
        });
        ++number;
    }
    DlgLine l;
    l.index = std::to_string(number);
    l.male_text = l.female_text = "New reply.";
    l.next = "0";
    return put_line(lines, l);
}

std::size_t add_start(DialogueLines& lines) {
    const DialogueTree tree = tree_of(lines);
    int number = past_all(lines, 2); // Leaves the last line's replies some room.
    if (!tree.starts.empty()) {
        // Behind the last, unless something is there.
        const int behind = number_of(lines[tree.starts.back()]) + 1;
        const bool taken = std::any_of(lines.begin(), lines.end(), [&](const DlgLine& l) {
            return number_of(l) == behind && row(l) != Row::None;
        });
        number = taken ? number : behind;
    }
    DlgLine l;
    l.index = std::to_string(number);
    l.male_text = l.female_text = "(Starting Condition)";
    l.next = tree.npc.empty() ? "1" : std::to_string(tree.npc.front().number);
    return put_line(lines, l);
}

void remove_line(DialogueLines& lines, std::size_t line) {
    const DialogueTree tree = tree_of(lines);
    std::vector<std::size_t> gone{line};
    if (const DialogueTree::Npc* n = tree.around(line); n && n->line == line) {
        gone.insert(gone.end(), n->replies.begin(), n->replies.end());
    }
    std::sort(gone.rbegin(), gone.rend());
    for (const std::size_t i : gone) {
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

std::size_t move_line(DialogueLines& lines, std::size_t line, bool up) {
    const DialogueTree tree = tree_of(lines);
    const DialogueTree::Npc* n = tree.around(line);
    const std::vector<std::size_t>& among = n ? n->replies : tree.starts;
    const auto it = std::find(among.begin(), among.end(), line);
    if (it == among.end() || (up ? it == among.begin() : std::next(it) == among.end())) {
        return line;
    }
    const std::size_t other = up ? *std::prev(it) : *std::next(it);
    swap_words(lines[line], lines[other]);
    return other;
}

std::string voice_path(const std::string& dialogue, int number, char column) {
    std::string folder = dialogue;
    if (folder.ends_with(".dlg")) {
        folder.resize(folder.size() - 4);
    }
    return "sound/character/" + folder + "/line" + std::to_string(number) + "_col_" + column + ".mp3";
}

} // namespace openbl::modding
