#pragma once

// Text KeyValues, the nested "key" "value" / "key" { ... } syntax used by
// .vmt materials and many other text files. See docs/formats/materials.md.

#include "openbl/formats/text_diagnostic.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {

struct KvNode {
    std::string key;
    std::string value;           // Leaf nodes only.
    std::vector<KvNode> children; // Block nodes only.
    bool is_block = false;
    std::size_t line = 0; // 1-based line of the key.
    // Where it is in the text, for changing it in place: the whole entry, and
    // its value with its quotes, or what is between a block's braces. A key
    // without a value has an empty body at its end.
    std::size_t begin = 0, end = 0;
    std::size_t body_begin = 0, body_end = 0;

    // Case-insensitive lookup among direct children; first match.
    const KvNode* find(std::string_view child_key) const;
};

using KvDiagnostic = TextDiagnostic;

struct KvDocument {
    std::vector<KvNode> roots;
    std::vector<KvDiagnostic> diagnostics;
};

struct KvOptions {
    // Treat \" inside quoted strings as a literal quote. vdata tables use it;
    // materials must not, as their paths contain backslashes.
    bool escaped_quotes = false;
    // Two backslashes where a token would start comment the line out, as
    // the "//" they were typed for.
    bool backslash_comments = false;
    // An unquoted token runs on through quotes, ending only at whitespace or
    // a brace: the materials' tokenizer (COM_Parse, MaterialSystem.dll
    // 0x100164e0 and engine.dll 0x20115210, whose words end at a character
    // of "{}()'" or one at or below space, never at a quote). So
    // `\\"$envmap" "env_cubemap"` is one junk key and its value (parse_vmt).
    bool quotes_in_words = false;
};

// Never throws on malformed input: problems are recovered from and reported
// as diagnostics. Text is treated as bytes (the game files are Windows-1252).
//   - "//" starts a comment to end of line, "/*" one that ends at "*/".
//   - No escape sequences unless KvOptions::escaped_quotes is set.
//   - Quoted strings may span lines. Unquoted tokens end at whitespace, '"', '{' or '}'.
//   - A string whose closing quote is missing is recovered when the next quote is
//     directly followed by a word character (see docs/formats/materials.md).
//   - Unclosed blocks are closed at end of input; stray '}' at top level are ignored.
KvDocument parse_keyvalues(std::string_view text, const KvOptions& options = {});

// (The length first, where it is called: most names asked about differ in it.)
bool iequals_same_length(std::string_view a, std::string_view b);
inline bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && iequals_same_length(a, b);
}

} // namespace openbl::formats
