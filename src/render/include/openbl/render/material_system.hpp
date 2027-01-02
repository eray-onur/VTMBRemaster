#pragma once

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/vmt_proxies.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/render/asset_source.hpp"
#include "openbl/render/texture_upload.hpp"
#include "openbl/render/thin_things.hpp"
#include "openbl/rhi/rhi.hpp"

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace openbl::render {

// What the world shader needs to know about a material.
struct RenderMaterial {
    std::string name;
    std::string shader;
    const rhi::Texture* base = nullptr;  // Never null; a checkerboard if missing.
    const rhi::Texture* base2 = nullptr; // Second layer (WorldVertexTransition, UnlitTwoTexture); equals base otherwise.
    bool blend_layers = false;           // WorldVertexTransition: blend base -> base2 by vertex alpha.
    bool multiply_layers = false;        // UnlitTwoTexture: base x base2, each with its own transform.
    bool eyes = false;                   // Eyes: base2 is the $iris, drawn over the eyeball (docs/RENDERING.md).
    bool eyes_vampire = false;           // Eyes with $vampire: the iris unlit over the lit eyeball.
    // The Teeth shader (docs/RENDERING.md#mouths-teeth): lit by how far its
    // normals face a forward. mouth_shader: $clientshader "mouthshader", the
    // forward and the light the model's mouth's; without it the shader's
    // defaults, the world's +x and all of the light.
    bool teeth = false;
    bool mouth_shader = false;
    // OpenBL's (docs/RENDERING.md#skin-and-eyes): a character's opaque
    // material, 2 its head or face, 1 another part (skin where its colour
    // is skin's); 0 not a character's, or not skin (hair, teeth, lenses).
    std::uint8_t skin = 0;
    // OpenBL's (docs/RENDERING.md#wet-characters): a character's hair or
    // beard, not see-through, wet darker and glossier than cloth.
    bool hair = false;
    // OpenBL's (docs/RENDERING.md#hair-in-two-parts): a character's hair or
    // beard that is see-through ($translucent, by name as `hair`). With Skin
    // and Eyes its solid part is drawn as a cut-out with the opaque things
    // and the rest blended (render/hair_parts.hpp).
    bool hair_blended = false;
    // OpenBL's (docs/RENDERING.md#the-conversation-face): a character's lens
    // or shades, by name (render/face_shadow.hpp's lens_name).
    bool lens = false;
    bool alpha_test = false;
    float alpha_ref = 0.5f;
    // $translucent and $alphatest both: a cut-out like any other, but in the
    // 3D skybox, where it is blended (PropRenderer's blended).
    bool cut_out = false;
    // OpenBL's thin things (render/thin_things.hpp): drawn smaller than its
    // texels, the cut-out covers a pixel by the share of it they fill
    // (MaterialSystem::set_cover_by_share; shader_alpha_ref).
    bool cover_by_share = false;
    // The base texture has no alpha channel (found for LightmappedGeneric
    // and VertexLitGeneric alone): an alpha test passes all of it (metal/
    // junkoilflr, a floor), so it is no cut-out.
    bool base_opaque = false;
    bool translucent = false;
    bool additive = false;
    bool self_illum = false; // Base alpha masks full-bright areas.
    bool unlit = false;      // Ignores lightmaps (UnlitGeneric and friends).
    bool no_fog = false;     // $nofog: the fog leaves it as it is (skies, cloud layers, far skylines).
    bool no_cull = false;
    bool skip = false;       // Never drawn (tool materials).
    // OpenBL's (docs/RENDERING.md#realistic-glass): a pane of glass, by its
    // name or its $surfaceprop; and one drawn by the realistic glass alone,
    // though `skip` (a Refract material with no reflection).
    bool glass = false;
    bool glass_only = false;
    // OpenBL's (docs/RENDERING.md#enhanced-water): water painted on an opaque
    // face, a plain material with an environment map and $surfaceprop "water".
    bool painted_water = false;
    // $decal: drawn over the surface it lies on. Source gives such a
    // material a depth offset wherever it is drawn, so a brush face of it
    // laid in the plane of the ground shows (the leaves of ch_temple_1's
    // garden, decals/details/leaves on a func_illusionary).
    bool decal = false;
    float decal_scale = 1.0f; // $decalscale: world units per base-texture texel when used as a decal.
    std::string model_material; // $modelmaterial: the variant used when this decal lands on a model.
    // $crackmaterial: what a breakable surface (func_breakable_surf) of it is
    // drawn with once broken, a ShatteredGlass material (docs/scripting/props.md#func_breakable_surf).
    std::string crack_material;
    bool modulate = false;    // DecalModulate: multiplies what is behind it by 2 x the texture.
    bool missing = false;    // The .vmt could not be found or parsed.
    bool camera_feed = false; // $basetexture is the camera render target (func_monitor screens).
    // A computer's screen (the TextConsole proxy): its picture is its
    // terminal's, painted as it changes (PropRenderer::set_screen); the
    // texture the material names is a placeholder, and not shown.
    bool text_console = false;
    // Cable shader: the range its lighting is clamped to, as encoded values
    // ($minlight, $maxlight; docs/RENDERING.md#ropes-and-cables).
    float min_light = 0.0f;
    float max_light = 1.0f;

    // Sprite shader: how the quad faces the camera ($spriteorientation) and
    // the point of the picture placed at the entity's origin ($spriteorigin, 0-1).
    enum class SpriteOrientation : std::uint8_t {
        ViewParallel,         // vp_parallel: in the view plane (the default).
        ParallelUpright,      // parallel_upright: turns about world z to face the camera.
        Oriented,             // oriented: fixed by the entity's angles.
        ViewParallelOriented, // vp_parallel_oriented: in the view plane, rolled by the entity's angles.
    } sprite_orientation = SpriteOrientation::ViewParallel;
    std::array<float, 2> sprite_origin{0.5f, 0.5f};

    // Environment map ($envmap): a cube map added after lighting, times
    // $envmaptint and the mask (docs/RENDERING.md). Null if none.
    const rhi::Texture* envmap = nullptr;
    bool envmap_nearest = false; // "env_cubemap": models use the cubemap nearest to them instead of `envmap`.
    // OpenBL's: the mips a weak reflection is read down by in a cubemap drawn
    // again from the map (docs/RENDERING.md#cubemaps-drawn-from-the-map; the
    // shaders' envmap_blur): log2 of the size they are drawn at over the
    // stored 32. 0 with the cubemaps as stored, and for a cubemap that is not
    // the map's.
    float envmap_soften = 0.0f;
    // Which of the map's cubemaps `envmap` is (set_map's); -1 if none of them.
    std::int32_t envmap_index = -1;
    const rhi::Texture* envmap_mask = nullptr; // $envmapmask (raw values), or the bump map with normal-alpha masks; white otherwise.
    enum class EnvmapMask : std::uint8_t {
        None,       // Full strength.
        Texture,    // $envmapmask's colour.
        BaseAlpha,  // $basealphaenvmapmask: 1 - base alpha.
        MaskAlpha,  // $normalmapalphaenvmapmask: the bump map's alpha (envmap_mask is the bump map).
    } envmap_mask_mode = EnvmapMask::None;

    // Water shader parameters. Colours are as authored (gamma-encoded): the
    // original multiplies encoded render-target colour by them.
    bool water = false;
    // $bottommaterial: what the same surface is drawn with from below the
    // water (often the material itself). Null if it names none.
    const RenderMaterial* bottom = nullptr;
    // OpenBL's: a normal map the game ships for a model's material whose .vmt
    // does not name it (render/shipped_bumps.hpp;
    // docs/RENDERING.md#the-shipped-normal-maps); its alpha is the material's
    // envmap mask. Null for all else, and where there is a $bumpmap.
    const rhi::Texture* shipped_bumpmap = nullptr;
    const rhi::Texture* bumpmap = nullptr;    // $bumpmap of LightmappedGeneric, WorldVertexTransition, VertexLitGeneric, Cable (linear).
    // $detail: raw (encoded) texels multiplied in at 2x, at the untransformed
    // base coordinates times $detailscale (docs/RENDERING.md). Null if none.
    const rhi::Texture* detail = nullptr;
    // OpenBL's surface detail (render/surface_grain.hpp): the tile of the
    // base texture's grain, base2's beside it; the world's shader takes it in
    // the detail's place. Null with a $detail, and for a material that takes
    // none.
    const rhi::Texture* grain = nullptr;
    const rhi::Texture* normal_map = nullptr; // $normalmap, linear; a flat normal if missing.
    const rhi::Texture* dudv = nullptr;       // $bumpmap: signed offsets, biased (0.5 = none).
    bool reflect = false;                     // Has $reflecttexture.
    bool refract = false;                     // Has $refracttexture.
    std::array<float, 3> reflect_tint{1.0f, 1.0f, 1.0f};
    std::array<float, 3> refract_tint{1.0f, 1.0f, 1.0f};
    float reflect_amount = 0.0f; // World units of displacement per unit of dudv offset.
    float refract_amount = 0.0f;
    std::array<float, 3> fog_color{0.0f, 0.0f, 0.0f}; // Below the surface ($fogcolor, $fogstart, $fogend).
    float fog_start = 0.0f, fog_end = 0.0f;
    // Cheap water: blends to fog colour + `envmap` between these distances
    // from the eye ($cheapwaterstartdistance, $cheapwaterenddistance; both 0:
    // never), or everywhere with $forcecheap.
    float cheap_start = 0.0f, cheap_end = 0.0f;
    bool force_cheap = false;
    // $bumptransform or $bumpoffset (scrolled by TextureScroll): u' = [0] u + [1] v + [2], v' = [3] u + [4] v + [5].
    std::array<float, 6> bump_transform{1, 0, 0, 0, 1, 0};

    // Animation from material proxies, updated by MaterialSystem::update.
    // Frames of an animated base texture or water normal map (empty if not
    // animated; frame 0 is also in `base` / `normal_map`). Water dudv frames
    // follow the normal map's frame.
    std::vector<const rhi::Texture*> base_frames;
    // A Sprite material whose picture has several frames and no
    // AnimatedTexture proxy: `base_frames` holds them and the sprite's
    // entity chooses among them (render::sprite_frames).
    bool entity_frames = false;
    std::vector<const rhi::Texture*> normal_frames;
    std::vector<const rhi::Texture*> dudv_frames;
    std::uint32_t base_frame = 0;
    std::uint32_t normal_frame = 0;
    // Row of MaterialSystem::params() with the texture transform and tints;
    // 0 for materials with the defaults.
    std::uint32_t params_index = 0;
};

// The alpha reference a cut-out's pixel shader takes (shaders/color.hlsli's
// alpha_test): 1 more than the material's for one that covers by share.
inline float shader_alpha_ref(const RenderMaterial& material) {
    return shader_reference(material.alpha_ref, material.cover_by_share);
}

// Per-material values the shaders read from a table, one row per material
// that needs them (row 0: defaults). Colours are linear unless noted. Shaders
// index rows as 8 float4 each, in this order.
struct MaterialParams {
    std::array<float, 4> transform_u{1, 0, 0, 0}; // $basetexturetransform rows: u' = x u + y v + z.
    std::array<float, 4> transform_v{0, 1, 0, 0};
    std::array<float, 4> color{1, 1, 1, 1};       // $color, $alpha.
    std::array<float, 4> self_illum_tint{1, 1, 1, 0};
    std::array<float, 4> transform2_u{1, 0, 0, 0}; // $texture2transform (UnlitTwoTexture); eyes: the iris's rows.
    std::array<float, 4> transform2_v{0, 1, 0, 0};
    std::array<float, 4> envmap_tint{1, 1, 1, 0};   // $envmaptint (encoded, as authored); w: $envmapcontrast.
    std::array<float, 4> envmap_tone{1, 4, 0, 0};   // x: $envmapsaturation; y: $detailscale; z: RenderMaterial::envmap_soften, or under 0 (color.hlsli's envmap_blur);
                                                    // w: 1 with $nofog.
};
static_assert(sizeof(MaterialParams) == 128);

// Parses a Source colour parameter: "{r g b}" in 0-255 or "[r g b]" in 0-1.
std::optional<std::array<float, 3>> parse_vmt_color(std::string_view value);

class MaterialSystem {
public:
    MaterialSystem(rhi::Device& device, const AssetSource& assets);
    ~MaterialSystem();

    // `name` is relative to materials/, without extension. Results are cached.
    const RenderMaterial& material(std::string_view name);
    // `path` is a texture game path without extension, e.g. materials/brick/wall. Null if missing.
    const rhi::Texture* texture(const std::string& path);
    // The largest picture of a material's $basetexture read again from its
    // file, for work on its texels (the sky's repair): its colours as
    // floats, three a texel in levels of 255, rows from the top
    // (formats::decode_to_rgb_float). Nullopt if the material or the texture
    // is missing or cannot be decoded. `name` as material() takes it.
    struct Pixels {
        std::uint32_t width = 0, height = 0;
        bool compressed = false; // Stored block-compressed (DXT).
        std::vector<float> rgb;
    };
    std::optional<Pixels> base_pixels(std::string_view name) const;
    // OpenBL's (render/sky_repair.hpp's flat_repair; docs/RENDERING.md#the-sky):
    // a material's $basetexture with its block compression's squares smoothed
    // out, for a see-through layer stretched over the sky. Half floats, the
    // colours as stored (0 to 1) and the alpha as stored, mipped by halving.
    // Null if the picture is not block-compressed, has frames, cannot be
    // read, is not one the repair keeps (render::flat_kept: fine lights on
    // black) or has nothing to repair (render::flat_worth: one even colour);
    // made once a texture. `name` as material() takes it.
    const rhi::Texture* repaired_base(std::string_view name);
    // RenderMaterial::shipped_bumpmap of the material `name` (lower case, forward
    // slashes), or null: `mask` is its envmap mask's path, empty for none.
    const rhi::Texture* shipped_bumpmap(std::string_view name, std::string_view mask);
    // What repaired_base has made so far.
    struct RepairedStats {
        std::size_t pictures = 0;
        std::size_t left = 0;   // Repaired and left as stored (render::flat_kept, flat_worth).
        std::size_t bytes = 0;  // Of the textures made, mips included.
        double seconds = 0.0;
        float mean_move = 0.0f; // A channel's, in levels of 255, over all of them.
        float max_move = 0.0f;
    };
    const RepairedStats& repaired_stats() const { return repaired_stats_; }
    // OpenBL's own material, made here rather than read from the game
    // (lasting blood's pools, docs/RENDERING.md#lasting-blood): kept under
    // `name` (as material() takes it), its base texture `width` x `height`
    // RGBA8 texels encoded as the game's are, mipped by halving, and
    // `params` its row. Made once: a name made already is returned as it is.
    const RenderMaterial& add_own_material(const std::string& name, RenderMaterial material, std::uint32_t width,
                                           std::uint32_t height, std::span<const std::uint8_t> rgba,
                                           const MaterialParams& params = {});

    // Every frame of an animated texture (one entry if not animated; empty if missing).
    std::vector<const rhi::Texture*> texture_frames(const std::string& path);

    std::size_t missing_textures() const { return missing_textures_; }

    // Reads the named materials (as material() takes them) and the textures
    // they name ahead of their use, on core::JobPool's threads together, so
    // that material() and texture() find them read: a map's load
    // (map_material_names). What is still unused at end_prefetch is dropped.
    // The materials and textures made are the same as without it.
    void prefetch(const std::vector<std::string>& names);
    void end_prefetch();

    // The map's cubemaps (materials/maps/<map>/c<x>_<y>_<z>, and cubemapdefault
    // for "$envmap env_cubemap"). Set before loading materials. World faces
    // use per-cubemap copies of their materials; models take the nearest.
    void set_map(const std::string& map_name, const std::vector<formats::BspCubemap>& cubemaps);
    // The cube map nearest to `position` (the default one if the map has none); null without a map.
    const rhi::Texture* nearest_cubemap(const std::array<float, 3>& position);
    // OpenBL's: the map's cubemaps (not cubemapdefault) are made this many
    // texels a side, updatable, to be drawn again from the map as it starts
    // (docs/RENDERING.md#cubemaps-drawn-from-the-map); 0 keeps them as stored.
    // Set before set_map.
    void set_cubemap_size(std::uint32_t size) { cubemap_size_ = size; }
    // OpenBL's thin things (docs/RENDERING.md#thin-things): the alpha-tested
    // materials loaded from here on cover by share (RenderMaterial::
    // cover_by_share). Off, as at first, each has the sharpened edge at every
    // size. Set before loading materials.
    void set_cover_by_share(bool on) { cover_by_share_ = on; }
    // OpenBL's surface detail: whether the world's materials loaded from here
    // on get their grain (RenderMaterial::grain). Set before loading them.
    void set_grain(bool on) { make_grain_ = on; }
    struct GrainStats {
        std::size_t tiles = 0;
        std::size_t bytes = 0;
        double seconds = 0.0; // Measuring and making them, all threads together.
    };
    const GrainStats& grain_stats() const { return grain_stats_; }
    struct MapCubemap {
        std::array<float, 3> origin;
        const rhi::Texture* texture; // Updatable.
    };
    // The map's cubemaps made updatable, loading them if need be.
    std::vector<MapCubemap> map_cubemaps();
    // OpenBL's (render/room_box.hpp): the materials that show one of the
    // map's cubemaps: their row of params() and which cubemap (set_map's order).
    const std::vector<std::pair<std::uint32_t, std::uint32_t>>& cubemap_rows() const { return cubemap_rows_; }
    // A black cube map and a white texture, for materials without an
    // environment map or mask.
    const rhi::Texture* black_cube() const { return black_cube_.get(); }
    const rhi::Texture* black() const { return black_.get(); }
    const rhi::Texture* white() const { return white_.get(); }

    // Runs the material proxies of every loaded material and refreshes their
    // frames and params() rows.
    void update(const formats::ProxyContext& context);
    const std::vector<MaterialParams>& params() const { return params_; }
    // A material's $alpha for one entity: its proxies run with `context`
    // (the entity's distance and direction from the camera), e.g. sprites
    // with PlayerProximity, LampBeam or LampHalo. Without proxies, its static $alpha.
    float entity_alpha(const RenderMaterial& material, const formats::ProxyContext& context);
    // Loaded materials whose proxies run, and how many of them animate a texture.
    std::size_t proxy_materials() const { return dynamic_.size(); }
    std::size_t animated_materials() const;

private:
    struct Dynamic {
        RenderMaterial* material;
        formats::MaterialProxies proxies;
        std::string base_frame_var, normal_frame_var; // Empty if not animated.
    };

    RenderMaterial load(const std::string& name, std::optional<formats::Material>& source);
    void register_dynamic(RenderMaterial& material, const formats::Material& source);
    std::optional<formats::VtfTexture> read_vtf(const std::string& path);
    std::string cubemap_path(const formats::BspCubemap& cubemap) const;
    const rhi::Texture* sphere_cubemap(const std::string& path);
    // The tile of these two textures' grain, made if it has not been; null
    // if neither has any.
    const rhi::Texture* grain_texture(const std::string& base, const std::string& base2);

    rhi::Device& device_;
    const AssetSource& assets_;
    std::unique_ptr<rhi::Texture> checker_;
    std::unique_ptr<rhi::Texture> flat_normal_;
    std::unique_ptr<rhi::Texture> black_cube_;
    std::unique_ptr<rhi::Texture> white_;
    std::unique_ptr<rhi::Texture> black_;
    std::string default_envmap_;
    std::string map_dir_; // materials/maps/<map>/
    std::vector<formats::BspCubemap> cubemaps_;
    std::uint32_t cubemap_size_ = 0;
    bool cover_by_share_ = false;
    bool make_grain_ = false;
    GrainStats grain_stats_;
    std::unordered_map<std::string, std::int32_t> cubemap_paths_; // cubemap_path of each of cubemaps_, and which it is.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> cubemap_rows_;
    std::unordered_map<std::string, std::unique_ptr<rhi::Texture>> textures_; // Null entries cache misses.
    // The textures loaded that have an alpha channel (VTF flags ONEBITALPHA
    // or EIGHTBITALPHA: Source's ITexture::IsTranslucent).
    std::unordered_map<std::string, bool> texture_alpha_;
    RepairedStats repaired_stats_;
    double repaired_moved_ = 0.0;    // The sum of every channel's move, and how many channels.
    double repaired_channels_ = 0.0;
    std::unordered_map<std::string, std::vector<const rhi::Texture*>> frames_;
    std::unordered_map<std::string, RenderMaterial> materials_;
    std::vector<Dynamic> dynamic_;
    std::vector<MaterialParams> params_{MaterialParams{}};
    std::size_t missing_textures_ = 0;
    // prefetch's materials and textures until they are used (nullopt: no such file).
    bool prefetching_ = false;
    std::unordered_map<std::string, std::optional<formats::Material>> prefetched_materials_;
    std::unordered_map<std::string, std::optional<formats::VtfTexture>> prefetched_textures_;
    std::unordered_map<std::string, PreparedTexture> prefetched_uploads_; // Their textures, decoded.
    struct GrainTile {
        std::vector<std::vector<std::uint8_t>> mips; // Empty: no grain.
        double seconds = 0.0;
    };
    std::unordered_map<std::string, GrainTile> prefetched_grain_; // By grain_key.
};

} // namespace openbl::render
