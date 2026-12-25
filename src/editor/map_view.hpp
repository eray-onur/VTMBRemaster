#pragma once

// A map being changed (docs/MOD_EDITOR.md#maps): drawn as the game draws it,
// its entities listed, picked in the view, moved, changed, removed and added.
// What is saved is the mod's patch of the map (docs/MODS.md#maps).

#include "openbl/formats/ain.hpp"
#include "openbl/modding/map_edit.hpp"
#include "preview.hpp"

#include <glm/glm.hpp>
#include <imgui.h>

#include <array>
#include <cstddef>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace openbl::editor {

class MapView {
public:
    // Throws formats::FormatError if the map cannot be read.
    MapView(PreviewStage& stage, std::string path, bool editable);
    ~MapView();
    MapView(const MapView&) = delete;
    MapView& operator=(const MapView&) = delete;

    void draw();
    // What draw() shows of the map, drawn off screen: in the frame, before the window.
    void render(rhi::CommandList& commands);

    const modding::MapEdit& edit() const { return edit_; }
    // Its static props (the models built into it), changed as its entities are.
    const modding::MapEdit& props() const { return props_edit_; }
    bool changed() const { return edit_.changed() || props_edit_.changed(); }
    void saved() {
        edit_.saved();
        props_edit_.saved();
    }
    void undo();
    void redo();
    // The game's files were read again: what is drawn is made anew when next shown.
    void drop_scene();
    // Shows an entity by its number in the list.
    void show(std::size_t entity);

private:
    enum class Category { Props, Statics, Characters, Items, Lights, Nodes, Points, Triggers, Brushes, Count };
    enum class Kind { Point, Brush, Model };
    // An entity as it is shown: made again whenever it changes.
    struct Item {
        modding::MapEdit::State state = modding::MapEdit::State::None;
        Category category = Category::Points;
        Kind kind = Kind::Point;
        glm::vec3 origin{0}, angles{0};
        glm::vec3 lo{-8}, hi{8}; // Its box about its origin, turned with it.
        std::string model;       // A model's path, or a brush model's "*12".
        std::string label;       // "prop_dynamic  door1"
        bool placed = false;     // It has an origin of its own.
        // What the renderers have of it.
        bool instance = false; // A model drawn for it,
        glm::mat4 pose0{1};    // made or built at this pose,
        std::string model0;    // of this model.
        std::int32_t built = -1; // A static prop: which of the map's as it is drawn; -1: a new one.
    };
    // What is listed has a number: an entity's is its place in the map's
    // list, a static prop's is kStatic and its place in theirs.
    static constexpr std::size_t kStatic = std::size_t{1} << 24;
    static bool is_static(std::size_t id) { return id >= kStatic; }
    static std::size_t place(std::size_t id) { return id >= kStatic ? id - kStatic : id; }
    modding::MapEdit& edit_of(std::size_t id) { return is_static(id) ? props_edit_ : edit_; }
    const modding::MapEdit& edit_of(std::size_t id) const { return is_static(id) ? props_edit_ : edit_; }
    Item& item(std::size_t id) { return is_static(id) ? static_items_[id - kStatic] : items_[id]; }
    const Item& item(std::size_t id) const { return is_static(id) ? static_items_[id - kStatic] : items_[id]; }
    bool known(std::size_t id) const { return is_static(id) ? id - kStatic < static_items_.size() : id < items_.size(); }
    std::vector<std::size_t> ids() const; // The entities', then the static props'.
    std::int32_t drawn_as(std::size_t id, const Item& item) const; // The renderers' number for it.
    // A change made by `f(edit, place)`: shown, and a step to take back if the edit made it one.
    template <class F>
    void change(std::size_t id, F&& f) {
        modding::MapEdit& edit = edit_of(id);
        const std::size_t before = edit.step();
        f(edit, place(id));
        stepped(is_static(id), before);
        refresh(id);
    }
    void stepped(bool in_props, std::size_t before);
    std::size_t add(bool to_props, formats::BspEntityPairs pairs);
    struct Scene; // The map's renderers and what picks in it (map_view.cpp).

    void make_scene();
    void refresh(std::size_t i);   // Item i from the list, and the renderers told.
    void refresh_all();
    Item describe(std::size_t i) const;
    // What an entity of these keys is: its kind, box and label.
    Item shape_of(const formats::BspEntityPairs& e) const;
    glm::mat4 pose(const Item& item) const;

    void draw_bar();
    void draw_list(float height);
    void draw_inspector(float height);
    void draw_view(ImVec2 size);
    void draw_overlay(ImVec2 at, ImVec2 size, bool hovered);
    void draw_new_popup();
    void move_camera(bool hovered, bool active, ImVec2 size);
    void look_at(std::size_t i);
    void select(std::optional<std::size_t> i);
    void add_entity(const std::string& classname, const glm::vec3& at);
    void duplicate(std::size_t i, const glm::vec3* at);
    void set_origin(std::size_t i, const glm::vec3& origin, bool same_step);
    void set_angles(std::size_t i, const glm::vec3& angles, bool same_step);
    void drop_to_floor(std::size_t i);
    glm::vec3 on_grid(glm::vec3 point) const; // Along the floor; its height stays.

    struct Ray {
        glm::vec3 from{0}, dir{0, 0, 1};
    };
    Ray ray_at(ImVec2 pixel, ImVec2 size) const;
    // Where a ray meets the map's walls and floors: how far along it; none within `reach`.
    std::optional<float> world_hit(const Ray& ray, float reach = 30000.0f) const;
    std::optional<float> box_hit(const Item& item, const Ray& ray) const;
    std::vector<std::size_t> picked(const Ray& ray) const; // Nearest first.
    bool shown(const Item& item) const;
    glm::mat4 view() const;
    glm::mat4 projection(ImVec2 size) const;
    glm::vec3 forward() const;
    std::optional<ImVec2> on_screen(const glm::mat4& vp, const glm::vec3& p, ImVec2 at, ImVec2 size) const;

    void start_graph();
    void take_graph();

    PreviewStage& stage_;
    std::string path_, name_;
    bool editable_ = false;
    std::vector<std::byte> below_; // The map without the mod: what the scene is built from.
    modding::MapEdit edit_, props_edit_;
    std::vector<Item> items_, static_items_;
    // Which of the two each step to take back was made in (1: the static props), and how many are taken.
    std::vector<std::uint8_t> order_;
    std::size_t order_at_ = 0;
    std::unique_ptr<Scene> scene_;
    std::string scene_error_;

    std::optional<std::size_t> selected_;
    std::string search_;
    bool only_changed_ = false, scroll_to_selected_ = false;
    std::vector<std::size_t> rows_; // The list as it is shown.
    std::string rows_search_;
    bool rows_changed_ = false, rows_stale_ = true;

    // The viewer.
    glm::vec3 eye_{0, 0, 64};
    float yaw_ = 0, pitch_ = 0;
    std::uint32_t width_ = 0, height_ = 0;
    std::unique_ptr<rhi::RenderTarget> target_;
    std::unique_ptr<ImGuiRenderer::Picture> picture_;
    float time_ = 0;
    float right_dragged_ = 0;
    ImVec2 menu_pixel_{0, 0};
    std::optional<glm::vec3> menu_point_;

    std::array<bool, static_cast<std::size_t>(Category::Count)> show_{};
    bool fullbright_ = false, show_links_ = false;
    float marker_reach_ = 2500.0f;
    int snap_ = 3; // Of kSnaps.
    // Markers hidden behind walls, found again as the viewer moves.
    std::vector<std::uint8_t> hidden_;
    glm::vec3 hidden_eye_{1e9f};
    bool hidden_stale_ = true;

    // The handle dragged: 0 to 2 an axis, 3 the plane it stands on.
    int grabbed_ = -1;
    glm::vec3 grab_origin_{0};
    float grab_at_ = 0;
    glm::vec3 grab_point_{0};
    bool grab_moved_ = false;
    std::vector<std::size_t> last_pick_;
    ImVec2 last_pick_pixel_{-1, -1};
    std::size_t pick_turn_ = 0;

    // A value being typed.
    std::string new_key_, new_value_, new_output_, class_search_;
    bool new_open_ = false;
    std::optional<glm::vec3> new_at_;
    std::string typed_name_;
    std::optional<std::size_t> typed_name_of_;

    // The node graph: the game's, and one made again for the nodes as they are now.
    std::optional<formats::AinGraph> graph_;
    struct Made {
        formats::AinGraph graph;
        std::size_t nodes_new = 0, nodes_gone = 0, links_made = 0, links_gone = 0, links_closed = 0, kept = 0;
    };
    std::future<Made> making_;
    std::optional<Made> made_;
    std::string note_;
};

} // namespace openbl::editor
