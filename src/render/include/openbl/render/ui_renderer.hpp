#pragma once

// The in-game UI's drawing: screen-space images of the game's HUD materials,
// solid fills and text in its bitmap fonts, drawn over the 3D frame in the
// order they are given. Coordinates are pixels from the top left.
//
// Fonts are named as the game's UI scheme names them (resource/
// trackerscheme.res: "Dlg_Base", "HudFont", ...). The scheme defines each
// for the 4:3 modes 640x480 ... 1600x1200 ("Dlg_Base_1280"); the renderer
// takes the one for the tallest of those the screen reaches, as a bitmap
// font file (materials/fonts/<face>_<tall>_<weight>_000.fnt). See
// docs/UI.md.

#include "openbl/formats/fnt.hpp"
#include "openbl/rhi/rhi.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openbl::render {

struct UiColor {
    float r = 1, g = 1, b = 1, a = 1; // Gamma-encoded, 0..1.
    static UiColor rgba8(int r, int g, int b, int a = 255) {
        return {static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f,
                static_cast<float>(a) / 255.0f};
    }
};

struct UiRect {
    float x = 0, y = 0, w = 0, h = 0;
};

class UiFont {
public:
    const std::string& file() const { return file_; } // "vamp_dialog_base_15_900_000".
    float line_height() const;
    float ascent() const;
    // Below the baseline; ascent + descent is the font's size (its "tall").
    float descent() const;
    // How much its glyphs are drawn larger than the file's: 1, unless no
    // file of the face was within 4 of the size asked for (a big screen
    // past the largest the game ships), when the nearest is scaled to it.
    float scale() const { return scale_; }

private:
    friend class UiRenderer;
    std::string file_;
    float scale_ = 1.0f;
    formats::FntFile fnt_;
    std::vector<const rhi::Texture*> pages_;
};

class UiRenderer {
public:
    UiRenderer(rhi::Device& device, const vfs::GameFileSystem& files);
    ~UiRenderer();
    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    // Starts collecting a frame's UI for a screen of this size; `time`
    // (seconds) runs animated materials (AnimatedTexture proxies).
    void begin(std::uint32_t width, std::uint32_t height, double time = 0.0);
    // Everything drawn from now on (until the next begin) at this opacity,
    // 0..1: fades.
    void set_opacity(float opacity) { opacity_ = opacity; }
    float opacity() const { return opacity_; }
    // Only what is within `clip` of everything drawn from now on (until the
    // next begin); none: all of it. A turned picture shows whole while its
    // middle is within.
    void set_clip(const std::optional<UiRect>& clip) { clip_ = clip; }
    float width() const { return width_; }
    float height() const { return height_; }

    // A UI material ("hud/new_ui/healthbarframe", under materials/), stretched
    // over `rect`; `uv` picks part of its texture. Missing materials draw nothing.
    void image(std::string_view material, const UiRect& rect, UiColor tint = {}, const UiRect& uv = {0, 0, 1, 1});
    // As image(), its art turned `quarter_turns` quarter turns clockwise
    // (`rect` is the turned art's: across and down as drawn). Its first
    // frame.
    void image_turned(std::string_view material, const UiRect& rect, int quarter_turns, UiColor tint = {});
    // As image(), turned about its middle by any angle, degrees clockwise (a
    // dial's arrow).
    void image_rotated(std::string_view material, const UiRect& rect, float degrees, UiColor tint = {});
    // As image(), a PNG in a mod's own openbl/ folder (docs/MODS.md#interface):
    // `mod` its index in the file system's mods(). image_rotated's turn too.
    void image_own(std::size_t mod, std::string_view path, const UiRect& rect, UiColor tint = {}, const UiRect& uv = {0, 0, 1, 1},
                   float degrees = 0);
    // A texture drawn as it is (a render target's: a model panel), alpha-blended.
    void texture(const rhi::Texture& texture, const UiRect& rect);
    void fill(const UiRect& rect, UiColor color);
    // The colour times its alpha added to what is under it.
    void fill_additive(const UiRect& rect, UiColor color);
    // A UI material's texture size in pixels; nullopt if it is missing.
    std::optional<std::pair<float, float>> image_size(std::string_view material);

    // A scheme font by name, sized for the screen; null if the scheme or the
    // font file lacks it.
    const UiFont* font(std::string_view name);
    // A scheme font by its exact name, whatever the screen: what the
    // original asks for without the mode's suffix ("Marlett", 14, where
    // "Marlett_800" is 11).
    const UiFont* scheme_font(std::string_view name);
    // A bitmap font by face and size in pixels ("Vamp_Small", 14), for
    // screens whose fonts the scheme does not name; the nearest size within
    // four pixels. Null if there is none.
    const UiFont* face(std::string_view face, int tall, int weight = 1000);
    // A font file by its name ("vamp_dialog_base_15_900_000"), drawn this much
    // larger than it is. Null if there is none.
    const UiFont* font_file(std::string_view file, float scale);
    // Draws `text` (Windows-1252) with its baseline at `y`; returns its width.
    // Wraps nothing: see wrap().
    float text(const UiFont& font, float x, float y, std::string_view text, UiColor color);
    float text_width(const UiFont& font, std::string_view text) const;
    // `text` broken into lines no wider than `width`, at spaces (a word longer
    // than the line is left whole).
    std::vector<std::string> wrap(const UiFont& font, std::string_view text, float width) const;
    // A colour from the scheme ("Dlg_Base", "Dlg_Persuasion", ...); its alpha as
    // written, which only some colours mean (Dlg_FillBkg's is the fill's opacity).
    std::optional<UiColor> scheme_color(std::string_view name) const;

    // Everything drawn from now on, until pop_part(), at x * scale + dx and
    // times `tint`, or not at all: a part of the HUD that a mod has changed.
    // One within another goes with it, unless it is `alone`.
    struct Part {
        float scale = 1, dx = 0, dy = 0;
        UiColor tint;
        bool hidden = false, alone = false;
    };
    void push_part(const Part& part);
    void pop_part() { parts_.pop_back(); }
    // Materials that image() draws a mod's PNG for (docs/MODS.md#pictures-of-the-games),
    // by their names in lower case: the mod's index in the file system's
    // mods(), and the PNG's path in its folder. Before anything is drawn.
    void set_swaps(std::map<std::string, std::pair<std::size_t, std::string>, std::less<>> swaps) { swaps_ = std::move(swaps); }

    // Draws what was collected since begin().
    void draw(rhi::CommandList& cmd);

    struct Stats {
        std::size_t quads = 0, draws = 0, textures = 0, fonts = 0, missing = 0;
    };
    const Stats& stats() const { return stats_; }

private:
    struct SchemeFont {
        std::string face;
        int tall = 0, weight = 0;
        // vgui's font flags, as the scheme sets them: "underline" 2,
        // "symbol" 8 (Marlett). The font files are named by them
        // (marlett_14_000_008.fnt).
        int flags = 0;
    };
    // How a quad blends: over what is drawn (alpha), added, or opaque
    // ("$translucent" "0": the art's colour where its alpha is clear too).
    enum class Blend : std::uint8_t { Alpha, Additive, Opaque };
    struct Quad {
        const rhi::Texture* texture;
        Blend blend;
        float data[12]; // Rectangle, texture coordinates, colour.
        float turn = 0; // Radians clockwise about its middle.
    };
    struct MaterialInfo {
        const rhi::Texture* texture = nullptr; // The first frame.
        std::vector<const rhi::Texture*> frames;
        float frame_rate = 0; // AnimatedTexture's frames per second; 0: still.
        Blend blend = Blend::Alpha;
        std::string path; // The texture's ("materials/hud/..."), without extension.
        bool own = false; // A mod's PNG in its place, a still picture.
        std::pair<float, float> size{0, 0}; // The game's texture, whatever is drawn for it.
    };
    const MaterialInfo& material(std::string_view name);
    const rhi::Texture* load_texture(const std::string& path);
    // Every frame of a texture (one if it is not animated; empty if missing).
    const std::vector<std::unique_ptr<rhi::Texture>>& load_frames(const std::string& path);
    const rhi::BindGroup& bind_group(const rhi::Texture* texture, Blend blend);
    const rhi::Pipeline& pipeline(Blend blend) const;
    void push(const rhi::Texture* texture, Blend blend, UiRect rect, UiRect uv, UiColor color, float degrees = 0);
    const rhi::Texture* own_texture(std::size_t mod, std::string_view path);
    const UiFont* fitted(const UiFont& font, float scale);
    void load_scheme();
    void load_font(std::unique_ptr<UiFont>& slot, std::string_view face, int tall, int weight, int flags = 0);
    void read_font(std::unique_ptr<UiFont>& slot, const std::string& file, float scale);

    rhi::Device& device_;
    const vfs::GameFileSystem& files_;
    std::unique_ptr<rhi::Pipeline> alpha_pipeline_, additive_pipeline_, opaque_pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::Texture> white_;
    std::map<std::string, std::vector<std::unique_ptr<rhi::Texture>>> textures_; // Frames by texture path.
    // Textures turned by quarter turns (image_turned), by path and turns;
    // null if the texture would not decode.
    std::map<std::pair<std::string, int>, std::unique_ptr<rhi::Texture>> turned_;
    std::map<std::pair<std::size_t, std::string>, std::unique_ptr<rhi::Texture>> own_; // image_own's; null if it cannot be read.
    std::map<std::string, MaterialInfo, std::less<>> materials_;
    std::map<std::pair<const rhi::Texture*, Blend>, std::unique_ptr<rhi::BindGroup>> bind_groups_;
    std::vector<const rhi::Texture*> borrowed_; // The caller's textures drawn this frame (texture()).
    std::map<std::string, SchemeFont, std::less<>> scheme_fonts_; // Lowercase names.
    std::map<std::string, UiColor, std::less<>> scheme_colors_;   // Lowercase names.
    std::map<std::string, std::unique_ptr<UiFont>, std::less<>> fonts_; // By scheme name and screen bucket.
    std::vector<Quad> quads_;
    float width_ = 0, height_ = 0;
    float opacity_ = 1;
    std::optional<UiRect> clip_;
    std::vector<Part> parts_; // Each with those it is within.
    std::map<std::string, std::pair<std::size_t, std::string>, std::less<>> swaps_;
    double time_ = 0;
    Stats stats_;
};

} // namespace openbl::render
