#include "openbl/render/ui_renderer.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/image_decode.hpp"
#include "openbl/formats/image_read.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/render/texture_upload.hpp"

#include "openbl_ui_ps.h"
#include "openbl_ui_vs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <span>
#include <utility>

namespace openbl::render {

namespace {

// Largest number of quads in one draw (shader data holds 48 bytes each).
constexpr std::size_t kMaxQuads = 4096;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string text_of(const std::optional<std::vector<std::byte>>& data) {
    return data ? std::string(reinterpret_cast<const char*>(data->data()), data->size()) : std::string();
}

} // namespace

float UiFont::line_height() const {
    return static_cast<float>(fnt_.header[4]) * scale_;
}

float UiFont::ascent() const {
    return static_cast<float>(fnt_.header[1]) * scale_;
}

float UiFont::descent() const {
    return static_cast<float>(fnt_.header[2]) * scale_;
}

UiRenderer::UiRenderer(rhi::Device& device, const vfs::GameFileSystem& files) : device_(device), files_(files) {
    rhi::PipelineDesc pd;
    pd.vertex.spirv = openbl_ui_vs;
    pd.pixel.spirv = openbl_ui_ps;
    pd.vertex_stride = 3 * sizeof(float);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0}};
    pd.texture_count = 1;
    pd.push_constant_size = 4 * sizeof(float);
    pd.shader_data = true;
    pd.cull = rhi::CullMode::None;
    pd.depth_test = false;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Alpha;
    alpha_pipeline_ = device.create_pipeline(pd);
    pd.blend = rhi::BlendMode::Additive;
    additive_pipeline_ = device.create_pipeline(pd);
    pd.blend = rhi::BlendMode::Opaque;
    opaque_pipeline_ = device.create_pipeline(pd);
    rhi::SamplerDesc sd;
    sd.address = rhi::AddressMode::Clamp;
    sd.max_anisotropy = 1.0f;
    sampler_ = device.create_sampler(sd);

    std::vector<float> corners;
    std::vector<std::uint32_t> indices;
    corners.reserve(kMaxQuads * 12);
    indices.reserve(kMaxQuads * 6);
    for (std::uint32_t q = 0; q < kMaxQuads; ++q) {
        const auto f = static_cast<float>(q);
        corners.insert(corners.end(), {0, 0, f, 1, 0, f, 1, 1, f, 0, 1, f});
        const std::uint32_t b = q * 4;
        indices.insert(indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    corners_ = device.create_buffer({corners.size() * sizeof(float), rhi::BufferUsage::Vertex},
                                    std::as_bytes(std::span(corners)));
    indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                    std::as_bytes(std::span(indices)));
    const std::uint8_t white[] = {255, 255, 255, 255};
    const std::span<const std::byte> mip = std::as_bytes(std::span(white));
    white_ = device.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm, false}, std::span(&mip, 1));
    load_scheme();
}

UiRenderer::~UiRenderer() = default;

void UiRenderer::load_scheme() {
    const auto doc = formats::parse_keyvalues(text_of(files_.read("resource/trackerscheme.res")));
    for (const auto& root : doc.roots) {
        if (const auto* fonts = root.find("Fonts")) {
            for (const auto& f : fonts->children) {
                const auto* first = f.find("1");
                if (!first) {
                    continue;
                }
                SchemeFont font;
                if (const auto* n = first->find("name")) {
                    font.face = n->value;
                }
                if (const auto* t = first->find("tall")) {
                    font.tall = std::atoi(t->value.c_str());
                }
                if (const auto* w = first->find("weight")) {
                    font.weight = std::atoi(w->value.c_str());
                }
                // vgui's FONTFLAG_* bits, by the keys the scheme uses.
                static constexpr std::pair<const char*, int> kFlags[] = {
                    {"italic", 0x1},     {"underline", 0x2},   {"strikeout", 0x4}, {"symbol", 0x8},
                    {"antialias", 0x10}, {"dropshadow", 0x80}, {"additive", 0x100}, {"outline", 0x200}};
                for (const auto& [key, bit] : kFlags) {
                    if (const auto* v = first->find(key); v && std::atoi(v->value.c_str()) != 0) {
                        font.flags |= bit;
                    }
                }
                scheme_fonts_[lower(f.key)] = font;
            }
        }
        if (const auto* colors = root.find("Colors")) {
            for (const auto& c : colors->children) {
                int r = 255, g = 255, b = 255, a = 0;
                if (!c.is_block && std::sscanf(c.value.c_str(), "%d %d %d %d", &r, &g, &b, &a) >= 3) {
                    // Alpha is opacity where it matters ("Dlg_FillBkg" "0 0 0 175",
                    // "Here we care about the alpha!"); text colours write 0 and
                    // are drawn opaque, so callers decide.
                    scheme_colors_[lower(c.key)] = UiColor::rgba8(r, g, b, a);
                }
            }
        }
    }
}

const std::vector<std::unique_ptr<rhi::Texture>>& UiRenderer::load_frames(const std::string& path) {
    auto [it, inserted] = textures_.try_emplace(path);
    if (!inserted) {
        return it->second;
    }
    try {
        std::optional<formats::VtfTexture> vtf;
        if (auto tth = files_.read(path + ".tth")) {
            const auto ttz = files_.read(path + ".ttz");
            auto assembled =
                formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt);
            vtf = formats::VtfTexture::parse(std::move(assembled.data));
        } else if (auto raw = files_.read(path + ".vtf")) {
            vtf = formats::VtfTexture::parse(std::move(*raw));
        }
        if (vtf) {
            const std::uint32_t frames = std::max<std::uint32_t>(1, vtf->header().frame_count);
            for (std::uint32_t f = 0; f < frames; ++f) {
                it->second.push_back(upload_vtf(device_, *vtf, f));
            }
        }
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "ui texture %s: %s\n", path.c_str(), e.what());
        it->second.clear();
    }
    if (!it->second.empty()) {
        ++stats_.textures;
    } else {
        ++stats_.missing;
    }
    return it->second;
}

const rhi::Texture* UiRenderer::load_texture(const std::string& path) {
    const auto& frames = load_frames(path);
    return frames.empty() ? nullptr : frames.front().get();
}

const rhi::Pipeline& UiRenderer::pipeline(Blend blend) const {
    return blend == Blend::Additive ? *additive_pipeline_ : blend == Blend::Opaque ? *opaque_pipeline_ : *alpha_pipeline_;
}

const rhi::BindGroup& UiRenderer::bind_group(const rhi::Texture* texture, Blend blend) {
    auto& g = bind_groups_[{texture, blend}];
    if (!g) {
        const rhi::Texture* textures[] = {texture};
        g = device_.create_bind_group(pipeline(blend), *sampler_, textures);
    }
    return *g;
}

void UiRenderer::begin(std::uint32_t width, std::uint32_t height, double time) {
    width_ = static_cast<float>(width);
    height_ = static_cast<float>(height);
    opacity_ = 1;
    clip_.reset();
    parts_.clear();
    time_ = time;
    quads_.clear();
    // The caller's own textures drawn last frame: their bind groups go, as
    // such a texture may be gone by now (a model panel's picture, with its
    // map), and one made later at its address (a font's page, loaded when
    // first used) would be drawn with the old one's.
    for (const rhi::Texture* t : borrowed_) {
        for (const Blend blend : {Blend::Alpha, Blend::Additive, Blend::Opaque}) {
            bind_groups_.erase({t, blend});
        }
    }
    borrowed_.clear();
}

void UiRenderer::push_part(const Part& part) {
    Part p = part;
    if (!parts_.empty() && !part.alone) {
        const Part& in = parts_.back();
        p.dx = p.dx * in.scale + in.dx;
        p.dy = p.dy * in.scale + in.dy;
        p.scale *= in.scale;
        p.tint = {p.tint.r * in.tint.r, p.tint.g * in.tint.g, p.tint.b * in.tint.b, p.tint.a * in.tint.a};
        p.hidden = p.hidden || in.hidden;
    }
    parts_.push_back(p);
}

void UiRenderer::push(const rhi::Texture* texture, Blend blend, UiRect rect, UiRect uv,
                      UiColor color, float degrees) {
    if (!parts_.empty()) {
        const Part& p = parts_.back();
        if (p.hidden) {
            return;
        }
        rect = {rect.x * p.scale + p.dx, rect.y * p.scale + p.dy, rect.w * p.scale, rect.h * p.scale};
        color = {color.r * p.tint.r, color.g * p.tint.g, color.b * p.tint.b, color.a * p.tint.a};
        if (blend == Blend::Additive) {
            // Its alpha counts for nothing: fainter is darker.
            color.r *= p.tint.a;
            color.g *= p.tint.a;
            color.b *= p.tint.a;
        }
    }
    if (clip_ && degrees != 0) {
        const float x = rect.x + rect.w / 2, y = rect.y + rect.h / 2;
        if (x < clip_->x || x > clip_->x + clip_->w || y < clip_->y || y > clip_->y + clip_->h) {
            return;
        }
    } else if (clip_) {
        const float x0 = std::max(rect.x, clip_->x), x1 = std::min(rect.x + rect.w, clip_->x + clip_->w);
        const float y0 = std::max(rect.y, clip_->y), y1 = std::min(rect.y + rect.h, clip_->y + clip_->h);
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        uv = {uv.x + uv.w * (x0 - rect.x) / rect.w, uv.y + uv.h * (y0 - rect.y) / rect.h, uv.w * (x1 - x0) / rect.w,
              uv.h * (y1 - y0) / rect.h};
        rect = {x0, y0, x1 - x0, y1 - y0};
    }
    if (blend == Blend::Opaque && opacity_ < 1.0f) {
        blend = Blend::Alpha; // Fading: blended after all (its clear parts show then).
    }
    if (blend == Blend::Additive) {
        // Additive art fades by darkening.
        color.r *= opacity_;
        color.g *= opacity_;
        color.b *= opacity_;
    } else {
        color.a *= opacity_;
    }
    quads_.push_back({texture,
                      blend,
                      {rect.x, rect.y, rect.x + rect.w, rect.y + rect.h, uv.x, uv.y, uv.x + uv.w, uv.y + uv.h, color.r,
                       color.g, color.b, color.a},
                      degrees * 3.14159265f / 180.0f});
}

const UiRenderer::MaterialInfo& UiRenderer::material(std::string_view name) {
    auto it = materials_.find(name);
    if (it == materials_.end()) {
        MaterialInfo info;
        try {
            const std::string vmt = text_of(files_.read("materials/" + lower(name) + ".vmt"));
            if (!vmt.empty()) {
                const auto m = formats::parse_vmt(vmt);
                if (const auto path = m.texture_path("$basetexture")) {
                    for (const auto& frame : load_frames(*path)) {
                        info.frames.push_back(frame.get());
                    }
                    info.texture = info.frames.empty() ? nullptr : info.frames.front();
                    info.path = *path;
                }
                info.blend = m.param("$additive").value_or("0") == "1" ? Blend::Additive
                             : m.param("$translucent").value_or("") == "0" ? Blend::Opaque
                                                                           : Blend::Alpha;
                for (const auto& proxy : m.proxies) {
                    if (formats::iequals(proxy.key, "AnimatedTexture")) {
                        const auto* rate = proxy.find("animatedTextureFrameRate");
                        info.frame_rate = rate ? static_cast<float>(std::atof(rate->value.c_str())) : 15.0f;
                    }
                }
            }
        } catch (const formats::FormatError&) {
        }
        if (!info.texture) {
            // A texture named directly ("hud/crosshairs/...") rather than a material.
            info.path = "materials/" + lower(name);
            info.texture = load_texture(info.path);
        }
        if (info.texture) {
            info.size = {static_cast<float>(info.texture->desc().width), static_cast<float>(info.texture->desc().height)};
        }
        if (const auto swap = swaps_.find(lower(name)); swap != swaps_.end()) {
            if (const rhi::Texture* own = own_texture(swap->second.first, swap->second.second)) {
                info.texture = own;
                info.frames.clear();
                info.own = true;
                if (info.size.first <= 0) {
                    info.size = {static_cast<float>(own->desc().width), static_cast<float>(own->desc().height)};
                }
            }
        }
        it = materials_.emplace(std::string(name), info).first;
    }
    return it->second;
}

void UiRenderer::image(std::string_view name, const UiRect& rect, UiColor tint, const UiRect& uv) {
    const MaterialInfo& m = material(name);
    if (!m.texture) {
        return;
    }
    const rhi::Texture* texture = m.texture;
    if (m.frame_rate > 0 && m.frames.size() > 1) {
        const auto frame = static_cast<std::size_t>(std::max(0.0, time_ * m.frame_rate)) % m.frames.size();
        texture = m.frames[frame];
    }
    push(texture, m.blend, rect, uv, tint);
}

void UiRenderer::image_rotated(std::string_view name, const UiRect& rect, float degrees, UiColor tint) {
    const std::size_t before = quads_.size();
    const auto clip = std::exchange(clip_, std::nullopt); // For what is not turned.
    const float x = rect.x + rect.w / 2, y = rect.y + rect.h / 2;
    if (!clip || (x >= clip->x && x <= clip->x + clip->w && y >= clip->y && y <= clip->y + clip->h)) {
        image(name, rect, tint);
    }
    clip_ = clip;
    if (quads_.size() > before) {
        quads_.back().turn = degrees * 3.14159265f / 180.0f;
    }
}

void UiRenderer::image_turned(std::string_view name, const UiRect& rect, int quarter_turns, UiColor tint) {
    const int turns = (quarter_turns % 4 + 4) % 4;
    if (turns == 0) {
        image(name, rect, tint);
        return;
    }
    const MaterialInfo& m = material(name);
    if (!m.texture || m.path.empty()) {
        return;
    }
    if (m.own) {
        // Turned as it is drawn; its own way up it is as wide as that is tall.
        const float w = turns % 2 ? rect.h : rect.w, h = turns % 2 ? rect.w : rect.h;
        push(m.texture, m.blend, {rect.x + (rect.w - w) / 2, rect.y + (rect.h - h) / 2, w, h}, {0, 0, 1, 1}, tint, 90.0f * static_cast<float>(turns));
        return;
    }
    const auto key = std::make_pair(m.path, turns);
    auto it = turned_.find(key);
    if (it == turned_.end()) {
        // The first frame's largest mip, decoded and turned on the CPU (the
        // quads' texture coordinates cannot swap their axes).
        std::unique_ptr<rhi::Texture> turned;
        try {
            std::optional<formats::VtfTexture> vtf;
            if (auto tth = files_.read(m.path + ".tth")) {
                const auto ttz = files_.read(m.path + ".ttz");
                auto assembled =
                    formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt);
                vtf = formats::VtfTexture::parse(std::move(assembled.data));
            } else if (auto raw = files_.read(m.path + ".vtf")) {
                vtf = formats::VtfTexture::parse(std::move(*raw));
            }
            if (vtf && formats::can_decode_to_rgba8(vtf->header().format)) {
                const std::uint32_t mip = vtf->largest_available_mip();
                const std::uint32_t w = vtf->mip_width(mip), h = vtf->mip_height(mip);
                const auto rgba = formats::decode_to_rgba8(vtf->header().format, vtf->image(mip, 0), w, h);
                const std::uint32_t tw = turns == 2 ? w : h, th = turns == 2 ? h : w;
                std::vector<std::uint8_t> out(rgba.size());
                for (std::uint32_t y = 0; y < h; ++y) {
                    for (std::uint32_t x = 0; x < w; ++x) {
                        // Clockwise: a quarter turn takes (x, y) to (h - 1 - y, x).
                        std::uint32_t tx = x, ty = y;
                        for (int k = 0; k < turns; ++k) {
                            const std::uint32_t height = k % 2 == 0 ? h : w;
                            const std::uint32_t nx = height - 1 - ty, ny = tx;
                            tx = nx;
                            ty = ny;
                        }
                        std::copy_n(&rgba[(y * w + x) * 4], 4, &out[(ty * tw + tx) * 4]);
                    }
                }
                rhi::TextureDesc desc;
                desc.width = tw;
                desc.height = th;
                const std::span<const std::byte> mips[] = {std::as_bytes(std::span(out))};
                turned = device_.create_texture(desc, mips);
            }
        } catch (const formats::FormatError& e) {
            std::fprintf(stderr, "ui texture %s: %s\n", m.path.c_str(), e.what());
        }
        it = turned_.emplace(key, std::move(turned)).first;
    }
    if (it->second) {
        push(it->second.get(), m.blend, rect, {0, 0, 1, 1}, tint);
    }
}

void UiRenderer::image_own(std::size_t mod, std::string_view path, const UiRect& rect, UiColor tint, const UiRect& uv,
                           float degrees) {
    if (const rhi::Texture* texture = own_texture(mod, path)) {
        push(texture, Blend::Alpha, rect, uv, tint, degrees);
    }
}

const rhi::Texture* UiRenderer::own_texture(std::size_t mod, std::string_view path) {
    const auto [it, fresh] = own_.try_emplace({mod, std::string(path)});
    if (fresh) {
        try {
            if (const auto data = files_.read_own(mod, path)) {
                formats::Image image = formats::decode_png(*data);
                // Every mip, as it is often drawn smaller than it is: each
                // texel the mean of four, by how opaque they are, so that a
                // clear one's colour does not show at an edge.
                rhi::TextureDesc desc;
                desc.width = image.width;
                desc.height = image.height;
                std::vector<std::vector<std::uint8_t>> mips;
                mips.push_back(std::move(image.rgba));
                std::uint32_t w = desc.width, h = desc.height;
                while (w > 1 || h > 1) {
                    const std::uint32_t nw = std::max(w / 2, 1u), nh = std::max(h / 2, 1u);
                    const std::vector<std::uint8_t>& from = mips.back();
                    std::vector<std::uint8_t> to(std::size_t{nw} * nh * 4);
                    for (std::uint32_t y = 0; y < nh; ++y) {
                        for (std::uint32_t x = 0; x < nw; ++x) {
                            float sum[4] = {}, plain[3] = {};
                            for (std::uint32_t k = 0; k < 4; ++k) {
                                const std::size_t sx = std::min(x * 2 + k % 2, w - 1), sy = std::min(y * 2 + k / 2, h - 1);
                                const std::uint8_t* t = &from[(sy * w + sx) * 4];
                                for (int c = 0; c < 3; ++c) {
                                    sum[c] += static_cast<float>(t[c]) * static_cast<float>(t[3]);
                                    plain[c] += static_cast<float>(t[c]);
                                }
                                sum[3] += static_cast<float>(t[3]);
                            }
                            std::uint8_t* t = &to[(std::size_t{y} * nw + x) * 4];
                            for (int c = 0; c < 3; ++c) {
                                t[c] = static_cast<std::uint8_t>(std::lround(sum[3] > 0 ? sum[c] / sum[3] : plain[c] / 4));
                            }
                            t[3] = static_cast<std::uint8_t>(std::lround(sum[3] / 4));
                        }
                    }
                    mips.push_back(std::move(to));
                    w = nw;
                    h = nh;
                }
                desc.mip_levels = static_cast<std::uint32_t>(mips.size());
                std::vector<std::span<const std::byte>> texels;
                for (const auto& m : mips) {
                    texels.push_back(std::as_bytes(std::span(m)));
                }
                it->second = device_.create_texture(desc, texels);
                ++stats_.textures;
            }
        } catch (const formats::FormatError& e) {
            std::fprintf(stderr, "ui picture %s: %s\n", it->first.second.c_str(), e.what());
        }
        if (!it->second) {
            ++stats_.missing;
        }
    }
    return it->second.get();
}

void UiRenderer::texture(const rhi::Texture& texture, const UiRect& rect) {
    borrowed_.push_back(&texture);
    push(&texture, Blend::Alpha, rect, {0, 0, 1, 1}, {});
}

std::optional<std::pair<float, float>> UiRenderer::image_size(std::string_view name) {
    const MaterialInfo& m = material(name);
    if (!m.texture) {
        return std::nullopt;
    }
    return m.size;
}

void UiRenderer::fill(const UiRect& rect, UiColor color) {
    push(white_.get(), Blend::Alpha, rect, {0, 0, 1, 1}, color);
}

void UiRenderer::fill_additive(const UiRect& rect, UiColor color) {
    push(white_.get(), Blend::Additive, rect, {0, 0, 1, 1}, color);
}

const UiFont* UiRenderer::font(std::string_view name) {
    // The scheme's sizes are named for the 4:3 modes (640x480 ... 1600x1200);
    // the original takes the one for the tallest of them the screen reaches
    // (at 1280x720, "_800": dialogue measured against footage).
    int bucket = 640;
    for (const auto [w, h] : {std::pair{800, 600}, {1024, 768}, {1280, 1024}, {1600, 1200}}) {
        if (height_ >= static_cast<float>(h)) {
            bucket = w;
        }
    }
    // The mode's size if the scheme has one, else the name's own.
    const std::string key = lower(name) + "_" + std::to_string(bucket);
    return scheme_font(scheme_fonts_.contains(key) ? std::string_view(key) : name);
}

const UiFont* UiRenderer::scheme_font(std::string_view name) {
    const std::string key = lower(name);
    if (const auto it = fonts_.find(key); it != fonts_.end()) {
        return it->second.get();
    }
    auto& slot = fonts_[key];
    if (const auto def = scheme_fonts_.find(key); def != scheme_fonts_.end()) {
        load_font(slot, def->second.face, def->second.tall, def->second.weight, def->second.flags);
    }
    return slot.get();
}

const UiFont* UiRenderer::face(std::string_view face, int tall, int weight) {
    const std::string key = "face:" + lower(face) + "_" + std::to_string(tall) + "_" + std::to_string(weight);
    if (const auto it = fonts_.find(key); it != fonts_.end()) {
        return it->second.get(); // Loaded, or tried (null: none of the face).
    }
    auto& slot = fonts_[key];
    load_font(slot, face, tall, weight);
    return slot.get();
}

const UiFont* UiRenderer::font_file(std::string_view file, float scale) {
    char key[160];
    std::snprintf(key, sizeof(key), "file:%.*s*%.4f", static_cast<int>(std::min<std::size_t>(file.size(), 120)), file.data(), static_cast<double>(scale));
    if (const auto it = fonts_.find(key); it != fonts_.end()) {
        return it->second.get();
    }
    auto& slot = fonts_[key];
    read_font(slot, std::string(file), scale);
    return slot.get();
}

void UiRenderer::load_font(std::unique_ptr<UiFont>& slot, std::string_view face_name, int wanted, int weight,
                           int flags) {
    std::string face = lower(face_name);
    std::replace(face.begin(), face.end(), ' ', '_');
    // The file of that face, weight and size; or the nearest size there is,
    // within 4. Past that (a screen taller than the largest file was made
    // for), the nearest file of the face, drawn scaled to the size asked for.
    for (int delta = 0; delta <= 64 && !slot; ++delta) {
        for (const int tall : {wanted - delta, wanted + delta}) {
            if (tall < 1) {
                continue;
            }
            char file[128];
            std::snprintf(file, sizeof(file), "%s_%02d_%03d_%03d", face.c_str(), tall, weight, flags);
            if (!slot) { // Without its pages: the next nearest size, rather than blank text.
                read_font(slot, file, delta > 4 ? static_cast<float>(wanted) / static_cast<float>(tall) : 1.0f);
            }
        }
    }
}

// The face of `font` at the size it has when drawn `scale` as large, so that
// text in a part a mod has resized is as sharp as other text; null if there is
// none.
const UiFont* UiRenderer::fitted(const UiFont& font, float scale) {
    // "face_18_500_000": its height, weight and flags.
    std::size_t at = font.file_.size();
    int part[3] = {};
    for (int i = 2; i >= 0; --i) {
        at = at == 0 ? std::string::npos : font.file_.rfind('_', at - 1);
        if (at == std::string::npos) {
            return nullptr;
        }
        part[i] = std::atoi(font.file_.c_str() + at + 1);
    }
    const int tall = std::max(static_cast<int>(std::lround(static_cast<float>(part[0]) * font.scale() * scale)), 1);
    const std::string key = "fitted:" + font.file_ + "*" + std::to_string(tall);
    if (const auto it = fonts_.find(key); it != fonts_.end()) {
        return it->second.get();
    }
    auto& slot = fonts_[key];
    load_font(slot, font.file_.substr(0, at), tall, part[1], part[2]);
    return slot.get();
}

void UiRenderer::read_font(std::unique_ptr<UiFont>& slot, const std::string& file, float scale) {
    const auto data = files_.read("materials/fonts/" + file + ".fnt");
    if (!data) {
        return;
    }
    try {
        auto f = std::make_unique<UiFont>();
        f->file_ = file;
        f->scale_ = scale;
        f->fnt_ = formats::parse_fnt(*data);
        // A page is a material, which may draw another font's texture: the
        // Unofficial Patch's sizes for tall screens reuse those of its smaller
        // ones (docs/formats/fonts.md).
        for (std::size_t p = 0; p < f->fnt_.pages.size(); ++p) {
            f->pages_.push_back(material("fonts/" + file + "-page" + std::to_string(p)).texture);
        }
        if (std::ranges::all_of(f->pages_, [](const rhi::Texture* t) { return !t; })) {
            std::fprintf(stderr, "font %s: no page textures\n", file.c_str());
            return;
        }
        slot = std::move(f);
        ++stats_.fonts;
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "font %s: %s\n", file.c_str(), e.what());
    }
}

namespace {

// Glyph advance: the glyph's A, B and C widths, as Windows' fonts have them
// (vguimatsurface.dll 0x100166b0): its left bearing, its pixel width and its
// right bearing. A space is its placeholder glyph's (docs/formats/fonts.md).
float advance(const UiFont& font, const formats::FntFile& fnt, unsigned char c) {
    const formats::FntGlyph* g = fnt.glyph_for(c);
    return g ? static_cast<float>(g->advance()) * font.scale() : 0.0f;
}

} // namespace

float UiRenderer::text(const UiFont& font, float x, float y, std::string_view text, UiColor color) {
    float pen = std::round(x);
    const float baseline = std::round(y);
    if (!parts_.empty() && parts_.back().scale != 1) {
        if (const UiFont* fit = parts_.back().hidden ? nullptr : fitted(font, parts_.back().scale)) {
            // Each letter where it would be, but the smaller or larger font's,
            // on whole pixels; push() makes them the part's again.
            const Part p = parts_.back();
            const float s = fit->scale(), foot = std::round(baseline * p.scale + p.dy);
            for (const char ch : text) {
                const auto c = static_cast<unsigned char>(ch);
                const formats::FntGlyph* g = fit->fnt_.glyph_for(c);
                if (c != ' ' && g && g->page >= 0 && static_cast<std::size_t>(g->page) < fit->pages_.size() &&
                    fit->pages_[static_cast<std::size_t>(g->page)]) {
                    const float left = std::round(pen * p.scale + p.dx + static_cast<float>(g->left_bearing()) * s);
                    const float top = foot + std::round(static_cast<float>(g->y_offset) * s);
                    const float h = std::round(static_cast<float>(g->y_bottom - g->y_offset) * s);
                    push(fit->pages_[static_cast<std::size_t>(g->page)], Blend::Alpha,
                         {(left - p.dx) / p.scale, (top - p.dy) / p.scale, static_cast<float>(g->width) * s / p.scale, h / p.scale},
                         {g->uv[0], g->uv[1], g->uv[2] - g->uv[0], g->uv[3] - g->uv[1]}, color);
                }
                pen += advance(font, font.fnt_, c);
            }
            return pen - std::round(x);
        }
    }
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        const formats::FntGlyph* g = font.fnt_.glyph_for(c);
        if (c != ' ' && g && g->page >= 0 && static_cast<std::size_t>(g->page) < font.pages_.size() &&
            font.pages_[static_cast<std::size_t>(g->page)]) {
            const float s = font.scale();
            // From the glyph's own top and bottom, not its share of the page:
            // the page may be a smaller font's (docs/formats/fonts.md).
            const float h = std::round(static_cast<float>(g->y_bottom - g->y_offset) * s);
            push(font.pages_[static_cast<std::size_t>(g->page)], Blend::Alpha,
                 {pen + std::round(static_cast<float>(g->left_bearing()) * s),
                  baseline + std::round(static_cast<float>(g->y_offset) * s), static_cast<float>(g->width) * s, h},
                 {g->uv[0], g->uv[1], g->uv[2] - g->uv[0], g->uv[3] - g->uv[1]}, color);
        }
        pen += advance(font, font.fnt_, c);
    }
    return pen - std::round(x);
}

float UiRenderer::text_width(const UiFont& font, std::string_view text) const {
    float w = 0;
    for (const char ch : text) {
        w += advance(font, font.fnt_, static_cast<unsigned char>(ch));
    }
    return w;
}

std::vector<std::string> UiRenderer::wrap(const UiFont& font, std::string_view text, float width) const {
    std::vector<std::string> lines;
    std::string line;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find(' ', at);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view word = text.substr(at, end - at);
        const std::string candidate = line.empty() ? std::string(word) : line + " " + std::string(word);
        if (!line.empty() && text_width(font, candidate) > width) {
            lines.push_back(line);
            line = std::string(word);
        } else {
            line = candidate;
        }
        at = end + 1;
    }
    if (!line.empty() || lines.empty()) {
        lines.push_back(line);
    }
    return lines;
}

std::optional<UiColor> UiRenderer::scheme_color(std::string_view name) const {
    const auto it = scheme_colors_.find(lower(name));
    return it == scheme_colors_.end() ? std::nullopt : std::optional<UiColor>(it->second);
}

void UiRenderer::draw(rhi::CommandList& cmd) {
    stats_.quads = quads_.size();
    stats_.draws = 0;
    if (quads_.empty()) {
        return;
    }
    float turn = 0;
    std::vector<float> data;
    const rhi::Pipeline* bound = nullptr;
    // Runs of quads with the same texture and blending, in order.
    for (std::size_t start = 0; start < quads_.size();) {
        std::size_t end = start + 1;
        while (end < quads_.size() && end - start < kMaxQuads && quads_[end].texture == quads_[start].texture &&
               quads_[end].blend == quads_[start].blend && quads_[end].turn == quads_[start].turn) {
            ++end;
        }
        const rhi::Pipeline& pipeline = this->pipeline(quads_[start].blend);
        const bool changed = bound != &pipeline;
        if (changed) {
            cmd.set_pipeline(pipeline);
            cmd.set_vertex_buffer(*corners_);
            cmd.set_index_buffer(*indices_);
            bound = &pipeline;
        }
        if (changed || quads_[start].turn != turn) {
            turn = quads_[start].turn;
            const float screen[4] = {2.0f / width_, 2.0f / height_, std::sin(turn), 1.0f - std::cos(turn)};
            cmd.push_constants(screen, sizeof(screen));
        }
        cmd.set_bind_group(bind_group(quads_[start].texture, quads_[start].blend));
        data.clear();
        for (std::size_t q = start; q < end; ++q) {
            data.insert(data.end(), std::begin(quads_[q].data), std::end(quads_[q].data));
        }
        cmd.set_shader_data(data.data(), data.size() * sizeof(float));
        cmd.draw_indexed(static_cast<std::uint32_t>((end - start) * 6), 0);
        ++stats_.draws;
        start = end;
    }
}

} // namespace openbl::render
