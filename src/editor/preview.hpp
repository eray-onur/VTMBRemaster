#pragma once

// Models, materials, textures, particle effects and sounds shown as the game
// has them, by its own renderer (docs/MOD_EDITOR.md#previews).

#include "imgui_renderer.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/modding/project.hpp"
#include "openbl/render/asset_source.hpp"
#include "openbl/render/character_renderer.hpp"
#include "openbl/render/material_system.hpp"
#include "voice_player.hpp"

#include <memory>
#include <string>
#include <utility>

namespace openbl::editor {

// What the previews share: the game's renderers over the files of the mod
// open, made as they are first needed.
class PreviewStage {
public:
    PreviewStage(rhi::Device& device, ImGuiRenderer& ui, VoicePlayer& sounds)
        : device_(device), ui_(ui), sounds_(sounds) {}
    // Other files, or the same read anew: every preview must be gone. Null: none.
    void set_project(const modding::ModProject* project);

    rhi::Device& device() { return device_; }
    ImGuiRenderer& ui() { return ui_; }
    VoicePlayer& sounds() { return sounds_; }
    const modding::ModProject& project() const { return *project_; }
    const render::AssetSource& assets();
    render::MaterialSystem& materials();
    render::CharacterRenderer& characters();

private:
    rhi::Device& device_;
    ImGuiRenderer& ui_;
    VoicePlayer& sounds_;
    const modding::ModProject* project_ = nullptr;
    formats::BspFile no_map_;
    std::unique_ptr<render::AssetSource> assets_;
    std::unique_ptr<render::MaterialSystem> materials_;
    std::unique_ptr<render::CharacterRenderer> characters_;
};

class Preview {
public:
    virtual ~Preview() = default;
    virtual void draw() = 0; // Its part of the window.
    // What draw() shows, drawn off screen: in the frame, before the window.
    virtual void render(rhi::CommandList&) {}
    std::string take_wanted() { return std::exchange(wanted_, {}); } // Another file asked for.

protected:
    std::string wanted_;
};

// Throws formats::FormatError if the file cannot be read.
std::unique_ptr<Preview> make_preview(PreviewStage& stage, modding::ModProject::Kind kind, const std::string& path);

} // namespace openbl::editor
