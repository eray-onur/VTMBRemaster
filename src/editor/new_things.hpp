#pragma once

// The dialogs that make a new discipline, clan, history, feat, item or quest
// (openbl/modding/templates.hpp).

#include "openbl/modding/templates.hpp"

#include <optional>
#include <string>

namespace openbl::editor {

class NewThings {
public:
    enum class Kind { Discipline, Clan, History, Feat, Item, Quest };

    void open(Kind kind, const modding::ModProject& project);
    // Draws the dialog that is open. True once its "Make it" is pressed:
    // make() then does it.
    bool draw();
    // Throws std::runtime_error with what is missing; the dialog stays open.
    modding::Made make(modding::ModProject& project);
    // How a script or dialogue uses what was made.
    std::string use_of(const modding::Made& made) const;

private:
    void head(std::string& id, std::string& name, std::string& text, const char* text_label);
    void discipline();
    void clan();
    void history();
    void feat();
    void item();
    void quest();

    Kind kind_ = Kind::Discipline;
    bool open_ = false;
    bool own_id_ = false; // The id was typed, so it no longer follows the name.
    std::string mod_id_;  // The start of a suggested id.
    std::string search_;  // In a list that is open.
    modding::TemplateChoices choices_;
    modding::NewDiscipline discipline_;
    modding::NewClan clan_;
    modding::NewHistory history_;
    modding::NewFeat feat_;
    modding::NewItem item_;
    modding::NewQuest quest_;
};

} // namespace openbl::editor
