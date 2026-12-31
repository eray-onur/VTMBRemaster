#pragma once

// What a layout of mods' own interface (game::ModInterface) has to know of
// fonts and pictures, read without a renderer: how wide a text is, how large a
// picture. The mod check and the tests lay out with it as the game does.

#include "openbl/formats/fnt.hpp"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::game {

class InterfaceAssets {
public:
    explicit InterfaceAssets(const vfs::GameFileSystem& files) : files_(files) {}
    virtual ~InterfaceAssets() = default;

    struct Font {
        std::string file; // "vamp_dialog_base_15_900_000", under materials/fonts.
        float scale = 1;  // How much larger than the file's its glyphs are drawn.
        std::shared_ptr<const formats::FntFile> glyphs;
        float ascent = 0, line = 0; // Pixels: above the baseline; from one line to the next.
        float width(std::string_view text) const;
    };
    // A face at a height in pixels: the file of nearly that height as it is,
    // else the next larger drawn smaller, else the largest drawn larger.
    // `face` is "text", "title", "small", "plain", "digits", "hand" or a face
    // there is ("Vamp_MainFont"). Null if there is none.
    virtual const Font* font(std::string_view face, float tall);

    struct Picture {
        // In the mod's own openbl/interface/ (a PNG), by its index in the file
        // system's mods(); none: a material of the game's or a mod's.
        std::optional<std::size_t> mod;
        std::string name;
        float width = 0, height = 0;
    };
    // `name`: "drop.png" of the mod's own, else "hud/new_ui/useicon".
    virtual const Picture* picture(std::size_t mod, std::string_view name);

private:
    struct Face {
        std::map<int, std::string> files; // By height.
    };
    void list_faces();
    const vfs::GameFileSystem& files_;
    bool listed_ = false;
    std::map<std::string, Face, std::less<>> faces_;
    std::map<std::pair<std::string, int>, std::unique_ptr<Font>> fonts_;
    std::map<std::string, std::shared_ptr<const formats::FntFile>> read_;
    std::map<std::pair<std::size_t, std::string>, std::unique_ptr<Picture>> pictures_;
};

// Where a mod's own pictures are, under its folder.
inline constexpr std::string_view kModPictures = "openbl/interface/";

} // namespace openbl::game
