#include "openbl/game/interface_assets.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace openbl::game {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = c == ' ' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// The faces by what they are for, so that a mod need not know the files.
std::string_view face_named(std::string_view name) {
    static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
        {"text", "vamp_dialog_base"}, {"title", "vamp_mainfont"}, {"small", "vamp_small"},
        {"plain", "tahoma"},          {"digits", "vamp_lcd"},     {"hand", "vamp_handwriting1"}};
    for (const auto& [word, face] : kNames) {
        if (word == name) {
            return face;
        }
    }
    return name;
}

} // namespace

float InterfaceAssets::Font::width(std::string_view text) const {
    float w = 0;
    for (const char c : text) {
        if (const formats::FntGlyph* g = glyphs->glyph_for(static_cast<unsigned char>(c))) {
            w += static_cast<float>(g->advance()) * scale;
        }
    }
    return w;
}

void InterfaceAssets::list_faces() {
    listed_ = true;
    // <face>_<height>_<weight>_<flags>.fnt. Of a face's weights, the one with
    // the most heights; never one underlined where there is one that is not.
    std::map<std::string, std::map<std::pair<int, int>, Face>> found;
    for (const std::string& path : files_.list_files()) {
        if (!path.starts_with("materials/fonts/") || !path.ends_with(".fnt")) {
            continue;
        }
        const std::string file = path.substr(16, path.size() - 20);
        std::size_t cut[3];
        std::size_t at = file.size();
        bool good = true;
        for (std::size_t& c : cut) {
            c = at == 0 ? std::string::npos : file.rfind('_', at - 1);
            good = good && c != std::string::npos;
            at = good ? c : 0;
        }
        if (!good) {
            continue;
        }
        const int tall = std::atoi(file.c_str() + cut[2] + 1);
        if (tall > 0) {
            found[file.substr(0, cut[2])][{std::atoi(file.c_str() + cut[0] + 1), std::atoi(file.c_str() + cut[1] + 1)}]
                .files.emplace(tall, file);
        }
    }
    for (auto& [face, kinds] : found) {
        const int least = kinds.begin()->first.first; // The flags: 0, 2 underlined, 8 a symbol font.
        const auto best = std::max_element(kinds.begin(), kinds.end(), [&](const auto& a, const auto& b) {
            const auto rank = [&](const auto& k) { return k.first.first == least ? k.second.files.size() : std::size_t{0}; };
            return rank(a) < rank(b);
        });
        faces_.emplace(face, std::move(best->second));
    }
}

const InterfaceAssets::Font* InterfaceAssets::font(std::string_view name, float tall) {
    if (!listed_) {
        list_faces();
    }
    const std::string face(face_named(lower(name)));
    const int wanted = std::clamp(static_cast<int>(std::lround(tall)), 4, 1000);
    const auto [slot, fresh] = fonts_.try_emplace({face, wanted});
    if (!fresh) {
        return slot->second.get();
    }
    const auto it = faces_.find(face);
    if (it == faces_.end() || it->second.files.empty()) {
        return nullptr;
    }
    const auto& files = it->second.files;
    auto pick = files.lower_bound(wanted); // The next larger.
    if (pick == files.end()) {
        --pick;
    }
    if (pick != files.begin()) {
        if (const auto below = std::prev(pick); pick->first > wanted && wanted - below->first < pick->first - wanted &&
                                                static_cast<float>(below->first) >= 0.93f * static_cast<float>(wanted)) {
            pick = below;
        }
    }
    auto& glyphs = read_[pick->second];
    if (!glyphs) {
        try {
            if (const auto data = files_.read("materials/fonts/" + pick->second + ".fnt")) {
                glyphs = std::make_shared<const formats::FntFile>(formats::parse_fnt(*data));
            }
        } catch (const formats::FormatError&) {
        }
        if (!glyphs) {
            return nullptr;
        }
    }
    auto f = std::make_unique<Font>();
    f->file = pick->second;
    f->glyphs = glyphs;
    const float ratio = static_cast<float>(wanted) / static_cast<float>(pick->first);
    f->scale = ratio > 0.93f && ratio < 1.075f ? 1.0f : ratio;
    f->ascent = static_cast<float>(glyphs->header[1]) * f->scale;
    f->line = static_cast<float>(std::max(glyphs->header[1] + glyphs->header[2], glyphs->header[4])) * f->scale;
    slot->second = std::move(f);
    return slot->second.get();
}

const InterfaceAssets::Picture* InterfaceAssets::picture(std::size_t mod, std::string_view name) {
    const auto [slot, fresh] = pictures_.try_emplace({mod, lower(name)});
    if (!fresh) {
        return slot->second.get();
    }
    const std::string wanted = slot->first.second;
    auto p = std::make_unique<Picture>();
    p->name = wanted;
    if (wanted.ends_with(".png")) {
        const auto data = files_.read_own(mod, std::string(kModPictures) + wanted);
        if (!data || data->size() < 24 || std::memcmp(data->data(), "\x89PNG\r\n\x1a\n", 8) != 0) {
            return nullptr;
        }
        // Kinds the game does not read (formats::decode_png): 16 bits a
        // channel, colours from a list, grey with alpha, interlaced.
        const auto byte = [&](std::size_t at) { return data->size() > at ? std::to_integer<int>((*data)[at]) : -1; };
        if (byte(24) != 8 || byte(25) == 3 || byte(25) == 4 || byte(28) != 0) {
            return nullptr;
        }
        const auto number = [&](std::size_t at) {
            float v = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                v = v * 256.0f + static_cast<float>(std::to_integer<int>((*data)[at + i]));
            }
            return v;
        };
        p->mod = mod;
        p->width = number(16);
        p->height = number(20);
    } else {
        // As render::UiRenderer finds one: a material, or a texture named directly.
        std::string path = "materials/" + wanted;
        try {
            if (const auto vmt = files_.read(path + ".vmt")) {
                const auto m = formats::parse_vmt(std::string_view(reinterpret_cast<const char*>(vmt->data()), vmt->size()));
                path = m.texture_path("$basetexture").value_or(path);
            }
            std::optional<formats::VtfTexture> vtf;
            if (const auto tth = files_.read(path + ".tth")) {
                vtf = formats::VtfTexture::parse(std::move(formats::assemble_vtf(*tth, std::nullopt).data));
            } else if (auto raw = files_.read(path + ".vtf")) {
                vtf = formats::VtfTexture::parse(std::move(*raw));
            }
            if (!vtf) {
                return nullptr;
            }
            p->width = static_cast<float>(vtf->header().width);
            p->height = static_cast<float>(vtf->header().height);
        } catch (const formats::FormatError&) {
            return nullptr;
        }
    }
    if (p->width <= 0 || p->height <= 0) {
        return nullptr;
    }
    slot->second = std::move(p);
    return slot->second.get();
}

} // namespace openbl::game
