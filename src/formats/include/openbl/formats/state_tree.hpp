#pragma once

// OpenBL's own saves (docs/formats/openbl_saves.md) are a tree of KeyValues
// text. Keys and values may hold anything (Python statements with quotes,
// backslashes and line breaks), so the file percent-encodes '%', '"', '\',
// '{', '}' and control characters, and reading decodes them.

#include "openbl/formats/keyvalues.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace openbl::formats {

// The tree as text, one key per line, blocks indented by tabs.
std::string write_state_tree(const KvNode& root);
// The first root of the text, decoded; nullopt if it has none or it is not
// a block.
std::optional<KvNode> read_state_tree(std::string_view text);
// The root with the values before its first block only, from the beginning of
// a tree's text (a save's title, map and play time, of its megabytes);
// nullopt if the text given ends before that block.
std::optional<KvNode> read_state_head(std::string_view text);

// Building and reading trees.
KvNode& add_block(KvNode& parent, std::string key);
void add_value(KvNode& parent, std::string key, std::string value);
void add_number(KvNode& parent, std::string key, double value);
// The first value of `key` (case-sensitive); empty or the fallback if absent.
std::string_view value_of(const KvNode& node, std::string_view key);
double number_of(const KvNode& node, std::string_view key, double fallback = 0.0);
const KvNode* block_of(const KvNode& node, std::string_view key);

} // namespace openbl::formats
