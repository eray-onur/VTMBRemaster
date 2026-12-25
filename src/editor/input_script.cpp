#include "input_script.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace openbl::editor {

namespace {

std::optional<ImGuiKey> key_of(const std::string& name) {
    static constexpr std::pair<const char*, ImGuiKey> kNames[] = {
        {"enter", ImGuiKey_Enter}, {"escape", ImGuiKey_Escape}, {"tab", ImGuiKey_Tab}, {"delete", ImGuiKey_Delete},
        {"backspace", ImGuiKey_Backspace}, {"home", ImGuiKey_Home}, {"end", ImGuiKey_End}, {"up", ImGuiKey_UpArrow},
        {"down", ImGuiKey_DownArrow}, {"left", ImGuiKey_LeftArrow}, {"right", ImGuiKey_RightArrow}, {"f5", ImGuiKey_F5}, {"f6", ImGuiKey_F6}, {"f7", ImGuiKey_F7}};
    for (const auto& [n, key] : kNames) {
        if (name == n) {
            return key;
        }
    }
    if (name.size() == 1 && std::isalpha(static_cast<unsigned char>(name[0]))) {
        return static_cast<ImGuiKey>(ImGuiKey_A + (std::tolower(static_cast<unsigned char>(name[0])) - 'a'));
    }
    return std::nullopt;
}

} // namespace

InputScript::InputScript(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) {
        throw std::runtime_error("cannot read the script " + file.string());
    }
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::istringstream words(line);
        std::string verb;
        words >> verb;
        if (verb.empty() || verb[0] == '#') {
            continue;
        }
        if (verb == "click" || verb == "rclick" || verb == "dclick") {
            std::string x, y;
            words >> x >> y;
            const std::string button = verb == "rclick" ? "1" : "0";
            steps_.push_back("move " + x + " " + y);
            for (int i = 0; i < (verb == "dclick" ? 2 : 1); ++i) {
                steps_.push_back("press " + button);
                steps_.push_back("release " + button);
            }
            steps_.push_back("wait 3");
        } else if (verb == "drag") {
            std::string x, y, to_x, to_y;
            words >> x >> y >> to_x >> to_y;
            for (const std::string& step : {"move " + x + " " + y, std::string("press 0"), "move " + to_x + " " + to_y,
                                            std::string("wait 2"), std::string("release 0"), std::string("wait 2")}) {
                steps_.push_back(step);
            }
        } else if (verb == "key") {
            std::string name;
            words >> name;
            steps_.push_back("keydown " + name);
            steps_.push_back("keyup " + name);
            steps_.push_back("wait 2");
        } else {
            steps_.push_back(line);
        }
    }
}

std::optional<std::filesystem::path> InputScript::update() {
    if (wait_ > 0) {
        --wait_;
        return std::nullopt;
    }
    if (steps_.empty()) {
        return std::nullopt;
    }
    const std::string line = steps_.front();
    steps_.pop_front();
    std::istringstream words(line);
    std::string verb;
    words >> verb;
    ImGuiIO& io = ImGui::GetIO();
    if (verb == "move" || verb == "wheel") {
        float x = 0, y = 0, n = 0;
        words >> x >> y >> n;
        io.AddMousePosEvent(x, y);
        if (n != 0) {
            io.AddMouseWheelEvent(0, n);
        }
    } else if (verb == "press" || verb == "release") {
        int button = 0;
        words >> button;
        io.AddMouseButtonEvent(button, verb == "press");
    } else if (verb == "type") {
        io.AddInputCharactersUTF8(line.substr(std::min<std::size_t>(5, line.size())).c_str());
    } else if (verb == "keydown" || verb == "keyup") {
        std::string name;
        words >> name;
        const bool down = verb == "keydown";
        if (name.starts_with("ctrl+")) {
            io.AddKeyEvent(ImGuiMod_Ctrl, down);
            name.erase(0, 5);
        }
        if (const auto key = key_of(name)) {
            io.AddKeyEvent(*key, down);
        } else {
            std::cerr << "script: no key " << name << "\n";
        }
    } else if (verb == "open") {
        std::string file;
        std::getline(words >> std::ws, file);
        opened_ = file;
    } else if (verb == "wait") {
        words >> wait_;
    } else if (verb == "snap") {
        std::string file;
        std::getline(words >> std::ws, file);
        return std::filesystem::path(file);
    } else {
        std::cerr << "script: " << line << "?\n";
    }
    return std::nullopt;
}

} // namespace openbl::editor
