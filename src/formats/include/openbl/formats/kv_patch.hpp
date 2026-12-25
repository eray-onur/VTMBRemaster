#pragma once

// Patches to KeyValues tables: a mod changes single entries of a file rather
// than bringing its own copy (docs/MODS.md#patches). A patch is KeyValues
// itself, laid out as the file it changes; its keys say what to do:
//
//   Key                 a value: set it (added if there is none);
//                       a block: go into it (added if there is none)
//   +Key                add another, at the end of the block; with selectors,
//                       right behind the one they pick, and +Key[#0] before
//                       the first
//   -Key                remove it
//   =Key                a block: put these contents in place of its own
//
// each with selectors that pick one of several entries of the same key:
//
//   Key[Child=Value]    the one whose Child (a path: Text/TemplateName) has
//                       this value; Key[=Value] a value by itself
//   Key[#2]             the second of those the other selectors leave
//   Key[*]              all of them
//
// Only the text a patch names is changed. All else stays byte for byte: the
// shipped tables have mistakes their readers know.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "openbl/formats/keyvalues.hpp"

namespace openbl::formats {

class KvPatchedText {
public:
    explicit KvPatchedText(std::string text) : text_(std::move(text)) {}

    // Applies a patch of `owner`'s (any number, for `Override`). Its entries
    // are all looked up in the text as it is before it. One that cannot be
    // applied is left out and reported; a patch that does not parse is left
    // out whole.
    void apply(std::string_view patch, std::size_t owner);

    const std::string& text() const { return text_; }

    struct Problem {
        std::size_t owner = 0;
        std::size_t line = 0; // Of the patch.
        std::string message;
    };
    const std::vector<Problem>& problems() const { return problems_; }

    // An entry one owner's patch changed and a later one's changed otherwise.
    struct Override {
        std::size_t owner = 0, loser = 0;
        std::string entry; // The later patch's keys, "Quest[Title=Courier]/DisplayName".
    };
    const std::vector<Override>& overrides() const { return overrides_; }

private:
    // Text a patch wrote, where it is now.
    struct Mark {
        std::size_t begin = 0, end = 0, owner = 0;
    };

    std::string text_;
    std::vector<Mark> marks_;
    std::vector<Problem> problems_;
    std::vector<Override> overrides_;
};

// The patch that makes `to` of `from` (both the text of a table): what a mod
// that brings a whole changed table could bring instead. Comments and spacing
// are not compared, nor in what order entries of different keys stand; that
// of entries of one key is kept. Checked by applying it.
struct KvDiff {
    std::string patch;   // Empty if nothing differs.
    std::string problem; // Not empty: `to` cannot be made by a patch, and why.
};
KvDiff diff_keyvalues(std::string_view from, std::string_view to);

// A table beside the one it was made from, entry by entry, for showing the
// two: the same pairs diff_keyvalues finds. The nodes are the two tables' own.
struct KvCompared {
    const KvNode* now = nullptr;
    const KvNode* was = nullptr; // Null: a new entry.
    bool changed = false;        // It, or something in it, is not as it was.
    std::vector<KvCompared> children;   // Of `now`, in its order.
    std::vector<const KvNode*> gone;    // Children of `was` that are not there any more.
};
KvCompared compare_keyvalues(const std::vector<KvNode>& was, const std::vector<KvNode>& now);

// Entries as a table's text, laid out as the game's are.
std::string write_keyvalues(const std::vector<KvNode>& entries, std::string_view newline = "\r\n");

// Whether two tables say the same, by the measure of diff_keyvalues; if not,
// where they first differ ("Quest/State").
std::optional<std::string> keyvalues_difference(std::string_view a, std::string_view b);

} // namespace openbl::formats
