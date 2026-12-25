// The mod editor (docs/MOD_EDITOR.md).

#include "editor.hpp"
#include "imgui_renderer.hpp"
#include "input_script.hpp"

#include "openbl/formats/image_write.hpp"
#include "openbl/platform/desktop.hpp"
#include "openbl/platform/window.hpp"
#include "openbl/rhi/vulkan.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/mod_list.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace openbl;

namespace {

constexpr const char* kUsage =
    "usage: VTMBModEditor [--game DIR] [--user-dir DIR] [--mod NAME] [--open FILE]... [--size WxH] [--script FILE] [--validation]\n";

struct Options {
    std::optional<fs::path> game, user_dir, script;
    std::string mod;
    std::vector<std::string> files;
    std::uint32_t width = 1600, height = 950;
    bool validation = false;
};

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                throw std::runtime_error(a + " needs a value\n" + kUsage);
            }
            return argv[++i];
        };
        if (a == "--game") {
            o.game = next();
        } else if (a == "--user-dir") {
            o.user_dir = next();
        } else if (a == "--mod") {
            o.mod = next();
        } else if (a == "--open") {
            o.files.push_back(next());
        } else if (a == "--script") {
            o.script = next();
        } else if (a == "--size") {
            const std::string s = next();
            if (std::sscanf(s.c_str(), "%ux%u", &o.width, &o.height) != 2) {
                throw std::runtime_error("--size expects WxH");
            }
        } else if (a == "--validation") {
            o.validation = true;
        } else {
            throw std::runtime_error("unknown argument " + a + "\n" + kUsage);
        }
    }
    return o;
}

// The game's folder: the one the game itself was given (docs/MODS.md#game-folder),
// OPENBL_GAME_DIR, one installed, or one the user picks.
std::optional<fs::path> find_game(const fs::path& user_dir, const platform::Window& window) {
    if (const auto chosen = vfs::read_game_dir(user_dir)) {
        return chosen;
    }
    if (const char* env = std::getenv("OPENBL_GAME_DIR"); env && *env) {
        return fs::path(env);
    }
    for (const auto& c : platform::game_install_candidates()) {
        if (const auto root = vfs::install_root(c.dir)) {
            return root;
        }
    }
    while (const auto picked = platform::pick_folder("Choose the folder Bloodlines is installed in", {}, &window)) {
        if (const auto root = vfs::install_root(*picked)) {
            vfs::write_game_dir(user_dir, *root);
            return root;
        }
        platform::show_error("OpenBL Mod Editor", "Bloodlines is not in this folder. Choose the one with its \"Vampire\" folder in it.");
    }
    return std::nullopt;
}

void load_fonts(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::GetStyle().FontSizeBase = 17.0f;
    ImGui::GetStyle().FontScaleDpi = scale;
    // The system's, if they are where Windows has them; ImGui's own else.
    const auto add = [&](const char* file) {
        std::error_code ec;
        const fs::path path = fs::path(std::getenv("WINDIR") ? std::getenv("WINDIR") : "C:/Windows") / "Fonts" / file;
        if (!fs::exists(path, ec) || !io.Fonts->AddFontFromFileTTF(path.string().c_str())) {
            io.Fonts->AddFontDefault();
        }
    };
    add("segoeui.ttf");
    add("consola.ttf"); // Last: the scripts'.
}

int run(const Options& o) {
    const fs::path user_dir = o.user_dir ? *o.user_dir : platform::user_data_dir();
    platform::Window window({"OpenBL Mod Editor", o.width, o.height});
    const auto game = o.game ? o.game : find_game(user_dir, window);
    if (!game) {
        return 0;
    }
    if (!vfs::GameFileSystem::find_content_dir(*game)) {
        throw std::runtime_error("Bloodlines is not in " + game->string());
    }
    const auto root = vfs::install_root(*game);

    rhi::VulkanOptions vo;
    vo.validation = o.validation;
    const auto device = rhi::create_vulkan_device(window, vo);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    ImGui::StyleColorsDark();
    const float scale = o.script ? 1.0f : SDL_GetWindowDisplayScale(window.handle());
    ImGuiStyle& style = ImGui::GetStyle();
    style.FrameRounding = 3;
    style.GrabRounding = 3;
    style.WindowPadding = {10, 10};
    style.Colors[ImGuiCol_WindowBg] = {0.09f, 0.09f, 0.10f, 1};
    style.Colors[ImGuiCol_PopupBg] = {0.12f, 0.12f, 0.14f, 1};
    style.Colors[ImGuiCol_FrameBg] = {0.20f, 0.20f, 0.23f, 1};
    style.Colors[ImGuiCol_FrameBgHovered] = {0.26f, 0.26f, 0.30f, 1};
    style.ScaleAllSizes(scale);
    load_fonts(scale);
    ImGui_ImplSDL3_InitForOther(window.handle());

    std::optional<editor::InputScript> script;
    if (o.script) {
        script.emplace(*o.script); // The user's mouse and keys do not mix with it.
    } else {
        window.set_event_hook([](const void* e) { ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(e)); });
    }

    {
        editor::ImGuiRenderer renderer(*device);
        editor::Settings settings{root ? *root : *game, user_dir, {}};
#ifdef _WIN32
        const fs::path program = platform::program_dir() / "VTMBRemastered.exe";
#else
        const fs::path program = platform::program_dir() / "VTMBRemastered";
#endif
        if (std::error_code ec; fs::exists(program, ec)) {
            settings.game_program = program;
        }
        editor::Editor app(settings, *device, renderer);
        if (!o.mod.empty()) {
            app.open_mod(o.mod);
            for (const std::string& file : o.files) {
                app.open_file(file);
            }
        }
        std::string title;
        while (!app.closed()) {
            if (!window.poll_events()) {
                app.ask_to_close();
            }
            if (window.minimized()) {
                SDL_Delay(50);
                continue;
            }
            if (app.title() != title) {
                title = app.title();
                window.set_title(title);
            }
            ImGui_ImplSDL3_NewFrame();
            std::optional<fs::path> snap;
            if (script) {
                if (script->done()) {
                    break;
                }
                snap = script->update();
                if (const std::string file = script->take_opened(); !file.empty()) {
                    app.open_file(file);
                }
            }
            ImGui::NewFrame();
            app.draw();
            ImGui::Render();
            ImDrawData& data = *ImGui::GetDrawData();
            renderer.update_textures(data);
            if (snap) {
                device->request_capture();
            }
            rhi::FrameDesc fd;
            if (rhi::CommandList* commands = device->begin_frame(fd)) {
                app.render(*commands);
                renderer.draw(*commands, data);
                device->end_frame();
            }
            if (snap) {
                if (const auto image = device->take_capture()) {
                    formats::write_png(*snap, image->rgba, image->width, image->height);
                }
            }
            // With nothing going on there is no need of the screen's full rate.
            if (!script && !SDL_GetKeyboardFocus()) {
                SDL_Delay(30);
            }
        }
    }
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    bool alone = false; // A script's run: no box that waits for a click.
    try {
        const Options o = parse(argc, argv);
        alone = o.script.has_value();
        platform::log_without_terminal((o.user_dir ? *o.user_dir : platform::user_data_dir()) / "editor.log");
        return run(o);
    } catch (const std::exception& e) {
        std::cerr << "VTMBModEditor: " << e.what() << "\n";
        if (!alone) {
            platform::show_error("OpenBL Mod Editor", e.what());
        }
        return 1;
    }
}
