#include "map_view.hpp"

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/static_props.hpp"
#include "openbl/formats/text_encoding.hpp"
#include "openbl/formats/zip.hpp"
#include "openbl/game/nav_build.hpp"
#include "openbl/render/light_styles.hpp"
#include "openbl/render/map_materials.hpp"
#include "openbl/render/projection.hpp"
#include "openbl/render/prop_renderer.hpp"
#include "openbl/render/sky_renderer.hpp"
#include "openbl/render/translucent.hpp"
#include "openbl/render/world_renderer.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace openbl::editor {

using formats::BspEntityPairs;
using modding::MapEdit;
using State = modding::MapEdit::State;

namespace {

constexpr ImVec4 kPale{0.62f, 0.62f, 0.66f, 1.0f}, kChanged{1.0f, 0.78f, 0.35f, 1.0f}, kNew{0.55f, 0.90f, 0.55f, 1.0f},
    kGone{0.75f, 0.45f, 0.45f, 1.0f}, kPlain{0.90f, 0.90f, 0.92f, 1.0f};
constexpr float kFov = 70.0f;
constexpr float kSnaps[] = {0, 1, 4, 8, 16, 32, 64};
constexpr const char* kCategories[] = {"Props", "Static props", "Characters", "Items", "Lights", "Nodes", "Other points", "Triggers", "Brushes"};
constexpr std::int32_t kStaticEntity = -2; // The renderers' numbers for static props go down from here.
constexpr ImU32 kCategoryColours[] = {IM_COL32(120, 200, 255, 255), IM_COL32(150, 170, 255, 255), IM_COL32(255, 150, 120, 255), IM_COL32(255, 220, 110, 255),
                                      IM_COL32(255, 255, 170, 255), IM_COL32(130, 230, 150, 255), IM_COL32(200, 170, 255, 255),
                                      IM_COL32(255, 170, 60, 255),  IM_COL32(170, 190, 210, 255)};

float em(float n) { return ImGui::GetFontSize() * n; }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string_view value_of(const BspEntityPairs& pairs, std::string_view key) {
    std::string_view found;
    for (const auto& [k, v] : pairs) {
        if (formats::iequals(k, key)) {
            found = v;
        }
    }
    return found;
}

glm::vec3 vec3_of(std::string_view text) {
    glm::vec3 v(0);
    const std::string s(text);
    std::sscanf(s.c_str(), "%f %f %f", &v.x, &v.y, &v.z);
    return v;
}

// A number as maps write them: no more digits than it needs.
std::string number(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(v));
    std::string s = b;
    while (s.back() == '0') {
        s.pop_back();
    }
    if (s.back() == '.') {
        s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

std::string text_of(const glm::vec3& v) { return number(v.x) + " " + number(v.y) + " " + number(v.z); }

// Source's angles (pitch, yaw, roll) as a turn.
glm::mat4 turn(const glm::vec3& angles) {
    const float p = glm::radians(angles.x), y = glm::radians(angles.y), r = glm::radians(angles.z);
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(r), cr = std::cos(r);
    glm::mat4 m(1);
    m[0] = {cp * cy, cp * sy, -sp, 0};
    m[1] = {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp, 0};
    m[2] = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp, 0};
    return m;
}

std::array<float, 16> array_of(const glm::mat4& m) {
    std::array<float, 16> out{};
    std::memcpy(out.data(), glm::value_ptr(m), sizeof out);
    return out;
}

// How far `now` is from `was`, as the renderers take a moved entity; nothing if it is not.
std::optional<std::array<float, 12>> moved(const glm::mat4& now, const glm::mat4& was) {
    const glm::mat4 d = now * glm::inverse(was);
    bool same = true;
    for (int c = 0; c < 4 && same; ++c) {
        for (int r = 0; r < 3 && same; ++r) {
            same = std::abs(d[c][r] - (c == r ? 1.0f : 0.0f)) < 1e-5f;
        }
    }
    if (same) {
        return std::nullopt;
    }
    return std::array<float, 12>{d[0][0], d[1][0], d[2][0], d[3][0], d[0][1], d[1][1], d[2][1], d[3][1], d[0][2], d[1][2], d[2][2], d[3][2]};
}

bool is_output(std::string_view key, std::string_view value) {
    return key.size() > 2 && (key[0] == 'O' || key[0] == 'o') && (key[1] == 'n' || key[1] == 'N') &&
           std::count(value.begin(), value.end(), ',') >= 4;
}

// An output's value: target, input, parameter, delay, times, script.
std::array<std::string, 6> output_fields(std::string_view value, std::string& rest) {
    std::array<std::string, 6> out;
    std::size_t at = 0;
    for (int i = 0; i < 5; ++i) {
        const std::size_t comma = value.find(',', at);
        out[static_cast<std::size_t>(i)] = std::string(value.substr(at, comma == std::string_view::npos ? comma : comma - at));
        at = comma == std::string_view::npos ? value.size() : comma + 1;
    }
    std::string_view script = value.substr(at);
    rest.clear();
    if (const std::size_t last = script.rfind(','); last != std::string_view::npos) {
        rest = std::string(script.substr(last)); // What stands behind the script: a comma.
        script = script.substr(0, last);
    }
    out[5] = std::string(script);
    return out;
}

std::string output_value(const std::array<std::string, 6>& f, const std::string& rest) {
    return f[0] + "," + f[1] + "," + f[2] + "," + f[3] + "," + f[4] + "," + f[5] + rest;
}

} // namespace

struct MapView::Scene {
    formats::BspFile bsp;
    std::unique_ptr<formats::ZipArchive> pak;
    std::unique_ptr<render::AssetSource> assets;
    std::unique_ptr<render::MaterialSystem> materials;
    std::unique_ptr<render::WorldRenderer> world;
    std::unique_ptr<render::PropRenderer> props;
    std::unique_ptr<render::SkyRenderer> sky;
    std::string sky_name;
    std::optional<render::LightStyles> styles;
    std::array<float, render::LightStyles::kCount> style_values{};
    std::unique_ptr<formats::BspDrawOrder> order;
    std::unique_ptr<game::NavBuildWorld> solid;
    std::vector<render::EntityState> states; // The brush entities', for the world.
    bool states_stale = true;
    std::vector<render::TranslucentItem> translucent;
    std::vector<std::string> skies;
};

MapView::MapView(PreviewStage& stage, std::string path, bool editable)
    : stage_(stage), path_(std::move(path)), editable_(editable), edit_("", "", ""), props_edit_("", "", "") {
    name_ = path_.substr(path_.rfind('/') + 1);
    name_ = name_.substr(0, name_.rfind('.'));
    const modding::ModProject& project = stage_.project();
    auto below = project.map_below(path_);
    if (!below) {
        throw formats::FormatError("cannot read " + path_);
    }
    below_ = std::move(below->bytes);
    edit_ = MapEdit(formats::bsp_entity_text(below_), below->whole ? std::string() : project.patch(path_), project.info().id, below->whole);
    props_edit_ = MapEdit(formats::bsp_static_prop_text(below_), below->whole ? std::string() : project.props_patch(path_), project.info().id,
                          below->whole, true);
    if (std::vector<std::string> problems = edit_.problems(); !problems.empty() || !props_edit_.problems().empty()) {
        problems.insert(problems.end(), props_edit_.problems().begin(), props_edit_.problems().end());
        note_ = std::to_string(problems.size()) + " part" + (problems.size() == 1 ? "" : "s") +
                " of this mod's patch fit nothing in the map and are left out when it is saved: " + problems.front();
    }
    show_.fill(true);
    show_[static_cast<std::size_t>(Category::Triggers)] = false;
    if (const auto graph = project.read("maps/graphs/" + name_ + ".ain")) {
        try {
            graph_ = formats::parse_ain(std::string_view(reinterpret_cast<const char*>(graph->data()), graph->size()));
        } catch (const formats::FormatError&) {
        }
    }
    refresh_all();
    // Where the player starts, if anywhere.
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (edit_.value(i, "classname") == "info_player_start") {
            eye_ = items_[i].origin + glm::vec3(0, 0, 64);
            yaw_ = items_[i].angles.y;
            break;
        }
    }
}

MapView::~MapView() { drop_scene(); }

void MapView::drop_scene() {
    if (making_.valid()) {
        making_.wait(); // It reads the scene's walls.
        take_graph();
    }
    if (!scene_) {
        return;
    }
    stage_.device().wait_idle();
    picture_.reset();
    target_.reset();
    scene_.reset();
    for (std::vector<Item>* list : {&items_, &static_items_}) {
        for (Item& item : *list) {
            item.instance = false;
            item.model0.clear();
            item.pose0 = glm::mat4(1);
            item.built = -1;
        }
    }
}

std::vector<std::size_t> MapView::ids() const {
    std::vector<std::size_t> out;
    out.reserve(items_.size() + static_items_.size());
    for (std::size_t i = 0; i < items_.size(); ++i) {
        out.push_back(i);
    }
    for (std::size_t j = 0; j < static_items_.size(); ++j) {
        out.push_back(kStatic + j);
    }
    return out;
}

std::int32_t MapView::drawn_as(std::size_t id, const Item& item) const {
    if (!is_static(id)) {
        return static_cast<std::int32_t>(id);
    }
    // One of the map's by its place in the map's own list; a new one behind them all.
    const std::size_t own = scene_ ? scene_->bsp.static_props.size() : 0;
    return kStaticEntity - (item.built >= 0 ? item.built : static_cast<std::int32_t>(own + place(id)));
}

void MapView::stepped(bool in_props, std::size_t before) {
    if ((in_props ? props_edit_ : edit_).step() != before) {
        order_.resize(order_at_);
        order_.push_back(in_props ? 1 : 0);
        order_at_ = order_.size();
    }
}

std::size_t MapView::add(bool to_props, BspEntityPairs pairs) {
    MapEdit& edit = to_props ? props_edit_ : edit_;
    const std::size_t before = edit.step();
    const std::size_t made = edit.add(std::move(pairs)) + (to_props ? kStatic : 0);
    stepped(to_props, before);
    refresh(made);
    select(made);
    return made;
}

glm::mat4 MapView::pose(const Item& item) const { return glm::translate(glm::mat4(1), item.origin) * turn(item.angles); }

void MapView::make_scene() {
    scene_error_.clear();
    try {
        auto scene = std::make_unique<Scene>();
        Scene& s = *scene;
        rhi::Device& device = stage_.device();
        s.bsp = formats::parse_bsp(below_);
        {
            const rhi::UploadBatch uploads(device);
            s.pak = std::make_unique<formats::ZipArchive>(s.bsp.pakfile);
            s.assets = std::make_unique<render::AssetSource>(stage_.project().with(), s.pak.get());
            s.materials = std::make_unique<render::MaterialSystem>(device, *s.assets);
            s.materials->set_map(name_, s.bsp.cubemaps);
            s.materials->prefetch(render::map_material_names(*s.assets, s.bsp));
            s.world = std::make_unique<render::WorldRenderer>(device, *s.materials, s.bsp);
            s.props = std::make_unique<render::PropRenderer>(device, *s.materials, *s.assets, s.bsp);
            s.materials->end_prefetch();
        }
        s.styles.emplace(s.bsp);
        s.order = std::make_unique<formats::BspDrawOrder>(s.bsp);
        s.solid = std::make_unique<game::NavBuildWorld>(s.bsp, stage_.project().with());
        s.states.resize(s.bsp.entities.size());
        std::set<std::string> skies;
        for (const std::string& file : stage_.project().with().list_files()) {
            constexpr std::string_view kStart = "materials/skybox/", kEnd = "rt.vmt";
            if (file.starts_with(kStart) && file.ends_with(kEnd)) {
                skies.insert(file.substr(kStart.size(), file.size() - kStart.size() - kEnd.size()));
            }
        }
        s.skies.assign(skies.begin(), skies.end());
        scene_ = std::move(scene);
    } catch (const std::exception& e) {
        scene_error_ = e.what();
        return;
    }
    // What the renderers have of each entity as the map has it below the mod.
    Scene& s = *scene_;
    items_.resize(edit_.size());
    for (std::size_t i = 0; i < s.bsp.entity_pairs.size() && i < items_.size(); ++i) {
        const BspEntityPairs& e = s.bsp.entity_pairs[i];
        Item& item = items_[i];
        Item at;
        at.origin = vec3_of(value_of(e, "origin"));
        at.angles = vec3_of(value_of(e, "angles"));
        item.pose0 = pose(at);
        const std::string_view cls = value_of(e, "classname");
        const std::string model = formats::normalize_game_path(value_of(e, "model"));
        if (value_of(e, "model").starts_with("*")) {
            item.model0 = std::string(value_of(e, "model"));
        } else if (model.ends_with(".mdl") && cls != "prop_dynamic_ornament") {
            // The props are drawn already; the rest that have a model stand as it is built.
            const bool drawn = (cls.starts_with("prop_") || cls == "security_camera") && cls != "prop_ragdoll";
            item.instance = drawn || s.props->add_entity_model(static_cast<std::int32_t>(i), model, {at.origin.x, at.origin.y, at.origin.z},
                                                               {at.angles.x, at.angles.y, at.angles.z});
            item.model0 = model;
        }
    }
    // Its static props: the renderer's own, which answer to numbers from here on.
    static_items_.resize(props_edit_.size());
    const std::vector<bool> drawn = s.props->number_static_props(kStaticEntity);
    std::size_t built = 0; // The map's own list has no empty places.
    for (std::size_t j = 0; j < props_edit_.size() && built < s.bsp.static_props.size(); ++j) {
        const BspEntityPairs* e = props_edit_.below(j);
        if (!e || e->empty()) {
            continue;
        }
        Item& item = static_items_[j];
        Item at;
        at.origin = vec3_of(value_of(*e, "origin"));
        at.angles = vec3_of(value_of(*e, "angles"));
        item.pose0 = pose(at);
        item.model0 = formats::normalize_game_path(value_of(*e, "model"));
        item.instance = drawn[built];
        item.built = static_cast<std::int32_t>(built++);
    }
    refresh_all();
}

MapView::Item MapView::describe(std::size_t id) const {
    // One removed is shown as it was.
    const MapEdit& edit = edit_of(id);
    const std::size_t i = place(id);
    const BspEntityPairs* below = edit.below(i);
    Item item = shape_of(edit.at(i).pairs.empty() && below ? *below : edit.at(i).pairs);
    item.state = edit.state(i);
    return item;
}

MapView::Item MapView::shape_of(const BspEntityPairs& e) const {
    Item item;
    const std::string cls(value_of(e, "classname"));
    const std::string_view name = value_of(e, "targetname");
    item.label = formats::cp1252_to_utf8(cls + (name.empty() ? "" : "  " + std::string(name)));
    if (cls == formats::kStaticPropClass) {
        // Known by its model: it has no name.
        const std::string_view path = value_of(e, "model");
        const std::size_t slash = path.find_last_of("/\\");
        item.label = "static  " + formats::cp1252_to_utf8(std::string(path.substr(slash == std::string_view::npos ? 0 : slash + 1)));
    }
    item.placed = !value_of(e, "origin").empty();
    item.origin = vec3_of(value_of(e, "origin"));
    item.angles = vec3_of(value_of(e, "angles"));
    const std::string_view model = value_of(e, "model");
    const bool node = game::nav_node_class(cls) || cls.starts_with("info_node") || cls.starts_with("info_hint");
    if (model.starts_with("*")) {
        item.kind = Kind::Brush;
        item.model = std::string(model);
        const auto n = static_cast<std::size_t>(std::atoi(item.model.c_str() + 1));
        if (scene_ && n < scene_->bsp.models.size()) {
            const formats::BspModel& m = scene_->bsp.models[n];
            item.lo = {m.mins[0], m.mins[1], m.mins[2]};
            item.hi = {m.maxs[0], m.maxs[1], m.maxs[2]};
        }
    } else if (const std::string path = formats::normalize_game_path(model); path.ends_with(".mdl") && cls != "prop_dynamic_ornament") {
        item.kind = Kind::Model;
        item.model = path;
        item.lo = glm::vec3(-12, -12, 0);
        item.hi = glm::vec3(12, 12, 24);
        if (scene_) {
            if (const auto mdl = scene_->assets->model(path)) {
                const glm::vec3 lo(mdl->hull_min[0], mdl->hull_min[1], mdl->hull_min[2]), hi(mdl->hull_max[0], mdl->hull_max[1], mdl->hull_max[2]);
                if (glm::all(glm::greaterThan(hi - lo, glm::vec3(0.5f)))) {
                    item.lo = lo;
                    item.hi = hi;
                }
            }
        }
    } else if (node) {
        item.lo = glm::vec3(-6, -6, -9); // A node stands 9 units over the floor.
        item.hi = glm::vec3(6, 6, 6);
    } else if (cls.starts_with("npc_") || cls == "info_player_start") {
        item.lo = glm::vec3(-13, -13, 0);
        item.hi = glm::vec3(13, 13, 72);
    }
    item.category = node                                                  ? Category::Nodes
                    : cls.starts_with("light")                            ? Category::Lights
                    : cls.starts_with("npc_")                             ? Category::Characters
                    : cls.starts_with("item_") || cls.starts_with("weapon_") ? Category::Items
                    : item.kind == Kind::Brush ? (cls.starts_with("trigger_") ? Category::Triggers : Category::Brushes)
                    : cls == formats::kStaticPropClass ? Category::Statics
                    : item.kind == Kind::Model ? Category::Props
                                               : Category::Points;
    return item;
}

void MapView::refresh(std::size_t i) {
    if (items_.size() < edit_.size()) {
        items_.resize(edit_.size());
    }
    if (static_items_.size() < props_edit_.size()) {
        static_items_.resize(props_edit_.size());
    }
    Item now = describe(i);
    now.instance = item(i).instance;
    now.pose0 = item(i).pose0;
    now.model0 = item(i).model0;
    now.built = item(i).built;
    rows_stale_ = hidden_stale_ = true;
    if (scene_) {
        Scene& s = *scene_;
        const bool gone = now.state == State::None || now.state == State::Removed;
        const std::int32_t entity = drawn_as(i, now);
        if (now.model0.starts_with("*")) {
            // A brush entity: the world draws it, moved from where it was built.
            render::EntityState& state = s.states[i];
            state.hidden = gone || now.model != now.model0;
            state.transform = moved(pose(now), now.pose0);
            s.states_stale = true;
        } else {
            bool hide = gone || now.kind != Kind::Model;
            if (!hide && !now.instance) {
                now.instance = s.props->add_entity_model(entity, now.model, {now.origin.x, now.origin.y, now.origin.z},
                                                         {now.angles.x, now.angles.y, now.angles.z});
                now.model0 = now.model;
                now.pose0 = pose(now);
            } else if (!hide && now.model != now.model0) {
                if (s.props->set_entity_model(entity, now.model)) {
                    now.model0 = now.model;
                } else {
                    hide = true;
                }
            }
            if (now.instance) {
                render::EntityState state;
                state.hidden = hide;
                const BspEntityPairs& e = edit_of(i).at(place(i)).pairs;
                state.skin = value_of(e, "skin").empty() ? -1 : std::atoi(std::string(value_of(e, "skin")).c_str());
                state.transform = moved(pose(now), now.pose0);
                s.props->set_entity_state(entity, state);
            }
        }
        if (i == 0) {
            const std::string sky(edit_.value(0, "skyname"));
            if (sky != s.sky_name) {
                stage_.device().wait_idle();
                s.sky.reset();
                s.sky_name = sky;
                try {
                    if (!sky.empty()) {
                        s.sky = std::make_unique<render::SkyRenderer>(stage_.device(), *s.materials, sky);
                    }
                } catch (const std::exception&) {
                    // No such sky: none is drawn, and the mod's check says so.
                }
            }
        }
    }
    item(i) = std::move(now);
}

void MapView::refresh_all() {
    items_.resize(edit_.size());
    static_items_.resize(props_edit_.size());
    if (scene_) {
        scene_->sky_name = "\n"; // Made again.
    }
    for (const std::size_t i : ids()) {
        refresh(i);
    }
}

void MapView::undo() {
    if (order_at_ == 0) {
        return;
    }
    const bool in_props = order_[order_at_ - 1] != 0;
    if (const auto i = (in_props ? props_edit_ : edit_).undo()) {
        --order_at_;
        refresh(*i + (in_props ? kStatic : 0));
        select(*i + (in_props ? kStatic : 0));
    }
}

void MapView::redo() {
    if (order_at_ >= order_.size()) {
        return;
    }
    const bool in_props = order_[order_at_] != 0;
    if (const auto i = (in_props ? props_edit_ : edit_).redo()) {
        ++order_at_;
        refresh(*i + (in_props ? kStatic : 0));
        select(*i + (in_props ? kStatic : 0));
    }
}

void MapView::select(std::optional<std::size_t> i) {
    selected_ = i;
    scroll_to_selected_ = i.has_value();
    typed_name_of_.reset();
    grabbed_ = -1;
}

void MapView::show(std::size_t entity) {
    if (entity < items_.size()) {
        select(entity);
        look_at(entity);
    }
}

// --- The viewer ---------------------------------------------------------------

glm::vec3 MapView::forward() const {
    const float y = glm::radians(yaw_), p = glm::radians(pitch_);
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

glm::mat4 MapView::view() const { return glm::lookAtRH(eye_, eye_ + forward(), glm::vec3(0, 0, 1)); }

glm::mat4 MapView::projection(ImVec2 size) const {
    glm::mat4 p = render::perspective(glm::radians(kFov), size.x / std::max(size.y, 1.0f), 4.0f, 40000.0f);
    for (int c = 0; c < 4; ++c) {
        p[c][1] = -p[c][1]; // Vulkan's clip space has +Y down.
    }
    return p;
}

MapView::Ray MapView::ray_at(ImVec2 pixel, ImVec2 size) const {
    const glm::mat4 inverse = glm::inverse(projection(size) * view());
    const float x = pixel.x / size.x * 2 - 1, y = pixel.y / size.y * 2 - 1;
    glm::vec4 a = inverse * glm::vec4(x, y, 1, 1), b = inverse * glm::vec4(x, y, 0, 1); // Near, far (projection.hpp).
    a /= a.w;
    b /= b.w;
    return {glm::vec3(a), glm::normalize(glm::vec3(b) - glm::vec3(a))};
}

std::optional<ImVec2> MapView::on_screen(const glm::mat4& vp, const glm::vec3& p, ImVec2 at, ImVec2 size) const {
    const glm::vec4 c = vp * glm::vec4(p, 1);
    if (c.w < 1.0f) {
        return std::nullopt;
    }
    return ImVec2(at.x + (c.x / c.w * 0.5f + 0.5f) * size.x, at.y + (c.y / c.w * 0.5f + 0.5f) * size.y);
}

std::optional<float> MapView::world_hit(const Ray& ray, float reach) const {
    if (!scene_) {
        return std::nullopt;
    }
    const glm::vec3 end = ray.from + ray.dir * reach;
    const sim::Trace t = scene_->solid->world().trace({ray.from.x, ray.from.y, ray.from.z}, {end.x, end.y, end.z}, {0, 0, 0}, {0, 0, 0},
                                                      sim::contents::Solid | sim::contents::Window | sim::contents::Grate);
    return t.fraction < 1.0f ? std::optional(t.fraction * reach) : std::nullopt;
}

std::optional<float> MapView::box_hit(const Item& item, const Ray& ray) const {
    // In the box's own space.
    const glm::mat4 inverse = glm::inverse(pose(item));
    const glm::vec3 from(inverse * glm::vec4(ray.from, 1)), dir(inverse * glm::vec4(ray.dir, 0));
    float near = 0, far = 1e9f;
    for (int a = 0; a < 3; ++a) {
        // Thin ones are given a little to be met by.
        const float lo = std::min(item.lo[a], -2.0f + (item.lo[a] + item.hi[a]) / 2), hi = std::max(item.hi[a], 2.0f + (item.lo[a] + item.hi[a]) / 2);
        if (std::abs(dir[a]) < 1e-6f) {
            if (from[a] < lo || from[a] > hi) {
                return std::nullopt;
            }
            continue;
        }
        float t0 = (lo - from[a]) / dir[a], t1 = (hi - from[a]) / dir[a];
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        near = std::max(near, t0);
        far = std::min(far, t1);
        if (near > far) {
            return std::nullopt;
        }
    }
    return near > 0 ? std::optional(near) : std::nullopt; // Not one the viewer is in.
}

bool MapView::shown(const Item& item) const {
    return item.state != State::None && item.state != State::Removed && show_[static_cast<std::size_t>(item.category)];
}

std::vector<std::size_t> MapView::picked(const Ray& ray) const {
    const float wall = world_hit(ray).value_or(1e9f) + 4.0f;
    std::vector<std::pair<float, std::size_t>> met;
    for (const std::size_t i : ids()) {
        const Item& item = this->item(i);
        if (i == 0 || !shown(item) || (item.kind == Kind::Point && !item.placed)) {
            continue;
        }
        if (const auto t = box_hit(item, ray); t && *t < wall) {
            if (item.kind == Kind::Point && glm::distance(item.origin, eye_) > marker_reach_) {
                continue; // Its marker is not shown.
            }
            met.emplace_back(*t, i);
        }
    }
    std::sort(met.begin(), met.end());
    std::vector<std::size_t> out;
    for (const auto& [t, i] : met) {
        out.push_back(i);
    }
    return out;
}

void MapView::look_at(std::size_t i) {
    const Item& item = this->item(i);
    if (item.kind == Kind::Point && !item.placed) {
        return; // It is nowhere.
    }
    const glm::vec3 centre = glm::vec3(pose(item) * glm::vec4((item.lo + item.hi) / 2.0f, 1));
    const float size = std::clamp(glm::length(item.hi - item.lo), 48.0f, 1500.0f);
    // From where the viewer is, as far as shows it whole; from the side if it is in it.
    glm::vec3 from = eye_ - centre;
    from.z = 0;
    from = glm::length(from) > 1 ? glm::normalize(from) : glm::vec3(-1, 0, 0);
    eye_ = centre + from * size * 1.3f + glm::vec3(0, 0, size * 0.6f);
    const glm::vec3 to = glm::normalize(centre - eye_);
    yaw_ = glm::degrees(std::atan2(to.y, to.x));
    pitch_ = glm::degrees(-std::asin(to.z));
    hidden_stale_ = true;
}

void MapView::move_camera(bool hovered, bool active, ImVec2 size) {
    const ImGuiIO& io = ImGui::GetIO();
    const glm::vec3 ahead = forward(), right = glm::normalize(glm::cross(ahead, glm::vec3(0, 0, 1)));
    const float fast = io.KeyShift ? 4.0f : 1.0f;
    if (hovered && io.MouseWheel != 0) {
        eye_ += ahead * (io.MouseWheel * 96.0f * fast);
    }
    if (!active) {
        return;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        yaw_ -= io.MouseDelta.x * 0.25f;
        pitch_ = std::clamp(pitch_ + io.MouseDelta.y * 0.25f, -89.0f, 89.0f);
        right_dragged_ += std::abs(io.MouseDelta.x) + std::abs(io.MouseDelta.y);
        const float step = 420.0f * fast * io.DeltaTime;
        if (!io.WantTextInput) {
            eye_ += ahead * (step * (static_cast<float>(ImGui::IsKeyDown(ImGuiKey_W)) - static_cast<float>(ImGui::IsKeyDown(ImGuiKey_S))));
            eye_ += right * (step * (static_cast<float>(ImGui::IsKeyDown(ImGuiKey_D)) - static_cast<float>(ImGui::IsKeyDown(ImGuiKey_A))));
            eye_.z += step * (static_cast<float>(ImGui::IsKeyDown(ImGuiKey_E)) - static_cast<float>(ImGui::IsKeyDown(ImGuiKey_Q)));
        }
    } else if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
        const float step = 600.0f * fast / std::max(size.y, 1.0f);
        const glm::vec3 up = glm::cross(right, ahead);
        eye_ += -right * (io.MouseDelta.x * step) + up * (io.MouseDelta.y * step);
    }
}

// --- Changes ------------------------------------------------------------------

void MapView::set_origin(std::size_t i, const glm::vec3& origin, bool same_step) {
    change(i, [&](MapEdit& edit, std::size_t at) { edit.set_value(at, "origin", text_of(origin), same_step); });
}

void MapView::set_angles(std::size_t i, const glm::vec3& angles, bool same_step) {
    change(i, [&](MapEdit& edit, std::size_t at) { edit.set_value(at, "angles", text_of(angles), same_step); });
}

glm::vec3 MapView::on_grid(glm::vec3 point) const {
    if (const float step = kSnaps[snap_]; step > 0) {
        point.x = std::round(point.x / step) * step;
        point.y = std::round(point.y / step) * step;
    }
    return point;
}

void MapView::drop_to_floor(std::size_t i) {
    const Item item = this->item(i);
    const glm::vec3 from = item.origin + glm::vec3(0, 0, std::max(item.hi.z, 8.0f));
    if (const auto t = world_hit({from, {0, 0, -1}}, 8192.0f)) {
        set_origin(i, {item.origin.x, item.origin.y, from.z - *t - item.lo.z}, false);
    }
}

void MapView::add_entity(const std::string& classname, const glm::vec3& at) {
    BspEntityPairs pairs;
    if (formats::iequals(classname, formats::kStaticPropClass)) {
        // A static prop: as the first the map has, or of the first model there is in it.
        for (std::size_t j = 0; j < props_edit_.size() && pairs.empty(); ++j) {
            for (const auto& [key, value] : props_edit_.at(j).pairs) {
                if (!formats::iequals(key, "origin") && !formats::iequals(key, "lightingorigin") && !formats::iequals(key, formats::kEntityIdKey)) {
                    pairs.emplace_back(key, value);
                }
            }
        }
        if (pairs.empty()) {
            std::string model;
            for (std::size_t i = 1; i < edit_.size() && model.empty(); ++i) {
                if (formats::normalize_game_path(edit_.value(i, "model")).ends_with(".mdl")) {
                    model = std::string(edit_.value(i, "model"));
                }
            }
            if (model.empty()) {
                note_ = "This map has no model to make a static prop of: copy one from another map's patch.";
                return;
            }
            formats::BspStaticProp prop;
            prop.solid = 6;
            pairs = formats::static_prop_pairs(prop, model);
            std::erase_if(pairs, [](const auto& p) { return p.first == "origin"; });
        }
        pairs.emplace_back("origin", text_of(on_grid(at) + glm::vec3(0, 0, -shape_of(pairs).lo.z)));
        add(true, std::move(pairs));
        return;
    }
    // As the first of its class in the map, without what is that one's own.
    for (std::size_t i = 1; i < edit_.size(); ++i) {
        if (formats::iequals(edit_.value(i, "classname"), classname) && !edit_.value(i, "model").starts_with("*")) {
            for (const auto& [key, value] : edit_.at(i).pairs) {
                const std::string k = lower(key);
                if (k != "targetname" && k != "parentname" && k != "origin" && k != "nodeid" && k != "hammerid" && !is_output(key, value)) {
                    pairs.emplace_back(key, value);
                }
            }
            break;
        }
    }
    if (pairs.empty()) {
        pairs.emplace_back("classname", classname);
    }
    // Stood on the floor by its box.
    pairs.emplace_back("origin", text_of(on_grid(at) + glm::vec3(0, 0, -shape_of(pairs).lo.z)));
    if (game::nav_node_class(classname)) {
        int id = 0;
        for (std::size_t i = 1; i < edit_.size(); ++i) {
            id = std::max(id, std::atoi(std::string(edit_.value(i, "nodeid")).c_str()));
        }
        pairs.emplace_back("nodeid", std::to_string(id + 1));
    }
    add(false, std::move(pairs));
}

void MapView::duplicate(std::size_t i, const glm::vec3* at) {
    BspEntityPairs pairs = edit_of(i).at(place(i)).pairs;
    std::erase_if(pairs, [](const auto& p) { return formats::iequals(p.first, formats::kEntityIdKey); }); // (A lower mod's new one.)
    const Item item = this->item(i);
    const glm::vec3 origin = at ? on_grid(*at) + glm::vec3(0, 0, -item.lo.z) : item.origin + glm::vec3(32, 0, 0);
    bool placed = false;
    for (auto& [key, value] : pairs) {
        if (formats::iequals(key, "origin")) {
            value = text_of(origin);
            placed = true;
        }
    }
    if (!placed) {
        pairs.emplace_back("origin", text_of(origin));
    }
    add(is_static(i), std::move(pairs));
}

// --- The node graph -----------------------------------------------------------

void MapView::start_graph() {
    if (!scene_ || making_.valid()) {
        return;
    }
    std::vector<BspEntityPairs> list;
    list.reserve(edit_.size());
    for (std::size_t i = 0; i < edit_.size(); ++i) {
        list.push_back(edit_.at(i).pairs);
    }
    // With static props changed the map is built as the game will build it, and what goes through the changed
    // places walked again.
    const bool rebuilt = props_edit_.changes() > 0;
    making_ = std::async(std::launch::async, [this, rebuilt, props = rebuilt ? props_edit_.places_text() : std::string(), solid = scene_->solid.get(),
                                              nodes = game::nav_nodes(list), shipped = graph_, files = &stage_.project().with(),
                                              changes = scene_->bsp.changed_boxes] {
        game::NavRebuild r;
        if (rebuilt) {
            const formats::BspFile bsp = formats::parse_bsp(
                formats::with_bsp_static_props(below_, props, [&](std::string_view model) { return files->model_box(model); }).bsp);
            const game::NavBuildWorld built(bsp, *files);
            r = game::rebuild_nav_graph(built.world(), nodes, shipped ? &*shipped : nullptr, false, bsp.changed_boxes);
        } else {
            r = game::rebuild_nav_graph(solid->world(), nodes, shipped ? &*shipped : nullptr, false, changes);
        }
        return Made{std::move(r.graph), r.nodes_new, r.nodes_gone, r.links_made, r.links_gone, r.links_closed, r.nodes_kept};
    });
}

void MapView::take_graph() {
    if (making_.valid()) {
        made_ = making_.get();
        show_links_ = true;
    }
}

// --- Drawing ------------------------------------------------------------------

void MapView::draw() {
    if (!scene_ && scene_error_.empty()) {
        make_scene();
    }
    if (making_.valid() && making_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        take_graph();
    }
    if (!note_.empty()) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(kChanged, "%s", note_.c_str());
        ImGui::PopTextWrapPos();
    }
    draw_bar();
    const float height = ImGui::GetContentRegionAvail().y;
    ImGui::BeginChild("entities", {em(14), height}, ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders);
    draw_list(height);
    ImGui::EndChild();
    ImGui::SameLine();
    const float inspector = em(23);
    ImGui::BeginChild("view", {std::max(ImGui::GetContentRegionAvail().x - inspector - ImGui::GetStyle().ItemSpacing.x, em(10)), height});
    if (!scene_error_.empty()) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(kGone, "The map cannot be drawn: %s", scene_error_.c_str());
        ImGui::PopTextWrapPos();
    } else {
        draw_view(ImGui::GetContentRegionAvail());
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("entity", {0, height}, ImGuiChildFlags_Borders);
    draw_inspector(height);
    ImGui::EndChild();
    draw_new_popup();
}

void MapView::draw_bar() {
    ImGui::BeginDisabled(order_at_ == 0);
    if (ImGui::SmallButton("Undo")) {
        undo();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(order_at_ >= order_.size());
    if (ImGui::SmallButton("Redo")) {
        redo();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!editable_ || !scene_);
    if (ImGui::SmallButton("New entity...")) {
        // Where the middle of the view meets the map, or a little ahead.
        const Ray ray{eye_, forward()};
        const auto t = world_hit(ray, 4000.0f);
        new_at_ = ray.from + ray.dir * t.value_or(160.0f);
        new_open_ = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextColored(kPale, " Show");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em(9));
    if (ImGui::BeginCombo("##show", "what is shown", ImGuiComboFlags_HeightLarge)) {
        for (std::size_t c = 0; c < show_.size(); ++c) {
            if (ImGui::Checkbox(kCategories[c], &show_[c])) {
                hidden_stale_ = true;
            }
        }
        ImGui::Separator();
        ImGui::Checkbox("Fully lit", &fullbright_);
        ImGui::SetItemTooltip("Without the map's lighting: for dark places");
        ImGui::SetNextItemWidth(em(8));
        if (ImGui::SliderFloat("Markers up to", &marker_reach_, 500.0f, 12000.0f, "%.0f units")) {
            hidden_stale_ = true;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em(6));
    ImGui::Combo("Grid", &snap_, "None\0001\0004\0008\00016\00032\00064\0");
    ImGui::SetItemTooltip("What is dragged in the view stops at these steps");
    ImGui::SameLine();
    ImGui::Checkbox("Node links", &show_links_);
    ImGui::SetItemTooltip("The node graph's links: blue ones a person walks, orange ones are jumped, grey ones are other creatures'");
    // The nodes are no longer the graph's, or what stands between them: the game makes it again.
    bool differ = props_edit_.changes() > 0;
    for (std::size_t i = 0; i < items_.size() && !differ; ++i) {
        differ = items_[i].category == Category::Nodes && items_[i].state != State::Same && items_[i].state != State::None;
    }
    if (differ || made_) {
        ImGui::SameLine();
        if (making_.valid()) {
            ImGui::TextColored(kPale, "Making the graph...");
        } else {
            if (ImGui::SmallButton(made_ ? "Make the graph again" : "Make the graph")) {
                start_graph();
            }
            ImGui::SetItemTooltip("The node graph as the game will make it for these nodes when it loads the map:\n"
                                  "nodes that stay keep their links, new and moved ones get those a person can walk");
            if (made_) {
                ImGui::SameLine();
                ImGui::TextColored(kNew, "%zu new or moved, %zu gone, %zu links made, %zu gone, %zu no longer walked", made_->nodes_new,
                                   made_->nodes_gone, made_->links_made, made_->links_gone, made_->links_closed);
            }
        }
    }
    ImGui::Separator();
}

void MapView::draw_list(float) {
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##find", "Find an entity", &search_);
    ImGui::Checkbox("Changed here", &only_changed_);
    ImGui::SameLine();
    ImGui::TextColored(kPale, "%zu", edit_.changes() + props_edit_.changes());
    if (rows_stale_ || rows_search_ != search_ || rows_changed_ != only_changed_) {
        rows_.clear();
        rows_search_ = search_;
        rows_changed_ = only_changed_;
        rows_stale_ = false;
        const std::string wanted = lower(search_);
        for (const std::size_t i : ids()) {
            const Item& item = this->item(i);
            if (item.state == State::None || (only_changed_ && item.state == State::Same)) {
                continue;
            }
            if (wanted.empty() || lower(item.label).find(wanted) != std::string::npos || std::to_string(place(i)) == wanted) {
                rows_.push_back(i);
            }
        }
    }
    ImGui::Separator();
    ImGui::BeginChild("rows");
    if (scroll_to_selected_ && selected_) {
        const auto row = std::find(rows_.begin(), rows_.end(), *selected_);
        if (row != rows_.end()) {
            const float line = ImGui::GetTextLineHeightWithSpacing();
            const float y = static_cast<float>(row - rows_.begin()) * line;
            if (y < ImGui::GetScrollY() || y > ImGui::GetScrollY() + ImGui::GetWindowHeight() - line * 2) {
                ImGui::SetScrollY(std::max(0.0f, y - ImGui::GetWindowHeight() / 2));
            }
        }
        scroll_to_selected_ = false;
    }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows_.size()), ImGui::GetTextLineHeightWithSpacing());
    std::optional<std::size_t> chosen, looked;
    while (clipper.Step()) {
        for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
            const std::size_t i = rows_[static_cast<std::size_t>(r)];
            const Item& item = this->item(i);
            const ImVec4& colour = item.state == State::Changed ? kChanged : item.state == State::New ? kNew : item.state == State::Removed ? kGone : kPlain;
            ImGui::PushStyleColor(ImGuiCol_Text, colour);
            const std::string label = (item.state == State::Removed ? "(removed) " : "") + item.label + "##" + std::to_string(i);
            if (ImGui::Selectable(label.c_str(), selected_ == i, ImGuiSelectableFlags_AllowDoubleClick)) {
                chosen = i;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    looked = i;
                }
            }
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
    if (chosen) {
        selected_ = chosen;
        typed_name_of_.reset();
        grabbed_ = -1;
    }
    if (looked) {
        look_at(*looked);
    }
}

void MapView::draw_inspector(float) {
    if (!selected_ || !known(*selected_)) {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(kPale, "Click an entity in the view or in the list. Double click one in the list to go to it.\n\n"
                                  "In the view: hold the right button to look round, and W A S D, Q and E to move, faster with Shift. "
                                  "The wheel moves ahead, the middle button sideways. A right click opens what can be done there.\n\n"
                                  "Drag an arrow of the one chosen to move it, or the square to move it over the floor.");
        ImGui::PopTextWrapPos();
        return;
    }
    const std::size_t i = *selected_;
    const Item item = this->item(i); // A copy: it is made again as it changes.
    const bool fixed_keys = is_static(i); // A static prop has its keys and no others.
    MapEdit& edit = edit_of(i);
    const std::size_t at = place(i);
    const State state = item.state;
    const bool gone = state == State::Removed || state == State::None;
    const bool can = editable_ && !gone;
    ImGui::PushTextWrapPos();
    ImGui::TextUnformatted(item.label.c_str());
    ImGui::PopTextWrapPos();
    const char* said = state == State::Changed ? "changed by this mod" : state == State::New ? "added by this mod" : state == State::Removed ? "removed by this mod" : "as in the game";
    ImGui::TextColored(state == State::Same ? kPale : state == State::New ? kNew : state == State::Removed ? kGone : kChanged, "%s%s",
                       edit.below(at) ? ("#" + std::to_string(at) + "  ").c_str() : "", said);
    if (state == State::New) {
        // Its name in the patch, by which saves know it.
        std::string name = typed_name_of_ == i ? typed_name_ : edit.at(at).name;
        ImGui::SetNextItemWidth(em(12));
        ImGui::BeginDisabled(!editable_);
        if (ImGui::InputText("name in the patch", &name)) {
            typed_name_ = name;
            typed_name_of_ = i;
        }
        if (ImGui::IsItemDeactivatedAfterEdit() && typed_name_of_ == i) {
            change(i, [&](MapEdit& e, std::size_t p) { e.rename(p, typed_name_); }); // One that is no name, or another's, is not taken.
            typed_name_of_.reset();
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", fixed_keys ? "Letters, digits, _ and -. Another mod's patch names a new static prop by this"
                                               : "Letters, digits, _ and -. Saved games know a new entity by this name:\nbest left as it is once the mod is played");
    }
    if (!(item.kind == Kind::Point && !item.placed) && ImGui::SmallButton("Go to it")) {
        look_at(i);
    }
    ImGui::SameLine();
    if (i != 0 && editable_) {
        if (state == State::Removed) {
            if (ImGui::SmallButton("Bring it back")) {
                change(i, [](MapEdit& e, std::size_t p) { e.restore(p); });
            }
        } else if (!gone) {
            if (ImGui::SmallButton("Remove")) {
                change(i, [](MapEdit& e, std::size_t p) { e.remove(p); });
                if (this->item(i).state == State::None) {
                    select(std::nullopt); // A new one: nothing is left of it.
                }
                return;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(item.kind == Kind::Brush);
            const bool copy = ImGui::SmallButton("Copy");
            ImGui::EndDisabled();
            if (copy) {
                duplicate(i, nullptr);
                return;
            }
            if (item.kind == Kind::Brush) {
                ImGui::SetItemTooltip("Its shape is part of the map as it was built: it cannot be copied");
            }
        }
    }
    if (state == State::Changed && editable_) {
        ImGui::SameLine();
        if (ImGui::SmallButton("As in the game")) {
            change(i, [](MapEdit& e, std::size_t p) { e.restore(p); });
        }
    }
    ImGui::Separator();
    if (gone) {
        return;
    }
    BspEntityPairs pairs = edit.at(at).pairs; // A copy: it is changed below.
    if (fixed_keys) {
        // All a static prop's keys are shown: those a patch written by hand left out as what they are taken for.
        for (const auto& [key, value] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"angles", "0 0 0"}, {"skin", "0"}, {"solid", "6"}, {"disableshadows", "0"}, {"fademindist", "0"}, {"fademaxdist", "0"}}) {
            if (std::none_of(pairs.begin(), pairs.end(), [&](const auto& p) { return formats::iequals(p.first, key); })) {
                pairs.emplace_back(key, value);
            }
        }
    }
    const BspEntityPairs* below = edit.below(at);
    ImGui::BeginDisabled(!can);
    if (i != 0 && (item.placed || item.kind != Kind::Point)) {
        glm::vec3 origin = item.origin, angles = item.angles;
        ImGui::SetNextItemWidth(-em(5));
        if (ImGui::DragFloat3("Place", &origin.x, 1.0f, 0, 0, "%.2f")) {
            set_origin(i, origin, ImGui::IsItemActive() && !ImGui::IsItemActivated());
        }
        ImGui::SetNextItemWidth(-em(5));
        if (ImGui::DragFloat3("Angles", &angles.x, 1.0f, 0, 0, "%.1f")) {
            set_angles(i, angles, ImGui::IsItemActive() && !ImGui::IsItemActivated());
        }
        ImGui::SetItemTooltip("Tilted down, turned to its left, rolled: in degrees");
        if (ImGui::SmallButton("Onto the floor")) {
            drop_to_floor(i);
        }
        ImGui::Separator();
    }
    // Its keys; the outputs after them.
    const auto was = [&](std::string_view key) -> std::optional<std::string> {
        if (!below) {
            return std::nullopt;
        }
        for (const auto& [k, v] : *below) {
            if (formats::iequals(k, key)) {
                return v;
            }
        }
        return std::nullopt;
    };
    std::optional<std::size_t> removed;
    std::optional<std::pair<std::size_t, std::string>> set;
    const auto value_field = [&](std::size_t k, const char* id, float width, const std::string& shown_value) {
        std::string v = formats::cp1252_to_utf8(shown_value);
        ImGui::SetNextItemWidth(width);
        ImGui::InputText(id, &v);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            set = {k, formats::utf8_to_cp1252(v)};
        }
    };
    if (ImGui::BeginTable("keys", 3, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("key", ImGuiTableColumnFlags_WidthFixed, em(8));
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("x", ImGuiTableColumnFlags_WidthFixed, em(1.4f));
        for (std::size_t k = 0; k < pairs.size(); ++k) {
            const auto& [key, value] = pairs[k];
            if (is_output(key, value) || formats::iequals(key, formats::kEntityIdKey)) {
                continue;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const auto old = was(key);
            const bool differs = below && !edit.whole() && (!old || *old != value);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(differs ? kChanged : kPlain, "%s", key.c_str());
            if (differs) {
                ImGui::SetItemTooltip("%s", old ? ("In the game: " + formats::cp1252_to_utf8(*old)).c_str() : "The game's has no such key");
            }
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(k));
            if (i == 0 && formats::iequals(key, "skyname") && scene_ && !scene_->skies.empty()) {
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##sky", value.c_str(), ImGuiComboFlags_HeightLarge)) {
                    for (const std::string& sky : scene_->skies) {
                        if (ImGui::Selectable(sky.c_str(), formats::iequals(sky, value))) {
                            set = {k, sky};
                        }
                    }
                    ImGui::EndCombo();
                }
            } else if (fixed_keys && formats::iequals(key, "solid")) {
                // What meets a static prop.
                static constexpr std::pair<const char*, const char*> kSolid[] = {
                    {"0", "0: nothing meets it"}, {"2", "2: its box"}, {"6", "6: its collision model"}};
                const char* shown_as = value.c_str();
                for (const auto& [number, said_so] : kSolid) {
                    shown_as = value == number ? said_so : shown_as;
                }
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##solid", shown_as)) {
                    for (const auto& [number, said_so] : kSolid) {
                        if (ImGui::Selectable(said_so, value == number)) {
                            set = {k, number};
                        }
                    }
                    ImGui::EndCombo();
                }
            } else if (fixed_keys && formats::iequals(key, "disableshadows")) {
                bool off = value == "1";
                if (ImGui::Checkbox("it shades no light", &off)) {
                    set = {k, off ? "1" : "0"};
                }
            } else {
                value_field(k, "##v", -FLT_MIN, value);
            }
            ImGui::TableNextColumn();
            const bool fixed = formats::iequals(key, "classname") || (item.kind == Kind::Brush && formats::iequals(key, "model")) ||
                               (fixed_keys && !formats::iequals(key, "lightingorigin"));
            ImGui::BeginDisabled(fixed);
            if (ImGui::SmallButton("x")) {
                removed = k;
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("%s", fixed ? "It cannot be without this" : "Remove this key");
            ImGui::PopID();
        }
        // Those the game's has and this no longer.
        if (below && !edit.whole()) {
            for (const auto& [key, value] : *below) {
                if (is_output(key, value) || !value_of(pairs, key).empty() ||
                    std::any_of(pairs.begin(), pairs.end(), [&](const auto& p) { return formats::iequals(p.first, key); })) {
                    continue;
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextColored(kGone, "%s", key.c_str());
                ImGui::TableNextColumn();
                ImGui::TextColored(kGone, "removed; in the game: %s", formats::cp1252_to_utf8(value).c_str());
            }
        }
        ImGui::EndTable();
    }
    if (fixed_keys) {
        // A static prop: no keys but its own, and no outputs. It is lit from its middle unless it says from where.
        bool lit_elsewhere = false;
        if (value_of(pairs, "lightingorigin").empty()) {
            lit_elsewhere = ImGui::SmallButton("Light it from another place");
            ImGui::SetItemTooltip("Adds lightingorigin: the place its light is taken at, for one that stands in a wall or in the dark");
        }
        ImGui::PushTextWrapPos();
        ImGui::TextColored(kPale, "A static prop is built into the map: it never moves, has no name and takes no inputs. fademindist and "
                                  "fademaxdist: it fades between these distances; 0: it never does.");
        ImGui::PopTextWrapPos();
        ImGui::EndDisabled();
        BspEntityPairs now = pairs;
        bool edited = false;
        if (set) {
            edited = now[set->first].second != set->second;
            now[set->first].second = set->second;
        } else if (removed) {
            now.erase(now.begin() + static_cast<std::ptrdiff_t>(*removed));
            edited = true;
        } else if (lit_elsewhere) {
            now.emplace_back("lightingorigin", text_of(item.origin + glm::vec3(0, 0, 16)));
            edited = true;
        }
        if (edited && can) {
            change(i, [&](MapEdit& e, std::size_t p) { e.set(p, std::move(now)); });
        }
        return;
    }
    ImGui::SetNextItemWidth(em(8));
    ImGui::InputTextWithHint("##newkey", "new key", &new_key_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-em(4));
    ImGui::InputTextWithHint("##newvalue", "value", &new_value_);
    ImGui::SameLine();
    const bool key_fits = !new_key_.empty() && new_key_.find_first_of("\"+-?#") != 0 && !formats::iequals(new_key_, formats::kEntityIdKey);
    ImGui::BeginDisabled(!key_fits);
    bool add_key = ImGui::SmallButton("Add");
    ImGui::EndDisabled();

    ImGui::SeparatorText("Outputs");
    ImGui::TextColored(kPale, "When it happens: whom it tells, what, with what value,\nafter how many seconds, how often (-1: always), a script");
    std::optional<std::size_t> output_removed;
    for (std::size_t k = 0; k < pairs.size(); ++k) {
        const auto& [key, value] = pairs[k];
        if (!is_output(key, value)) {
            continue;
        }
        ImGui::PushID(static_cast<int>(k) + 100000);
        std::string rest;
        std::array<std::string, 6> fields = output_fields(value, rest);
        const bool mine = below && !edit.whole() &&
                          std::none_of(below->begin(), below->end(), [&](const auto& p) { return formats::iequals(p.first, key) && p.second == value; });
        ImGui::TextColored(mine ? kChanged : kPlain, "%s", key.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            output_removed = k;
        }
        static constexpr const char* kHints[] = {"whom", "what", "value", "after", "times", "script"};
        static constexpr float kWidths[] = {7.5f, 7.5f, 5.0f, 3.0f, 3.0f, 0.0f};
        for (std::size_t f = 0; f < fields.size(); ++f) {
            ImGui::PushID(static_cast<int>(f));
            std::string v = formats::cp1252_to_utf8(fields[f]);
            ImGui::SetNextItemWidth(kWidths[f] > 0 ? em(kWidths[f]) : -FLT_MIN);
            ImGui::InputTextWithHint("##f", kHints[f], &v);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                fields[f] = formats::utf8_to_cp1252(v);
                set = {k, output_value(fields, rest)};
            }
            ImGui::PopID();
            if (f != 2 && f + 1 < fields.size()) {
                ImGui::SameLine();
            }
        }
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(em(10));
    ImGui::InputTextWithHint("##newoutput", "OnTrigger, OnOpen...", &new_output_);
    ImGui::SameLine();
    ImGui::BeginDisabled(new_output_.size() < 3 || lower(new_output_).substr(0, 2) != "on");
    const bool add_output = ImGui::SmallButton("Add an output");
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    BspEntityPairs now = pairs;
    bool edited = false;
    if (set) {
        edited = now[set->first].second != set->second;
        now[set->first].second = set->second;
    } else if (removed || output_removed) {
        now.erase(now.begin() + static_cast<std::ptrdiff_t>(removed ? *removed : *output_removed));
        edited = true;
    } else if (add_key && key_fits) {
        now.emplace_back(new_key_, formats::utf8_to_cp1252(new_value_));
        new_key_.clear();
        new_value_.clear();
        edited = true;
    } else if (add_output) {
        now.emplace_back(new_output_, ",,,0,-1,,");
        new_output_.clear();
        edited = true;
    }
    if (edited && can) {
        change(i, [&](MapEdit& e, std::size_t p) { e.set(p, std::move(now)); });
    }
}

void MapView::draw_new_popup() {
    if (std::exchange(new_open_, false)) {
        ImGui::OpenPopup("New entity");
        class_search_.clear();
    }
    ImGui::SetNextWindowSize({em(24), em(26)}, ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("New entity", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    ImGui::TextWrapped("Its class. One this map has already is made like the first of them, without its name and outputs. "
                       "prop_static is a model built into the map.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::InputTextWithHint("##class", "Find or type a class", &class_search_);
    std::set<std::string> classes;
    for (std::size_t i = 1; i < edit_.size(); ++i) {
        if (!edit_.value(i, "model").starts_with("*") && !edit_.value(i, "classname").empty()) {
            classes.insert(std::string(edit_.value(i, "classname")));
        }
    }
    classes.insert(std::string(formats::kStaticPropClass));
    std::string chosen;
    const std::string wanted = lower(class_search_);
    ImGui::BeginChild("classes", {0, -ImGui::GetFrameHeightWithSpacing() * 1.3f}, ImGuiChildFlags_Borders);
    for (const std::string& c : classes) {
        if ((wanted.empty() || lower(c).find(wanted) != std::string::npos) && ImGui::Selectable(c.c_str())) {
            chosen = c;
        }
    }
    ImGui::EndChild();
    const bool typed = !class_search_.empty() && class_search_.find_first_of(" \"") == std::string::npos;
    ImGui::BeginDisabled(!typed);
    if (ImGui::Button(typed ? ("Make a " + class_search_ + "###make").c_str() : "Make###make", {em(16), 0}) ||
        (typed && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
        chosen = class_search_;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {em(6), 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    if (!chosen.empty()) {
        add_entity(chosen, new_at_.value_or(eye_ + forward() * 160.0f));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MapView::draw_view(ImVec2 avail) {
    const auto w = static_cast<std::uint32_t>(std::clamp(avail.x, 16.0f, 4096.0f));
    const auto h = static_cast<std::uint32_t>(std::clamp(avail.y, 16.0f, 4096.0f));
    if (!target_ || w != width_ || h != height_) {
        stage_.device().wait_idle();
        picture_.reset();
        target_ = stage_.device().create_render_target(w, h, 4);
        picture_ = stage_.ui().picture(target_->texture(), ImGuiRenderer::Alpha::Ignore);
        width_ = w;
        height_ = h;
    }
    time_ += ImGui::GetIO().DeltaTime;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 size{static_cast<float>(w), static_cast<float>(h)};
    ImGui::InvisibleButton("map", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    const glm::vec3 eye_before = eye_;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        right_dragged_ = 0;
    }
    move_camera(hovered, active, size);
    if (glm::distance(eye_before, eye_) > 0.01f) {
        hidden_stale_ = hidden_stale_ || glm::distance(hidden_eye_, eye_) > 24.0f;
    }
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(picture_->id()), at, {at.x + size.x, at.y + size.y});
    draw_overlay(at, size, hovered);

    // A right click that did not look round: what can be done there.
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const ImVec2 pixel{mouse.x - at.x, mouse.y - at.y};
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && right_dragged_ < 4.0f) {
        const Ray ray = ray_at(pixel, size);
        const auto t = world_hit(ray);
        menu_point_ = t ? std::optional(ray.from + ray.dir * *t) : std::nullopt;
        ImGui::OpenPopup("there");
    }
    if (ImGui::BeginPopup("there")) {
        const bool can = editable_ && menu_point_.has_value();
        if (ImGui::MenuItem("New entity here...", nullptr, false, can)) {
            new_at_ = menu_point_;
            new_open_ = true;
        }
        const bool one = selected_ && *selected_ != 0 && known(*selected_) && item(*selected_).state != State::Removed &&
                         item(*selected_).state != State::None;
        if (ImGui::MenuItem("Put the chosen one here", nullptr, false, can && one)) {
            set_origin(*selected_, on_grid(*menu_point_) + glm::vec3(0, 0, -item(*selected_).lo.z), false);
        }
        if (ImGui::MenuItem("A copy of the chosen one here", nullptr, false, can && one && item(*selected_).kind != Kind::Brush)) {
            duplicate(*selected_, &*menu_point_);
        }
        if (!menu_point_) {
            ImGui::TextColored(kPale, "Nothing of the map is there");
        }
        ImGui::EndPopup();
    }
}

void MapView::draw_overlay(ImVec2 at, ImVec2 size, bool hovered) {
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->PushClipRect(at, {at.x + size.x, at.y + size.y}, true);
    const glm::mat4 vp = projection(size) * view();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const auto line = [&](const glm::vec3& a, const glm::vec3& b, ImU32 colour, float thick = 1.0f) {
        glm::vec4 p = vp * glm::vec4(a, 1), q = vp * glm::vec4(b, 1);
        constexpr float kNear = 1.0f;
        if (p.w < kNear && q.w < kNear) {
            return;
        }
        if (p.w < kNear) {
            p = glm::mix(p, q, (kNear - p.w) / (q.w - p.w));
        } else if (q.w < kNear) {
            q = glm::mix(q, p, (kNear - q.w) / (p.w - q.w));
        }
        const auto on = [&](const glm::vec4& c) { return ImVec2(at.x + (c.x / c.w * 0.5f + 0.5f) * size.x, at.y + (c.y / c.w * 0.5f + 0.5f) * size.y); };
        list->AddLine(on(p), on(q), colour, thick);
    };
    const auto box = [&](const Item& item, ImU32 colour, float thick) {
        const glm::mat4 m = pose(item);
        glm::vec3 c[8];
        for (int k = 0; k < 8; ++k) {
            c[k] = glm::vec3(m * glm::vec4(k & 1 ? item.hi.x : item.lo.x, k & 2 ? item.hi.y : item.lo.y, k & 4 ? item.hi.z : item.lo.z, 1));
        }
        static constexpr int kEdges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        for (const auto& e : kEdges) {
            line(c[e[0]], c[e[1]], colour, thick);
        }
    };

    // The node graph's links.
    if (show_links_ && (made_ || graph_)) {
        const formats::AinGraph& g = made_ ? made_->graph : *graph_;
        const float reach = marker_reach_ * 1.5f;
        for (const formats::AinLink& l : g.links) {
            if (l.source < 0 || l.dest < 0 || static_cast<std::size_t>(l.source) >= g.nodes.size() || static_cast<std::size_t>(l.dest) >= g.nodes.size()) {
                continue;
            }
            const glm::vec3 a = glm::make_vec3(g.nodes[static_cast<std::size_t>(l.source)].origin.data()),
                            b = glm::make_vec3(g.nodes[static_cast<std::size_t>(l.dest)].origin.data());
            if (glm::distance(a, eye_) > reach && glm::distance(b, eye_) > reach) {
                continue;
            }
            const int human = l.hull_moves.empty() ? 0 : l.hull_moves[0];
            line(a, b, human & 1 ? IM_COL32(110, 190, 255, 170) : human & 2 ? IM_COL32(255, 160, 70, 190) : IM_COL32(150, 150, 150, 110));
        }
    }

    // Which markers a wall hides, found again as the viewer has moved.
    if (hidden_stale_ || hidden_.size() != items_.size()) {
        hidden_.assign(items_.size(), 0);
        hidden_eye_ = eye_;
        hidden_stale_ = false;
        for (std::size_t i = 1; i < items_.size(); ++i) {
            const Item& item = items_[i];
            if (item.kind != Kind::Point || !item.placed || !shown(item)) {
                continue;
            }
            const float far = glm::distance(item.origin, eye_);
            if (far > marker_reach_ + 64.0f) {
                hidden_[i] = 1;
            } else if (far > 1.0f) {
                const auto t = world_hit({eye_, (item.origin - eye_) / far}, far);
                hidden_[i] = t && *t < far - 4.0f ? 1 : 0;
            }
        }
    }

    // Markers of what has no shape, and the boxes of triggers.
    std::optional<std::size_t> under;
    float under_far = 1e9f;
    for (std::size_t i = 1; i < items_.size(); ++i) {
        const Item& item = items_[i];
        if (!shown(item)) {
            continue;
        }
        const ImU32 colour = kCategoryColours[static_cast<std::size_t>(item.category)];
        if (item.category == Category::Triggers) {
            if (glm::distance(glm::vec3(pose(item) * glm::vec4((item.lo + item.hi) / 2.0f, 1)), eye_) < marker_reach_ + glm::length(item.hi - item.lo)) {
                box(item, (colour & 0x00ffffff) | 0x90000000, 1.0f);
            }
            continue;
        }
        if (item.kind != Kind::Point || !item.placed || hidden_[i]) {
            continue;
        }
        const float far = glm::distance(item.origin, eye_);
        const auto p = on_screen(vp, item.origin, at, size);
        if (!p || far > marker_reach_) {
            continue;
        }
        const float r = std::clamp(900.0f / std::max(far, 1.0f), 2.5f, 7.0f);
        list->AddRectFilled({p->x - r, p->y - r}, {p->x + r, p->y + r}, colour);
        list->AddRect({p->x - r, p->y - r}, {p->x + r, p->y + r}, item.state == State::Same ? IM_COL32(0, 0, 0, 200) : IM_COL32(255, 200, 90, 255));
        if (hovered && std::abs(mouse.x - p->x) <= r + 2 && std::abs(mouse.y - p->y) <= r + 2 && far < under_far) {
            under = i;
            under_far = far;
        }
    }

    // The chosen one: its box, what its outputs tell, and the handle to move it by.
    bool on_handle = false;
    if (selected_ && known(*selected_) && *selected_ != 0) {
        const std::size_t i = *selected_;
        const Item item = this->item(i); // A copy: dragged, it is made again.
        const bool there = item.state != State::None && !(item.kind == Kind::Point && !item.placed);
        if (there) {
            box(item, item.state == State::Removed ? IM_COL32(220, 110, 110, 255) : IM_COL32(255, 235, 120, 255), 2.0f);
            for (const auto& [key, value] : edit_of(i).at(place(i)).pairs) {
                if (is_static(i) || !is_output(key, value)) {
                    continue;
                }
                const std::string_view whom = std::string_view(value).substr(0, value.find(','));
                for (std::size_t j = 1; j < items_.size() && !whom.empty(); ++j) {
                    if (j != i && items_[j].state != State::None && items_[j].state != State::Removed && formats::iequals(edit_.value(j, "targetname"), whom) &&
                        !(items_[j].kind == Kind::Point && !items_[j].placed)) {
                        line(glm::vec3(pose(item) * glm::vec4((item.lo + item.hi) / 2.0f, 1)),
                             glm::vec3(pose(items_[j]) * glm::vec4((items_[j].lo + items_[j].hi) / 2.0f, 1)), IM_COL32(255, 120, 220, 200), 1.5f);
                    }
                }
            }
        }
        if (there && editable_ && item.state != State::Removed) {
            const float far = std::max(glm::distance(item.origin, eye_), 16.0f);
            const float length = far * 0.16f;
            const auto centre = on_screen(vp, item.origin, at, size);
            static constexpr ImU32 kAxes[] = {IM_COL32(240, 90, 90, 255), IM_COL32(110, 220, 110, 255), IM_COL32(110, 150, 255, 255)};
            int over = -1;
            std::array<std::optional<ImVec2>, 3> tips;
            for (int a = 0; a < 3 && centre; ++a) {
                glm::vec3 axis(0);
                axis[a] = 1;
                tips[static_cast<std::size_t>(a)] = on_screen(vp, item.origin + axis * length, at, size);
                if (const auto& tip = tips[static_cast<std::size_t>(a)]) {
                    // How near the pointer is to the arrow.
                    const ImVec2 d{tip->x - centre->x, tip->y - centre->y}, m{mouse.x - centre->x, mouse.y - centre->y};
                    const float len2 = d.x * d.x + d.y * d.y;
                    const float t = len2 > 1 ? std::clamp((m.x * d.x + m.y * d.y) / len2, 0.0f, 1.0f) : 0.0f;
                    const float dx = m.x - d.x * t, dy = m.y - d.y * t;
                    if (hovered && t > 0.25f && dx * dx + dy * dy < 49.0f) {
                        over = a;
                    }
                }
            }
            if (centre && hovered && over < 0 && std::abs(mouse.x - centre->x) < 9 && std::abs(mouse.y - centre->y) < 9) {
                over = 3;
            }
            const int lit = grabbed_ >= 0 ? grabbed_ : over;
            for (int a = 0; a < 3 && centre; ++a) {
                if (const auto& tip = tips[static_cast<std::size_t>(a)]) {
                    list->AddLine(*centre, *tip, kAxes[a], lit == a ? 5.0f : 3.0f);
                    list->AddCircleFilled(*tip, lit == a ? 7.0f : 5.0f, kAxes[a]);
                }
            }
            if (centre) {
                list->AddRectFilled({centre->x - 6, centre->y - 6}, {centre->x + 6, centre->y + 6}, lit == 3 ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 235, 120, 255));
            }
            on_handle = over >= 0;
            const Ray ray = ray_at({mouse.x - at.x, mouse.y - at.y}, size);
            // How far along an axis through the origin the pointer's ray comes nearest.
            const auto along = [&](const glm::vec3& origin, int a) {
                glm::vec3 axis(0);
                axis[a] = 1;
                const glm::vec3 w = origin - ray.from;
                const float b = glm::dot(axis, ray.dir), d = glm::dot(axis, w), e = glm::dot(ray.dir, w);
                const float denom = 1 - b * b;
                return denom < 1e-4f ? 0.0f : (b * e - d) / denom;
            };
            const auto on_plane = [&](float z) -> std::optional<glm::vec3> {
                if (std::abs(ray.dir.z) < 1e-3f) {
                    return std::nullopt;
                }
                const float t = (z - ray.from.z) / ray.dir.z;
                return t > 0 && t < 20000 ? std::optional(ray.from + ray.dir * t) : std::nullopt;
            };
            if (over >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                grabbed_ = over;
                grab_origin_ = item.origin;
                grab_moved_ = false;
                if (over < 3) {
                    grab_at_ = along(item.origin, over);
                } else {
                    grab_point_ = on_plane(item.origin.z).value_or(item.origin);
                }
            }
            if (grabbed_ >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                glm::vec3 to = grab_origin_;
                const float step = kSnaps[snap_];
                const auto snapped = [&](float v) { return step > 0 ? std::round(v / step) * step : v; };
                if (grabbed_ < 3) {
                    to[grabbed_] = snapped(grab_origin_[grabbed_] + along(grab_origin_, grabbed_) - grab_at_);
                } else if (const auto p = on_plane(grab_origin_.z)) {
                    to.x = snapped(grab_origin_.x + p->x - grab_point_.x);
                    to.y = snapped(grab_origin_.y + p->y - grab_point_.y);
                }
                if (glm::distance(to, item.origin) > 1e-4f) {
                    set_origin(i, to, grab_moved_);
                    grab_moved_ = true;
                }
            } else {
                grabbed_ = -1;
            }
        }
    }

    // A click: what is under the pointer, the next behind it on another click.
    if (hovered && !on_handle && grabbed_ < 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImVec2 pixel{mouse.x - at.x, mouse.y - at.y};
        std::vector<std::size_t> met = picked(ray_at(pixel, size));
        if (under) {
            std::erase(met, *under);
            met.insert(met.begin(), *under);
        }
        const bool again = std::abs(pixel.x - last_pick_pixel_.x) < 3 && std::abs(pixel.y - last_pick_pixel_.y) < 3 && met == last_pick_ && !met.empty();
        pick_turn_ = again ? (pick_turn_ + 1) % met.size() : 0;
        last_pick_ = met;
        last_pick_pixel_ = pixel;
        select(met.empty() ? std::nullopt : std::optional(met[pick_turn_]));
    }
    if (under && hovered && grabbed_ < 0) {
        ImGui::SetTooltip("%s", items_[*under].label.c_str());
    }
    list->PopClipRect();
}

void MapView::render(rhi::CommandList& commands) {
    if (!scene_ || !target_) {
        return;
    }
    Scene& s = *scene_;
    if (s.states_stale) {
        s.world->set_entity_states(s.states);
        s.states_stale = false;
    }
    s.materials->update({.time = time_});
    s.style_values = s.styles->values(time_);
    s.props->update_lighting(s.style_values);

    const ImVec2 size{static_cast<float>(width_), static_cast<float>(height_)};
    const glm::mat4 v = view(), p = projection(size);
    const std::array<float, 16> vp = array_of(p * v);
    render::WorldDrawSettings world;
    world.fullbright = fullbright_;
    world.camera_position = {eye_.x, eye_.y, eye_.z};
    world.time = time_;
    world.style_values = &s.style_values;
    world.material_params = &s.materials->params();
    world.draw_monitors = false;
    render::PropDrawSettings props;
    props.fullbright = fullbright_;
    props.material_params = &s.materials->params();
    props.eye = {eye_.x, eye_.y, eye_.z};

    const float clear[4] = {0.05f, 0.05f, 0.07f, 1};
    commands.begin_render_target(*target_, clear);
    if (s.sky) {
        s.sky->draw(commands, array_of(p * glm::mat4(glm::mat3(v))));
    }
    s.world->draw_opaque(commands, vp, world);
    s.props->draw_opaque(commands, vp, props);
    s.world->draw_water_surfaces(commands, vp, world);
    // What is seen through, from the back to the front.
    enum Source : std::uint32_t { kWorld, kProps };
    s.order->update({eye_.x, eye_.y, eye_.z});
    s.translucent.clear();
    s.world->collect_translucent(*s.order, world, kWorld, s.translucent);
    s.props->collect_translucent(*s.order, props, kProps, s.translucent);
    render::sort_back_to_front(s.translucent);
    s.world->begin_translucent(commands, vp, world);
    s.props->begin_translucent(commands, vp, props);
    std::uint32_t last = UINT32_MAX;
    for (const render::TranslucentItem& item : s.translucent) {
        const bool rebind = item.source != last;
        last = item.source;
        if (item.source == kWorld) {
            s.world->draw_translucent_item(commands, item.index, rebind);
        } else {
            s.props->draw_translucent_item(commands, item.index, rebind);
        }
    }
    commands.end_render_target();
}

} // namespace openbl::editor
