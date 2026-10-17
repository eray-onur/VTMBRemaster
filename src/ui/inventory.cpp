#include "openbl/ui/inventory.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

const UiColor kTitle = UiColor::rgba8(238, 228, 196);
const UiColor kText = UiColor::rgba8(236, 236, 236);
const UiColor kButtonOn = UiColor::rgba8(236, 236, 236);
const UiColor kButtonOff = UiColor::rgba8(120, 120, 120);
const UiColor kSelected = UiColor::rgba8(200, 0, 0, 230); // The selected tile's fill.

// The categories in the original's order: an item's type (the first word
// of its item_type) and the category's icon.
constexpr std::pair<const char*, const char*> kCategories[] = {
    {"weapon_melee", "meleeweapons"}, {"weapon_firearm", "rangedweapons"}, {"weapon_thrown", "thrownweapons"},
    {"armor", "armors"},              {"generic", "generalinven"},         {"bloodpack", "generalinven"},
};

// At 1280x720: the category icon and its arrows; the tiles' column; the
// middle panel (infowindow's art, 27..480 x 0..981 of 512x1024, onto
// 447..829 x 48..627); its picture, name and text; the three buttons.
constexpr UiRect kIcon{96, 0, 96, 90};
constexpr UiRect kLeft{40, 15, 55, 55}, kRight{193, 15, 55, 55};
constexpr float kTileX = 92, kTileW = 105, kTileTop = 88, kTileGap = 4;
constexpr UiRect kPanel{424.3f, 48, 430.8f, 603.8f};
constexpr UiRect kPicture{460, 95, 355, 165};
constexpr float kTextX = 468, kTitleBaseline = 303, kTextBaseline = 360, kLineStep = 21, kTextWidth = 335;
constexpr UiRect kButtons[] = {{445, 642, 123, 50}, {579, 642, 123, 50}, {713, 642, 123, 50}};

std::string first_word(std::string_view s) {
    const auto space = s.find(' ');
    return std::string(s.substr(0, space));
}

} // namespace

const render::UiFont* Inventory::font(std::string_view face, int tall_at_720) const {
    return ui_.face(face, static_cast<int>(std::lround(tall_at_720 * ui_.height() / 720.0f)));
}

std::vector<Inventory::Category> Inventory::categories(const sim::Character& character) {
    std::vector<Category> out;
    for (const auto& [type, icon] : kCategories) {
        Category c{icon, {}};
        for (const auto& [item, count] : character.items) {
            const auto def = character.rules().item_defs.find(item);
            if (count > 0 && def != character.rules().item_defs.end() && first_word(def->second.type) == type) {
                c.items.push_back(item);
            }
        }
        if (c.items.empty()) {
            continue;
        }
        // Bloodpacks join the general items.
        if (!out.empty() && out.back().icon == c.icon) {
            out.back().items.insert(out.back().items.end(), c.items.begin(), c.items.end());
        } else {
            out.push_back(std::move(c));
        }
    }
    return out;
}

std::string Inventory::sprite(const sim::Character& character, const formats::ItemDef& item, bool selected) const {
    std::string file = selected || item.sprite_unselected.empty() ? item.sprite : item.sprite_unselected;
    std::replace(file.begin(), file.end(), '\\', '/');
    std::string lower = file;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (const auto at = lower.find("armors/brujahf/brujah_f"); at != std::string::npos) {
        std::string clan(sim::clan_name(character.current("Clan")));
        std::transform(clan.begin(), clan.end(), clan.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const char sex = character.male() ? 'm' : 'f';
        lower.replace(at, 23, "armors/" + clan + sex + "/" + clan + "_" + sex);
    }
    return lower;
}

bool Inventory::click(const sim::Character& character, float x, float y) {
    const auto cats = categories(character);
    const auto in = [&](const UiRect& r) { return x >= X(r.x) && x <= X(r.x + r.w) && y >= Y(r.y) && y <= Y(r.y + r.h); };
    if (!cats.empty() && in(kLeft)) {
        category_ = (category_ + cats.size() - 1) % cats.size();
        selected_ = 0;
    } else if (!cats.empty() && in(kRight)) {
        category_ = (category_ + 1) % cats.size();
        selected_ = 0;
    } else if (in(kButtons[2])) {
        return true;
    } else if (x >= X(kTileX) && x <= X(kTileX + kTileW)) {
        for (std::size_t i = 0; i < tiles_.size(); ++i) {
            if (y >= tiles_[i].first && y <= tiles_[i].second) {
                selected_ = i;
            }
        }
    }
    return false;
}

void Inventory::draw(const sim::Character& character) {
    const auto cats = categories(character);
    tiles_.clear();
    if (cats.empty()) {
        return;
    }
    category_ = std::min(category_, cats.size() - 1);
    const Category& cat = cats[category_];
    selected_ = std::min(selected_, cat.items.size() - 1);
    const auto rect = [&](const UiRect& r) { return UiRect{X(r.x), Y(r.y), X(r.w), Y(r.h)}; };

    // The category and its arrows (barter's cycle buttons; lit red under the mouse).
    const auto over = [&](const UiRect& r) {
        return mouse_.first >= X(r.x) && mouse_.first <= X(r.x + r.w) && mouse_.second >= Y(r.y) &&
               mouse_.second <= Y(r.y + r.h);
    };
    ui_.image(over(kLeft) ? "hud/barter_loot/bart_catcycle_l_dwn" : "hud/barter_loot/bart_catcycle_l_up", rect(kLeft));
    ui_.image(over(kRight) ? "hud/barter_loot/bart_catcycle_r_dwn" : "hud/barter_loot/bart_catcycle_r_up", rect(kRight));
    ui_.image("hud/catagory_icons/" + cat.icon, rect(kIcon));

    // Its items, top down: the selected one on red in the selection frame.
    float y = kTileTop;
    for (std::size_t i = 0; i < cat.items.size(); ++i) {
        const formats::ItemDef& def = character.rules().item_defs.at(cat.items[i]);
        const bool selected = i == selected_;
        const std::string art = sprite(character, def, selected);
        const auto size = ui_.image_size(art);
        const float tw = size ? size->first : 128, th = size ? size->second : 64;
        // The art's used part: 100 wide; the sprite's height, or all of it
        // for the taller armor pictures.
        const float uw = std::min(def.sprite_width, tw);
        const float uh = th > 64 ? th : std::min(def.sprite_height, th);
        const float h = kTileW * uh / uw;
        const UiRect tile{kTileX, y, kTileW, h};
        if (selected) {
            ui_.fill(rect(tile), kSelected);
        }
        ui_.image(art, rect(tile), {}, {0, 0, uw / tw, uh / th});
        if (selected) {
            ui_.image("hud/selectionframe", rect({tile.x - 6, tile.y - 6, tile.w + 12, tile.h + 12}), {},
                      {0, 55.0f / 256, 191.0f / 256, 127.0f / 256});
        }
        tiles_.emplace_back(Y(y), Y(y + h));
        y += h + kTileGap + (selected ? 6 : 0);
    }

    // The selected item.
    const std::string& item = cat.items[selected_];
    const formats::ItemDef& def = character.rules().item_defs.at(item);
    ui_.image("hud/infowindow", rect(kPanel));
    {
        // Its picture: the original turns its info model here; until that
        // is drawn, its tile art, as large as fits.
        const std::string art = sprite(character, def, false);
        const auto size = ui_.image_size(art);
        const float tw = size ? size->first : 128, th = size ? size->second : 64;
        const float uw = std::min(def.sprite_width, tw);
        const float uh = th > 64 ? th : std::min(def.sprite_height, th);
        const float k = std::min(kPicture.w / uw, kPicture.h / uh);
        ui_.image(art, rect({kPicture.x + (kPicture.w - uw * k) * 0.5f, kPicture.y + (kPicture.h - uh * k) * 0.5f, uw * k, uh * k}),
                  {}, {0, 0, uw / tw, uh / th});
    }
    if (const render::UiFont* f = font("Vamp_MainFont", 26)) {
        ui_.text(*f, X(kTextX), Y(kTitleBaseline), def.print_name, kTitle);
    }
    if (const render::UiFont* f = font("Vamp_Plain", 20)) {
        float ty = kTextBaseline;
        for (const std::string& line : ui_.wrap(*f, def.description, X(kTextWidth))) {
            ui_.text(*f, X(kTextX), Y(ty), line, kText);
            ty += kLineStep;
        }
    }

    // Equip (weapons; the armor worn cannot be), Drop (if it can be), Exit.
    const std::string type = first_word(def.type);
    const bool equips = type.starts_with("weapon_");
    const std::pair<std::string, bool> labels[] = {
        {equips ? "Equip" : "Can't Equip", equips}, {def.droppable ? "Drop" : "Can't drop", def.droppable}, {"Exit", true}};
    const render::UiFont* small = font("Vamp_Small", 14);
    for (std::size_t b = 0; b < 3; ++b) {
        // The button art (charactermaintenance's: 61..192 x 33..98 of 256x128).
        const UiRect& r = kButtons[b];
        ui_.image("interface/charactermaintenance/buttonmid",
                  rect({r.x - 61 * r.w / 132, r.y - 33 * r.h / 66, 256 * r.w / 132, 128 * r.h / 66}));
        if (small) {
            const auto& [text, on] = labels[b];
            ui_.text(*small, std::round(X(r.x + r.w * 0.5f) - ui_.text_width(*small, text) * 0.5f), Y(r.y + 30), text,
                     on ? kButtonOn : kButtonOff);
        }
    }
}

} // namespace openbl::ui
