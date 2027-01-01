// Vulkan 1.3 backend: dynamic rendering, synchronization2, VMA allocations.

#include "openbl/rhi/vulkan.hpp"

#include "openbl/core/jobs.hpp"
#include "openbl/platform/window.hpp"

#include <volk.h>
#include <vk_mem_alloc.h>

#include "openbl_gamma_ps.h"
#include "openbl_gamma_vs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace openbl::rhi {

namespace {

constexpr std::uint32_t kFramesInFlight = 2;
// GPU pass times: the most timestamps a frame writes (its scopes, and one
// that closes the last).
constexpr std::uint32_t kMaxGpuMarks = 256;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
constexpr float kFarDepth = 0.0f; // Depth is reversed: 1 near, 0 far, the greater kept (render/projection.hpp).
// Float render targets (create_render_target: RGBA16_Float), for OpenBL's tone mapping.
constexpr VkFormat kFloatTargetFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string("Vulkan: ") + what + " failed (VkResult " + std::to_string(result) + ")");
    }
}

VkFormat to_vk(Format f) {
    switch (f) {
    case Format::RGBA8_UNorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::RGBA8_sRGB: return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::BGRA8_UNorm: return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::BGRA8_sRGB: return VK_FORMAT_B8G8R8A8_SRGB;
    case Format::BC1_UNorm: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case Format::BC1_sRGB: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case Format::BC2_UNorm: return VK_FORMAT_BC2_UNORM_BLOCK;
    case Format::BC2_sRGB: return VK_FORMAT_BC2_SRGB_BLOCK;
    case Format::BC3_UNorm: return VK_FORMAT_BC3_UNORM_BLOCK;
    case Format::BC3_sRGB: return VK_FORMAT_BC3_SRGB_BLOCK;
    case Format::R32_Float: return VK_FORMAT_R32_SFLOAT;
    case Format::RG32_Float: return VK_FORMAT_R32G32_SFLOAT;
    case Format::RGB32_Float: return VK_FORMAT_R32G32B32_SFLOAT;
    case Format::RGBA32_Float: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Format::RGBA16_Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::RGBA16_UInt: return VK_FORMAT_R16G16B16A16_UINT;
    case Format::RGBA8_UInt: return VK_FORMAT_R8G8B8A8_UINT;
    case Format::D32_Float: return VK_FORMAT_D32_SFLOAT;
    case Format::Undefined: break;
    }
    return VK_FORMAT_UNDEFINED;
}

Format from_vk(VkFormat f) {
    switch (f) {
    case VK_FORMAT_B8G8R8A8_SRGB: return Format::BGRA8_sRGB;
    case VK_FORMAT_B8G8R8A8_UNORM: return Format::BGRA8_UNorm;
    case VK_FORMAT_R8G8B8A8_SRGB: return Format::RGBA8_sRGB;
    case VK_FORMAT_R8G8B8A8_UNORM: return Format::RGBA8_UNorm;
    case VK_FORMAT_R16G16B16A16_SFLOAT: return Format::RGBA16_Float;
    default: return Format::Undefined;
    }
}

VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                              VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data,
                                              void*) {
    const char* level = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ? "error" : "warning";
    std::fprintf(stderr, "[vulkan %s] %s\n", level, data->pMessage);
    return VK_FALSE;
}

class VulkanDevice;

class VulkanBuffer final : public Buffer {
public:
    VulkanBuffer(VulkanDevice& device, VkBuffer buffer, VmaAllocation allocation, std::size_t size)
        : device_(device), buffer_(buffer), allocation_(allocation), size_(size) {}
    ~VulkanBuffer() override;
    std::size_t size() const override { return size_; }
    VkBuffer handle() const { return buffer_; }

private:
    VulkanDevice& device_;
    VkBuffer buffer_;
    VmaAllocation allocation_;
    std::size_t size_;
};

class VulkanTexture final : public Texture {
public:
    VulkanTexture(VulkanDevice& device, const TextureDesc& desc, VkImage image, VkImageView view, VmaAllocation allocation)
        : device_(device), desc_(desc), image_(image), view_(view), allocation_(allocation) {}
    ~VulkanTexture() override;
    const TextureDesc& desc() const override { return desc_; }
    VkImageView view() const { return view_; }
    VkImage image() const { return image_; }

private:
    VulkanDevice& device_;
    TextureDesc desc_;
    VkImage image_;
    VkImageView view_;
    VmaAllocation allocation_;
};

// A multisampled colour image that a pass resolves into a single-sampled one.
struct MsaaImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
};

class VulkanRenderTarget final : public RenderTarget {
public:
    VulkanRenderTarget(VulkanDevice& device, std::unique_ptr<VulkanTexture> color, VkImageView attachment_view,
                       VkImage depth, VkImageView depth_view, VmaAllocation depth_allocation,
                       VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT, MsaaImage msaa = {},
                       std::unique_ptr<VulkanTexture> depth_copy = nullptr, VkFormat format = VK_FORMAT_UNDEFINED)
        : device_(device), color_(std::move(color)), attachment_view_(attachment_view), depth_(depth),
          depth_view_(depth_view), depth_allocation_(depth_allocation), samples_(samples), msaa_(msaa),
          depth_copy_(std::move(depth_copy)), format_(format) {}
    VkFormat format() const { return format_; }
    ~VulkanRenderTarget() override;
    // Multisampled: drawn into msaa() and its depth at samples(), resolved
    // into the texture as each pass on it ends.
    VkSampleCountFlagBits samples() const { return samples_; }
    const MsaaImage& msaa() const { return msaa_; }
    const Texture& texture() const override { return *color_; }
    const VulkanTexture& color() const { return *color_; }
    // Drawn through a plain view (encoded values, like the window); sampled
    // through the texture's sRGB view, so shaders read linear colour.
    VkImageView attachment_view() const { return attachment_view_; }
    VkImage depth() const { return depth_; }
    VkImageView depth_view() const { return depth_view_; }
    // Sampled depth: single-sampled, resolved into (sample zero) as each
    // multisampled pass ends, else copied into; shader-readable between passes.
    const VulkanTexture* depth_copy() const { return depth_copy_.get(); }
    const Texture* depth_texture() const override { return depth_copy_.get(); }

private:
    VulkanDevice& device_;
    std::unique_ptr<VulkanTexture> color_;
    VkImageView attachment_view_;
    VkImage depth_;
    VkImageView depth_view_;
    VmaAllocation depth_allocation_;
    VkSampleCountFlagBits samples_;
    MsaaImage msaa_;
    std::unique_ptr<VulkanTexture> depth_copy_;
    VkFormat format_;
};

class VulkanSampler final : public Sampler {
public:
    VulkanSampler(VulkanDevice& device, VkSampler sampler) : device_(device), sampler_(sampler) {}
    ~VulkanSampler() override;
    VkSampler handle() const { return sampler_; }

private:
    VulkanDevice& device_;
    VkSampler sampler_;
};

class VulkanPipeline final : public Pipeline {
public:
    // What a variant is built from: the description (its SPIR-V spans not
    // used again) and the shader modules, kept.
    struct Build {
        PipelineDesc desc;
        VkShaderModule vs = VK_NULL_HANDLE, ps = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
    };
    VulkanPipeline(VulkanDevice& device, Build build, VkDescriptorSetLayout set_layout)
        : device_(device), build_(std::move(build)), set_layout_(set_layout) {}
    ~VulkanPipeline() override;
    // The pipeline for a pass of `samples` (1, 2, 4 or 8) into the window's
    // format or a float target (`float_target`): each made the first time a
    // pass of that kind binds it (the window's when created), on whichever
    // thread binds it first.
    VkPipeline handle(VkSampleCountFlagBits samples, bool float_target = false) const;
    Build& build() { return build_; }
    VkPipelineLayout layout() const { return build_.layout; }
    VkDescriptorSetLayout set_layout() const { return set_layout_; }
    std::uint32_t texture_count() const { return build_.desc.texture_count; }
    std::uint32_t push_size() const { return build_.desc.push_constant_size; }
    bool shader_data() const { return build_.desc.shader_data; }

private:
    VulkanDevice& device_;
    Build build_;
    VkDescriptorSetLayout set_layout_;
    // 1, 2, 4 and 8 samples, into the window's format, then into a float target.
    mutable std::array<std::atomic<VkPipeline>, 8> variants_{};
    mutable std::mutex making_; // Held while one is made.
};

class VulkanBindGroup final : public BindGroup {
public:
    VulkanBindGroup(VulkanDevice& device, VkDescriptorPool pool, VkDescriptorSet set)
        : device_(device), pool_(pool), set_(set) {}
    ~VulkanBindGroup() override;
    VkDescriptorSet handle() const { return set_; }

private:
    VulkanDevice& device_;
    VkDescriptorPool pool_;
    VkDescriptorSet set_;
};

// The frame's memory for shader data, shared by its command list and the
// parts recorded beside it (record_parallel), which place blocks at once.
// It comes in chunks: a frame that fills one goes on in the next, made the
// first time a frame needs it and kept (a frame with water seen draws six
// views, each placing the material params several times).
struct ShaderDataRing {
    static constexpr std::size_t kMaxChunks = 16;
    struct Chunk {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        std::byte* base = nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    std::array<Chunk, kMaxChunks>* chunks = nullptr; // The frame's.
    std::atomic<std::size_t> chunk_count{0};        // How many it has.
    std::function<void(std::size_t)> grow;           // Makes its chunks up to that one.
    VkDeviceSize chunk_size = 0;
    // Where the next block goes, kept aligned: chunk k holds the offsets
    // from k * chunk_size, each block with kMaxShaderDataSize after it.
    std::atomic<VkDeviceSize> cursor{0};
    VkDeviceSize alignment = 256;

    // A block of `size` bytes: its offset. One after another, the blocks
    // fall where they did with one chunk, each at the aligned end of the one before.
    VkDeviceSize place(std::size_t size) {
        const VkDeviceSize aligned = (size + alignment - 1) / alignment * alignment;
        VkDeviceSize at = cursor.load(std::memory_order_relaxed), start = 0;
        do {
            start = at;
            if (start % chunk_size + kMaxShaderDataSize > chunk_size) {
                start = (start / chunk_size + 1) * chunk_size; // On in the next chunk.
            }
        } while (!cursor.compare_exchange_weak(at, start + aligned, std::memory_order_relaxed));
        const std::size_t k = static_cast<std::size_t>(start / chunk_size);
        if (k >= kMaxChunks) {
            throw std::runtime_error("per-frame shader data exhausted");
        }
        if (chunk_count.load(std::memory_order_acquire) <= k) {
            grow(k);
        }
        return start;
    }
    const Chunk& chunk_of(VkDeviceSize offset) const { return (*chunks)[static_cast<std::size_t>(offset / chunk_size)]; }
};

// A layout change of some mips and layers of a colour image, waiting on
// everything before it: for the copies made while a map starts, where its
// cost does not matter.
inline void range_barrier(VkCommandBuffer cmd, VkImage image, std::uint32_t mip, std::uint32_t mips,
                          std::uint32_t layer, std::uint32_t layers, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, mips, layer, layers};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

class VulkanCommandList final : public CommandList {
public:
    // What is recorded into: outside a pass, the frame's primary command
    // buffer; in a pass, a secondary one (a segment), run in the primary
    // where the pass ends or parts are recorded beside it. A part's list
    // records into the part's own secondary.
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBuffer primary = VK_NULL_HANDLE;
    const VulkanPipeline* pipeline = nullptr;

    void set_pipeline(const Pipeline& p) override {
        ensure_pass();
        pipeline = static_cast<const VulkanPipeline*>(&p);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          pipeline->handle(samples, color_format == kFloatTargetFormat));
    }
    void set_bind_group(const BindGroup& group) override {
        const VkDescriptorSet set = static_cast<const VulkanBindGroup&>(group).handle();
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, require_pipeline().layout(), 0, 1, &set, 0, nullptr);
    }
    void set_vertex_buffer(const Buffer& buffer, std::size_t offset) override {
        ensure_pass();
        const VkBuffer b = static_cast<const VulkanBuffer&>(buffer).handle();
        const VkDeviceSize o = offset;
        vkCmdBindVertexBuffers(cmd, 0, 1, &b, &o);
    }
    void set_second_vertex_buffer(const Buffer& buffer, std::size_t offset) override {
        ensure_pass();
        const VkBuffer b = static_cast<const VulkanBuffer&>(buffer).handle();
        const VkDeviceSize o = offset;
        vkCmdBindVertexBuffers(cmd, 1, 1, &b, &o);
    }
    void set_index_buffer(const Buffer& buffer, std::size_t offset) override {
        ensure_pass();
        vkCmdBindIndexBuffer(cmd, static_cast<const VulkanBuffer&>(buffer).handle(), offset, VK_INDEX_TYPE_UINT32);
    }
    void push_constants(const void* data, std::uint32_t size) override {
        const VulkanPipeline& p = require_pipeline();
        if (size > p.push_size()) {
            throw std::runtime_error("push constants larger than the pipeline declares");
        }
        vkCmdPushConstants(cmd, p.layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, size, data);
    }
    void draw_indexed(std::uint32_t index_count, std::uint32_t first_index, std::int32_t vertex_offset) override {
        ensure_pass();
        vkCmdDrawIndexed(cmd, index_count, 1, first_index, vertex_offset, 0);
    }
    void set_scissor(std::int32_t x, std::int32_t y, std::uint32_t width, std::uint32_t height) override {
        const VkRect2D scissor{{std::max(x, 0), std::max(y, 0)}, {width, height}};
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    }
    ShaderDataRef set_shader_data(const void* data, std::size_t size) override {
        const VulkanPipeline& p = require_pipeline();
        if (!p.shader_data()) {
            throw std::runtime_error("bound pipeline does not use shader data");
        }
        if (size == 0 || size > kMaxShaderDataSize) {
            throw std::invalid_argument("bad shader data size");
        }
        const VkDeviceSize offset = ring->place(size);
        const ShaderDataRing::Chunk& chunk = ring->chunk_of(offset);
        const VkDeviceSize local = offset % ring->chunk_size;
        std::memcpy(chunk.base + local, data, size);
        const auto dynamic_offset = static_cast<std::uint32_t>(local);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout(), 1, 1, &chunk.set, 1, &dynamic_offset);
        return {offset};
    }
    void bind_shader_data(ShaderDataRef ref) override {
        const VulkanPipeline& p = require_pipeline();
        if (!p.shader_data()) {
            throw std::runtime_error("bound pipeline does not use shader data");
        }
        // Every block was placed with a full kMaxShaderDataSize range left after it.
        if (ref.offset >= ring->cursor.load(std::memory_order_relaxed)) {
            throw std::invalid_argument("shader data not placed in this frame");
        }
        const ShaderDataRing::Chunk& chunk = ring->chunk_of(ref.offset);
        const auto dynamic_offset = static_cast<std::uint32_t>(ref.offset % ring->chunk_size);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout(), 1, 1, &chunk.set, 1, &dynamic_offset);
    }

    void begin_render_target(const RenderTarget& rt, const float clear_color[4]) override {
        begin_target(rt, clear_color);
    }
    void resume_render_target(const RenderTarget& rt) override { begin_target(rt, nullptr); }

    // `clear_color` null: what the target holds is kept (resume_render_target).
    void begin_target(const RenderTarget& rt, const float* clear_color) {
        if (part_) {
            throw std::logic_error("a part recorded in parallel cannot begin a render target");
        }
        if (main_begun) {
            throw std::logic_error("render targets must be drawn before the window in a frame");
        }
        if (target) {
            throw std::logic_error("render target already active");
        }
        target = static_cast<const VulkanRenderTarget*>(&rt);
        samples = target->samples();
        color_format = target->format();
        image_barrier_fn(primary, target->color().image(), VK_IMAGE_ASPECT_COLOR_BIT, 1,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        const bool msaa = samples != VK_SAMPLE_COUNT_1_BIT;
        if (msaa) {
            // Kept between passes for resume_render_target.
            image_barrier_fn(primary, target->msaa().image, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                             clear_color ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
        }
        image_barrier_fn(primary, target->depth(), VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                         clear_color ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
        // A pass that starts afresh resolves its depth into the copy; a resumed
        // one leaves the copy to be sampled while it draws.
        depth_resolving = msaa && target->depth_copy() && clear_color;
        if (depth_resolving) {
            // Resolved into whole as the pass ends.
            image_barrier_fn(primary, target->depth_copy()->image(), VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                             VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                             VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                             VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        }
        const VkExtent2D extent{target->texture().desc().width, target->texture().desc().height};
        VkRenderingAttachmentInfo color_info{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color_info.imageView = msaa ? target->msaa().view : target->attachment_view();
        color_info.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color_info.loadOp = clear_color ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        color_info.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (msaa) {
            color_info.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            color_info.resolveImageView = target->attachment_view();
            color_info.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        if (clear_color) {
            std::memcpy(color_info.clearValue.color.float32, clear_color, 4 * sizeof(float));
        }
        VkRenderingAttachmentInfo depth_info{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth_info.imageView = target->depth_view();
        depth_info.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth_info.loadOp = clear_color ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth_info.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // Kept for resume_render_target.
        depth_info.clearValue.depthStencil = {kFarDepth, 0};
        if (depth_resolving) {
            depth_info.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT; // Every device takes it (Vulkan 1.2).
            depth_info.resolveImageView = target->depth_copy()->view();
            depth_info.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        }
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, extent};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color_info;
        rendering.pDepthAttachment = &depth_info;
        begin_rendering(rendering);
    }

    void end_render_target() override {
        if (part_) {
            throw std::logic_error("a part recorded in parallel cannot end a render target");
        }
        if (!target) {
            throw std::logic_error("no render target active");
        }
        end_rendering();
        image_barrier_fn(primary, target->color().image(), VK_IMAGE_ASPECT_COLOR_BIT, 1,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        if (const VulkanTexture* copy = target->depth_copy()) {
            const VkImage image = copy->image();
            if (target->samples() != VK_SAMPLE_COUNT_1_BIT) {
                if (depth_resolving) {
                image_barrier_fn(primary, image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                }
            } else {
                // Copied; the depth goes back to an attachment for resume_render_target.
                image_barrier_fn(primary, target->depth(), VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                                 VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
                                 VK_ACCESS_2_TRANSFER_READ_BIT);
                image_barrier_fn(primary, image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                                 VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                VkImageCopy region{};
                region.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
                region.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
                region.extent = {copy->desc().width, copy->desc().height, 1};
                vkCmdCopyImage(primary, target->depth(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                image_barrier_fn(primary, target->depth(), VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_COPY_BIT, 0,
                                 VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                     VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                     VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
                image_barrier_fn(primary, image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                                 VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            }
        }
        target = nullptr;
        pipeline = nullptr;
        color_format = window_format;
    }

    void begin_sample_query(std::uint64_t tag) override;
    void end_sample_query() override;

    void clear_depth() override {
        ensure_pass();
        const VkExtent2D extent = target ? VkExtent2D{target->texture().desc().width, target->texture().desc().height}
                                         : window_extent;
        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        clear.clearValue.depthStencil = {kFarDepth, 0};
        VkClearRect rect{};
        rect.rect = {{0, 0}, extent};
        rect.layerCount = 1;
        vkCmdClearAttachments(cmd, 1, &clear, 1, &rect);
    }

    // A cube face is read from inside the cube: a view drawn from its middle
    // along the face's axis, its up the face's, is mirrored left to right
    // into it.
    void copy_to_cube_face(const RenderTarget& rt, const Texture& cube, std::uint32_t face) override {
        if (part_ || target || main_begun) {
            throw std::logic_error("cube faces are copied outside any pass, before the window");
        }
        const VulkanTexture& src = static_cast<const VulkanRenderTarget&>(rt).color();
        const auto& dst = static_cast<const VulkanTexture&>(cube);
        if (!dst.desc().cube || !dst.desc().updatable || face >= 6) {
            throw std::invalid_argument("copy_to_cube_face needs an updatable cube texture and a face under 6");
        }
        range_barrier(primary, src.image(), 0, 1, 0, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        range_barrier(primary, dst.image(), 0, 1, face, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[0] = {static_cast<std::int32_t>(src.desc().width), 0, 0};
        blit.srcOffsets[1] = {0, static_cast<std::int32_t>(src.desc().height), 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, face, 1};
        blit.dstOffsets[1] = {static_cast<std::int32_t>(dst.desc().width), static_cast<std::int32_t>(dst.desc().height), 1};
        vkCmdBlitImage(primary, src.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image(),
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        range_barrier(primary, src.image(), 0, 1, 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        range_barrier(primary, dst.image(), 0, 1, face, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    void generate_mips(const Texture& texture) override {
        if (part_ || target || main_begun) {
            throw std::logic_error("mips are made outside any pass, before the window");
        }
        const auto& t = static_cast<const VulkanTexture&>(texture);
        const TextureDesc& d = t.desc();
        if (!d.updatable) {
            throw std::invalid_argument("generate_mips needs an updatable texture");
        }
        const std::uint32_t layers = d.cube ? 6 : 1;
        for (std::uint32_t m = 1; m < d.mip_levels; ++m) {
            range_barrier(primary, t.image(), m - 1, 1, 0, layers,
                          m == 1 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            range_barrier(primary, t.image(), m, 1, 0, layers, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m - 1, 0, layers};
            blit.srcOffsets[1] = {static_cast<std::int32_t>(std::max(1u, d.width >> (m - 1))),
                                  static_cast<std::int32_t>(std::max(1u, d.height >> (m - 1))), 1};
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, m, 0, layers};
            blit.dstOffsets[1] = {static_cast<std::int32_t>(std::max(1u, d.width >> m)),
                                  static_cast<std::int32_t>(std::max(1u, d.height >> m)), 1};
            vkCmdBlitImage(primary, t.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.image(),
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        }
        if (d.mip_levels > 1) {
            range_barrier(primary, t.image(), 0, d.mip_levels - 1, 0, layers, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            range_barrier(primary, t.image(), d.mip_levels - 1, 1, 0, layers, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }

    void record_parallel(std::size_t count, const std::function<void(std::size_t, CommandList&)>& part) override;
    void gpu_scope(std::string_view name) override;

    // Starts the window pass on first use, unless a render target is active
    // (a part is always in its caller's pass).
    void ensure_pass() {
        if (!part_ && !target && !main_begun) {
            begin_main();
            main_begun = true;
        }
    }

    // Begins a pass in the primary, its commands in segments; `samples`
    // must already be the pass's.
    void begin_rendering(VkRenderingInfo rendering) {
        rendering.flags |= VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
        vkCmdBeginRendering(primary, &rendering);
        pass_extent = rendering.renderArea.extent;
        open_segment();
    }
    void end_rendering() {
        close_segment();
        vkCmdEndRendering(primary);
    }

    std::function<void()> begin_main; // Begins rendering to the window (set by begin_frame).
    VkExtent2D window_extent{};
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT; // The pass's: its pipelines' variant.
    bool main_begun = false;
    const VulkanRenderTarget* target = nullptr;
    bool depth_resolving = false; // The target's pass resolves its depth into its copy.
    void (*image_barrier_fn)(VkCommandBuffer, VkImage, VkImageAspectFlags, std::uint32_t, VkImageLayout, VkImageLayout,
                             VkPipelineStageFlags2, VkAccessFlags2, VkPipelineStageFlags2, VkAccessFlags2) = nullptr;
    VulkanDevice* device = nullptr;
    VkFormat color_format = VK_FORMAT_UNDEFINED;  // The pass's: the window's or its target's.
    VkFormat window_format = VK_FORMAT_UNDEFINED; // The window's.
    ShaderDataRing* ring = nullptr;              // Set up by begin_frame().

private:
    const VulkanPipeline& require_pipeline() const {
        if (!pipeline) {
            throw std::runtime_error("no pipeline bound");
        }
        return *pipeline;
    }

    // Begins recording `c` to run inside the pass, its viewport the pass's.
    void begin_secondary(VkCommandBuffer c) const {
        VkCommandBufferInheritanceRenderingInfo rendering{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &color_format;
        rendering.depthAttachmentFormat = kDepthFormat;
        rendering.rasterizationSamples = samples;
        VkCommandBufferInheritanceInfo inheritance{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
        inheritance.pNext = &rendering;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
        begin.pInheritanceInfo = &inheritance;
        check(vkBeginCommandBuffer(c, &begin), "vkBeginCommandBuffer (secondary)");
        const VkViewport viewport{0, 0, static_cast<float>(pass_extent.width), static_cast<float>(pass_extent.height),
                                  0, 1};
        const VkRect2D scissor{{0, 0}, pass_extent};
        vkCmdSetViewport(c, 0, 1, &viewport);
        vkCmdSetScissor(c, 0, 1, &scissor);
    }
    void open_segment();
    void close_segment() {
        check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer (secondary)");
        vkCmdExecuteCommands(primary, 1, &cmd);
        cmd = primary;
        pipeline = nullptr;
    }

    bool part_ = false; // A part recorded in parallel (record_parallel).
    VkExtent2D pass_extent{};
};

class VulkanDevice final : public Device {
public:
    VulkanDevice(platform::Window& window, const VulkanOptions& options) : window_(window), options_(options) {
        check(volkInitialize(), "loading the Vulkan library");
        create_instance();
        surface_ = reinterpret_cast<VkSurfaceKHR>(window_.create_vulkan_surface(instance_));
        pick_physical_device();
        create_device();
        create_allocator();
        create_frame_resources();
        create_swapchain();
    }

    ~VulkanDevice() override {
        {
            const std::lock_guard lock(variants_mutex_);
            variants_quit_ = true;
        }
        variants_wake_.notify_all();
        if (variants_thread_.joinable()) {
            variants_thread_.join();
        }
        if (device_) {
            vkDeviceWaitIdle(device_);
            flush_uploads();
            gamma_group_.reset();
            gamma_view_group_.reset();
            gamma_view_.reset();
            gamma_source_.reset();
            gamma_pipeline_.reset();
            gamma_sampler_.reset();
            gamma_indices_.reset();
            run_deletions(true);
            if (capture_.buffer) {
                vmaDestroyBuffer(allocator_, capture_.buffer, capture_.allocation);
            }
            destroy_swapchain();
            for (auto& f : frames_) {
                for (std::size_t k = 0; k < f.data_chunks; ++k) {
                    vmaDestroyBuffer(allocator_, f.data[k].buffer, f.data[k].allocation);
                }
                vkDestroyFence(device_, f.fence, nullptr);
                vkDestroySemaphore(device_, f.image_available, nullptr);
                if (f.gpu_queries) {
                    vkDestroyQueryPool(device_, f.gpu_queries, nullptr);
                }
                vkDestroyQueryPool(device_, f.sample_queries, nullptr);
                vkDestroyCommandPool(device_, f.pool, nullptr);
                for (const PartPool& part : f.parts) {
                    vkDestroyCommandPool(device_, part.pool, nullptr);
                }
            }
            vkDestroyCommandPool(device_, upload_pool_, nullptr);
            vkDestroyDescriptorPool(device_, shader_data_pool_, nullptr);
            vkDestroyDescriptorSetLayout(device_, shader_data_layout_, nullptr);
            vkDestroyFence(device_, upload_fence_, nullptr);
            for (VkDescriptorPool pool : descriptor_pools_) {
                vkDestroyDescriptorPool(device_, pool, nullptr);
            }
            vmaDestroyAllocator(allocator_);
            vkDestroyDevice(device_, nullptr);
        }
        if (surface_) {
            vkDestroySurfaceKHR(instance_, surface_, nullptr);
        }
        if (messenger_) {
            vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
        }
        if (instance_) {
            vkDestroyInstance(instance_, nullptr);
        }
    }

    VkDevice handle() const { return device_; }
    VmaAllocator allocator() const { return allocator_; }

    // Destroys GPU objects once no in-flight frame can still use them.
    void defer(std::function<void()> fn) {
        const std::lock_guard lock(mutex_);
        deletions_.emplace_back(frame_counter_, std::move(fn));
    }
    // Held while objects are made or destroyed, which parts recorded in
    // parallel may do at once (rhi::Device).
    std::recursive_mutex& mutex() { return mutex_; }

    DeviceInfo info() const override { return {"Vulkan 1.3", adapter_name_}; }
    std::uint32_t frame_width() const override { return extent_.width; }
    std::uint32_t frame_height() const override { return extent_.height; }
    Format color_format() const override { return from_vk(swapchain_format_); }
    Format depth_format() const override { return Format::D32_Float; }
    void wait_idle() override { vkDeviceWaitIdle(device_); }

    // GPU pass times: a timestamp where each scope starts, in a query pool
    // of the frame's own, read back when the frame's slot comes round again
    // (its fence waited for), the time between two timestamps going to the
    // scope the first one started.
    void set_gpu_timing(bool on) override { gpu_timing_ = on && timestamp_bits_ != 0; }
    std::vector<GpuTime> gpu_times(std::uint64_t* frames) override {
        const std::lock_guard lock(gpu_mutex_);
        if (frames) {
            *frames = gpu_frames_;
        }
        std::vector<GpuTime> out = gpu_totals_;
        for (GpuTime& t : out) {
            t.seconds /= static_cast<double>(std::max<std::uint64_t>(gpu_frames_, 1));
        }
        return out;
    }
    // A scope starts in `cmd` (the frame's primary, or a pass's segment).
    void gpu_mark(VkCommandBuffer cmd, std::string_view name, bool closing = false) {
        Frame& frame = frames_[frame_index_];
        if (!frame.gpu_timed || frame.gpu_scopes.size() >= kMaxGpuMarks - (closing ? 0 : 1)) {
            return;
        }
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, frame.gpu_queries,
                            static_cast<std::uint32_t>(frame.gpu_scopes.size()));
        frame.gpu_scopes.emplace_back(name);
    }
    // Sample queries: one a frame, in a pool of its own, reset as the frame
    // begins and read back as its slot comes round again.
    std::optional<SampleQuery> sample_query() const override { return sample_answer_; }
    void begin_sample_query(VkCommandBuffer cmd, std::uint64_t tag) {
        Frame& frame = frames_[frame_index_];
        if (frame.sample_tag) {
            throw std::runtime_error("a second sample query in one frame");
        }
        frame.sample_tag = tag;
        vkCmdBeginQuery(cmd, frame.sample_queries, 0, 0);
    }
    void end_sample_query(VkCommandBuffer cmd) { vkCmdEndQuery(cmd, frames_[frame_index_].sample_queries, 0); }
    void begin_uploads() override { batching_ = true; }
    void end_uploads() override {
        flush_uploads();
        batching_ = false;
    }
    // Waits for the batch's uploads and frees what they read.
    void flush_uploads() {
        submit_batch();
        if (batch_commands_.empty() && batch_staging_.empty()) {
            return;
        }
        check(vkQueueWaitIdle(queue_), "vkQueueWaitIdle (uploads)");
        for (VkCommandBuffer cmd : batch_commands_) {
            vkFreeCommandBuffers(device_, upload_pool_, 1, &cmd);
        }
        for (const Staging& staging : batch_staging_) {
            vmaDestroyBuffer(allocator_, staging.buffer, staging.allocation);
        }
        batch_commands_.clear();
        batch_staging_.clear();
        batch_bytes_ = 0;
    }
    // Submits the transfers recorded into the batch's open command buffer
    // since the last submit, without waiting for them.
    void submit_batch() {
        if (!batch_cmd_) {
            return;
        }
        check(vkEndCommandBuffer(batch_cmd_), "vkEndCommandBuffer (uploads)");
        VkCommandBufferSubmitInfo cmd_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cmd_info.commandBuffer = batch_cmd_;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &cmd_info;
        check(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2 (uploads)");
        batch_commands_.push_back(batch_cmd_);
        batch_cmd_ = VK_NULL_HANDLE;
        batch_unsubmitted_ = 0;
    }

    std::unique_ptr<Buffer> create_buffer(const BufferDesc& desc, std::span<const std::byte> data) override {
        const std::lock_guard lock(mutex_);
        if (desc.size == 0 || data.size() > desc.size) {
            throw std::invalid_argument("bad buffer size");
        }
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = desc.size;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                     (desc.usage == BufferUsage::Vertex ? VK_BUFFER_USAGE_VERTEX_BUFFER_BIT : VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        check(vmaCreateBuffer(allocator_, &info, &alloc, &buffer, &allocation, nullptr), "vmaCreateBuffer");
        auto result = std::make_unique<VulkanBuffer>(*this, buffer, allocation, desc.size);
        if (!data.empty()) {
            Staging staging = create_staging(data.size());
            std::memcpy(staging.mapped, data.data(), data.size());
            const bool done = submit_upload([&](VkCommandBuffer cmd) {
                const VkBufferCopy region{0, 0, data.size()};
                vkCmdCopyBuffer(cmd, staging.buffer, buffer, 1, &region);
                // For the draws after it, which nobody waits before.
                VkMemoryBarrier2 written{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
                written.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
                written.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
                written.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
                written.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT;
                VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dep.memoryBarrierCount = 1;
                dep.pMemoryBarriers = &written;
                vkCmdPipelineBarrier2(cmd, &dep);
            });
            release_staging(staging, done);
        }
        return result;
    }

    std::unique_ptr<Texture> create_texture(const TextureDesc& desc,
                                            std::span<const std::span<const std::byte>> mips) override {
        const std::lock_guard lock(mutex_);
        if (desc.width == 0 || desc.height == 0 || desc.mip_levels == 0 || mips.size() > desc.mip_levels) {
            throw std::invalid_argument("bad texture description");
        }
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = to_vk(desc.format);
        info.extent = {desc.width, desc.height, 1};
        const std::uint32_t layers = desc.cube ? 6 : 1;
        if (desc.cube && desc.width != desc.height) {
            throw std::invalid_argument("cube map faces must be square");
        }
        info.mipLevels = desc.mip_levels;
        info.arrayLayers = layers;
        info.flags = desc.cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                     (desc.updatable ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0); // generate_mips reads it.
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        check(vmaCreateImage(allocator_, &info, &alloc, &image, &allocation, nullptr), "vmaCreateImage");

        VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = image;
        view_info.viewType = desc.cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = info.format;
        view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, desc.mip_levels, 0, layers};
        VkImageView view = VK_NULL_HANDLE;
        check(vkCreateImageView(device_, &view_info, nullptr, &view), "vkCreateImageView");
        auto result = std::make_unique<VulkanTexture>(*this, desc, image, view, allocation);

        std::size_t total = 0;
        for (std::size_t m = 0; m < mips.size(); ++m) {
            const std::size_t expected =
                format_image_size(desc.format, std::max(1u, desc.width >> m), std::max(1u, desc.height >> m)) * layers;
            if (mips[m].size() < expected) {
                throw std::invalid_argument("texture mip data too small");
            }
            total += (expected + 15) & ~std::size_t{15};
        }
        Staging staging = create_staging(std::max<std::size_t>(total, 16));
        std::vector<VkBufferImageCopy> regions;
        std::size_t offset = 0;
        for (std::size_t m = 0; m < mips.size(); ++m) {
            const std::uint32_t w = std::max(1u, desc.width >> m);
            const std::uint32_t h = std::max(1u, desc.height >> m);
            const std::size_t face = format_image_size(desc.format, w, h);
            std::memcpy(static_cast<std::byte*>(staging.mapped) + offset, mips[m].data(), face * layers);
            for (std::uint32_t l = 0; l < layers; ++l) {
                VkBufferImageCopy region{};
                region.bufferOffset = offset + face * l;
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<std::uint32_t>(m), l, 1};
                region.imageExtent = {w, h, 1};
                regions.push_back(region);
            }
            offset += (face * layers + 15) & ~std::size_t{15};
        }
        const bool done = submit_upload([&](VkCommandBuffer cmd) {
            image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, desc.mip_levels, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                          VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            if (!regions.empty()) {
                vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       static_cast<std::uint32_t>(regions.size()), regions.data());
            }
            image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, desc.mip_levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        });
        release_staging(staging, done);
        return result;
    }

    void update_texture(const Texture& texture, std::span<const std::byte> data) override {
        const std::lock_guard lock(mutex_);
        const TextureDesc& desc = texture.desc();
        const std::size_t size = format_image_size(desc.format, desc.width, desc.height);
        if (desc.cube || desc.mip_levels != 1 || data.size() < size) {
            throw std::invalid_argument("bad texture update");
        }
        const VkImage image = static_cast<const VulkanTexture&>(texture).image();
        Staging staging = create_staging(size);
        std::memcpy(staging.mapped, data.data(), size);
        const bool done = submit_upload([&](VkCommandBuffer cmd) {
            image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkBufferImageCopy region{};
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {desc.width, desc.height, 1};
            vkCmdCopyBufferToImage(cmd, staging.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        });
        release_staging(staging, done);
    }

    std::unique_ptr<Sampler> create_sampler(const SamplerDesc& desc) override {
        const std::lock_guard lock(mutex_);
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        const VkFilter filter = desc.filter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.magFilter = filter;
        info.minFilter = filter;
        info.mipmapMode = desc.filter == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        const VkSamplerAddressMode mode =
            desc.address == AddressMode::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.addressModeU = info.addressModeV = info.addressModeW = mode;
        info.anisotropyEnable = desc.max_anisotropy > 1.0f;
        info.maxAnisotropy = std::min(desc.max_anisotropy, max_anisotropy_);
        info.maxLod = VK_LOD_CLAMP_NONE;
        VkSampler sampler = VK_NULL_HANDLE;
        check(vkCreateSampler(device_, &info, nullptr, &sampler), "vkCreateSampler");
        return std::make_unique<VulkanSampler>(*this, sampler);
    }

    std::unique_ptr<RenderTarget> create_render_target(std::uint32_t width, std::uint32_t height,
                                                       std::uint32_t sample_count, bool sampled_depth,
                                                       Format color_format) override {
        const std::lock_guard lock(mutex_);
        if (width == 0 || height == 0) {
            throw std::invalid_argument("bad render target size");
        }
        if (color_format != Format::Undefined && color_format != Format::RGBA16_Float) {
            throw std::invalid_argument("render targets are in the window's format or RGBA16_Float");
        }
        const VkFormat format = color_format == Format::RGBA16_Float ? kFloatTargetFormat : swapchain_format_;
        const VkSampleCountFlagBits samples = supported_samples(sample_count);
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {width, height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // copy_to_cube_face.
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        check(vmaCreateImage(allocator_, &info, &alloc, &image, &allocation, nullptr), "render target image");
        const VkImageView attachment_view = create_view(image, format, VK_IMAGE_ASPECT_COLOR_BIT);
        const VkImageView view = create_view(image, format, VK_IMAGE_ASPECT_COLOR_BIT);
        TextureDesc desc{width, height, 1, from_vk(format)};
        auto color = std::make_unique<VulkanTexture>(*this, desc, image, view, allocation);

        // Multisampled: drawn at that count, resolved into the image above.
        MsaaImage msaa;
        info.samples = samples;
        if (samples != VK_SAMPLE_COUNT_1_BIT) {
            info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            check(vmaCreateImage(allocator_, &info, &alloc, &msaa.image, &msaa.allocation, nullptr),
                  "render target multisampled image");
            msaa.view = create_view(msaa.image, format, VK_IMAGE_ASPECT_COLOR_BIT);
        }

        info.format = kDepthFormat;
        info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (sampled_depth && samples == VK_SAMPLE_COUNT_1_BIT) {
            info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // Copied out as each pass ends.
        }
        VkImage depth = VK_NULL_HANDLE;
        VmaAllocation depth_allocation = nullptr;
        check(vmaCreateImage(allocator_, &info, &alloc, &depth, &depth_allocation, nullptr), "render target depth");
        const VkImageView depth_view = create_view(depth, kDepthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);

        std::unique_ptr<VulkanTexture> depth_copy;
        if (sampled_depth) {
            info.samples = VK_SAMPLE_COUNT_1_BIT;
            info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            VkImage copy = VK_NULL_HANDLE;
            VmaAllocation copy_allocation = nullptr;
            check(vmaCreateImage(allocator_, &info, &alloc, &copy, &copy_allocation, nullptr),
                  "render target sampled depth");
            const VkImageView copy_view = create_view(copy, kDepthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);
            depth_copy = std::make_unique<VulkanTexture>(*this, TextureDesc{width, height, 1, Format::D32_Float}, copy,
                                                         copy_view, copy_allocation);
        }

        // Start black and ready to sample.
        submit_upload([&](VkCommandBuffer cmd) {
            image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT);
            const VkClearColorValue black{{0, 0, 0, 1}};
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
            image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                          VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            if (depth_copy) {
                // Far everywhere until a pass is drawn.
                image_barrier(cmd, depth_copy->image(), VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                              VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
                const VkClearDepthStencilValue far{kFarDepth, 0};
                const VkImageSubresourceRange depth_range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
                vkCmdClearDepthStencilImage(cmd, depth_copy->image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1,
                                            &depth_range);
                image_barrier(cmd, depth_copy->image(), VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            }
        });
        return std::make_unique<VulkanRenderTarget>(*this, std::move(color), attachment_view, depth, depth_view,
                                                    depth_allocation, samples, msaa, std::move(depth_copy), format);
    }

    std::unique_ptr<Pipeline> create_pipeline(const PipelineDesc& desc) override {
        const std::lock_guard lock(mutex_);
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        bindings.push_back({0, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
        for (std::uint32_t t = 0; t < desc.texture_count; ++t) {
            bindings.push_back({t + 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
        }
        VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        set_info.pBindings = bindings.data();
        VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
        check(vkCreateDescriptorSetLayout(device_, &set_info, nullptr, &set_layout), "vkCreateDescriptorSetLayout");

        const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                       desc.push_constant_size};
        const VkDescriptorSetLayout set_layouts[] = {set_layout, shader_data_layout_};
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = desc.shader_data ? 2 : 1;
        layout_info.pSetLayouts = set_layouts;
        layout_info.pushConstantRangeCount = desc.push_constant_size ? 1 : 0;
        layout_info.pPushConstantRanges = &push;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        check(vkCreatePipelineLayout(device_, &layout_info, nullptr, &layout), "vkCreatePipelineLayout");

        VulkanPipeline::Build build;
        build.desc = desc;
        build.desc.vertex.spirv = {};
        build.desc.pixel.spirv = {};
        build.layout = layout;
        auto pipeline = std::make_unique<VulkanPipeline>(*this, std::move(build), set_layout);
        // (Through the pipeline, so its destructor frees what was made.)
        auto& b = pipeline->build();
        b.vs = create_shader(desc.vertex);
        b.ps = create_shader(desc.pixel);
        pipeline->handle(wanted_samples_); // The window's variant, now.
        if (float_targets_) {
            pipeline->handle(wanted_samples_, true); // And the float targets', if they are drawn into.
        }
        return pipeline;
    }

    void prepare_variant(const Pipeline& pipeline, std::uint32_t samples) override {
        {
            const std::lock_guard lock(variants_mutex_);
            variants_wanted_.emplace_back(&static_cast<const VulkanPipeline&>(pipeline), supported_samples(samples));
            if (!variants_thread_.joinable()) {
                variants_thread_ = std::thread([this] { make_variants(); });
            }
        }
        variants_wake_.notify_all();
    }

    // A pipeline goes: none of its variants is made any more, the one being
    // made waited for. (The thread takes no lock its callers hold.)
    void forget_variants(const VulkanPipeline& pipeline) {
        std::unique_lock lock(variants_mutex_);
        std::erase_if(variants_wanted_, [&](const auto& w) { return w.first == &pipeline; });
        variants_done_.wait(lock, [&] { return variants_making_ != &pipeline; });
    }

    // A pipeline's variant for passes of `samples` into the window's format or
    // a float target (VulkanPipeline::handle).
    VkPipeline build_pipeline(const VulkanPipeline::Build& b, VkSampleCountFlagBits samples, bool float_target) {
        const PipelineDesc& desc = b.desc;
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, b.vs,
                     desc.vertex_entry.c_str(), nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, b.ps,
                     desc.pixel_entry.c_str(), nullptr};
        // Alpha to coverage, and the pixel shader told so (constant 0); a
        // float target, and the pixel shader told so (constant 1). A shader
        // without one of them ignores it.
        const VkBool32 constants[2] = {
            desc.alpha_to_coverage && desc.blend == BlendMode::Opaque && samples != VK_SAMPLE_COUNT_1_BIT,
            float_target ? VK_TRUE : VK_FALSE};
        const VkBool32 a2c = constants[0];
        const VkSpecializationMapEntry entries[2] = {{0, 0, sizeof(VkBool32)}, {1, sizeof(VkBool32), sizeof(VkBool32)}};
        const VkSpecializationInfo specialization{2, entries, sizeof(constants), constants};
        stages[1].pSpecializationInfo = &specialization;

        const VkVertexInputBindingDescription vertex_bindings[] = {
            {0, desc.vertex_stride, VK_VERTEX_INPUT_RATE_VERTEX}, {1, desc.second_stride, VK_VERTEX_INPUT_RATE_VERTEX}};
        std::vector<VkVertexInputAttributeDescription> attributes;
        for (const auto& a : desc.attributes) {
            attributes.push_back({a.location, a.second ? 1u : 0u, to_vk(a.format), a.offset});
        }
        VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex_input.vertexBindingDescriptionCount = desc.second_stride ? 2 : 1;
        vertex_input.pVertexBindingDescriptions = vertex_bindings;
        vertex_input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
        vertex_input.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = desc.cull == CullMode::None ? VK_CULL_MODE_NONE
                          : desc.cull == CullMode::Back ? VK_CULL_MODE_BACK_BIT
                                                        : VK_CULL_MODE_FRONT_BIT;
        raster.frontFace = desc.front_counter_clockwise ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = samples;
        multisample.alphaToCoverageEnable = a2c;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = desc.depth_test;
        depth.depthWriteEnable = desc.depth_write;
        depth.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reversed (kFarDepth).

        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                               VK_COLOR_COMPONENT_A_BIT;
        if (desc.blend == BlendMode::Modulate) {
            blend.blendEnable = VK_TRUE;
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
            blend.colorBlendOp = VK_BLEND_OP_ADD;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.alphaBlendOp = VK_BLEND_OP_ADD;
        } else if (desc.blend == BlendMode::Premultiplied) {
            blend.blendEnable = VK_TRUE;
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.colorBlendOp = VK_BLEND_OP_ADD;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.alphaBlendOp = VK_BLEND_OP_ADD;
        } else if (desc.blend != BlendMode::Opaque) {
            blend.blendEnable = VK_TRUE;
            blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend.dstColorBlendFactor =
                desc.blend == BlendMode::Alpha ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
            blend.colorBlendOp = VK_BLEND_OP_ADD;
            blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend.alphaBlendOp = VK_BLEND_OP_ADD;
            if (float_target && desc.blend == BlendMode::Additive) {
                // Light added over a float view leaves its alpha, which says how much
                // of what is under it only gives back light (shaders/color.hlsli's gives_back).
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            }
        }
        VkPipelineColorBlendStateCreateInfo blend_state{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend_state.attachmentCount = 1;
        blend_state.pAttachments = &blend;

        const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamic_states;

        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        const VkFormat color_format = float_target ? kFloatTargetFormat : swapchain_format_;
        rendering.pColorAttachmentFormats = &color_format;
        rendering.depthAttachmentFormat = kDepthFormat;

        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &vertex_input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &depth;
        info.pColorBlendState = &blend_state;
        info.pDynamicState = &dynamic;
        info.layout = b.layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline), "vkCreateGraphicsPipelines");
        return pipeline;
    }

    std::unique_ptr<BindGroup> create_bind_group(const Pipeline& pipeline, const Sampler& sampler,
                                                 std::span<const Texture* const> textures) override {
        const std::lock_guard lock(mutex_);
        const auto& p = static_cast<const VulkanPipeline&>(pipeline);
        if (textures.size() != p.texture_count()) {
            throw std::invalid_argument("bind group texture count does not match the pipeline");
        }
        VkDescriptorPool pool = VK_NULL_HANDLE;
        const VkDescriptorSet set = allocate_set(p.set_layout(), pool);

        const VkDescriptorImageInfo sampler_info{static_cast<const VulkanSampler&>(sampler).handle(), VK_NULL_HANDLE,
                                                 VK_IMAGE_LAYOUT_UNDEFINED};
        std::vector<VkDescriptorImageInfo> image_infos;
        for (const Texture* t : textures) {
            image_infos.push_back({VK_NULL_HANDLE, static_cast<const VulkanTexture*>(t)->view(),
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        }
        std::vector<VkWriteDescriptorSet> writes;
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        w.pImageInfo = &sampler_info;
        writes.push_back(w);
        for (std::uint32_t t = 0; t < image_infos.size(); ++t) {
            w.dstBinding = t + 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            w.pImageInfo = &image_infos[t];
            writes.push_back(w);
        }
        vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
        return std::make_unique<VulkanBindGroup>(*this, pool, set);
    }

    void set_output_gamma(float exponent) override { output_gamma_ = exponent; }

    const RenderTarget* output_view() override {
        if (!gamma_frame_) {
            return nullptr;
        }
        if (!gamma_view_) { // Of gamma_source_'s size: prepare_gamma() drops it with that one.
            gamma_view_ = create_render_target(extent_.width, extent_.height, 1, false, Format::RGBA16_Float);
            const Texture* textures[] = {&gamma_source_->texture(), &gamma_view_->texture()};
            gamma_view_group_ = create_bind_group(*gamma_pipeline_, *gamma_sampler_, textures);
        }
        return gamma_view_.get();
    }
    void show_output_view(float dither) override { gamma_dither_ = gamma_frame_ && gamma_view_ ? dither : 0.0f; }

    void set_msaa(std::uint32_t samples) override {
        // Taken at the next frame's start, with the swapchain made again (and
        // its multisampled images), not in the middle of a frame.
        wanted_samples_ = supported_samples(samples);
        if (wanted_samples_ != window_samples_) {
            swapchain_dirty_ = true;
        }
    }
    std::uint32_t msaa() const override { return static_cast<std::uint32_t>(window_samples_); }
    void prepare_float_targets(bool wanted) override { float_targets_ = wanted; }

    void set_vsync(bool on) override {
        // The present mode is the swapchain's: made again at the next frame's start.
        if (on != options_.vsync) {
            options_.vsync = on;
            swapchain_dirty_ = true;
        }
    }

    // The most samples up to `count` (1, 2, 4 or 8) the device draws colour and depth with.
    VkSampleCountFlagBits supported_samples(std::uint32_t count) const {
        for (const VkSampleCountFlagBits s : {VK_SAMPLE_COUNT_8_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_2_BIT}) {
            if (count >= static_cast<std::uint32_t>(s) && (msaa_counts_ & s)) {
                return s;
            }
        }
        return VK_SAMPLE_COUNT_1_BIT;
    }

    CommandList* begin_frame(const FrameDesc& desc) override {
        if (window_.minimized()) {
            return nullptr;
        }
        Frame& frame = frames_[frame_index_];
        check(vkWaitForFences(device_, 1, &frame.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        collect_gpu_times(frame);
        collect_sample_query(frame);
        run_deletions(false);
        submit_batch(); // A batch's transfers before the frame that may draw with them.

        const auto [w, h] = window_.framebuffer_size();
        if (w == 0 || h == 0) {
            return nullptr;
        }
        if (swapchain_dirty_ || w != extent_.width || h != extent_.height) {
            recreate_swapchain();
        }
        VkResult acquired = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, frame.image_available,
                                                  VK_NULL_HANDLE, &image_index_);
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
            swapchain_dirty_ = true;
            return nullptr;
        }
        if (acquired != VK_SUBOPTIMAL_KHR) {
            check(acquired, "vkAcquireNextImageKHR");
        }
        check(vkResetFences(device_, 1, &frame.fence), "vkResetFences");
        check(vkResetCommandPool(device_, frame.pool, 0), "vkResetCommandPool");
        frame.segments_used = 0;
        for (PartPool& part : frame.parts) {
            check(vkResetCommandPool(device_, part.pool, 0), "vkResetCommandPool (part)");
            part.used = 0;
        }
        // The output gamma: the frame is drawn into a copy of the window's
        // size, and shown through the gamma pass at end_frame().
        gamma_frame_ = std::abs(output_gamma_ - 1.0f) > 1e-4f;
        gamma_dither_ = 0.0f;
        if (gamma_frame_) {
            prepare_gamma();
        }

        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(frame.cmd, &begin), "vkBeginCommandBuffer");
        if (!frame.sample_queries) {
            VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            queries.queryType = VK_QUERY_TYPE_OCCLUSION;
            queries.queryCount = 1;
            check(vkCreateQueryPool(device_, &queries, nullptr, &frame.sample_queries), "vkCreateQueryPool (samples)");
        }
        vkCmdResetQueryPool(frame.cmd, frame.sample_queries, 0, 1);
        frame.gpu_timed = gpu_timing_;
        if (frame.gpu_timed) {
            if (!frame.gpu_queries) {
                VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
                queries.queryCount = kMaxGpuMarks;
                check(vkCreateQueryPool(device_, &queries, nullptr, &frame.gpu_queries), "vkCreateQueryPool");
            }
            vkCmdResetQueryPool(frame.cmd, frame.gpu_queries, 0, kMaxGpuMarks);
            gpu_mark(frame.cmd, "other"); // Until the frame's first scope.
        }

        ring_.chunks = &frame.data;
        ring_.chunk_count.store(frame.data_chunks);
        ring_.chunk_size = kShaderDataPerFrame;
        ring_.cursor.store(0);
        ring_.alignment = storage_alignment_;
        command_list_.cmd = frame.cmd;
        command_list_.primary = frame.cmd;
        command_list_.pipeline = nullptr;
        command_list_.ring = &ring_;
        command_list_.device = this;
        command_list_.color_format = swapchain_format_;
        command_list_.window_format = swapchain_format_;
        command_list_.target = nullptr;
        command_list_.main_begun = false;
        command_list_.window_extent = extent_;
        command_list_.image_barrier_fn = &VulkanDevice::image_barrier;
        const FrameDesc frame_desc = desc;
        command_list_.begin_main = [this, frame_desc] { begin_window_pass(frame_desc); };
        in_frame_ = true;
        return &command_list_;
    }

    // Starts rendering to the acquired swapchain image (called lazily, so
    // render targets can be drawn first).
    void begin_window_pass(const FrameDesc& desc) {
        Frame& frame = frames_[frame_index_];
        // With the output gamma, into its copy of the frame instead.
        const auto* gamma = gamma_frame_ ? static_cast<const VulkanRenderTarget*>(gamma_source_.get()) : nullptr;
        const VkImage image = gamma ? gamma->color().image() : swapchain_images_[image_index_];
        image_barrier(frame.cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        // Multisampled: drawn into the window's multisampled images, resolved
        // into that image at the pass's end.
        const bool msaa = window_samples_ != VK_SAMPLE_COUNT_1_BIT;
        if (msaa) {
            // After the previous frame's pass, which drew into the same image.
            image_barrier(frame.cmd, window_msaa_.image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
        }
        image_barrier(frame.cmd, msaa ? window_msaa_depth_.image : depth_image_, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);

        const VkImageView shown = gamma ? gamma->attachment_view() : swapchain_views_[image_index_];
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = msaa ? window_msaa_.view : shown;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = msaa ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        if (msaa) {
            color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            color.resolveImageView = shown;
            color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        std::memcpy(color.clearValue.color.float32, desc.clear_color, sizeof(desc.clear_color));
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = msaa ? window_msaa_depth_.view : depth_view_;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth.clearValue.depthStencil = {kFarDepth, 0};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, extent_};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        command_list_.samples = window_samples_;
        command_list_.begin_rendering(rendering);
    }

    // A secondary command buffer for the pass being drawn, from the frame's
    // own pool (VulkanCommandList's segments).
    VkCommandBuffer take_segment() {
        Frame& frame = frames_[frame_index_];
        if (frame.segments_used == frame.segments.size()) {
            frame.segments.push_back(allocate_secondary(frame.pool));
        }
        return frame.segments[frame.segments_used++];
    }
    // One for part `part` of record_parallel, from that part's own pool,
    // which only the thread recording the part uses meanwhile.
    VkCommandBuffer take_part_buffer(std::size_t part) {
        Frame& frame = frames_[frame_index_];
        while (frame.parts.size() <= part) {
            VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            info.queueFamilyIndex = queue_family_;
            PartPool pool;
            check(vkCreateCommandPool(device_, &info, nullptr, &pool.pool), "vkCreateCommandPool (part)");
            frame.parts.push_back(std::move(pool));
        }
        PartPool& pool = frame.parts[part];
        if (pool.used == pool.buffers.size()) {
            pool.buffers.push_back(allocate_secondary(pool.pool));
        }
        return pool.buffers[pool.used++];
    }
    VkCommandBuffer allocate_secondary(VkCommandPool pool) {
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        alloc.commandBufferCount = 1;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        check(vkAllocateCommandBuffers(device_, &alloc, &cmd), "vkAllocateCommandBuffers (secondary)");
        return cmd;
    }

    // begin_frame() and end_frame() may run on different threads, one after
    // the other (the program's render thread ends the frames). While a frame
    // is being recorded, objects may be made on another thread: what they
    // share with end_frame() (in_frame_, the queue, the frame counter) is
    // under the mutex.
    void end_frame() override {
        if (!in_frame_) {
            return;
        }
        {
            const std::lock_guard lock(mutex_);
            in_frame_ = false;
        }
        Frame& frame = frames_[frame_index_];
        if (command_list_.target) {
            command_list_.end_render_target();
        }
        command_list_.ensure_pass(); // Clears the window even if nothing was drawn to it.
        command_list_.end_rendering();
        const VkImage image = swapchain_images_[image_index_];
        if (gamma_frame_) {
            gpu_mark(frame.cmd, "output gamma");
            draw_gamma(frame.cmd, image);
        }
        if (capture_requested_) {
            record_capture(frame.cmd, image);
        } else {
            image_barrier(frame.cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
        }
        gpu_mark(frame.cmd, "", true); // Closes the last scope.
        check(vkEndCommandBuffer(frame.cmd), "vkEndCommandBuffer");
        const VkDeviceSize used = ring_.cursor.load();
        for (std::size_t k = 0; k < frame.data_chunks && used > k * kShaderDataPerFrame; ++k) {
            check(vmaFlushAllocation(allocator_, frame.data[k].allocation, 0,
                                     std::min(used - k * kShaderDataPerFrame, kShaderDataPerFrame)),
                  "flush shader data");
        }

        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = frame.image_available;
        wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        signal.semaphore = render_finished_[image_index_];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo cmd_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cmd_info.commandBuffer = frame.cmd;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &cmd_info;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        const std::lock_guard lock(mutex_);
        check(vkQueueSubmit2(queue_, 1, &submit, frame.fence), "vkQueueSubmit2");

        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &render_finished_[image_index_];
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain_;
        present.pImageIndices = &image_index_;
        const VkResult presented = vkQueuePresentKHR(queue_, &present);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
            swapchain_dirty_ = true;
        } else {
            check(presented, "vkQueuePresentKHR");
        }
        frame_index_ = (frame_index_ + 1) % kFramesInFlight;
        ++frame_counter_;
    }

    void request_capture() override { capture_requested_ = true; }

    std::optional<CapturedImage> take_capture() override {
        if (!capture_.buffer) {
            return std::nullopt;
        }
        vkDeviceWaitIdle(device_);
        check(vmaInvalidateAllocation(allocator_, capture_.allocation, 0, VK_WHOLE_SIZE), "vmaInvalidateAllocation");
        CapturedImage out;
        out.width = capture_extent_.width;
        out.height = capture_extent_.height;
        const auto* src = static_cast<const std::uint8_t*>(capture_.mapped);
        out.rgba.assign(src, src + std::size_t{out.width} * out.height * 4);
        if (capture_format_ == VK_FORMAT_B8G8R8A8_SRGB || capture_format_ == VK_FORMAT_B8G8R8A8_UNORM) {
            for (std::size_t i = 0; i < out.rgba.size(); i += 4) {
                std::swap(out.rgba[i], out.rgba[i + 2]);
            }
        }
        vmaDestroyBuffer(allocator_, capture_.buffer, capture_.allocation);
        capture_ = {};
        return out;
    }

private:
    // The output gamma's resources: its copy of the frame (the window's
    // size) and the pipeline that shows it, from that copy and, when the
    // frame gives one, the finer view under it (output_view()).
    void prepare_gamma() {
        if (!gamma_pipeline_) {
            PipelineDesc pd;
            pd.vertex.spirv = openbl_gamma_vs;
            pd.pixel.spirv = openbl_gamma_ps;
            pd.texture_count = 2;
            pd.push_constant_size = 16;
            pd.cull = CullMode::None;
            pd.depth_test = false;
            pd.depth_write = false;
            gamma_pipeline_ = create_pipeline(pd);
            SamplerDesc sd;
            sd.filter = Filter::Nearest;
            sd.address = AddressMode::Clamp;
            sd.max_anisotropy = 1.0f;
            gamma_sampler_ = create_sampler(sd);
            const std::uint32_t indices[] = {0, 1, 2};
            gamma_indices_ = create_buffer({sizeof(indices), BufferUsage::Index}, std::as_bytes(std::span(indices)));
        }
        if (!gamma_source_ || gamma_source_->texture().desc().width != extent_.width ||
            gamma_source_->texture().desc().height != extent_.height) {
            gamma_group_.reset();
            gamma_view_group_.reset();
            gamma_view_.reset();
            gamma_source_ = create_render_target(extent_.width, extent_.height, 1, false, Format::Undefined);
            // Without a finer view, the frame twice (the second unread).
            const Texture* textures[] = {&gamma_source_->texture(), &gamma_source_->texture()};
            gamma_group_ = create_bind_group(*gamma_pipeline_, *gamma_sampler_, textures);
        }
    }

    // Shows the frame drawn into the gamma's copy on the swapchain image,
    // each value raised to the output gamma.
    void draw_gamma(VkCommandBuffer cmd, VkImage image) {
        const auto& source = static_cast<const VulkanRenderTarget&>(*gamma_source_);
        image_barrier(cmd, source.color().image(), VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        image_barrier(cmd, depth_image_, VK_IMAGE_ASPECT_DEPTH_BIT, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                      VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = swapchain_views_[image_index_];
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        // The pipelines are made for the window's depth format; unused here.
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = depth_view_;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea = {{0, 0}, extent_};
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        vkCmdBeginRendering(cmd, &rendering);
        const VkViewport viewport{0, 0, static_cast<float>(extent_.width), static_cast<float>(extent_.height), 0, 1};
        const VkRect2D scissor{{0, 0}, extent_};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        const auto& pipeline = static_cast<const VulkanPipeline&>(*gamma_pipeline_);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.handle(VK_SAMPLE_COUNT_1_BIT));
        const bool fine = gamma_dither_ > 0.0f && gamma_view_group_;
        const VkDescriptorSet set =
            static_cast<const VulkanBindGroup&>(fine ? *gamma_view_group_ : *gamma_group_).handle();
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout(), 0, 1, &set, 0, nullptr);
        vkCmdBindIndexBuffer(cmd, static_cast<const VulkanBuffer&>(*gamma_indices_).handle(), 0, VK_INDEX_TYPE_UINT32);
        const float push[4] = {output_gamma_, fine ? gamma_dither_ : 0.0f, 0.0f, 0.0f};
        vkCmdPushConstants(cmd, pipeline.layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(push), push);
        vkCmdDrawIndexed(cmd, 3, 1, 0, 0, 0);
        vkCmdEndRendering(cmd);
    }

    // Copies the back buffer into a host-readable buffer and leaves it ready to present.
    void record_capture(VkCommandBuffer cmd, VkImage image) {
        capture_requested_ = false;
        if (capture_.buffer) {
            vmaDestroyBuffer(allocator_, capture_.buffer, capture_.allocation);
        }
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = std::size_t{extent_.width} * extent_.height * 4;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo out{};
        check(vmaCreateBuffer(allocator_, &info, &alloc, &capture_.buffer, &capture_.allocation, &out), "capture buffer");
        capture_.mapped = out.pMappedData;
        capture_extent_ = extent_;
        capture_format_ = swapchain_format_;

        image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {extent_.width, extent_.height, 1};
        vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, capture_.buffer, 1, &region);
        image_barrier(cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COPY_BIT, 0, VK_PIPELINE_STAGE_2_NONE, 0);
    }

    struct PartPool {
        VkCommandPool pool = VK_NULL_HANDLE;
        std::vector<VkCommandBuffer> buffers;
        std::size_t used = 0;
    };
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore image_available = VK_NULL_HANDLE;
        // GPU pass times: the frame's timestamps, one where each scope
        // starts and one that closes the last, and the scopes' names.
        VkQueryPool gpu_queries = VK_NULL_HANDLE;
        std::vector<std::string> gpu_scopes;
        bool gpu_timed = false;
        // The frame's sample query, and its tag if one was made.
        VkQueryPool sample_queries = VK_NULL_HANDLE;
        std::optional<std::uint64_t> sample_tag;
        // Per-draw shader data written by the CPU during the frame.
        std::array<ShaderDataRing::Chunk, ShaderDataRing::kMaxChunks> data{};
        std::size_t data_chunks = 0;
        // Secondary command buffers: the passes' segments (from `pool`), and
        // each part's of record_parallel (from that part's pool).
        std::vector<VkCommandBuffer> segments;
        std::size_t segments_used = 0;
        std::vector<PartPool> parts;
    };
    static constexpr VkDeviceSize kShaderDataPerFrame = 8 * 1024 * 1024;

    struct Staging {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        void* mapped = nullptr;
        std::size_t size = 0;
    };

    void create_instance() {
        std::uint32_t layer_count = 0;
        vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
        std::vector<VkLayerProperties> layers(layer_count);
        vkEnumerateInstanceLayerProperties(&layer_count, layers.data());
        std::uint32_t ext_count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, nullptr);
        std::vector<VkExtensionProperties> available(ext_count);
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, available.data());
        auto has_extension = [&](const char* name) {
            return std::any_of(available.begin(), available.end(),
                               [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
        };

        std::vector<const char*> extensions = window_.vulkan_instance_extensions();
        std::vector<const char*> enabled_layers;
        bool debug_utils = false;
        if (options_.validation) {
            const bool has_layer = std::any_of(layers.begin(), layers.end(), [](const VkLayerProperties& l) {
                return std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0;
            });
            if (has_layer) {
                enabled_layers.push_back("VK_LAYER_KHRONOS_validation");
            } else {
                std::fprintf(stderr, "Vulkan validation layer not installed; continuing without it\n");
            }
            if (has_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
                extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
                debug_utils = true;
            }
        }

        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "OpenBL";
        app.pEngineName = "OpenBL";
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        info.enabledLayerCount = static_cast<std::uint32_t>(enabled_layers.size());
        info.ppEnabledLayerNames = enabled_layers.data();
        check(vkCreateInstance(&info, nullptr, &instance_), "vkCreateInstance");
        volkLoadInstance(instance_);

        if (debug_utils) {
            VkDebugUtilsMessengerCreateInfoEXT messenger{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
            messenger.messageSeverity =
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                    VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                    VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            messenger.pfnUserCallback = debug_callback;
            check(vkCreateDebugUtilsMessengerEXT(instance_, &messenger, nullptr, &messenger_), "debug messenger");
        }
    }

    void pick_physical_device() {
        std::uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance_, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance_, &count, devices.data());

        int best_score = -1;
        for (VkPhysicalDevice pd : devices) {
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(pd, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) {
                continue;
            }
            VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f2.pNext = &f13;
            vkGetPhysicalDeviceFeatures2(pd, &f2);
            if (!f13.dynamicRendering || !f13.synchronization2 || !f2.features.textureCompressionBC) {
                continue;
            }
            std::uint32_t ext_count = 0;
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, nullptr);
            std::vector<VkExtensionProperties> exts(ext_count);
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, exts.data());
            const bool swapchain = std::any_of(exts.begin(), exts.end(), [](const VkExtensionProperties& e) {
                return std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
            });
            if (!swapchain) {
                continue;
            }
            std::uint32_t family_count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &family_count, nullptr);
            std::vector<VkQueueFamilyProperties> families(family_count);
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &family_count, families.data());
            for (std::uint32_t q = 0; q < family_count; ++q) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, surface_, &present);
                if (!(families[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present) {
                    continue;
                }
                const int score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 1000 : 0) +
                                  (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 100 : 0);
                if (score > best_score) {
                    best_score = score;
                    physical_ = pd;
                    queue_family_ = q;
                    adapter_name_ = props.deviceName;
                    max_anisotropy_ = f2.features.samplerAnisotropy ? props.limits.maxSamplerAnisotropy : 1.0f;
                    storage_alignment_ = std::max<VkDeviceSize>(props.limits.minStorageBufferOffsetAlignment, 16);
                    timestamp_period_ = props.limits.timestampPeriod;
                    timestamp_bits_ = families[q].timestampValidBits;
                    anisotropy_supported_ = f2.features.samplerAnisotropy;
                    msaa_counts_ = props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
                }
                break;
            }
        }
        if (!physical_) {
            throw std::runtime_error("no GPU with Vulkan 1.3, dynamic rendering and BC texture support found");
        }
    }

    void create_device() {
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue_info.queueFamilyIndex = queue_family_;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;

        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        f13.dynamicRendering = VK_TRUE;
        f13.synchronization2 = VK_TRUE;
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        f2.pNext = &f13;
        f2.features.textureCompressionBC = VK_TRUE;
        f2.features.samplerAnisotropy = anisotropy_supported_;

        const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.pNext = &f2;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queue_info;
        info.enabledExtensionCount = 1;
        info.ppEnabledExtensionNames = extensions;
        check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice");
        volkLoadDevice(device_);
        vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    }

    void create_allocator() {
        VmaAllocatorCreateInfo info{};
        info.vulkanApiVersion = VK_API_VERSION_1_3;
        info.physicalDevice = physical_;
        info.device = device_;
        info.instance = instance_;
        VmaVulkanFunctions functions{};
        check(vmaImportVulkanFunctionsFromVolk(&info, &functions), "vmaImportVulkanFunctionsFromVolk");
        info.pVulkanFunctions = &functions;
        check(vmaCreateAllocator(&info, &allocator_), "vmaCreateAllocator");
    }

    void create_frame_resources() {
        VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.queueFamilyIndex = queue_family_;
        VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkSemaphoreCreateInfo sem_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (Frame& f : frames_) {
            check(vkCreateCommandPool(device_, &pool_info, nullptr, &f.pool), "vkCreateCommandPool");
            VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            alloc.commandPool = f.pool;
            alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            alloc.commandBufferCount = 1;
            check(vkAllocateCommandBuffers(device_, &alloc, &f.cmd), "vkAllocateCommandBuffers");
            check(vkCreateFence(device_, &fence_info, nullptr, &f.fence), "vkCreateFence");
            check(vkCreateSemaphore(device_, &sem_info, nullptr, &f.image_available), "vkCreateSemaphore");
        }
        pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        check(vkCreateCommandPool(device_, &pool_info, nullptr, &upload_pool_), "vkCreateCommandPool");
        create_shader_data_resources();
        fence_info.flags = 0;
        check(vkCreateFence(device_, &fence_info, nullptr, &upload_fence_), "vkCreateFence");
    }

    void create_shader_data_resources() {
        const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1,
                                                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout_info.bindingCount = 1;
        layout_info.pBindings = &binding;
        check(vkCreateDescriptorSetLayout(device_, &layout_info, nullptr, &shader_data_layout_), "shader data layout");

        constexpr std::uint32_t kSets = kFramesInFlight * ShaderDataRing::kMaxChunks;
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, kSets};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.maxSets = kSets;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &size;
        check(vkCreateDescriptorPool(device_, &pool_info, nullptr, &shader_data_pool_), "shader data pool");

        for (Frame& f : frames_) {
            make_data_chunk(f);
        }
        // A part recorded on another thread may need one more (ShaderDataRing::place).
        ring_.grow = [this](std::size_t k) {
            const std::lock_guard lock(mutex_);
            Frame& f = frames_[frame_index_];
            while (f.data_chunks <= k) {
                make_data_chunk(f);
            }
            ring_.chunk_count.store(f.data_chunks, std::memory_order_release);
        };
    }

    void make_data_chunk(Frame& f) {
        ShaderDataRing::Chunk& c = f.data[f.data_chunks];
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = kShaderDataPerFrame;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        // Shaders read this for every vertex (bones) and pixel (material
        // params), so keep it in video memory the CPU can write to rather
        // than in system memory across the bus.
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo out{};
        check(vmaCreateBuffer(allocator_, &info, &alloc, &c.buffer, &c.allocation, &out), "shader data buffer");
        c.base = static_cast<std::byte*>(out.pMappedData);

        VkDescriptorSetAllocateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        set_info.descriptorPool = shader_data_pool_;
        set_info.descriptorSetCount = 1;
        set_info.pSetLayouts = &shader_data_layout_;
        check(vkAllocateDescriptorSets(device_, &set_info, &c.set), "shader data set");
        const VkDescriptorBufferInfo buffer_info{c.buffer, 0, kMaxShaderDataSize};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = c.set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
        write.pBufferInfo = &buffer_info;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        ++f.data_chunks;
    }

    void create_swapchain() {
        VkSurfaceCapabilitiesKHR caps;
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps), "surface capabilities");
        std::uint32_t count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, formats.data());
        VkSurfaceFormatKHR chosen = formats.at(0);
        for (const auto& f : formats) {
            // A plain format: shaders encode sRGB themselves, so blending works
            // on encoded values (gamma space), as the original's did.
            if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen = f;
                break;
            }
        }
        swapchain_format_ = chosen.format;

        vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, nullptr);
        std::vector<VkPresentModeKHR> modes(count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, modes.data());
        VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
        if (!options_.vsync) {
            for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR}) {
                if (std::find(modes.begin(), modes.end(), m) != modes.end()) {
                    mode = m;
                    break;
                }
            }
        }

        const auto [w, h] = window_.framebuffer_size();
        extent_ = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent : VkExtent2D{w, h};
        extent_.width = std::clamp(extent_.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent_.height = std::clamp(extent_.height, caps.minImageExtent.height, caps.maxImageExtent.height);
        std::uint32_t image_count = caps.minImageCount + 1;
        if (caps.maxImageCount > 0) {
            image_count = std::min(image_count, caps.maxImageCount);
        }

        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface = surface_;
        info.minImageCount = image_count;
        info.imageFormat = chosen.format;
        info.imageColorSpace = chosen.colorSpace;
        info.imageExtent = extent_;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                          (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT); // for captures
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = caps.currentTransform;
        info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        info.presentMode = mode;
        info.clipped = VK_TRUE;
        check(vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain_), "vkCreateSwapchainKHR");

        vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr);
        swapchain_images_.resize(count);
        vkGetSwapchainImagesKHR(device_, swapchain_, &count, swapchain_images_.data());
        VkSemaphoreCreateInfo sem_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (VkImage image : swapchain_images_) {
            swapchain_views_.push_back(create_view(image, swapchain_format_, VK_IMAGE_ASPECT_COLOR_BIT));
            VkSemaphore s = VK_NULL_HANDLE;
            check(vkCreateSemaphore(device_, &sem_info, nullptr, &s), "vkCreateSemaphore");
            render_finished_.push_back(s);
        }

        VkImageCreateInfo depth{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        depth.imageType = VK_IMAGE_TYPE_2D;
        depth.format = kDepthFormat;
        depth.extent = {extent_.width, extent_.height, 1};
        depth.mipLevels = 1;
        depth.arrayLayers = 1;
        depth.samples = VK_SAMPLE_COUNT_1_BIT;
        depth.tiling = VK_IMAGE_TILING_OPTIMAL;
        depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        check(vmaCreateImage(allocator_, &depth, &alloc, &depth_image_, &depth_allocation_, nullptr), "depth image");
        depth_view_ = create_view(depth_image_, kDepthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (window_samples_ != VK_SAMPLE_COUNT_1_BIT) {
            depth.samples = window_samples_;
            depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
            check(vmaCreateImage(allocator_, &depth, &alloc, &window_msaa_depth_.image, &window_msaa_depth_.allocation,
                                 nullptr),
                  "multisampled depth image");
            window_msaa_depth_.view = create_view(window_msaa_depth_.image, kDepthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);
            depth.format = swapchain_format_;
            depth.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
            check(vmaCreateImage(allocator_, &depth, &alloc, &window_msaa_.image, &window_msaa_.allocation, nullptr),
                  "multisampled colour image");
            window_msaa_.view = create_view(window_msaa_.image, swapchain_format_, VK_IMAGE_ASPECT_COLOR_BIT);
        }
        swapchain_dirty_ = false;
    }

    void destroy_swapchain() {
        for (VkImageView v : swapchain_views_) {
            vkDestroyImageView(device_, v, nullptr);
        }
        for (VkSemaphore s : render_finished_) {
            vkDestroySemaphore(device_, s, nullptr);
        }
        swapchain_views_.clear();
        render_finished_.clear();
        swapchain_images_.clear();
        if (depth_view_) {
            vkDestroyImageView(device_, depth_view_, nullptr);
            vmaDestroyImage(allocator_, depth_image_, depth_allocation_);
            depth_view_ = VK_NULL_HANDLE;
        }
        for (MsaaImage* m : {&window_msaa_, &window_msaa_depth_}) {
            if (m->image) {
                vkDestroyImageView(device_, m->view, nullptr);
                vmaDestroyImage(allocator_, m->image, m->allocation);
                *m = {};
            }
        }
        if (swapchain_) {
            vkDestroySwapchainKHR(device_, swapchain_, nullptr);
            swapchain_ = VK_NULL_HANDLE;
        }
    }

    void recreate_swapchain() {
        vkDeviceWaitIdle(device_);
        destroy_swapchain();
        window_samples_ = wanted_samples_;
        create_swapchain();
    }

    VkImageView create_view(VkImage image, VkFormat format, VkImageAspectFlags aspect) {
        VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        info.image = image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = format;
        info.subresourceRange = {aspect, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        check(vkCreateImageView(device_, &info, nullptr, &view), "vkCreateImageView");
        return view;
    }

    VkShaderModule create_shader(const ShaderCode& code) {
        if (code.spirv.empty()) {
            throw std::invalid_argument("pipeline is missing SPIR-V code");
        }
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = code.spirv.size_bytes();
        info.pCode = code.spirv.data();
        VkShaderModule module = VK_NULL_HANDLE;
        check(vkCreateShaderModule(device_, &info, nullptr, &module), "vkCreateShaderModule");
        return module;
    }

    static void image_barrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, std::uint32_t mips,
                              VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage,
                              VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
        VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        barrier.srcStageMask = src_stage;
        barrier.srcAccessMask = src_access;
        barrier.dstStageMask = dst_stage;
        barrier.dstAccessMask = dst_access;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {aspect, 0, mips, 0, VK_REMAINING_ARRAY_LAYERS};
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    Staging create_staging(std::size_t size) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        Staging s;
        VmaAllocationInfo out{};
        check(vmaCreateBuffer(allocator_, &info, &alloc, &s.buffer, &s.allocation, &out), "staging buffer");
        s.mapped = out.pMappedData;
        s.size = size;
        return s;
    }

    // Records and runs a one-off transfer, without waiting for it: the queue
    // runs it before the commands of the frame being recorded, or of the next
    // one, which are submitted after it, so what the frame draws with is
    // there in time, and the game does not stop for the GPU each time
    // something is made as it plays (a character's shadow, built again as it
    // walks; a texture first used; the blood a blow leaves, made between two
    // frames: a wait there is for all the GPU has been given, a frame or two).
    // Between two frames it waits only once what is not waited for holds
    // kUploadBatchBytes, for no frame may be coming to free it.
    // Returns whether the transfer is done (false: what it reads must be
    // kept until the frame is, release_staging).
    bool submit_upload(const std::function<void(VkCommandBuffer)>& record) {
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = upload_pool_;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 1;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (batching_ && !in_frame_) {
            // In a batch (begin_uploads): recorded with the others into one
            // command buffer, submitted every kBatchSubmitBytes of sources
            // (release_staging), so the GPU copies while the rest is made.
            // A submit of its own for each cost 55 us, a twelfth of la_hub_1's load.
            if (!batch_cmd_) {
                check(vkAllocateCommandBuffers(device_, &alloc, &batch_cmd_), "vkAllocateCommandBuffers (uploads)");
                check(vkBeginCommandBuffer(batch_cmd_, &begin), "vkBeginCommandBuffer (uploads)");
            }
            record(batch_cmd_);
            return false;
        }
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        check(vkAllocateCommandBuffers(device_, &alloc, &cmd), "vkAllocateCommandBuffers");
        check(vkBeginCommandBuffer(cmd, &begin), "vkBeginCommandBuffer");
        record(cmd);
        check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
        VkCommandBufferSubmitInfo cmd_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        cmd_info.commandBuffer = cmd;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &cmd_info;
        if (in_frame_ || loose_bytes() < kUploadBatchBytes) {
            check(vkQueueSubmit2(queue_, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit2 (upload)");
            defer([d = device_, pool = upload_pool_, cmd] { vkFreeCommandBuffers(d, pool, 1, &cmd); });
            return false;
        }
        check(vkQueueSubmit2(queue_, 1, &submit, upload_fence_), "vkQueueSubmit2 (upload)");
        check(vkWaitForFences(device_, 1, &upload_fence_, VK_TRUE, UINT64_MAX), "vkWaitForFences (upload)");
        check(vkResetFences(device_, 1, &upload_fence_), "vkResetFences");
        vkFreeCommandBuffers(device_, upload_pool_, 1, &cmd);
        free_loose(true); // Submitted before it, so done as well.
        return true;
    }
    // The sources of the transfers not waited for: freed once the frame after them has run.
    std::size_t loose_bytes() const {
        std::size_t bytes = 0;
        for (const auto& [frame, staging] : loose_staging_) {
            bytes += staging.size;
        }
        return bytes;
    }
    void free_loose(bool all) {
        std::erase_if(loose_staging_, [&](const std::pair<std::uint64_t, Staging>& l) {
            if (!all && l.first + kFramesInFlight > frame_counter_) {
                return false;
            }
            vmaDestroyBuffer(allocator_, l.second.buffer, l.second.allocation);
            return true;
        });
    }

    // A transfer's source: destroyed now if the transfer is done, else once
    // the frame being recorded has run.
    void release_staging(const Staging& staging, bool done) {
        if (done) {
            vmaDestroyBuffer(allocator_, staging.buffer, staging.allocation);
        } else if (batching_ && !in_frame_) {
            batch_staging_.push_back(staging);
            batch_bytes_ += staging.size;
            batch_unsubmitted_ += staging.size;
            if (batch_unsubmitted_ >= kBatchSubmitBytes) {
                submit_batch();
            }
            if (batch_bytes_ >= kUploadBatchBytes) {
                flush_uploads();
            }
        } else {
            loose_staging_.emplace_back(frame_counter_, staging);
        }
    }

    VkDescriptorSet allocate_set(VkDescriptorSetLayout layout, VkDescriptorPool& pool_out) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            // The pool last allocated from, then the others: a map left
            // behind gives back its sets to the pools they came from.
            for (std::size_t i = 0; i < descriptor_pools_.size(); ++i) {
                const std::size_t at = (descriptor_pool_ + i) % descriptor_pools_.size();
                VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                info.descriptorPool = descriptor_pools_[at];
                info.descriptorSetCount = 1;
                info.pSetLayouts = &layout;
                VkDescriptorSet set = VK_NULL_HANDLE;
                const VkResult r = vkAllocateDescriptorSets(device_, &info, &set);
                if (r == VK_SUCCESS) {
                    descriptor_pool_ = at;
                    pool_out = descriptor_pools_[at];
                    return set;
                }
                if (r != VK_ERROR_OUT_OF_POOL_MEMORY && r != VK_ERROR_FRAGMENTED_POOL) {
                    check(r, "vkAllocateDescriptorSets");
                }
            }
            const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLER, 4096},
                                                  {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16384}};
            VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
            info.maxSets = 4096;
            info.poolSizeCount = 2;
            info.pPoolSizes = sizes;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            check(vkCreateDescriptorPool(device_, &info, nullptr, &pool), "vkCreateDescriptorPool");
            descriptor_pool_ = descriptor_pools_.size();
            descriptor_pools_.push_back(pool);
        }
        throw std::runtime_error("descriptor set allocation failed");
    }

    void run_deletions(bool all) {
        const std::lock_guard lock(mutex_);
        free_loose(all);
        auto it = deletions_.begin();
        while (it != deletions_.end()) {
            if (all || it->first + kFramesInFlight <= frame_counter_) {
                it->second();
                it = deletions_.erase(it);
            } else {
                ++it;
            }
        }
    }

    platform::Window& window_;
    VulkanOptions options_;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;
    std::string adapter_name_;
    float max_anisotropy_ = 1.0f;
    VkBool32 anisotropy_supported_ = VK_FALSE;
    VkSampleCountFlags msaa_counts_ = VK_SAMPLE_COUNT_1_BIT;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = nullptr;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchain_format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D extent_{};
    std::vector<VkImage> swapchain_images_;
    std::vector<VkImageView> swapchain_views_;
    std::vector<VkSemaphore> render_finished_;
    VkImage depth_image_ = VK_NULL_HANDLE;
    VmaAllocation depth_allocation_ = nullptr;
    VkImageView depth_view_ = VK_NULL_HANDLE;
    // Multisampled (set_msaa): the window pass draws into these and
    // resolves into the swapchain image (or the gamma's copy).
    VkSampleCountFlagBits window_samples_ = VK_SAMPLE_COUNT_1_BIT;
    VkSampleCountFlagBits wanted_samples_ = VK_SAMPLE_COUNT_1_BIT; // set_msaa's, from the next frame.
    std::atomic<bool> float_targets_{false}; // prepare_float_targets'.
    MsaaImage window_msaa_;
    MsaaImage window_msaa_depth_;
    bool swapchain_dirty_ = false;

    std::array<Frame, kFramesInFlight> frames_{};
    std::uint32_t frame_index_ = 0;
    std::uint64_t frame_counter_ = 0;
    std::uint32_t image_index_ = 0;
    bool in_frame_ = false;
    // begin_uploads' batch: the command buffer its transfers are recorded
    // into, those submitted and their sources, and how much those hold
    // (submitted past kBatchSubmitBytes, flushed past kUploadBatchBytes).
    bool batching_ = false;
    VkCommandBuffer batch_cmd_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> batch_commands_;
    std::vector<Staging> batch_staging_;
    std::size_t batch_bytes_ = 0, batch_unsubmitted_ = 0;
    std::vector<std::pair<std::uint64_t, Staging>> loose_staging_; // By the frame they were submitted in or before.
    static constexpr std::size_t kUploadBatchBytes = std::size_t{64} << 20;
    static constexpr std::size_t kBatchSubmitBytes = std::size_t{4} << 20;
    VulkanCommandList command_list_;

    bool capture_requested_ = false;
    Staging capture_;
    VkExtent2D capture_extent_{};
    VkFormat capture_format_ = VK_FORMAT_UNDEFINED;

    VkCommandPool upload_pool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout shader_data_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool shader_data_pool_ = VK_NULL_HANDLE;
    VkDeviceSize storage_alignment_ = 256;
    VkFence upload_fence_ = VK_NULL_HANDLE;

    // GPU pass times: the clock's nanoseconds a tick and how many bits of a
    // timestamp count (0: the queue cannot time); the scopes' summed times.
    float timestamp_period_ = 1.0f;
    std::uint32_t timestamp_bits_ = 0;
    bool gpu_timing_ = false;
    std::mutex gpu_mutex_;
    std::vector<GpuTime> gpu_totals_;
    std::uint64_t gpu_frames_ = 0;
    std::optional<SampleQuery> sample_answer_;
    void collect_sample_query(Frame& frame) {
        std::uint64_t samples = 0;
        if (frame.sample_tag &&
            vkGetQueryPoolResults(device_, frame.sample_queries, 0, 1, sizeof(samples), &samples, sizeof(samples),
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            sample_answer_ = SampleQuery{*frame.sample_tag, samples != 0};
        }
        frame.sample_tag.reset();
    }
    // Reads back the timestamps of the frame last recorded in this slot (it
    // has finished: its fence was waited for) and adds its scopes' times.
    void collect_gpu_times(Frame& frame) {
        const auto count = static_cast<std::uint32_t>(frame.gpu_scopes.size());
        if (count >= 2) {
            std::array<std::uint64_t, kMaxGpuMarks> ticks{};
            if (vkGetQueryPoolResults(device_, frame.gpu_queries, 0, count, count * sizeof(std::uint64_t), ticks.data(),
                                      sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                const std::uint64_t mask = timestamp_bits_ >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << timestamp_bits_) - 1;
                const std::lock_guard lock(gpu_mutex_);
                for (std::uint32_t i = 0; i + 1 < count; ++i) {
                    const double seconds =
                        static_cast<double>((ticks[i + 1] - ticks[i]) & mask) * static_cast<double>(timestamp_period_) * 1e-9;
                    auto at = std::find_if(gpu_totals_.begin(), gpu_totals_.end(),
                                           [&](const GpuTime& t) { return t.name == frame.gpu_scopes[i]; });
                    if (at == gpu_totals_.end()) {
                        at = gpu_totals_.insert(at, GpuTime{frame.gpu_scopes[i], 0.0});
                    }
                    at->seconds += seconds;
                }
                ++gpu_frames_;
            }
        }
        frame.gpu_scopes.clear();
    }
    std::vector<VkDescriptorPool> descriptor_pools_;
    std::size_t descriptor_pool_ = 0; // The one last allocated from.
    std::vector<std::pair<std::uint64_t, std::function<void()>>> deletions_;
    std::recursive_mutex mutex_; // See mutex().

    // prepare_variant's thread, begun by the first one wanted.
    void make_variants() {
        std::unique_lock lock(variants_mutex_);
        for (;;) {
            variants_wake_.wait(lock, [&] { return variants_quit_ || !variants_wanted_.empty(); });
            if (variants_quit_) {
                return;
            }
            const auto [pipeline, samples] = variants_wanted_.front();
            variants_wanted_.pop_front();
            variants_making_ = pipeline;
            lock.unlock();
            try {
                pipeline->handle(samples);
            } catch (const std::exception&) {
                // Tried again by the pass that binds it, which tells.
            }
            lock.lock();
            variants_making_ = nullptr;
            variants_done_.notify_all();
        }
    }
    std::thread variants_thread_;
    std::mutex variants_mutex_;
    std::condition_variable variants_wake_, variants_done_;
    std::deque<std::pair<const VulkanPipeline*, VkSampleCountFlagBits>> variants_wanted_;
    const VulkanPipeline* variants_making_ = nullptr;
    bool variants_quit_ = false;
    ShaderDataRing ring_;

    // The output gamma (set_output_gamma).
    float output_gamma_ = 1.0f;
    bool gamma_frame_ = false; // This frame goes through the gamma pass.
    std::unique_ptr<RenderTarget> gamma_source_;
    // The finer view under the frame (output_view()) and the group that
    // reads both, and this frame's noise over it (show_output_view; 0: the
    // frame alone).
    std::unique_ptr<RenderTarget> gamma_view_;
    std::unique_ptr<BindGroup> gamma_view_group_;
    float gamma_dither_ = 0.0f;
    std::unique_ptr<Pipeline> gamma_pipeline_;
    std::unique_ptr<Sampler> gamma_sampler_;
    std::unique_ptr<BindGroup> gamma_group_;
    std::unique_ptr<Buffer> gamma_indices_;
};

void VulkanCommandList::open_segment() {
    cmd = device->take_segment();
    begin_secondary(cmd);
    pipeline = nullptr;
}

void VulkanCommandList::gpu_scope(std::string_view name) {
    if (!part_) {
        device->gpu_mark(cmd, name);
    }
}

void VulkanCommandList::begin_sample_query(std::uint64_t tag) {
    ensure_pass();
    device->begin_sample_query(cmd, tag);
}

void VulkanCommandList::end_sample_query() {
    device->end_sample_query(cmd);
}

// OPENBL_PARALLEL_RECORDING=0: parts recorded one after another on the
// calling thread, into its own commands (for comparing).
bool parallel_recording() {
    static const bool on = [] {
        const char* value = std::getenv("OPENBL_PARALLEL_RECORDING");
        return !(value && std::string_view(value) == "0");
    }();
    return on;
}

void VulkanCommandList::record_parallel(std::size_t count,
                                        const std::function<void(std::size_t, CommandList&)>& part) {
    if (part_ || count < 2 || !parallel_recording() || core::JobPool::shared().workers() == 0) {
        CommandList::record_parallel(count, part);
        return;
    }
    ensure_pass();
    // Each part into a secondary of its own; what this list recorded so far
    // runs before them, what it records next after them.
    std::vector<VkCommandBuffer> buffers(count);
    for (std::size_t i = 0; i < count; ++i) {
        buffers[i] = device->take_part_buffer(i);
    }
    close_segment();
    std::vector<char> recorded(count, 0);
    std::exception_ptr error;
    try {
        core::JobPool::shared().parallel_for(count, [&](std::size_t i) {
            VulkanCommandList list;
            list.part_ = true;
            list.cmd = buffers[i];
            list.samples = samples;
            list.target = target;
            list.main_begun = main_begun;
            list.window_extent = window_extent;
            list.pass_extent = pass_extent;
            list.color_format = color_format;
            list.window_format = window_format;
            list.ring = ring;
            list.device = device;
            list.begin_secondary(buffers[i]);
            try {
                part(i, list);
            } catch (...) {
                vkEndCommandBuffer(buffers[i]);
                recorded[i] = 1;
                throw;
            }
            check(vkEndCommandBuffer(buffers[i]), "vkEndCommandBuffer (part)");
            recorded[i] = 1;
        });
    } catch (...) {
        error = std::current_exception();
    }
    std::vector<VkCommandBuffer> run;
    for (std::size_t i = 0; i < count; ++i) {
        if (recorded[i]) {
            run.push_back(buffers[i]);
        }
    }
    if (!run.empty()) {
        vkCmdExecuteCommands(primary, static_cast<std::uint32_t>(run.size()), run.data());
    }
    open_segment();
    if (error) {
        std::rethrow_exception(error);
    }
}

VulkanBuffer::~VulkanBuffer() {
    VmaAllocator a = device_.allocator();
    VkBuffer b = buffer_;
    VmaAllocation m = allocation_;
    device_.defer([a, b, m] { vmaDestroyBuffer(a, b, m); });
}

VulkanRenderTarget::~VulkanRenderTarget() {
    VkDevice d = device_.handle();
    VmaAllocator a = device_.allocator();
    VkImage i = depth_;
    VkImageView v = depth_view_;
    VkImageView av = attachment_view_;
    VmaAllocation m = depth_allocation_;
    const MsaaImage msaa = msaa_;
    device_.defer([d, a, i, v, av, m, msaa] {
        vkDestroyImageView(d, av, nullptr);
        vkDestroyImageView(d, v, nullptr);
        vmaDestroyImage(a, i, m);
        if (msaa.image) {
            vkDestroyImageView(d, msaa.view, nullptr);
            vmaDestroyImage(a, msaa.image, msaa.allocation);
        }
    });
}

VulkanTexture::~VulkanTexture() {
    VkDevice d = device_.handle();
    VmaAllocator a = device_.allocator();
    VkImage i = image_;
    VkImageView v = view_;
    VmaAllocation m = allocation_;
    device_.defer([d, a, i, v, m] {
        vkDestroyImageView(d, v, nullptr);
        vmaDestroyImage(a, i, m);
    });
}

VulkanSampler::~VulkanSampler() {
    VkDevice d = device_.handle();
    VkSampler s = sampler_;
    device_.defer([d, s] { vkDestroySampler(d, s, nullptr); });
}

VkPipeline VulkanPipeline::handle(VkSampleCountFlagBits samples, bool float_target) const {
    const std::size_t i = (samples == VK_SAMPLE_COUNT_8_BIT   ? 3
                           : samples == VK_SAMPLE_COUNT_4_BIT ? 2
                           : samples == VK_SAMPLE_COUNT_2_BIT ? 1
                                                              : 0) +
                          (float_target ? 4 : 0);
    VkPipeline p = variants_[i].load(std::memory_order_acquire);
    if (!p) {
        const std::lock_guard lock(making_);
        p = variants_[i].load(std::memory_order_relaxed);
        if (!p) {
            p = device_.build_pipeline(build_, samples, float_target);
            variants_[i].store(p, std::memory_order_release);
        }
    }
    return p;
}

VulkanPipeline::~VulkanPipeline() {
    device_.forget_variants(*this);
    VkDevice d = device_.handle();
    std::array<VkPipeline, 8> v{};
    for (std::size_t i = 0; i < v.size(); ++i) {
        v[i] = variants_[i].load();
    }
    VkShaderModule vs = build_.vs, ps = build_.ps;
    VkPipelineLayout l = build_.layout;
    VkDescriptorSetLayout s = set_layout_;
    device_.defer([d, v, vs, ps, l, s] {
        for (VkPipeline p : v) {
            if (p) {
                vkDestroyPipeline(d, p, nullptr);
            }
        }
        if (vs) {
            vkDestroyShaderModule(d, vs, nullptr);
        }
        if (ps) {
            vkDestroyShaderModule(d, ps, nullptr);
        }
        vkDestroyPipelineLayout(d, l, nullptr);
        vkDestroyDescriptorSetLayout(d, s, nullptr);
    });
}

VulkanBindGroup::~VulkanBindGroup() {
    VkDevice d = device_.handle();
    VkDescriptorPool p = pool_;
    VkDescriptorSet s = set_;
    device_.defer([d, p, s] { vkFreeDescriptorSets(d, p, 1, &s); });
}

} // namespace

std::unique_ptr<Device> create_vulkan_device(platform::Window& window, const VulkanOptions& options) {
    return std::make_unique<VulkanDevice>(window, options);
}

} // namespace openbl::rhi
