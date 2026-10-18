#include "openbl/formats/state_tree.hpp"

#include <cstdio>
#include <cstdlib>

namespace openbl::formats {

namespace {

std::string encode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 32 || c == 127 || c == '%' || c == '"' || c == '\\' || c == '{' || c == '}') {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        } else {
            out += ch;
        }
    }
    return out;
}

int hex_digit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::string decode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && hex_digit(text[i + 1]) >= 0 && hex_digit(text[i + 2]) >= 0) {
            out += static_cast<char>(hex_digit(text[i + 1]) * 16 + hex_digit(text[i + 2]));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

void write(const KvNode& node, int depth, std::string& out) {
    out.append(static_cast<std::size_t>(depth), '\t');
    out += '"' + encode(node.key) + '"';
    if (!node.is_block) {
        out += " \"" + encode(node.value) + "\"\n";
        return;
    }
    out += '\n';
    out.append(static_cast<std::size_t>(depth), '\t');
    out += "{\n";
    for (const KvNode& child : node.children) {
        write(child, depth + 1, out);
    }
    out.append(static_cast<std::size_t>(depth), '\t');
    out += "}\n";
}

void decode_tree(KvNode& node) {
    node.key = decode(node.key);
    node.value = decode(node.value);
    for (KvNode& child : node.children) {
        decode_tree(child);
    }
}

} // namespace

std::string write_state_tree(const KvNode& root) {
    std::string out;
    write(root, 0, out);
    return out;
}

std::optional<KvNode> read_state_tree(std::string_view text) {
    KvDocument doc = parse_keyvalues(text);
    if (doc.roots.empty() || !doc.roots.front().is_block) {
        return std::nullopt;
    }
    KvNode root = std::move(doc.roots.front());
    decode_tree(root);
    return root;
}

KvNode& add_block(KvNode& parent, std::string key) {
    KvNode& node = parent.children.emplace_back();
    node.key = std::move(key);
    node.is_block = true;
    return node;
}

void add_value(KvNode& parent, std::string key, std::string value) {
    KvNode& node = parent.children.emplace_back();
    node.key = std::move(key);
    node.value = std::move(value);
}

void add_number(KvNode& parent, std::string key, double value) {
    char text[40];
    std::snprintf(text, sizeof(text), "%.17g", value);
    add_value(parent, std::move(key), text);
}

std::string_view value_of(const KvNode& node, std::string_view key) {
    for (const KvNode& child : node.children) {
        if (!child.is_block && child.key == key) {
            return child.value;
        }
    }
    return {};
}

double number_of(const KvNode& node, std::string_view key, double fallback) {
    const std::string text(value_of(node, key));
    if (text.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    return end == text.c_str() ? fallback : v;
}

const KvNode* block_of(const KvNode& node, std::string_view key) {
    for (const KvNode& child : node.children) {
        if (child.is_block && child.key == key) {
            return &child;
        }
    }
    return nullptr;
}

} // namespace openbl::formats
