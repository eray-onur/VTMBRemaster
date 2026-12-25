#pragma once

// A dialogue being edited: the conversation as a tree, and the line chosen in
// it beside that (docs/MOD_EDITOR.md#dialogue).

#include "openbl/modding/dialogue.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/modding/project.hpp"
#include "voice_player.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace openbl::editor {

class DialogueView {
public:
    // `was`: the dialogue without the mod (nothing for one of its own); `now`: with it.
    DialogueView(std::string path, const std::string& was, const std::string& now, const modding::ModProject& project, VoicePlayer& voices);
    DialogueView(const DialogueView&) = delete;
    DialogueView& operator=(const DialogueView&) = delete;

    // `problems`: those found in the mod when it was last checked.
    void draw(const std::vector<modding::Finding>& problems);
    void show(int number); // Chooses this line.

    const modding::DialogueLines& lines() const { return now_; }
    bool changed() const { return typed_ || at_ != saved_; }
    void saved() { saved_ = at_; }
    void undo();
    void redo();
    // Takes what is still being typed as an edit, before saving.
    void commit();
    // Why the last edit could not be done; empty once read.
    std::string take_problem() { return std::exchange(problem_, {}); }

private:
    using Field = std::string formats::DlgLine::*;
    enum class Change { Same, Changed, New };
    struct Step {
        modding::DialogueLines lines;
        std::size_t chosen = 0;
    };

    void draw_tree();
    void draw_found();
    void draw_npc(const modding::DialogueTree::Npc& n);
    void draw_reply(std::size_t line);
    void draw_start(std::size_t line);
    void draw_gone();
    void draw_line(const std::vector<modding::Finding>& problems);
    void draw_npc_line(const modding::DialogueTree::Npc& n);
    void draw_reply_line(std::size_t line);
    void draw_start_line(std::size_t line);
    void draw_link(std::size_t line);
    void draw_voice(int number, char column, const char* whose);
    void draw_texts(std::size_t line);
    // A field of the line chosen; true as it changes.
    bool text(const char* label, std::string& value, const char* hint, float lines = 1, bool script = false);
    // A line to click on, which chooses it.
    void entry(std::size_t line, const std::string& label, bool open_ended = false);

    Change change_of(const formats::DlgLine& l) const;
    std::string label_of(std::size_t line) const;
    void choose(std::size_t line);
    // After this frame's drawing, which holds the lines as they are.
    void later(std::function<void()> edit) { edit_ = std::move(edit); }
    void changed_now();
    void rebuild();

    std::string path_;
    const modding::ModProject& project_;
    VoicePlayer& voices_;
    modding::DialogueLines was_, now_;
    modding::DialogueTree tree_;
    std::map<std::string, std::size_t> before_; // The game's lines by number.
    bool editable_ = false;

    std::vector<Step> steps_; // Each as it was after an edit; the first as opened.
    std::size_t at_ = 0, saved_ = 0;
    bool typed_ = false; // Something was typed since the last step.
    std::function<void()> edit_;
    std::string problem_;

    std::size_t chosen_ = static_cast<std::size_t>(-1);
    std::string search_, link_search_;
    bool only_changed_ = false;
    std::map<std::string, bool> there_; // Recordings, looked for now and then.
    double looked_ = -1;
};

} // namespace openbl::editor
