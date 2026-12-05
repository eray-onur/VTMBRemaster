#include "openbl/ui/inventory.hpp"

#include "openbl/sim/feeding.hpp"

#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/barter.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

const UiColor kTitle = UiColor::rgba8(238, 228, 196);
const UiColor kText = UiColor::rgba8(236, 236, 236);
const UiColor kMoney = UiColor::rgba8(250, 224, 40); // "Current Money: $99999".
const UiColor kButtonOn = UiColor::rgba8(236, 236, 236);
const UiColor kButtonOff = UiColor::rgba8(120, 120, 120);
const UiColor kSelected = UiColor::rgba8(200, 0, 0, 230); // The selected tile's fill.

// The categories in the original's order: an item's type (the first word
// of its item_type) and the category's icon.
constexpr std::pair<const char*, const char*> kCategories[] = {
    {"weapon_melee", "meleeweapons"}, {"weapon_firearm", "rangedweapons"}, {"weapon_thrown", "thrownweapons"},
    {"armor", "armors"},              {"generic", "generalinven"},         {"bloodpack", "generalinven"},
};

// At 1280x720: the category icon and its arrows; the tiles' column (the
// vendor's mirrored on the right, under the cash register and its own
// picture); the middle panel (infowindow's art, 27..480 x 0..981 of
// 512x1024, onto 447..829 x 48..627); its picture, name and text; the
// three buttons; the money carried, at the top.
constexpr UiRect kIcon{96, 0, 96, 90};
constexpr UiRect kLeft{40, 15, 55, 55}, kRight{193, 15, 55, 55};
constexpr float kTileX = 92, kVendorTileX = 1093, kTileW = 105, kTileTop = 88, kTileGap = 4;
constexpr UiRect kVendorIcon{1093, 0, 96, 90}, kVendorImage{1186, 50, 58, 58};
constexpr UiRect kPanel{424.3f, 48, 430.8f, 603.8f};
constexpr UiRect kPicture{460, 95, 355, 165};
constexpr float kTextX = 468, kTitleBaseline = 303, kTextBaseline = 360, kLineStep = 21, kTextWidth = 335;
constexpr UiRect kButtons[] = {{445, 642, 123, 50}, {579, 642, 123, 50}, {713, 642, 123, 50}};
constexpr float kMoneyX = 642, kMoneyBaseline = 25;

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

void Inventory::open_loot(sim::World& world, sim::EntityId container) {
    shop_.reset();
    loot_world_ = &world;
    loot_ = container;
    const auto* items = other();
    vendor_side_ = items && !items->empty();
    vendor_selected_ = 0;
}

const std::vector<std::string>* Inventory::other() const {
    if (shop_) {
        return &shop_->items;
    }
    if (loot_world_) {
        const sim::Entity* e = loot_world_->entity(loot_);
        return e ? e->contents() : nullptr;
    }
    return nullptr;
}

void Inventory::open_shop(const formats::Vendor& vendor, int stage, int vendor_state) {
    close_loot();
    shop_ = Shop{vendor.image, game::stock(vendor, stage, vendor_state)};
    vendor_side_ = !shop_->items.empty();
    vendor_selected_ = 0;
}

std::pair<std::string, bool> Inventory::action(const sim::Character& character, const formats::ItemDef& item) {
    // UIBarterActionStrs: Equip / Can't Equip (7, 8), Use / Can't Use (11, 12).
    const std::string type = first_word(item.type);
    if (type == "bloodpack") {
        const bool on = sim::can_drink_blood_pack(character);
        return {on ? "Use" : "Can't Use", on};
    }
    // (The armour worn is worn already.)
    const bool worn = type == "armor" && item.armor_index >= 0 && !character.armor().empty() &&
                      character.rules().item_defs.contains(character.armor()) &&
                      &character.rules().item_defs.at(character.armor()) == &item;
    const bool equips = (type.starts_with("weapon_") || type == "armor") && !worn;
    return {equips ? "Equip" : "Can't Equip", equips};
}

std::string Inventory::sprite(const sim::Character& character, const formats::ItemDef& item, bool selected) {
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

std::optional<std::pair<std::string, bool>> Inventory::selection(const sim::Character& character) const {
    if (const auto* items = other(); items && vendor_side_ && vendor_selected_ < items->size()) {
        return std::pair{(*items)[vendor_selected_], true};
    }
    const auto cats = categories(character);
    if (cats.empty()) {
        return std::nullopt;
    }
    const Category& cat = cats[std::min(category_, cats.size() - 1)];
    return std::pair{cat.items[std::min(selected_, cat.items.size() - 1)], false};
}

bool Inventory::click(sim::Character& character, float x, float y) {
    const auto cats = categories(character);
    const auto in = [&](const UiRect& r) { return x >= X(r.x) && x <= X(r.x + r.w) && y >= Y(r.y) && y <= Y(r.y + r.h); };
    if (!cats.empty() && in(kLeft)) {
        category_ = (category_ + cats.size() - 1) % cats.size();
        selected_ = 0;
        vendor_side_ = false;
    } else if (!cats.empty() && in(kRight)) {
        category_ = (category_ + 1) % cats.size();
        selected_ = 0;
        vendor_side_ = false;
    } else if (in(kButtons[2])) {
        return true;
    } else if (in(kButtons[0]) && loot_world_) {
        // Take what the container's column has selected, or give ours.
        const auto picked = selection(character);
        sim::Entity* box = loot_world_->entity(loot_);
        const sim::Player* me = loot_world_->player();
        if (picked && box && me) {
            if (picked->second) {
                box->take_item(*loot_world_, vendor_selected_, me->id());
            } else {
                const auto def = character.rules().item_defs.find(picked->first);
                if (def != character.rules().item_defs.end() && def->second.droppable) {
                    box->give_item(*loot_world_, picked->first, me->id());
                }
            }
        }
    } else if ((in(kButtons[0]) || in(kButtons[1])) && !shop_ && !loot_world_) {
        // The item's own action (Equip, Use) or Drop, when it can.
        if (const auto picked = selection(character)) {
            const auto def = character.rules().item_defs.find(picked->first);
            if (def != character.rules().item_defs.end()) {
                if (in(kButtons[1])) {
                    if (def->second.droppable) {
                        request_ = std::pair{Request::Drop, picked->first};
                    }
                } else if (const auto [label, on] = action(character, def->second); on) {
                    request_ = std::pair{label == "Use" ? Request::Use : Request::Equip, picked->first};
                }
            }
        }
    } else if (in(kButtons[0]) && shop_) {
        // Buy what the vendor's column has selected, or sell ours.
        const auto picked = selection(character);
        const auto def = picked ? character.rules().item_defs.find(picked->first) : character.rules().item_defs.end();
        if (def != character.rules().item_defs.end()) {
            if (picked->second) {
                const int price = game::buy_price(character, def->second);
                if (character.money >= price) {
                    character.money -= price;
                    ++character.items[picked->first];
                }
            } else if (def->second.droppable) {
                character.money += game::sell_price(character, def->second);
                if (--character.items[picked->first] <= 0) {
                    character.items.erase(picked->first);
                }
            }
        }
    } else if (x >= X(kTileX) && x <= X(kTileX + kTileW)) {
        for (std::size_t i = 0; i < tiles_.size(); ++i) {
            if (y >= tiles_[i].first && y <= tiles_[i].second) {
                selected_ = i;
                vendor_side_ = false;
            }
        }
    } else if (other() && x >= X(kVendorTileX) && x <= X(kVendorTileX + kTileW)) {
        for (std::size_t i = 0; i < vendor_tiles_.size(); ++i) {
            if (y >= vendor_tiles_[i].first && y <= vendor_tiles_[i].second) {
                vendor_selected_ = i;
                vendor_side_ = true;
            }
        }
    }
    return false;
}

std::vector<std::pair<float, float>> Inventory::column(const sim::Character& character,
                                                       const std::vector<std::string>& items, float x,
                                                       std::optional<std::size_t> selected) {
    const auto rect = [&](const UiRect& r) { return UiRect{X(r.x), Y(r.y), X(r.w), Y(r.h)}; };
    std::vector<std::pair<float, float>> spans;
    float y = kTileTop;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto found = character.rules().item_defs.find(items[i]);
        if (found == character.rules().item_defs.end()) {
            spans.emplace_back(Y(y), Y(y));
            continue;
        }
        const formats::ItemDef& def = found->second;
        const bool on = selected && *selected == i;
        const std::string art = sprite(character, def, on);
        const auto size = ui_.image_size(art);
        const float tw = size ? size->first : 128, th = size ? size->second : 64;
        // The art's used part: 100 wide; the sprite's height, or all of it
        // for the taller armor pictures.
        const float uw = std::min(def.sprite_width, tw);
        const float uh = th > 64 ? th : std::min(def.sprite_height, th);
        const float h = kTileW * uh / uw;
        const UiRect tile{x, y, kTileW, h};
        if (on) {
            ui_.fill(rect(tile), kSelected);
        }
        ui_.image(art, rect(tile), {}, {0, 0, uw / tw, uh / th});
        if (on) {
            ui_.image("hud/selectionframe", rect({tile.x - 6, tile.y - 6, tile.w + 12, tile.h + 12}), {},
                      {0, 55.0f / 256, 191.0f / 256, 127.0f / 256});
        }
        spans.emplace_back(Y(y), Y(y + h));
        y += h + kTileGap + (on ? 6 : 0);
    }
    return spans;
}

void Inventory::draw(const sim::Character& character) {
    const auto cats = categories(character);
    const auto rect = [&](const UiRect& r) { return UiRect{X(r.x), Y(r.y), X(r.w), Y(r.h)}; };
    tiles_.clear();
    vendor_tiles_.clear();
    const std::vector<std::string>* theirs = other();
    if (cats.empty() && !theirs) {
        return;
    }
    if (theirs && theirs->empty()) {
        vendor_side_ = false;
    }
    if (cats.empty()) {
        vendor_side_ = true;
    }

    // Ours: the category, its arrows (lit red under the mouse) and its items.
    if (!cats.empty()) {
        category_ = std::min(category_, cats.size() - 1);
        const Category& cat = cats[category_];
        selected_ = std::min(selected_, cat.items.size() - 1);
        const auto over = [&](const UiRect& r) {
            return mouse_.first >= X(r.x) && mouse_.first <= X(r.x + r.w) && mouse_.second >= Y(r.y) &&
                   mouse_.second <= Y(r.y + r.h);
        };
        ui_.image(over(kLeft) ? "hud/barter_loot/bart_catcycle_l_dwn" : "hud/barter_loot/bart_catcycle_l_up", rect(kLeft));
        ui_.image(over(kRight) ? "hud/barter_loot/bart_catcycle_r_dwn" : "hud/barter_loot/bart_catcycle_r_up", rect(kRight));
        ui_.image("hud/catagory_icons/" + cat.icon, rect(kIcon));
        tiles_ = column(character, cat.items, kTileX, vendor_side_ ? std::nullopt : std::optional(selected_));
    }

    // A container's: the loot picture and its items.
    if (loot_world_ && theirs) {
        ui_.image("hud/barter_loot/bart_icon_loot", rect(kVendorIcon));
        vendor_selected_ = std::min(vendor_selected_, theirs->empty() ? 0 : theirs->size() - 1);
        vendor_tiles_ = column(character, *theirs, kVendorTileX,
                               vendor_side_ ? std::optional(vendor_selected_) : std::nullopt);
    }

    // The vendor's: the cash register, its picture, its goods; the money.
    if (shop_) {
        ui_.image("hud/catagory_icons/cashregister", rect(kVendorIcon));
        if (!shop_->image.empty() && !formats::iequals(shop_->image, "hud/catagory_icons/cashregister") &&
            ui_.image_size(shop_->image)) {
            ui_.image(shop_->image, rect(kVendorImage));
        }
        vendor_selected_ = std::min(vendor_selected_, shop_->items.empty() ? 0 : shop_->items.size() - 1);
        vendor_tiles_ = column(character, shop_->items, kVendorTileX,
                               vendor_side_ ? std::optional(vendor_selected_) : std::nullopt);
        // (Vamp_MainFont has no digits.)
        if (const render::UiFont* f = ui_.face("Vamp_Ammo", static_cast<int>(std::lround(24 * ui_.height() / 720.0f)), 900)) {
            // "Current Money:" (strings.txt UI_Wallet_Strings).
            const auto table = character.rules().name_tables.find("UI_Wallet_Strings");
            const std::string label =
                table != character.rules().name_tables.end() && !table->second.empty() ? table->second[0] : "Current Money:";
            const std::string text = label + " $" + std::to_string(character.money);
            ui_.text(*f, std::round(X(kMoneyX) - ui_.text_width(*f, text) * 0.5f), Y(kMoneyBaseline), text, kMoney);
        }
    }

    // The selected item.
    const auto picked = selection(character);
    const auto found = picked ? character.rules().item_defs.find(picked->first) : character.rules().item_defs.end();
    if (found == character.rules().item_defs.end()) {
        return;
    }
    const formats::ItemDef& def = found->second;
    const bool vendors = picked->second;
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
        if (shop_) {
            // What it costs us, or what the vendor pays.
            const int price = vendors ? game::buy_price(character, def) : game::sell_price(character, def);
            ui_.text(*f, X(kTextX), Y(ty), "Value: $" + std::to_string(price), kText);
            ty += kLineStep;
        }
        for (const std::string& line : ui_.wrap(*f, def.description, X(kTextWidth))) {
            ui_.text(*f, X(kTextX), Y(ty), line, kText);
            ty += kLineStep;
        }
    }

    // Equip (weapons; the armor worn cannot be) or, bartering, Buy or Sell;
    // Drop (if it can be); Exit.
    const std::string type = first_word(def.type);
    std::pair<std::string, bool> first;
    if (loot_world_ && vendors) {
        first = {"Take", true};
    } else if (loot_world_) {
        first = {def.droppable ? "Give" : "Can't drop", def.droppable};
    } else if (shop_ && vendors) {
        first = {"Buy", character.money >= game::buy_price(character, def)};
    } else if (shop_) {
        first = {def.droppable ? "Sell" : "Can't Sell", def.droppable};
    } else {
        first = action(character, def);
    }
    const bool drops = !vendors && def.droppable;
    const std::pair<std::string, bool> labels[] = {first, {drops ? "Drop" : "Can't drop", drops}, {"Exit", true}};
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
