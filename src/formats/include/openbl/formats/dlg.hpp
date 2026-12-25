#pragma once

// Dialogue trees (.dlg). One line per record, each record a run of 13
// brace-delimited fields. See docs/formats/dialogue.md.

#include "openbl/formats/text_diagnostic.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {

struct DlgLine {
    std::size_t source_line = 0; // 1-based line in the file where the record starts.
    std::string index;           // Usually equals the record's position (1-based); kept as written.
    std::string male_text;       // NPC lines: spoken to a male player. Player lines: the male player's reply.
    std::string female_text;
    // "#" marks an NPC line. On a player reply: the index of the NPC line it
    // leads to, "0" to end the conversation, or a script expression such as
    // "RandomLine([571, 561])". Empty on placeholder rows.
    std::string next;
    std::string condition; // Script expression; on NPC lines mostly a statement run when the line plays (unverified).
    std::string action;    // Script statements run when the line is chosen or spoken.
    std::array<std::string, 6> unused; // Columns 6-11, empty in shipped files apart from a note.
    std::string malkavian_text;        // Alternative text for Malkavian players; empty means use the normal text.

    bool is_npc() const { return next == "#"; }
    bool is_placeholder() const;            // No text, link, condition or action.
    std::optional<int> number() const;      // index as an integer, if numeric.
    std::optional<int> next_number() const; // next as an integer, if numeric.
};

struct DlgFile {
    std::vector<DlgLine> lines; // In file order, including placeholder rows.
    std::vector<TextDiagnostic> diagnostics;
};

// Text is treated as bytes (Windows-1252). Never throws.
DlgFile parse_dlg(std::string_view text);

// A dialogue's text, a record a line. None of the fields may hold a brace.
std::string write_dlg(const std::vector<DlgLine>& lines);

// A dialogue with mods' patches in it (docs/MODS.md#dialogue). A patch is
// records itself. One whose number the dialogue has changes that record: an
// empty field, or one left off the end, stays as it was, and {-} empties it.
// Any other is added at the end. All else stays byte for byte.
class DlgPatchedText {
public:
    explicit DlgPatchedText(std::string text) : text_(std::move(text)) {}

    // Applies a patch of `owner`'s. What cannot be done is left out and
    // reported.
    void apply(std::string_view patch, std::size_t owner);

    const std::string& text() const { return text_; }

    struct Problem {
        std::size_t owner = 0;
        std::size_t line = 0; // Of the patch.
        std::string message;
    };
    const std::vector<Problem>& problems() const { return problems_; }

    // A field one owner's patch set and a later one's set otherwise.
    struct Override {
        std::size_t owner = 0, loser = 0;
        std::string entry; // "line 12, condition".
    };
    const std::vector<Override>& overrides() const { return overrides_; }

private:
    struct Written {
        std::string index;
        std::size_t field = 0, owner = 0;
        std::string value;
    };

    std::string text_;
    std::vector<Written> written_;
    std::vector<Problem> problems_;
    std::vector<Override> overrides_;
};

// The patch that makes the dialogue `to` of `from`, as diff_keyvalues for
// tables: rows without a text are no lines (docs/formats/dialogue.md) and
// their order in the file does not matter. Checked by applying it.
struct DlgDiff {
    std::string patch;   // Empty if nothing differs.
    std::string problem; // Not empty: `to` cannot be made by a patch, and why.
};
DlgDiff diff_dlg(std::string_view from, std::string_view to);

} // namespace openbl::formats
