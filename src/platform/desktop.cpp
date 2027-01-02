#include "openbl/platform/desktop.hpp"

#include "openbl/platform/window.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#endif

namespace openbl::platform {

namespace {

#ifdef _WIN32
std::optional<std::filesystem::path> registry_path(HKEY root, const wchar_t* key, const wchar_t* value) {
    // Steam's and GOG's keys are in either view of the registry.
    for (const DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
        wchar_t text[1024];
        DWORD bytes = sizeof(text);
        if (RegGetValueW(root, key, value, RRF_RT_REG_SZ | view, nullptr, text, &bytes) == ERROR_SUCCESS && text[0]) {
            return std::filesystem::path(text);
        }
    }
    return std::nullopt;
}
#endif

} // namespace

std::vector<InstallCandidate> game_install_candidates() {
    std::vector<InstallCandidate> out;
    if (const char* base = SDL_GetBasePath()) {
        // (It ends in a separator, so its parent is the folder itself.)
        const std::filesystem::path own = std::filesystem::path(reinterpret_cast<const char8_t*>(base)).parent_path();
        out.push_back({"", own});
        out.push_back({"", own.parent_path()});
    }
    const std::filesystem::path steam_folder = std::filesystem::path("steamapps") / "common" / "Vampire The Masquerade - Bloodlines";
#ifdef _WIN32
    if (const auto dir = registry_path(HKEY_LOCAL_MACHINE,
                                       L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 2600",
                                       L"InstallLocation")) {
        out.push_back({"Steam", *dir});
    }
    if (const auto steam = registry_path(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath")) {
        out.push_back({"Steam", *steam / steam_folder});
    }
    if (const auto dir = registry_path(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games\\1207659240", L"path")) {
        out.push_back({"GOG", *dir});
    }
#else
    if (const char* home = std::getenv("HOME")) {
        out.push_back({"Steam", std::filesystem::path(home) / ".steam" / "steam" / steam_folder});
        out.push_back({"Steam", std::filesystem::path(home) / ".local" / "share" / "Steam" / steam_folder});
    }
#endif
    return out;
}

bool log_without_terminal([[maybe_unused]] const std::filesystem::path& log) {
#ifdef _WIN32
    DWORD processes[2];
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    const DWORD type = out && out != INVALID_HANDLE_VALUE ? GetFileType(out) : FILE_TYPE_UNKNOWN;
    if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE) {
        return false;
    }
    if (GetConsoleWindow() && GetConsoleProcessList(processes, 2) != 1) {
        return false; // A terminal's.
    }
    FreeConsole();
    std::error_code ec;
    std::filesystem::create_directories(log.parent_path(), ec);
    FILE* file = nullptr;
    if (_wfreopen_s(&file, log.c_str(), L"w", stdout) != 0) {
        return false;
    }
    // Errors are written once, as the program ends: after the rest.
    if (_wfreopen_s(&file, log.c_str(), L"a", stderr) != 0) {
        return true;
    }
    return true;
#else
    return false;
#endif
}

void show_error(const std::string& title, const std::string& text) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), nullptr);
}

std::optional<std::size_t> ask(const std::string& title, const std::string& text, const std::vector<std::string>& buttons) {
    std::vector<SDL_MessageBoxButtonData> data;
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        const SDL_MessageBoxButtonFlags flags = (i == 0 ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : 0u) |
                                                (i + 1 == buttons.size() ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT : 0u);
        data.push_back({flags, static_cast<int>(i), buttons[i].c_str()});
    }
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_INFORMATION | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT;
    box.title = title.c_str();
    box.message = text.c_str();
    box.numbuttons = static_cast<int>(data.size());
    box.buttons = data.data();
    int clicked = -1;
    if (!SDL_ShowMessageBox(&box, &clicked) || clicked < 0) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(clicked);
}

namespace {

// Asks for one path; `filter`: the files shown, null for folders.
std::optional<std::filesystem::path> pick(SDL_FileDialogType type, const std::string& title, const std::filesystem::path& start,
                                          const SDL_DialogFileFilter* filter, const Window* window) {
    // The answer comes from the picker's own thread.
    struct Answer {
        std::optional<std::filesystem::path> dir;
        std::atomic<bool> done{false};
    } answer;
    const auto chosen = [](void* to, const char* const* files, int) {
        auto& a = *static_cast<Answer*>(to);
        if (files && files[0]) {
            a.dir = std::filesystem::path(reinterpret_cast<const char8_t*>(files[0]));
        } else if (!files) {
            std::fprintf(stderr, "the file picker: %s\n", SDL_GetError());
        }
        a.done.store(true, std::memory_order_release);
    };
    const std::u8string at = start.u8string();
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, title.c_str());
    if (!at.empty()) {
        SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, reinterpret_cast<const char*>(at.c_str()));
    }
    if (window) {
        SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window->handle());
    }
    if (filter) {
        SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, const_cast<SDL_DialogFileFilter*>(filter));
        SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 1);
    }
    SDL_ShowFileDialogWithProperties(type, chosen, &answer, props);
    while (!answer.done.load(std::memory_order_acquire)) {
        SDL_PumpEvents(); // The window behind it keeps answering the system.
        SDL_Delay(10);
    }
    SDL_DestroyProperties(props);
    return answer.dir;
}

} // namespace

std::optional<std::filesystem::path> pick_folder(const std::string& title, const std::filesystem::path& start,
                                                 const Window* window) {
    return pick(SDL_FILEDIALOG_OPENFOLDER, title, start, nullptr, window);
}

std::optional<std::filesystem::path> pick_file(const std::string& title, const std::string& kind, const std::string& endings,
                                               const Window* window) {
    const SDL_DialogFileFilter filter{kind.c_str(), endings.c_str()};
    return pick(SDL_FILEDIALOG_OPENFILE, title, {}, &filter, window);
}

namespace {

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

} // namespace

bool start_program(const std::filesystem::path& program, const std::vector<std::string>& arguments) {
    const std::string name = utf8(program);
    std::vector<const char*> args{name.c_str()};
    for (const std::string& a : arguments) {
        args.push_back(a.c_str());
    }
    args.push_back(nullptr);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!process) {
        std::fprintf(stderr, "%s: %s\n", name.c_str(), SDL_GetError());
        return false;
    }
    SDL_DestroyProcess(process); // The handle; the program runs on.
    return true;
}

bool keep_shaders_in(const std::filesystem::path& dir, std::uintmax_t most) {
#ifdef _WIN32
    constexpr const wchar_t* kVariable = L"__GL_SHADER_DISK_CACHE_PATH"; // NVIDIA's, for Vulkan too.
    const std::wstring& path = dir.native();
    if (path.empty() || GetEnvironmentVariableW(kVariable, nullptr, 0) != 0 ||
        std::any_of(path.begin(), path.end(), [](wchar_t c) { return c > 126; })) {
        return false;
    }
    std::error_code ec;
    std::uintmax_t size = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code gone;
        if (it->is_regular_file(gone)) {
            const std::uintmax_t bytes = it->file_size(gone);
            size += gone ? 0 : bytes;
        }
    }
    if (size > most) {
        std::filesystem::remove_all(dir, ec); // (What another game running holds open stays.)
    }
    std::filesystem::create_directories(dir, ec);
    return std::filesystem::is_directory(dir, ec) && SetEnvironmentVariableW(kVariable, path.c_str()) != 0;
#else
    (void)dir;
    (void)most;
    return false;
#endif
}

std::filesystem::path program_dir() {
    const char* base = SDL_GetBasePath();
    return base ? std::filesystem::path(reinterpret_cast<const char8_t*>(base)) : std::filesystem::path();
}

void show_folder(const std::filesystem::path& dir) {
    const std::u8string path = dir.generic_u8string();
    SDL_OpenURL(("file:///" + std::string(path.begin(), path.end())).c_str());
}

} // namespace openbl::platform
