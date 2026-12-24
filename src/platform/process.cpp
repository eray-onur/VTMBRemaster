#include "openbl/platform/process.hpp"

#include <SDL3/SDL.h>

#include <filesystem>

namespace openbl::platform {

bool start_again(const std::string& program, const std::vector<std::string>& arguments) {
    // The program's own folder: its name may have been found on the path.
    const char* base = SDL_GetBasePath();
    const std::u8string file = std::filesystem::path(program).filename().u8string();
    const std::string path = (base ? base : "") + std::string(reinterpret_cast<const char*>(file.data()), file.size());
    std::vector<const char*> args{path.c_str()};
    for (const std::string& a : arguments) {
        args.push_back(a.c_str());
    }
    args.push_back(nullptr);
    SDL_Process* process = SDL_CreateProcess(args.data(), false);
    if (!process) {
        return false;
    }
    SDL_DestroyProcess(process); // Our hold on it; it runs on.
    return true;
}

} // namespace openbl::platform
