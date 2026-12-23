#pragma once

// Patches to KeyValues tables: a mod changes single entries of a file rather
// than bringing its own copy (docs/MODS.md#patches). A patch is KeyValues
// itself, laid out as the file it changes; its keys say what to do:
//
//   Key                 a value: set it (added if there is none);
//                       a block: go into it (added if there is none)
//   +Key                add another, at the end of the block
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
#include <string>
#include <string_view>
#include <vector>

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

} // namespace openbl::formats
