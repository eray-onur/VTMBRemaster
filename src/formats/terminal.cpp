#include "openbl/formats/terminal.hpp"

#include <cstdlib>

namespace openbl::formats {
namespace {

std::string text(const KvNode& block, std::string_view key) {
    const KvNode* n = block.find(key);
    return n && !n->is_block ? n->value : std::string();
}

std::optional<int> number(const KvNode& block, std::string_view key) {
    const KvNode* n = block.find(key);
    if (!n || n->is_block || n->value.empty()) {
        return std::nullopt;
    }
    return std::atoi(n->value.c_str());
}

} // namespace

TerminalDefinition parse_terminal(const KvDocument& doc) {
    TerminalDefinition t;
    for (const KvNode& root : doc.roots) {
        if (!root.is_block || !iequals(root.key, "TerminalDefinition")) {
            continue;
        }
        t.screen_saver = text(root, "screen saver");
        if (const std::string b = text(root, "brackets"); b.size() >= 2) {
            t.brackets = b;
        }
        t.email_username = text(root, "email_username");
        t.email_password = text(root, "email_password");
        t.difficulty = number(root, "difficulty");
        for (const KvNode& block : root.children) {
            if (!block.is_block) {
                continue;
            }
            if (iequals(block.key, "LogonScreen")) {
                for (int i = 0;; ++i) {
                    const KvNode* line = block.find("line" + std::to_string(i));
                    if (!line) {
                        break;
                    }
                    t.logon.push_back(line->value);
                }
            } else if (iequals(block.key, "Email")) {
                t.emails.push_back({text(block, "subject"), text(block, "sender"), text(block, "body"),
                                    text(block, "dependency"), text(block, "runscript"),
                                    number(block, "autodelete").value_or(0) != 0});
            } else if (iequals(block.key, "SubDir")) {
                TerminalMenu m{text(block, "name"), text(block, "password"), text(block, "description"),
                               number(block, "difficulty"), {}};
                for (const KvNode& f : block.children) {
                    if (f.is_block && iequals(f.key, "Function")) {
                        m.functions.push_back({text(f, "name"), text(f, "description"), text(f, "runtext"),
                                               text(f, "runscript"), text(f, "dependency"), number(f, "trigger")});
                    }
                }
                t.menus.push_back(std::move(m));
            }
        }
        break;
    }
    return t;
}

std::optional<std::string> keypad_title(const KvDocument& doc, std::string_view text_id) {
    for (const KvNode& root : doc.roots) {
        for (const KvNode& pad : root.children) {
            if (pad.is_block && iequals(pad.key, "keypad") && iequals(text(pad, "TextID"), text_id)) {
                return text(pad, "TitleText");
            }
        }
    }
    return std::nullopt;
}

} // namespace openbl::formats
