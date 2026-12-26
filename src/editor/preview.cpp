#include "preview.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/image_decode.hpp"
#include "openbl/formats/image_read.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/render/particle_renderer.hpp"
#include "openbl/render/projection.hpp"
#include "openbl/render/translucent.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace openbl::editor {

using modding::ModProject;
using Alpha = ImGuiRenderer::Alpha;
using Picture = ImGuiRenderer::Picture;

void PreviewStage::set_project(const ModProject* project) {
    device_.wait_idle();
    characters_.reset();
    materials_.reset();
    assets_.reset();
    project_ = project;
}

const render::AssetSource& PreviewStage::assets() {
    if (!assets_) {
        assets_ = std::make_unique<render::AssetSource>(project_->with());
    }
    return *assets_;
}

render::MaterialSystem& PreviewStage::materials() {
    if (!materials_) {
        materials_ = std::make_unique<render::MaterialSystem>(device_, assets());
    }
    return *materials_;
}

render::CharacterRenderer& PreviewStage::characters() {
    if (!characters_) {
        characters_ = std::make_unique<render::CharacterRenderer>(device_, materials(), assets(), no_map_);
    }
    return *characters_;
}

namespace {

constexpr ImVec4 kPale{0.62f, 0.62f, 0.66f, 1.0f}, kError{0.95f, 0.50f, 0.50f, 1.0f};

float em(float n) { return ImGui::GetFontSize() * n; }
ImTextureID id_of(const Picture& p) { return static_cast<ImTextureID>(p.id()); }

std::vector<std::byte> read(PreviewStage& stage, const std::string& path) {
    auto data = stage.project().read(path);
    if (!data) {
        throw formats::FormatError("cannot read " + path);
    }
    if (data->empty()) {
        throw formats::FormatError(path + " is an empty file, as some of the game's are");
    }
    return std::move(*data);
}

std::string_view text_of(const std::vector<std::byte>& data) { return {reinterpret_cast<const char*>(data.data()), data.size()}; }

// A file another names: opened by a click, or said to be missing.
void link(const ModProject& project, const std::string& path, std::string& wanted, const char* label = nullptr) {
    if (!project.exists(path)) {
        ImGui::TextColored(kError, "%s", label ? label : path.c_str());
        ImGui::SetItemTooltip("%s\nThere is no such file", path.c_str());
    } else {
        if (ImGui::TextLink(((label ? label : path.c_str()) + std::string("##") + path).c_str())) {
            wanted = path;
        }
        ImGui::SetItemTooltip("%s", path.c_str());
    }
}

// A space seen from a point that goes round it: dragged to turn it, with the
// right button to move it, the wheel to come nearer.
class View3D {
public:
    explicit View3D(PreviewStage& stage) : stage_(stage) {}

    void look_at(const glm::vec3& centre, float distance) {
        centre_ = centre;
        distance_ = distance;
        yaw_ = 25;
        pitch_ = 12;
    }

    void draw(ImVec2 size) {
        const auto w = static_cast<std::uint32_t>(std::clamp(size.x, 16.0f, 4096.0f));
        const auto h = static_cast<std::uint32_t>(std::clamp(size.y, 16.0f, 4096.0f));
        if (!target_ || w != width_ || h != height_) {
            stage_.device().wait_idle();
            picture_.reset();
            behind_.reset();
            target_ = stage_.device().create_render_target(w, h, 4);
            picture_ = stage_.ui().picture(target_->texture(), Alpha::Ignore);
            width_ = w;
            height_ = h;
        }
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec2 shape{static_cast<float>(w), static_cast<float>(h)};
        ImGui::InvisibleButton("view", shape, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsItemHovered() && io.MouseWheel != 0) {
            distance_ = std::clamp(distance_ * std::pow(0.88f, io.MouseWheel), 1.0f, 20000.0f);
        }
        if (ImGui::IsItemActive()) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0)) {
                const float step = distance_ * 2 * std::tan(glm::radians(kFov) / 2) / shape.y;
                const glm::mat4 v = view();
                centre_ -= glm::vec3(v[0][0], v[1][0], v[2][0]) * (io.MouseDelta.x * step);
                centre_ += glm::vec3(v[0][1], v[1][1], v[2][1]) * (io.MouseDelta.y * step);
            } else {
                yaw_ -= io.MouseDelta.x * 0.4f;
                pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.4f, -89.0f, 89.0f);
            }
        }
        ImGui::GetWindowDrawList()->AddImage(id_of(*picture_), at, {at.x + shape.x, at.y + shape.y});
    }

    void options() {
        ImGui::SetNextItemWidth(em(6));
        ImGui::Combo("Behind it", &backdrop_, "Dark\0Grey\0Light\0");
        ImGui::SameLine();
        ImGui::Checkbox("Floor", &floor_);
        ImGui::SetItemTooltip("Its thin lines are %s apart; a person is about 72 units tall", step_name());
    }

    glm::vec3 eye() const {
        const float y = glm::radians(yaw_), p = glm::radians(pitch_);
        return centre_ + distance_ * glm::vec3(std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p));
    }
    glm::mat4 view() const { return glm::lookAtRH(eye(), centre_, glm::vec3(0, 0, 1)); }
    glm::mat4 projection() const {
        const float near = std::max(distance_ * 0.02f, 0.25f);
        glm::mat4 p = render::perspective(glm::radians(kFov), static_cast<float>(width_) / static_cast<float>(height_), near,
                                            distance_ * 4 + 8000.0f);
        for (int c = 0; c < 4; ++c) {
            p[c][1] = -p[c][1]; // Vulkan's clip space has +Y down.
        }
        return p;
    }
    static std::array<float, 16> array(const glm::mat4& m) {
        std::array<float, 16> out{};
        std::memcpy(out.data(), glm::value_ptr(m), sizeof out);
        return out;
    }

    bool shown() const { return target_ != nullptr; }
    // Draws the floor, then what `scene` does; `bending`, if any, draws on
    // with a copy of that to bend.
    template <typename Scene, typename Bending>
    void render(rhi::CommandList& commands, const Scene& scene, bool bends, const Bending& bending) {
        const auto pass = [&](const rhi::RenderTarget& to) {
            static constexpr float kShades[] = {0.07f, 0.36f, 0.80f};
            const float s = kShades[backdrop_];
            const float clear[4] = {s, s, s, 1};
            commands.begin_render_target(to, clear);
            if (floor_) {
                draw_floor(commands);
            }
            scene();
        };
        if (bends) {
            if (!behind_) {
                behind_ = stage_.device().create_render_target(width_, height_, 4);
            }
            pass(*behind_);
            commands.end_render_target();
        }
        pass(*target_);
        if (bends) {
            bending(behind_->texture());
        }
        commands.end_render_target();
    }

private:
    static constexpr float kFov = 40.0f;

    float step() const { return distance_ < 60 ? 1.0f : distance_ < 600 ? 16.0f : distance_ < 5000 ? 128.0f : 1024.0f; }
    const char* step_name() const {
        return distance_ < 60 ? "1 unit" : distance_ < 600 ? "16 units" : distance_ < 5000 ? "128 units" : "1024 units";
    }

    void draw_floor(rhi::CommandList& commands) {
        const glm::mat4 vp = projection() * view();
        const ImVec2 size{static_cast<float>(width_), static_cast<float>(height_)};
        ImDrawList list(ImGui::GetDrawListSharedData());
        list._ResetForNewFrame();
        list._SetPixelDensity(1.0f);
        list.PushTexture(ImGui::GetIO().Fonts->TexRef);
        list.PushClipRect({0, 0}, size);
        const auto line = [&](const glm::vec3& a, const glm::vec3& b, ImU32 colour) {
            glm::vec4 p = vp * glm::vec4(a, 1), q = vp * glm::vec4(b, 1);
            constexpr float kNear = 0.1f;
            if (p.w < kNear && q.w < kNear) {
                return;
            }
            if (p.w < kNear) {
                p = glm::mix(p, q, (kNear - p.w) / (q.w - p.w));
            } else if (q.w < kNear) {
                q = glm::mix(q, p, (kNear - q.w) / (p.w - q.w));
            }
            const auto on = [&](const glm::vec4& c) {
                return ImVec2((c.x / c.w * 0.5f + 0.5f) * size.x, (c.y / c.w * 0.5f + 0.5f) * size.y);
            };
            list.AddLine(on(p), on(q), colour);
        };
        constexpr int kLines = 8;
        const float s = step(), reach = s * kLines;
        const ImU32 thin = backdrop_ == 2 ? IM_COL32(0, 0, 0, 45) : IM_COL32(255, 255, 255, 28);
        const ImU32 thick = backdrop_ == 2 ? IM_COL32(0, 0, 0, 110) : IM_COL32(255, 255, 255, 80);
        for (int i = -kLines; i <= kLines; ++i) {
            const float at = static_cast<float>(i) * s;
            line({at, -reach, 0}, {at, reach, 0}, i == 0 ? thick : thin);
            line({-reach, at, 0}, {reach, at, 0}, i == 0 ? thick : thin);
        }
        ImDrawData data;
        data.Valid = true;
        data.DisplaySize = size;
        data.FramebufferScale = {1, 1};
        data.AddDrawList(&list);
        stage_.ui().draw(commands, data);
    }

    PreviewStage& stage_;
    std::unique_ptr<rhi::RenderTarget> target_, behind_;
    std::unique_ptr<Picture> picture_;
    std::uint32_t width_ = 0, height_ = 0;
    glm::vec3 centre_{0};
    float distance_ = 160, yaw_ = 25, pitch_ = 12;
    int backdrop_ = 0;
    bool floor_ = true;
};

// The time a preview runs on: held, or faster and slower.
struct Clock {
    float now = 0, speed = 1;
    bool runs = true;
    void step() { now += runs ? std::min(ImGui::GetIO().DeltaTime, 0.1f) * speed : 0; }
    void draw() {
        if (ImGui::Button(runs ? "Hold" : "Go on", {em(4.5f), 0})) {
            runs = !runs;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(em(7));
        ImGui::SliderFloat("Speed", &speed, 0.1f, 2.0f, "%.1f x");
    }
};

// Room for the picture, and a column of facts on its right.
template <typename Left, typename Right> void beside(const Left& left, const Right& right) {
    const ImVec2 size = ImGui::GetContentRegionAvail();
    const float side = std::min(em(21), size.x * 0.4f);
    ImGui::BeginChild("shown", {size.x - side - ImGui::GetStyle().ItemSpacing.x, size.y}, 0,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    left();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("facts", {0, size.y});
    right();
    ImGui::EndChild();
}

class ModelPreview final : public Preview {
public:
    ModelPreview(PreviewStage& stage, std::string path) : stage_(stage), view_(stage), path_(std::move(path)) {
        mdl_ = stage.project().with().model(path_);
        if (!mdl_) {
            throw formats::FormatError(path_ + " is not a model the game can read");
        }
        std::set<std::string> seen;
        render::ModelLibrary library(stage.assets());
        for (const auto& ref : library.find_sequences(path_, [](const formats::MdlSequence&) { return true; })) {
            const formats::MdlSequence& s = ref.file->sequences[ref.sequence];
            if (!seen.insert(s.label).second) {
                continue; // The game plays the first of a name.
            }
            Movement m{s.label, s.activity_name, (s.flags & formats::sequence_flags::Looping) != 0,
                       (s.flags & formats::sequence_flags::Delta) != 0, 0, 30};
            if (s.animation >= 0 && static_cast<std::size_t>(s.animation) < ref.file->animations.size()) {
                const formats::MdlAnimation& a = ref.file->animations[static_cast<std::size_t>(s.animation)];
                m.frames = a.frame_count;
                m.fps = a.fps;
            }
            movements_.push_back(std::move(m));
        }
        // Standing, if it can.
        for (const Movement& m : movements_) {
            if (formats::iequals(m.activity, "ACT_IDLE") && !m.added) {
                panel_.sequence = m.label;
                break;
            }
        }
        if (!panel_.sequence) {
            panel_.sequence = "";
        }
        panel_.model = path_;
        for (const std::string& texture : mdl_->textures) {
            std::string found;
            for (const std::string& dir : mdl_->texture_dirs) {
                const std::string material = formats::normalize_game_path("materials/" + dir + "/" + texture + ".vmt");
                if (found.empty() || (!stage.project().exists(found) && stage.project().exists(material))) {
                    found = material;
                }
            }
            if (!found.empty() && std::find(materials_.begin(), materials_.end(), found) == materials_.end()) {
                materials_.push_back(found);
            }
        }
        for (const auto& part : mdl_->body_parts) {
            for (const auto& model : part.models) {
                vertices_ += model.vertices.size();
            }
        }
    }

    void draw() override {
        clock_.step();
        beside(
            [&] {
                if (vertices_ == 0) {
                    ImGui::TextWrapped("This model has no shape. It holds movements that other models use.");
                    return;
                }
                clock_.draw();
                ImGui::SameLine();
                view_.options();
                stage_.characters().set_panel_model(panel_, clock_.now);
                const auto bounds = stage_.characters().panel_bounds();
                if (!bounds) {
                    ImGui::TextColored(kError, "The game cannot show this model.");
                    ready_ = false;
                    return;
                }
                if (!ready_) {
                    ready_ = true;
                    frame();
                }
                view_.draw(ImGui::GetContentRegionAvail());
            },
            [&] { facts(); });
    }

    void render(rhi::CommandList& commands) override {
        if (!ready_ || !view_.shown()) {
            return;
        }
        render::ModelLighting lighting;
        for (auto& face : lighting.cube.color) {
            face = {0.35f, 0.35f, 0.35f}; // As the inventory's models are lit (docs/UI.md#model-panels).
        }
        lighting.folded = lighting.cube;
        // From over the viewer's shoulder, so that no side is dark.
        const glm::mat4 v = view_.view();
        const glm::vec3 right(v[0][0], v[1][0], v[2][0]), up(v[0][1], v[1][1], v[2][1]), back(v[0][2], v[1][2], v[2][2]);
        const glm::vec3 shines = -glm::normalize(back + 0.6f * up - 0.5f * right);
        render::LocalLight& light = lighting.lights[0];
        light.type = render::LocalLight::Type::Directional;
        light.direction = {shines.x, shines.y, shines.z};
        light.color = {0.85f, 0.85f, 0.85f};
        stage_.materials().update({.time = clock_.now});
        render::CharacterDrawSettings s{1.0f, false, &stage_.materials().params()};
        const glm::vec3 eye = view_.eye();
        s.eye = {eye.x, eye.y, eye.z};
        view_.render(
            commands, [&] { stage_.characters().draw_panel(commands, View3D::array(view_.projection() * v), lighting, s); }, false,
            [](const rhi::Texture&) {});
    }

private:
    struct Movement {
        std::string label, activity;
        bool loops = false, added = false;
        std::uint32_t frames = 0;
        float fps = 30;
    };

    // The whole of it, by its points as they are built.
    void frame() {
        glm::vec3 lo(1e9f), hi(-1e9f);
        for (const auto& part : mdl_->body_parts) {
            for (const auto& model : part.models) {
                for (const auto& v : model.vertices) {
                    const auto& p = v.position;
                    lo = glm::min(lo, glm::vec3(p[0], p[1], p[2]));
                    hi = glm::max(hi, glm::vec3(p[0], p[1], p[2]));
                }
            }
        }
        const float radius = std::max(glm::length(hi - lo) / 2, 0.5f);
        view_.look_at((lo + hi) / 2.0f, radius * 3.1f);
        size_ = hi - lo;
    }

    void facts() {
        if (mdl_->skin_families.size() > 1) {
            int skin = static_cast<int>(panel_.skin);
            ImGui::SetNextItemWidth(em(8));
            if (ImGui::SliderInt("Skin", &skin, 0, static_cast<int>(mdl_->skin_families.size()) - 1, "%d", ImGuiSliderFlags_AlwaysClamp)) {
                panel_.skin = static_cast<std::size_t>(skin);
            }
        }
        int body = 0;
        for (std::size_t i = 0; i < mdl_->body_parts.size(); ++i) {
            const auto& part = mdl_->body_parts[i];
            const int count = static_cast<int>(part.models.size());
            if (count < 2 || part.base < 1) {
                continue;
            }
            int choice = panel_.body / part.base % count;
            ImGui::SetNextItemWidth(em(8));
            ImGui::SliderInt((formats::cp1252_to_utf8(part.name) + "##part" + std::to_string(i)).c_str(), &choice, 0, count - 1, "%d",
                             ImGuiSliderFlags_AlwaysClamp);
            body += choice * part.base;
        }
        if (body != panel_.body) {
            panel_.body = body;
        }
        if (vertices_ != 0) {
            ImGui::TextColored(kPale, "%zu points, %zu bones, %.0f x %.0f x %.0f units", vertices_, mdl_->bones.size(),
                               static_cast<double>(size_.x), static_cast<double>(size_.y), static_cast<double>(size_.z));
            if (!mdl_->surface_prop.empty()) {
                ImGui::TextColored(kPale, "Made of %s", mdl_->surface_prop.c_str());
            }
            ImGui::SeparatorText("Materials");
            ImGui::BeginChild("materials", {0, 0}, ImGuiChildFlags_AutoResizeY);
            for (const std::string& m : materials_) {
                link(stage_.project(), m, wanted_, m.substr(m.rfind('/') + 1).c_str());
            }
            ImGui::EndChild();
        }
        ImGui::SeparatorText(("Movements (" + std::to_string(movements_.size()) + ")").c_str());
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##find", "Find a movement", &search_);
        std::string wanted = search_;
        std::transform(wanted.begin(), wanted.end(), wanted.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        std::vector<const Movement*> shown;
        for (const Movement& m : movements_) {
            std::string all = m.label + " " + m.activity;
            std::transform(all.begin(), all.end(), all.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
            if (all.find(wanted) != std::string::npos) {
                shown.push_back(&m);
            }
        }
        const float least = em(8);
        ImGui::BeginChild("movements", {0, std::max(ImGui::GetContentRegionAvail().y, least)});
        if (ImGui::Selectable("As built, still", panel_.sequence == "")) {
            panel_.sequence = "";
        }
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(shown.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const Movement& m = *shown[static_cast<std::size_t>(i)];
                if (ImGui::Selectable((formats::cp1252_to_utf8(m.label) + "##" + std::to_string(i)).c_str(), panel_.sequence == m.label)) {
                    panel_.sequence = m.label;
                }
                ImGui::SetItemTooltip("%s\n%u frames, %.1f s%s%s", m.activity.empty() ? "No activity: played by its name" : m.activity.c_str(),
                                      m.frames, m.fps > 0 && m.frames > 1 ? static_cast<double>(static_cast<float>(m.frames - 1) / m.fps) : 0.0,
                                      m.loops ? "\nGoes round" : "", m.added ? "\nAdded over another movement, so odd by itself" : "");
            }
        }
        ImGui::EndChild();
    }

    PreviewStage& stage_;
    View3D view_;
    std::string path_;
    std::shared_ptr<const formats::MdlFile> mdl_;
    std::vector<Movement> movements_;
    std::vector<std::string> materials_;
    std::size_t vertices_ = 0;
    glm::vec3 size_{0};
    render::CharacterRenderer::PanelModel panel_;
    Clock clock_;
    bool ready_ = false;
    std::string search_;
};

// A picture as large as fits, or by the wheel larger, over a chequered ground where it is see-through.
class Sheet {
public:
    void options(bool alpha) {
        if (alpha) {
            ImGui::SetNextItemWidth(em(9));
            ImGui::Combo("##alpha", &alpha_, "Colour only\0See-through\0Alpha only\0");
            ImGui::SameLine();
        }
        if (ImGui::Button("Fit")) {
            zoom_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("1:1")) {
            zoom_ = 1;
        }
    }
    Alpha alpha() const { return alpha_ == 0 ? Alpha::Ignore : alpha_ == 1 ? Alpha::Blend : Alpha::Only; }
    void set_alpha(Alpha a) { alpha_ = a == Alpha::Ignore ? 0 : a == Alpha::Blend ? 1 : 2; }

    void draw(const Picture& picture, float width, float height, const std::array<ImVec2, 4>& corners, const ImVec4& tint = {1, 1, 1, 1}) {
        ImGui::BeginChild("sheet", {0, 0}, 0, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const float fits = std::min({room.x / width, room.y / height, std::max(1.0f, 256.0f / std::max(width, height))});
        if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0) {
            zoom_ = std::clamp((zoom_ > 0 ? zoom_ : fits) * std::pow(1.2f, ImGui::GetIO().MouseWheel), 0.05f, 32.0f);
        }
        const float zoom = zoom_ > 0 ? zoom_ : fits;
        const ImVec2 size{width * zoom, height * zoom}, a = ImGui::GetCursorScreenPos(), b{a.x + size.x, a.y + size.y};
        ImDrawList& list = *ImGui::GetWindowDrawList();
        if (picture.alpha == Alpha::Blend) {
            list.PushClipRect(a, b, true);
            list.AddRectFilled(a, b, IM_COL32(70, 70, 74, 255));
            const ImVec2 lo = list.GetClipRectMin(), hi = list.GetClipRectMax();
            const float square = em(0.8f);
            for (float y = a.y + std::floor((lo.y - a.y) / square) * square; y < hi.y; y += square) {
                for (float x = a.x + std::floor((lo.x - a.x) / square) * square; x < hi.x; x += square) {
                    if ((std::lround((x - a.x) / square) + std::lround((y - a.y) / square)) % 2 == 0) {
                        list.AddRectFilled({x, y}, {x + square, y + square}, IM_COL32(110, 110, 116, 255));
                    }
                }
            }
            list.PopClipRect();
        }
        list.AddImageQuad(id_of(picture), a, {b.x, a.y}, b, {a.x, b.y}, corners[0], corners[1], corners[2], corners[3],
                          ImGui::ColorConvertFloat4ToU32(tint));
        ImGui::Dummy(size);
        ImGui::EndChild();
    }

private:
    int alpha_ = 0;
    float zoom_ = 0; // 0: as fits.
};

constexpr std::array<ImVec2, 4> kWhole{ImVec2{0, 0}, ImVec2{1, 0}, ImVec2{1, 1}, ImVec2{0, 1}};

class TexturePreview final : public Preview {
public:
    TexturePreview(PreviewStage& stage, const std::string& path) : stage_(stage) {
        const auto data = read(stage, path);
        if (path.ends_with(".tga")) {
            image_ = formats::decode_tga(data);
            return;
        }
        if (path.ends_with(".tth")) {
            const std::string large = path.substr(0, path.size() - 1) + "z";
            const auto ttz = stage.project().read(large);
            auto whole = formats::assemble_vtf(data, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt);
            if (whole.damage != formats::TextureDamage::None) {
                damage_ = whole.damage == formats::TextureDamage::MissingTtz
                              ? "Its " + large.substr(large.rfind('/') + 1) + " is missing, which has the larger sizes."
                              : "Its " + large.substr(large.rfind('/') + 1) + " is damaged, which has the larger sizes.";
            }
            vtf_ = formats::VtfTexture::parse(std::move(whole.data));
            const std::string material = path.substr(0, path.size() - 4) + ".vmt";
            material_ = stage.project().exists(material) ? material : std::string();
        } else {
            vtf_ = formats::VtfTexture::parse(std::vector<std::byte>(data));
        }
        mip_ = static_cast<int>(vtf_->largest_available_mip());
        if (mip_ >= vtf_->header().mip_count) {
            throw formats::FormatError(path + " has no picture in it");
        }
    }

    void draw() override {
        beside(
            [&] {
                sheet_.options(true);
                if (vtf_ && vtf_->header().frame_count > 1) {
                    const int count = vtf_->header().frame_count;
                    ImGui::SameLine();
                    if (ImGui::Button(runs_ ? "Hold" : "Run", {em(4), 0})) {
                        runs_ = !runs_;
                    }
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(em(8));
                    if (ImGui::SliderInt("Frame", &frame_, 0, count - 1, "%d", ImGuiSliderFlags_AlwaysClamp)) {
                        runs_ = false;
                    }
                    passed_ += runs_ ? ImGui::GetIO().DeltaTime : 0;
                    for (constexpr float kFrame = 1.0f / 15; passed_ >= kFrame; passed_ -= kFrame) {
                        frame_ = (frame_ + 1) % count;
                    }
                }
                const auto [w, h] = size();
                const Picture& p = picture();
                sheet_.draw(p, static_cast<float>(w), static_cast<float>(h), kWhole);
            },
            [&] { facts(); });
    }

private:
    std::pair<std::uint32_t, std::uint32_t> size() const {
        const auto m = static_cast<std::uint32_t>(mip_);
        return image_ ? std::pair(image_->width, image_->height) : std::pair(vtf_->mip_width(m), vtf_->mip_height(m));
    }

    const Picture& picture() {
        auto& kept = pictures_[{mip_, frame_, face_, static_cast<int>(sheet_.alpha())}];
        if (!kept) {
            const auto [w, h] = size();
            const std::vector<std::uint8_t> rgba =
                image_ ? image_->rgba
                       : formats::decode_to_rgba8(vtf_->header().format,
                                                  vtf_->image(static_cast<std::uint32_t>(mip_), static_cast<std::uint32_t>(frame_),
                                                              static_cast<std::uint32_t>(face_)),
                                                  w, h);
            kept = stage_.ui().picture(w, h, rgba, sheet_.alpha());
        }
        return *kept;
    }

    void facts() {
        if (image_) {
            ImGui::Text("%u x %u", image_->width, image_->height);
            return;
        }
        const formats::VtfHeader& h = vtf_->header();
        ImGui::Text("%u x %u, %s", h.width, h.height, std::string(formats::vtf_format_name(h.format)).c_str());
        if (h.frame_count > 1) {
            ImGui::Text("%u frames", h.frame_count);
        }
        if (!damage_.empty()) {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(kError, "%s", damage_.c_str());
            ImGui::PopTextWrapPos();
        }
        if (h.mip_count > 1) {
            ImGui::SetNextItemWidth(em(8));
            const auto [w, t] = size();
            const std::string label = std::to_string(w) + " x " + std::to_string(t);
            ImGui::SliderInt("Size", &mip_, static_cast<int>(vtf_->largest_available_mip()), h.mip_count - 1, label.c_str(),
                             ImGuiSliderFlags_AlwaysClamp);
        }
        if (vtf_->face_count() > 1) {
            ImGui::SetNextItemWidth(em(8));
            ImGui::Combo("Side", &face_, "East\0West\0North\0South\0Up\0Down\0The ball\0", static_cast<int>(vtf_->face_count()));
        }
        if (!material_.empty()) {
            ImGui::SeparatorText("Material");
            link(stage_.project(), material_, wanted_, material_.substr(material_.rfind('/') + 1).c_str());
        }
    }

    PreviewStage& stage_;
    std::optional<formats::Image> image_;
    std::optional<formats::VtfTexture> vtf_;
    std::string damage_, material_;
    int mip_ = 0, frame_ = 0, face_ = 0;
    bool runs_ = true;
    float passed_ = 0;
    std::map<std::array<int, 4>, std::unique_ptr<Picture>> pictures_;
    Sheet sheet_;
};

class MaterialPreview final : public Preview {
public:
    MaterialPreview(PreviewStage& stage, const std::string& path)
        : stage_(stage), name_(path.substr(10, path.size() - 14)), text_(formats::cp1252_to_utf8(std::string(text_of(read(stage, path))))) {
        std::erase(text_, '\r');
        const formats::Material source = formats::parse_vmt(text_of(read(stage, path)));
        for (const auto& [key, _] : source.params) {
            const auto texture = source.texture_path(key);
            if (!texture) {
                continue;
            }
            for (const char* end : {".tth", ".vtf"}) {
                if (stage.project().exists(*texture + end)) {
                    textures_.emplace_back(key, *texture + end);
                    break;
                }
            }
        }
        std::sort(textures_.begin(), textures_.end());
        has_base_ = source.params.contains("$basetexture");
        const render::RenderMaterial& m = stage.materials().material(name_);
        sheet_.set_alpha(m.translucent || m.alpha_test ? Alpha::Blend : Alpha::Ignore);
    }

    void draw() override {
        time_ += ImGui::GetIO().DeltaTime;
        stage_.materials().update({.time = time_});
        const render::RenderMaterial& m = stage_.materials().material(name_);
        beside(
            [&] {
                if (std::none_of(textures_.begin(), textures_.end(), [](const auto& t) { return t.first == "$basetexture"; })) {
                    ImGui::TextWrapped(has_base_ ? "Its main picture ($basetexture) is not a file: it is missing, or made as the game runs."
                                                 : "It has no main picture ($basetexture), as water and glass have none.");
                    return;
                }
                sheet_.options(true);
                const rhi::Texture* base = m.base_frames.empty() ? m.base : m.base_frames[m.base_frame % m.base_frames.size()];
                auto& kept = pictures_[{base, sheet_.alpha()}];
                if (!kept) {
                    kept = stage_.ui().picture(*base, sheet_.alpha());
                }
                const render::MaterialParams& p = stage_.materials().params()[m.params_index];
                std::array<ImVec2, 4> corners = kWhole;
                for (ImVec2& c : corners) {
                    c = {p.transform_u[0] * c.x + p.transform_u[1] * c.y + p.transform_u[2],
                         p.transform_v[0] * c.x + p.transform_v[1] * c.y + p.transform_v[2]};
                }
                const auto encoded = [](float v) { return std::pow(std::clamp(v, 0.0f, 1.0f), 1 / 2.2f); };
                const auto [w, h] = base_size();
                sheet_.draw(*kept, w, h, corners,
                            {encoded(p.color[0]), encoded(p.color[1]), encoded(p.color[2]),
                             sheet_.alpha() == Alpha::Blend ? std::clamp(p.color[3], 0.0f, 1.0f) : 1.0f});
            },
            [&] {
                ImGui::TextWrapped("Its main picture, moving and coloured as the material says. Its bumps, shine and light show on a model.");
                ImGui::SeparatorText("Pictures");
                for (const auto& [key, texture] : textures_) {
                    ImGui::PushID(key.c_str());
                    link(stage_.project(), texture, wanted_, texture.substr(texture.rfind('/') + 1).c_str());
                    ImGui::SameLine();
                    ImGui::TextColored(kPale, "%s", key.c_str());
                    ImGui::PopID();
                }
                ImGui::SeparatorText("As written");
                ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.back(), 0.0f);
                ImGui::InputTextMultiline("##text", &text_, {-FLT_MIN, std::max(ImGui::GetContentRegionAvail().y, em(8))},
                                          ImGuiInputTextFlags_ReadOnly);
                ImGui::PopFont();
            });
    }

private:
    // Its main picture's, by the file: a texture does not tell.
    std::pair<float, float> base_size() {
        if (size_.first == 0) {
            size_ = {256.0f, 256.0f};
            for (const auto& [key, texture] : textures_) {
                if (key != "$basetexture") {
                    continue;
                }
                if (const auto data = stage_.project().read(texture)) {
                    try {
                        const auto vtf = formats::VtfTexture::parse(
                            texture.ends_with(".tth") ? formats::assemble_vtf(*data, std::nullopt).data : *data);
                        size_ = {static_cast<float>(vtf.header().width), static_cast<float>(vtf.header().height)};
                    } catch (const formats::FormatError&) {
                    }
                }
            }
        }
        return size_;
    }

    PreviewStage& stage_;
    std::string name_, text_;
    std::vector<std::pair<std::string, std::string>> textures_; // The parameter, the file.
    std::pair<float, float> size_{0.0f, 0.0f};
    std::map<std::pair<const rhi::Texture*, Alpha>, std::unique_ptr<Picture>> pictures_;
    float time_ = 0;
    bool has_base_ = false;
    Sheet sheet_;
};

class ParticlePreview final : public Preview {
public:
    ParticlePreview(PreviewStage& stage, const std::string& path)
        : stage_(stage), view_(stage), name_(path.substr(10, path.size() - 14)),
          text_(formats::cp1252_to_utf8(std::string(text_of(read(stage, path))))), effects_(stage.device(), stage.assets()) {
        std::erase(text_, '\r');
        view_.look_at({0, 0, 24}, 220);
        find_links(formats::parse_keyvalues(text_).roots);
        start();
    }

    void draw() override {
        clock_.step();
        beside(
            [&] {
                if (ImGui::Button("Again")) {
                    start();
                }
                ImGui::SameLine();
                ImGui::Checkbox("Over and over", &repeats_);
                ImGui::SameLine();
                clock_.draw();
                ImGui::SameLine();
                view_.options();
                if (!effect_) {
                    ImGui::TextColored(kError, "The game cannot show this effect.");
                    return;
                }
                const glm::vec3 eye = view_.eye();
                effects_.update(clock_.now - started_, {eye.x, eye.y, eye.z});
                // Over once nothing has been left of it for a while.
                const bool empty = effects_.ended(*effect_);
                empty_since_ = empty ? empty_since_.value_or(clock_.now) : std::optional<float>();
                if (repeats_ && empty_since_ && clock_.now - *empty_since_ > 0.5f) {
                    start();
                }
                view_.draw(ImGui::GetContentRegionAvail());
            },
            [&] {
                ImGui::TextWrapped("Alone in an empty space. In the game an effect may follow someone, start along their body, or end where "
                                   "it meets a wall.");
                if (!links_.empty()) {
                    ImGui::SeparatorText("Pictures and effects in it");
                    for (const std::string& l : links_) {
                        link(stage_.project(), l, wanted_, l.substr(l.rfind('/') + 1).c_str());
                    }
                }
                ImGui::SeparatorText("As written");
                ImGui::PushFont(ImGui::GetIO().Fonts->Fonts.back(), 0.0f);
                ImGui::InputTextMultiline("##text", &text_, {-FLT_MIN, std::max(ImGui::GetContentRegionAvail().y, em(8))},
                                          ImGuiInputTextFlags_ReadOnly);
                ImGui::PopFont();
            });
    }

    void render(rhi::CommandList& commands) override {
        if (!effect_ || !view_.shown()) {
            return;
        }
        const glm::vec3 eye = view_.eye();
        const glm::mat4 v = view_.view();
        const std::array<float, 3> at{eye.x, eye.y, eye.z};
        items_.clear();
        effects_.collect_translucent(at, 0, items_);
        render::sort_back_to_front(items_);
        effects_.begin_translucent(View3D::array(view_.projection() * v), {v[0][0], v[1][0], v[2][0]}, {v[0][1], v[1][1], v[2][1]}, at);
        view_.render(
            commands,
            [&] {
                for (const render::TranslucentItem& item : items_) {
                    effects_.draw_translucent_item(commands, item.index);
                }
            },
            effects_.has_refracting(), [&](const rhi::Texture& behind) { effects_.draw_refracting(commands, behind); });
    }

private:
    void start() {
        if (effect_) {
            effects_.remove(*effect_);
        }
        started_ = clock_.now;
        empty_since_.reset();
        effects_.update(0, {0, 0, 0}); // Its time starts over.
        effect_ = effects_.add(name_, {0, 0, 0});
    }

    void find_links(const std::vector<formats::KvNode>& nodes) {
        for (const formats::KvNode& n : nodes) {
            if (n.is_block) {
                find_links(n.children);
                continue;
            }
            std::string value = formats::normalize_game_path(n.value);
            const bool effect = formats::iequals(n.key, "particle");
            if (value.empty() || !(effect || formats::iequals(n.key, "sprite") || formats::iequals(n.key, "normal"))) {
                continue;
            }
            value = "particles/" + value + (effect ? ".txt" : ".tga");
            if (std::find(links_.begin(), links_.end(), value) == links_.end()) {
                links_.push_back(value);
            }
        }
    }

    PreviewStage& stage_;
    View3D view_;
    std::string name_, text_;
    render::ParticleRenderer effects_;
    std::optional<std::size_t> effect_;
    std::vector<render::TranslucentItem> items_;
    std::vector<std::string> links_;
    Clock clock_;
    float started_ = 0;
    std::optional<float> empty_since_;
    bool repeats_ = true;
};

class SoundPreview final : public Preview {
public:
    SoundPreview(PreviewStage& stage, const std::string& path)
        : stage_(stage), path_(path), clip_(VoicePlayer::decode(read(stage, path))) {
        constexpr std::size_t kColumns = 1200;
        const std::size_t count = std::max<std::size_t>(clip_.samples.size(), 1);
        shape_.assign(kColumns, 0.0f);
        for (std::size_t i = 0; i < clip_.samples.size(); ++i) {
            float& most = shape_[i * kColumns / count];
            most = std::max(most, std::abs(static_cast<float>(clip_.samples[i])) / 32768.0f);
        }
    }
    ~SoundPreview() override {
        if (stage_.sounds().playing(path_)) {
            stage_.sounds().stop();
        }
    }

    void draw() override {
        const bool on = stage_.sounds().playing(path_);
        if (ImGui::Button(on ? "Stop" : "Listen", {em(6), 0})) {
            on ? stage_.sounds().stop() : stage_.sounds().play(path_, clip_);
            started_ = ImGui::GetTime();
        }
        ImGui::SameLine();
        ImGui::Text("%.2f s, %s, %u Hz%s", clip_.seconds(), clip_.channels == 1 ? "mono" : clip_.channels == 2 ? "stereo" : "several channels",
                    clip_.sample_rate, clip_.loop ? ", goes round" : "");
        const ImVec2 a = ImGui::GetCursorScreenPos(), size{ImGui::GetContentRegionAvail().x, em(9)};
        ImDrawList& list = *ImGui::GetWindowDrawList();
        list.AddRectFilled(a, {a.x + size.x, a.y + size.y}, IM_COL32(28, 28, 33, 255), 3);
        const float middle = a.y + size.y / 2;
        for (float x = 0; x < size.x; x += 2) {
            const float tall = shape_[static_cast<std::size_t>(x / size.x * static_cast<float>(shape_.size()))] * size.y * 0.48f + 0.5f;
            list.AddRectFilled({a.x + x, middle - tall}, {a.x + x + 1, middle + tall}, IM_COL32(130, 160, 205, 255));
        }
        if (on && clip_.seconds() > 0) {
            const double share = std::fmod(ImGui::GetTime() - started_, clip_.seconds()) / clip_.seconds();
            const float x = a.x + static_cast<float>(share) * size.x;
            list.AddLine({x, a.y}, {x, a.y + size.y}, IM_COL32(255, 200, 90, 255), 2);
        }
        ImGui::Dummy(size);
    }

private:
    PreviewStage& stage_;
    std::string path_;
    formats::AudioClip clip_;
    std::vector<float> shape_; // Its loudest, a column at a time.
    double started_ = 0;
};

} // namespace

std::unique_ptr<Preview> make_preview(PreviewStage& stage, ModProject::Kind kind, const std::string& path) {
    switch (kind) {
    case ModProject::Kind::Model:
        return std::make_unique<ModelPreview>(stage, path);
    case ModProject::Kind::Material:
        return std::make_unique<MaterialPreview>(stage, path);
    case ModProject::Kind::Texture:
        return std::make_unique<TexturePreview>(stage, path);
    case ModProject::Kind::Particle:
        return std::make_unique<ParticlePreview>(stage, path);
    case ModProject::Kind::Sound:
        return std::make_unique<SoundPreview>(stage, path);
    default:
        throw formats::FormatError("nothing to show of " + path);
    }
}

} // namespace openbl::editor
