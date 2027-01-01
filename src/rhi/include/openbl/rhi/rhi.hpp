#pragma once

// Rendering hardware interface: the thin layer between the renderer and the
// graphics API. Backends: Vulkan (vulkan.hpp); Direct3D 12 later. Concepts map
// directly onto both APIs: bind groups are descriptor sets / descriptor tables,
// push constants are push constants / root constants.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::rhi {

enum class Format : std::uint8_t {
    Undefined,
    RGBA8_UNorm,
    RGBA8_sRGB,
    BGRA8_UNorm,
    BGRA8_sRGB,
    BC1_UNorm,
    BC1_sRGB,
    BC2_UNorm,
    BC2_sRGB,
    BC3_UNorm,
    BC3_sRGB,
    R32_Float,
    RG32_Float,
    RGB32_Float,
    RGBA32_Float,
    RGBA16_Float,
    RGBA16_UInt, // Vertex attribute only (e.g. bone indices).
    RGBA8_UInt,  // Vertex attribute only (e.g. light style indices).
    D32_Float,
};

bool format_is_block_compressed(Format format);
// Bytes for one mip level of the given size.
std::size_t format_image_size(Format format, std::uint32_t width, std::uint32_t height);

enum class BufferUsage : std::uint8_t { Vertex, Index };

struct BufferDesc {
    std::size_t size = 0;
    BufferUsage usage = BufferUsage::Vertex;
};

class Buffer {
public:
    virtual ~Buffer() = default;
    virtual std::size_t size() const = 0;
};

struct TextureDesc {
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    std::uint32_t mip_levels = 1;
    Format format = Format::RGBA8_UNorm;
    // A cube map (sampled as TextureCube): each mip's data holds its six faces
    // one after another, in the order +X, -X, +Y, -Y, +Z, -Z.
    bool cube = false;
    // Drawn into after it is made (CommandList::copy_to_cube_face,
    // generate_mips): OpenBL's cubemaps made from the map as it loads.
    bool updatable = false;
};

class Texture {
public:
    virtual ~Texture() = default;
    virtual const TextureDesc& desc() const = 0;
};

// Colour output: the window and render targets use plain (UNORM) 8-bit
// formats, and pixel shaders write gamma-encoded colour themselves, so
// blending happens on encoded values (gamma space), as in the original game.
// A float render target (Device::create_render_target, RGBA16_Float) holds
// the same encoded values, past 1 too (OpenBL's tone mapping).

// An off-screen colour target with its own depth buffer, in the window's
// colour and depth formats (or a float colour format: below), so every
// pipeline can draw into it. Its texture
// can be bound like any other (shaders read the encoded values); it starts
// out black.
class RenderTarget {
public:
    virtual ~RenderTarget() = default;
    virtual const Texture& texture() const = 0;
    // Made with sampled depth (Device::create_render_target): a copy of its
    // depth (0 near to 1 far, in .r) as each pass on it ends, single-sampled
    // (each pixel's first sample when multisampled); else null.
    virtual const Texture* depth_texture() const { return nullptr; }
};

enum class Filter : std::uint8_t { Nearest, Linear };
enum class AddressMode : std::uint8_t { Repeat, Clamp };

struct SamplerDesc {
    Filter filter = Filter::Linear;
    AddressMode address = AddressMode::Repeat;
    float max_anisotropy = 16.0f; // 1 disables anisotropic filtering.
};

class Sampler {
public:
    virtual ~Sampler() = default;
};

// Compiled shader code for each backend; a backend uses the field it needs.
struct ShaderCode {
    std::span<const std::uint32_t> spirv;
};

struct VertexAttribute {
    std::uint32_t location = 0;
    Format format = Format::RGB32_Float;
    std::uint32_t offset = 0;
    bool second = false; // From the second vertex buffer (PipelineDesc::second_stride).
};

enum class CullMode : std::uint8_t { None, Back, Front };
// Modulate: destination * source * 2 (colour only; destination alpha kept).
// Premultiplied: source + destination * (1 - source alpha), so one draw can
// add light (colour) and darken (alpha) at once.
enum class BlendMode : std::uint8_t { Opaque, Alpha, Additive, Modulate, Premultiplied };

// Resource layout shared by all pipelines: set/table 0 holds one sampler at
// binding 0 and `texture_count` sampled 2D textures at bindings 1..N, visible
// to the pixel shader. Push constants are visible to all stages. Pipelines
// with `shader_data` also read per-draw data (CommandList::set_shader_data)
// as a read-only structured buffer at set/space 1, binding 0, in all stages.

// Largest block accepted by CommandList::set_shader_data.
// Props need the most, a block of lights for each one drawn: 255 KB for
// sm_hub_1's 1,100 when every option is on.
constexpr std::size_t kMaxShaderDataSize = 512 * 1024;
struct PipelineDesc {
    ShaderCode vertex;
    ShaderCode pixel;
    std::string vertex_entry = "vs_main";
    std::string pixel_entry = "ps_main";
    std::uint32_t vertex_stride = 0;
    // The stride of a second vertex buffer, stepped with the first
    // (CommandList::set_second_vertex_buffer); 0: there is none.
    std::uint32_t second_stride = 0;
    std::vector<VertexAttribute> attributes;
    std::uint32_t texture_count = 1;
    std::uint32_t push_constant_size = 64;
    bool shader_data = false;
    CullMode cull = CullMode::Back;
    bool front_counter_clockwise = false;
    bool depth_test = true; // Drawn where no farther than what is there: depth is 1 near and 0 far, cleared to 0.
    bool depth_write = true;
    BlendMode blend = BlendMode::Opaque;
    // OpenBL's: an opaque pipeline drawn multisampled turns its pixel
    // shader's alpha into how many of a pixel's samples it covers, and its
    // pixel shader sees specialization constant 0 (kAlphaToCoverage in
    // shaders/color.hlsli) true; drawn single-sampled, neither.
    bool alpha_to_coverage = false;
};

class Pipeline {
public:
    virtual ~Pipeline() = default;
};

// A sampler and textures bound together for a pipeline's layout.
class BindGroup {
public:
    virtual ~BindGroup() = default;
};

// Shader data already placed in this frame's memory (see set_shader_data).
struct ShaderDataRef {
    std::uint64_t offset = ~std::uint64_t{0};
};

class CommandList {
public:
    virtual ~CommandList() = default;
    virtual void set_pipeline(const Pipeline& pipeline) = 0;
    virtual void set_bind_group(const BindGroup& group) = 0;
    virtual void set_vertex_buffer(const Buffer& buffer, std::size_t offset = 0) = 0;
    virtual void set_second_vertex_buffer(const Buffer& buffer, std::size_t offset = 0) = 0;
    virtual void set_index_buffer(const Buffer& buffer, std::size_t offset = 0) = 0; // 32-bit indices
    virtual void push_constants(const void* data, std::uint32_t size) = 0;
    // Copies `size` bytes (at most kMaxShaderDataSize) into per-frame memory and
    // binds them for the following draws. The bound pipeline must use shader_data.
    virtual ShaderDataRef set_shader_data(const void* data, std::size_t size) = 0;
    // Binds data placed earlier in this frame again, without copying it: for
    // drawing a renderer's items interleaved with other renderers' draws.
    virtual void bind_shader_data(ShaderDataRef ref) = 0;
    // Draws only within this rectangle, in pixels from the top left, until
    // the next one; a target begun starts with all of itself.
    virtual void set_scissor(std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height) = 0;
    virtual void draw_indexed(std::uint32_t index_count, std::uint32_t first_index = 0, std::int32_t vertex_offset = 0) = 0;

    // Draws the following commands into `target` (cleared to `clear_color`)
    // until end_render_target(). In a frame, render targets are drawn before
    // anything is drawn to the window.
    virtual void begin_render_target(const RenderTarget& target, const float clear_color[4]) = 0;
    virtual void end_render_target() = 0;
    // Draws on into `target` as its last end_render_target() this frame
    // left it, colour and depth: for a pass that samples a copy of what was
    // drawn so far and still needs the scene's depth.
    virtual void resume_render_target(const RenderTarget& target) = 0;
    // Clears the depth of whatever is being drawn to (e.g. after a 3D skybox).
    virtual void clear_depth() = 0;

    // Outside any render target and before the window is drawn, like a
    // render target: copies what `source` last held into face `face` (+X,
    // -X, +Y, -Y, +Z, -Z) of the largest mip of the cube texture `cube`
    // (made updatable), scaled to fit with linear filtering.
    virtual void copy_to_cube_face(const RenderTarget& source, const Texture& cube, std::uint32_t face) = 0;
    // Remakes every smaller mip of an updatable texture from its largest,
    // each half the one before.
    virtual void generate_mips(const Texture& texture) = 0;

    // Records `count` parts of what is being drawn, each into commands of
    // its own on the job pool's threads (docs/ARCHITECTURE.md, decision 7),
    // and returns once all are recorded; the GPU runs them in index order,
    // as if they had been recorded one after another here. Each part starts
    // with nothing bound, and leaves nothing bound for what follows. A part
    // must not begin, resume or end a render target, and parts must not
    // share mutable state; the device's create_* calls, and destroying what
    // it made, are safe in them. Inside a part, this records its own parts
    // one after another.
    virtual void record_parallel(std::size_t count, const std::function<void(std::size_t, CommandList&)>& part) {
        for (std::size_t i = 0; i < count; ++i) {
            part(i, *this);
        }
    }

    // GPU pass times (OpenBL's; docs/RENDERING.md#gpu-pass-times): what the
    // GPU does with the commands from here to the next gpu_scope, or to the
    // frame's end, is timed under `name` while the device times its frames
    // (Device::set_gpu_timing); scopes of one name in a frame add up. It may
    // be called inside a pass or between passes, but not from a part
    // recorded in parallel, where it does nothing.
    virtual void gpu_scope(std::string_view name) { (void)name; }

    // Asks whether any sample of what is drawn from here to
    // end_sample_query() passes the depth test: once a frame, inside one
    // pass, with nothing recorded in parallel between. `tag` names the
    // answer, which Device::sample_query() gives some frames later.
    virtual void begin_sample_query(std::uint64_t tag) { (void)tag; }
    virtual void end_sample_query() {}
};

// The answer to a CommandList::begin_sample_query.
struct SampleQuery {
    std::uint64_t tag = 0;
    bool any = false;
};

// The GPU's time in one scope (CommandList::gpu_scope): the mean a frame.
struct GpuTime {
    std::string name;
    double seconds = 0.0;
};

struct FrameDesc {
    float clear_color[4] = {0.05f, 0.05f, 0.07f, 1.0f};
};

struct CapturedImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba; // Tightly packed, top row first.
};

struct DeviceInfo {
    std::string backend;
    std::string adapter;
};

class Device {
public:
    virtual ~Device() = default;

    virtual DeviceInfo info() const = 0;

    // The create_* calls, and destroying what they made, may be made from
    // several threads at once (CommandList::record_parallel's parts); the
    // rest is for the thread that runs the frames.

    // Device-local buffer filled with `data` (which may be shorter than the buffer).
    virtual std::unique_ptr<Buffer> create_buffer(const BufferDesc& desc, std::span<const std::byte> data) = 0;
    // `mips` holds the data for each mip level, largest first; missing levels stay undefined.
    virtual std::unique_ptr<Texture> create_texture(const TextureDesc& desc,
                                                    std::span<const std::span<const std::byte>> mips) = 0;
    // Writes a plain texture's largest mip anew. For a map's load: no frame
    // may be under way or still being drawn that reads it.
    virtual void update_texture(const Texture& texture, std::span<const std::byte> data) = 0;
    // Between begin_uploads and end_uploads (a map's load), buffers and
    // textures made outside a frame are not waited for one by one: what they
    // are made from is kept until a batch of them is in flight, or until
    // end_uploads, which waits once for all.
    virtual void begin_uploads() {}
    virtual void end_uploads() {}
    virtual std::unique_ptr<Sampler> create_sampler(const SamplerDesc& desc) = 0;
    // `samples` above 1 (as many as the device takes, up to 8): drawn
    // multisampled, and resolved into texture() as each pass on it ends.
    // `sampled_depth`: its depth copied out too (RenderTarget::depth_texture).
    // `format`: Undefined for the window's; RGBA16_Float for a float target
    // (OpenBL's tone mapping), which holds encoded values past 1. Pipelines
    // drawing into one use a variant of their own, its pixel shader told so
    // by specialization constant 1 (shaders/color.hlsli: kFloatTarget), so
    // what they write is not clamped.
    virtual std::unique_ptr<RenderTarget> create_render_target(std::uint32_t width, std::uint32_t height,
                                                               std::uint32_t samples = 1,
                                                               bool sampled_depth = false,
                                                               Format format = Format::Undefined) = 0;
    virtual std::unique_ptr<Pipeline> create_pipeline(const PipelineDesc& desc) = 0;
    // Has the pipeline's variant for passes of `samples` into the window's
    // format made ready on a thread of the device's own. A variant is
    // otherwise made as a pass first binds it, which takes seconds for a
    // large shader the driver has not compiled before (docs/ARCHITECTURE.md, decision 9). Returns
    // at once; whoever binds it while it is being made waits for it.
    virtual void prepare_variant(const Pipeline& pipeline, std::uint32_t samples) {
        (void)pipeline;
        (void)samples;
    }
    // `textures.size()` must equal the pipeline's texture_count.
    virtual std::unique_ptr<BindGroup> create_bind_group(const Pipeline& pipeline, const Sampler& sampler,
                                                         std::span<const Texture* const> textures) = 0;

    // Begins a frame rendering to the window. Returns nullptr when there is
    // nothing to render to (e.g. a minimized window); skip the frame then.
    virtual CommandList* begin_frame(const FrameDesc& desc) = 0;
    virtual void end_frame() = 0;
    // Size of the current back buffer in pixels.
    virtual std::uint32_t frame_width() const = 0;
    virtual std::uint32_t frame_height() const = 0;
    virtual Format color_format() const = 0;
    virtual Format depth_format() const = 0;

    // The window's output gamma (the options' Gamma, as the original's
    // hardware gamma ramp): each encoded value v of a finished frame is shown
    // as v ^ exponent, by a last pass over the whole frame; 1 shows it as
    // drawn (no pass). Screenshots take the frame as shown.
    virtual void set_output_gamma(float exponent) { (void)exponent; }
    // The output gamma of a view finer than the window's levels (OpenBL's
    // Smooth Gradients: docs/RENDERING.md#smooth-gradients). output_view():
    // the device's own float target of the window's size, in a frame that
    // goes through the gamma pass; nullptr in one that does not (the view is
    // put on the window as it is, and that is all). A frame that draws its
    // view into it (in the window's range: tone mapped), then puts the same
    // view on the window before anything else and calls
    // show_output_view(dither), is shown so: where the finished frame still
    // holds the view's level, nothing was drawn over it, and the pass raises
    // the finer value to the exponent and brings it to the window's levels
    // through the noise at `dither` (shaders/output.hlsli); everywhere else
    // (the HUD, the menus) it shows the frame's own value, as without.
    // For the frame being recorded only.
    virtual const RenderTarget* output_view() { return nullptr; }
    virtual void show_output_view(float dither) { (void)dither; }

    // Anti-aliasing (OpenBL's): the window is drawn with this many samples a
    // pixel (1: none; as many as the device takes, up to 8) and resolved.
    // msaa() is the count in use, for render targets that stand in for the
    // window (rhi::CommandList::begin_render_target).
    virtual void set_msaa(std::uint32_t samples) { (void)samples; }
    virtual std::uint32_t msaa() const { return 1; }
    // Views drawn into float targets (OpenBL's tone mapping): pipelines made
    // from now on build their float variant for the window's samples as they
    // are made, not when first drawn, so the first frames do not stall.
    virtual void prepare_float_targets(bool wanted) { (void)wanted; }

    // Vertical sync (OpenBL's option): frames are shown at the display's
    // refresh, else as soon as they are done; from the next frame.
    virtual void set_vsync(bool on) { (void)on; }

    // The newest answer read back (it stays until the next); nullopt: none yet.
    virtual std::optional<SampleQuery> sample_query() const { return std::nullopt; }

    // GPU pass times (OpenBL's): while on, each frame's scopes
    // (CommandList::gpu_scope) are timed by the GPU's own clock, at the cost
    // of a timestamp a scope; what the frame does before its first scope is
    // timed as "other". gpu_times() gives each scope's mean time a frame
    // over the frames read back so far (a frame's times arrive a few frames
    // after it), in the order the scopes first came, and how many frames
    // that is. Off, and empty, where the device cannot time.
    virtual void set_gpu_timing(bool on) { (void)on; }
    virtual std::vector<GpuTime> gpu_times(std::uint64_t* frames = nullptr) {
        if (frames) {
            *frames = 0;
        }
        return {};
    }

    // Screenshots: the next end_frame() copies the back buffer, and
    // take_capture() waits for that frame and returns the pixels.
    virtual void request_capture() = 0;
    virtual std::optional<CapturedImage> take_capture() = 0;

    virtual void wait_idle() = 0;
};

// Device::begin_uploads for as long as it lives; end_uploads when it goes.
class UploadBatch {
public:
    explicit UploadBatch(Device& device) : device_(device) { device_.begin_uploads(); }
    ~UploadBatch() { device_.end_uploads(); }
    UploadBatch(const UploadBatch&) = delete;
    UploadBatch& operator=(const UploadBatch&) = delete;

private:
    Device& device_;
};

} // namespace openbl::rhi
