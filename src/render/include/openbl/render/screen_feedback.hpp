#pragma once

// The original's screen feedback overlays (CViewRender::ScreenFeedbackOverlay;
// docs/RENDERING.md#screen-feedback): Celerity's motion blur draws the last
// frame over the new one, zoomed in a little and faint, so moving things
// leave trails. The view is drawn into a target, combined with the last
// combined frame into one of two targets taken in turn, and that is shown.

#include "openbl/rhi/rhi.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace openbl::render {

class ScreenFeedback {
public:
    explicit ScreenFeedback(rhi::Device& device);
    ~ScreenFeedback();

    // The target to draw this frame's view into (the window's size, its
    // depth sampled for ambient occlusion if asked); made again when the
    // window's size changes, or that. `float_target`: it and the combined
    // frames are float targets, the frame tone mapped as it is presented
    // (OpenBL's: docs/RENDERING.md#tone-mapping).
    const rhi::RenderTarget& scene(bool sampled_depth = false, bool float_target = false);
    // Combines the view with the last combined frame (zoomed in by `inset`
    // of the screen at each edge, blurred by `blur` of it, through `mask`'s
    // colour, at `alpha` times its alpha) into the next target. Before the
    // window's pass.
    void combine(rhi::CommandList& cmd, float inset, float alpha, float blur = 0,
                 const rhi::Texture* mask = nullptr);
    // In place of combine(): the view alone, soft beyond `distance` along the
    // view and sharp up to it, `radius` of the screen's height wide far
    // beyond (Auspex's focus, OpenBL's: docs/scripting/disciplines.md#auspex-focus).
    // The scene needs sampled depth; without it the view is as it is.
    void focus(rhi::CommandList& cmd, const glm::mat4& projection, float distance, float radius);
    // In place of combine(): the view, sharp, with trails behind those who
    // move (Celerity's, OpenBL's: docs/scripting/disciplines.md#celerity-trails).
    // The scene needs sampled depth; without it the view is as it is.
    struct Mover {
        glm::vec3 centre{}; // In the world, now.
        float radius = 0;   // Of the ball all of them fits in, where they were a frame ago too.
        float start = 0;    // How strong a trail of theirs begins, 0..1,
        float gain = 1;     // and how much brighter than they are.
    };
    // The air behind a slowed bullet: it bends what is behind it.
    struct Wake {
        glm::vec3 head{}, tail{}; // In the world.
        float flown = 0;          // Units the bullet has come, for the rings to stand still.
        float radius = 0;         // At its end.
        float strength = 1;
    };
    struct Trails {
        float seconds = 0; // Since the last frame; none (paused): the trails hold.
        float lasts = 0;   // Seconds in which one fades to a third (1/e).
        std::vector<Mover> movers;
        std::vector<Wake> wakes;
    };
    void trails(rhi::CommandList& cmd, const glm::mat4& projection, const glm::mat4& view, const Trails& t);
    // The mid-pass copy (docs/RENDERING.md#refract): the scene as drawn so
    // far, copied to a second target, for what refracts it to sample
    // (CharacterRenderer::draw_refraction,
    // ParticleRenderer::draw_refracting) while it is drawn on into scene()
    // (rhi::CommandList::resume_render_target), which keeps its depth.
    // Between the scene's end_render_target() and that resume.
    const rhi::Texture& copy_scene(rhi::CommandList& cmd);
    // Draws the combined frame onto the window, before anything over it;
    // `red`: through the RedVision shader's colours (CViewRender::DrawRedVision,
    // after the other overlays; docs/RENDERING.md#red-vision).
    // A float frame (scene(…, true)) is tone mapped as it is drawn, `glow`
    // (the bloom's, at `glow_strength`) added first, and with `dither`
    // brought to the window's levels through a noise of one level
    // (OpenBL's: docs/RENDERING.md#smooth-gradients).
    void present(rhi::CommandList& cmd, bool red = false, const rhi::Texture* glow = nullptr,
                 float glow_strength = 0.0f, bool dither = false);
    // Forgets the trails (the effect stopped): the next frame starts clean.
    void reset() { fresh_ = true; }

private:
    struct PushConstants;
    struct TrailConstants;
    void draw(rhi::CommandList& cmd, const rhi::Texture& frame, const rhi::Texture& previous, const rhi::Texture& mask,
              const PushConstants& pc);
    void draw(rhi::CommandList& cmd, const rhi::Texture& frame, const rhi::Texture& previous, const rhi::Texture& mask,
              float inset, float alpha, float blur, bool red = false, bool tone = false, float glow = 0.0f,
              bool dither = false);

    rhi::Device& device_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::Buffer> corners_, indices_;
    std::unique_ptr<rhi::Texture> white_; // The mask when there is none.
    std::unique_ptr<rhi::RenderTarget> scene_, refracted_;
    std::array<std::unique_ptr<rhi::RenderTarget>, 2> combined_;
    std::size_t current_ = 0; // The target combined into last.
    std::uint32_t scene_samples_ = 1; // scene_'s, the window's anti-aliasing.
    bool scene_sampled_depth_ = false;
    bool scene_float_ = false;
    bool fresh_ = true;
    // Celerity's trails: the combined frames are float ones then, for the
    // distances in their alpha.
    std::unique_ptr<rhi::Pipeline> trail_pipeline_;
    bool trailing_ = false; // The last combined frame has them.
    glm::mat4 trail_projection_{1.0f}, trail_view_{1.0f};
    std::map<std::array<const rhi::Texture*, 3>, std::unique_ptr<rhi::BindGroup>> groups_;
};

} // namespace openbl::render
