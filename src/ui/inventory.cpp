#include "openbl/ui/inventory.hpp"

#include "openbl/sim/advancement.hpp"
#include "openbl/sim/feeding.hpp"

#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/barter.hpp"
#include "openbl/game/item_figures.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>
#include <set>
#include <sstream>

namespace openbl::ui {

namespace {

using render::UiColor;
using render::UiRect;

const UiColor kTitle = UiColor::rgba8(238, 228, 196);
const UiColor kText = UiColor::rgba8(236, 236, 236);
const UiColor kFigures = UiColor::rgba8(255, 255, 0); // A weapon's figures (client.dll 0x10184590).
const UiColor kMoney = UiColor::rgba8(250, 224, 40); // "Current Money: $99999".
const UiColor kButtonOn = UiColor::rgba8(236, 236, 236);
const UiColor kButtonOff = UiColor::rgba8(120, 120, 120);
const UiColor kSelected = UiColor::rgba8(200, 0, 0, 230); // The selected tile's fill.
const UiColor kTabOff = UiColor::rgba8(160, 170, 149);    // LabelDimText.
const UiColor kBar = UiColor::rgba8(150, 128, 88, 220), kBarLit = UiColor::rgba8(224, 200, 150); // The scroll bars' thumbs.

// The categories in the original's order: an item's type (the first word
// of its item_type) and the category's icon.
constexpr std::pair<const char*, const char*> kCategories[] = {
    {"weapon_melee", "meleeweapons"}, {"weapon_firearm", "rangedweapons"}, {"weapon_thrown", "thrownweapons"},
    {"armor", "armors"},              {"generic", "generalinven"},         {"bloodpack", "generalinven"},
    {"powerup", "generalinven"}, // The occult items, the research books, the valuables, some of the quests'.
};

// Whether an item of type `type` goes in the category of `category`. One of
// a type the game does not have (a mod's) is with the general items, so
// nothing carried goes unseen; one only "hidden" is in none.
bool in_category(std::string_view type, std::string_view category) {
    if (formats::iequals(type, category)) {
        return true;
    }
    return category == "generic" && !formats::iequals(type, "hidden") &&
           std::none_of(std::begin(kCategories), std::end(kCategories),
                        [&](const auto& c) { return formats::iequals(type, c.first); });
}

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
// Tiles 64 high by eight to a column (512 of the 1024x768 layout, client.dll
// 0x1016daab), then another beside it, three at most (0x1016d788). *OpenBL's:*
// the next column is toward the middle on both sides, and what fits in no
// column scrolls (game::lay_out_items).
constexpr float kColumnBottom = 666, kColumnStep = 113;
constexpr int kColumns = 3;
constexpr game::GridSpace kSpace{kTileTop, kColumnBottom, kTileGap, 6, kColumns};
// OpenBL's: the scroll bars, outside the tiles on both sides; and the bag's
// tabs, down the left edge, from more tiles on than the columns hold.
constexpr float kBarX = 79, kTheirBarX = 1204, kBarW = 5, kBarGrip = 6;
constexpr std::size_t kTabsFrom = 25;
constexpr UiRect kTabs{2, 92, 73, 26};
constexpr float kTabStep = 30;
constexpr float kTextX = 468, kTitleBaseline = 303, kTextBaseline = 360, kLineStep = 21, kTextWidth = 335;
constexpr float kTextBottom = 620; // The last baseline inside the panel's frame.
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

const render::UiFont* Inventory::fitted(std::string_view face, int tall, int least, std::string_view text, float width) const {
    // Pixel by pixel of the screen's: a font has few sizes, and the nearest is taken.
    const auto pixels = [&](int at_720) { return static_cast<int>(std::lround(at_720 * ui_.height() / 720.0f)); };
    const render::UiFont* best = nullptr;
    for (int size = pixels(tall); size >= pixels(least); --size) {
        if (const render::UiFont* f = ui_.face(face, size)) {
            best = f;
            if (ui_.text_width(*f, text) <= width) {
                break;
            }
        }
    }
    return best;
}

std::vector<Inventory::Category> Inventory::categories(const sim::Character& character) {
    std::vector<Category> out;
    const std::vector<std::string> ring = character.keys_on_ring();
    const std::set<std::string> keys(ring.begin(), ring.end());
    for (const auto& [type, icon] : kCategories) {
        Category c{icon, {}};
        for (const auto& [item, count] : character.items) {
            if (keys.contains(item)) {
                continue; // On the keyring.
            }
            const auto def = character.rules().item_defs.find(item);
            if (count > 0 && def != character.rules().item_defs.end() && in_category(first_word(def->second.type), type)) {
                c.items.push_back(item);
            }
        }
        if (c.items.empty()) {
            continue;
        }
        // Bloodpacks and powerups join the general items.
        if (!out.empty() && out.back().icon == c.icon) {
            out.back().items.insert(out.back().items.end(), c.items.begin(), c.items.end());
        } else {
            out.push_back(std::move(c));
        }
    }
    return out;
}

game::BagTab Inventory::tab(const sim::Character& character, const Category& category) const {
    if (category.icon != "generalinven" || category.items.size() < kTabsFrom) {
        return game::BagTab::All;
    }
    const auto& defs = character.rules().item_defs;
    return std::any_of(category.items.begin(), category.items.end(),
                       [&](const std::string& item) { return game::bag_tab(item, defs.at(item)) == tab_; })
               ? tab_
               : game::BagTab::All;
}

std::vector<std::string> Inventory::shown_items(const sim::Character& character, const Category& category) const {
    std::vector<std::string> items = category.items;
    if (const game::BagTab on = tab(character, category); on != game::BagTab::All) {
        const auto& defs = character.rules().item_defs;
        std::erase_if(items, [&](const std::string& item) { return game::bag_tab(item, defs.at(item)) != on; });
    }
    return items;
}

bool Inventory::fresh(const sim::Character& character, const std::string& item) const {
    if (!known_) {
        return false;
    }
    if (formats::iequals(item, sim::kKeyring)) {
        for (const std::string& key : character.keys_on_ring()) {
            if (!known_->contains(key)) {
                return true;
            }
        }
    }
    return !known_->contains(item);
}

void Inventory::track(const sim::Character& character) {
    if (!known_) {
        known_.emplace();
        for (const auto& [item, count] : character.items) {
            known_->insert(item);
        }
    }
}

void Inventory::drag(Side& side, float y) const {
    if (side.last_first == 0 || side.bar.h <= 0) {
        return;
    }
    // The middle of the thumb goes to the mouse.
    const float thumb = side.bar.h * static_cast<float>(side.shown_rows) / static_cast<float>(side.rows);
    const float at = (y / Y(1) - side.bar.y - thumb * 0.5f) / std::max(1.0f, side.bar.h - thumb);
    side.first = static_cast<std::size_t>(std::lround(std::clamp(at, 0.0f, 1.0f) * static_cast<float>(side.last_first)));
}

void Inventory::point(float x, float y, bool held) {
    mouse_ = {x, y};
    if (!held) {
        dragged_ = nullptr;
    } else if (dragged_) {
        drag(*dragged_, y);
    }
}

void Inventory::scroll(float notches) {
    const int turn = static_cast<int>(std::lround(notches));
    Side* side = mouse_.first < X(kPanel.x)                          ? &ours_
                 : other() && mouse_.first > X(kPanel.x + kPanel.w) ? &theirs_
                                                                      : nullptr;
    if (side && side->last_first > 0) {
        const int last = static_cast<int>(side->last_first);
        side->first = static_cast<std::size_t>(std::clamp(static_cast<int>(std::min(side->first, side->last_first)) - turn, 0, last));
        return;
    }
    text_scroll_ -= turn;
}

void Inventory::close_shop() {
    // The barter window closed (vampire.dll 0x100d5000): the vendor's
    // OnBarterClose, itself the activator. The taxi ride's vendors go back
    // to the cabbie's talk by it.
    if (shop_ && shop_->world) {
        if (sim::Entity* vendor = shop_->world->entity(shop_->npc)) {
            vendor->fire_output(*shop_->world, "OnBarterClose", shop_->npc);
        }
    }
    shop_.reset();
}

void Inventory::open_loot(sim::World& world, sim::EntityId container) {
    shop_.reset();
    loot_world_ = &world;
    loot_ = container;
    const auto* items = other();
    vendor_side_ = items && !items->empty();
    vendor_selected_ = theirs_.first = 0;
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

void Inventory::open_shop(const formats::Vendor& vendor, int stage, int vendor_state, sim::World& world,
                          sim::EntityId npc, int restrict_flags) {
    close_loot();
    sim::Player* me = world.player();
    const sim::Character* player = me ? me->character() : nullptr;
    const auto carried = [&](const std::string& item) {
        const auto had = player ? player->items.find(item) : decltype(player->items.end()){};
        return player && had != player->items.end() && had->second > 0;
    };
    shop_ = Shop{vendor.image, {}, game::stock(vendor, stage, vendor_state, carried), &vendor, &world, npc, {}, restrict_flags};
    restock();
    vendor_side_ = !shop_->items.empty();
    vendor_selected_ = theirs_.first = 0;
}

std::vector<std::string>& Inventory::sold_goods() {
    if (auto* npc = dynamic_cast<sim::Npc*>(shop_->world->entity(shop_->npc))) {
        return npc->sold_goods();
    }
    return shop_->sold;
}

void Inventory::restock() {
    shop_->items = shop_->stock;
    const std::vector<std::string>& sold = sold_goods();
    shop_->items.insert(shop_->items.end(), sold.begin(), sold.end());
}

Inventory::TheirColumn Inventory::their_column(const sim::Character& character) const {
    TheirColumn out;
    const std::vector<std::string>* items = other();
    if (!items) {
        return out;
    }
    for (std::size_t i = 0; i < items->size(); ++i) {
        const std::string& item = (*items)[i];
        const auto seen = std::find(out.items.begin(), out.items.end(), item);
        if (seen != out.items.end()) {
            continue; // Grouped with the first of its class.
        }
        const auto def = character.rules().item_defs.find(item);
        if (def == character.rules().item_defs.end()) {
            continue; // No such item: nothing to show.
        }
        const auto had = character.items.find(item);
        const bool carried = had != character.items.end() && had->second > 0;
        const bool has_ammo_art = !def->second.sprite_ammo.empty();
        const bool stackable = def->second.stackable;
        // Carried, with no ammo art: not shown (0x1016dfa4). OpenBL shows a
        // stackable one all the same, by its own art, so its stack can be
        // topped up (the original hides the drugs, rings and watches so,
        // though they would merge: ORIGINAL_ISSUES).
        if (carried && !has_ammo_art && !stackable) {
            continue;
        }
        out.items.push_back(item);
        out.source.push_back(i);
        out.ammo.push_back(carried);
        std::string label;
        const auto held = std::count(items->begin(), items->end(), item);
        if (stackable) {
            // "\n%d": how many of it the column holds.
            label = std::to_string(held);
        } else if (carried && def->second.has_magazine) {
            // A gun shown as its ammunition: "\n%d/%d", a magazine's Size
            // and that times how many of it the column holds (0x1016e835).
            const int size = def->second.magazine;
            label = std::to_string(size) + "/" + std::to_string(size * static_cast<int>(held));
        } else if (held > 1) {
            label = "x" + std::to_string(held); // OpenBL's: the original shows one, and no count.
        }
        out.labels.push_back(label);
        out.rank.push_back(game::goods_rank(item, def->second));
    }
    // Like with like (OpenBL's): the original keeps the order first held.
    std::vector<std::size_t> order(out.items.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return out.rank[a] < out.rank[b]; });
    TheirColumn sorted;
    for (const std::size_t i : order) {
        sorted.items.push_back(std::move(out.items[i]));
        sorted.labels.push_back(std::move(out.labels[i]));
        sorted.source.push_back(out.source[i]);
        sorted.ammo.push_back(out.ammo[i]);
        sorted.rank.push_back(out.rank[i]);
    }
    return sorted;
}

std::pair<std::string, bool> Inventory::action(const sim::Character& character, const formats::ItemDef& item) {
    // UIBarterActionStrs: Equip / Can't Equip (7, 8), Use / Can't Use (11, 12).
    const std::string type = first_word(item.type);
    if (type == "bloodpack") {
        const bool on = sim::can_drink_blood_pack(character);
        return {on ? "Use" : "Can't Use", on};
    }
    // A research book (client.dll 0x1016f642): Read / Can't Read (9, 10).
    if (!item.upgrade_ability.empty()) {
        const bool on = sim::can_read_book(character, item);
        return {on ? "Read" : "Can't Read", on};
    }
    // The Odious Chalice (client.dll 0x1016f929: occult power 4, always
    // Use; *OpenBL's:* Can't Use while it holds nothing or nothing would
    // take it).
    if (formats::iequals(item.occult_power, "regen")) {
        const bool on = sim::can_drink_chalice(character);
        return {on ? "Use" : "Can't Use", on};
    }
    // (The armour worn is worn already.)
    const bool worn = type == "armor" && item.armor_index >= 0 && !character.armor().empty() &&
                      character.rules().item_defs.contains(character.armor()) &&
                      &character.rules().item_defs.at(character.armor()) == &item;
    const bool equips = (type.starts_with("weapon_") || type == "armor") && !worn;
    return {equips ? "Equip" : "Can't Equip", equips};
}

namespace {

// The wallet's step: the last of four whose Wallet_Scale amount (0, 1, 250,
// 750) the money reaches (client.dll 0x1016ead0).
std::size_t wallet_step(const sim::Character& character) {
    std::size_t step = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        if (static_cast<float>(character.money) >= character.rules().table("Wallet_Scale", static_cast<int>(i))) {
            step = i;
        }
    }
    return step;
}

} // namespace

std::string Inventory::sprite(const sim::Character& character, const formats::ItemDef& item, bool selected) {
    std::string file = selected || item.sprite_unselected.empty() ? item.sprite : item.sprite_unselected;
    if (!item.status_sprites.empty()) {
        const auto& pair = item.status_sprites[std::min(wallet_step(character), item.status_sprites.size() - 1)];
        file = selected ? pair.first : pair.second;
    }
    std::replace(file.begin(), file.end(), '\\', '/');
    std::string lower = file;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (const auto at = lower.find("armors/brujahf/brujah_f"); at != std::string::npos) {
        std::string clan = character.clan();
        std::transform(clan.begin(), clan.end(), clan.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const char sex = character.male() ? 'm' : 'f';
        lower.replace(at, 23, "armors/" + clan + sex + "/" + clan + "_" + sex);
    }
    return lower;
}

std::optional<std::pair<std::string, bool>> Inventory::selection(const sim::Character& character) const {
    if (vendor_side_) {
        const TheirColumn theirs = their_column(character);
        if (vendor_selected_ < theirs.items.size()) {
            return std::pair{theirs.items[vendor_selected_], true};
        }
    }
    const auto cats = categories(character);
    if (cats.empty()) {
        return std::nullopt;
    }
    const std::vector<std::string> items = shown_items(character, cats[std::min(category_, cats.size() - 1)]);
    return std::pair{items[std::min(selected_, items.size() - 1)], false};
}

bool Inventory::selection_is_ammo(const sim::Character& character) const {
    if (!vendor_side_) {
        return false;
    }
    const TheirColumn theirs = their_column(character);
    return vendor_selected_ < theirs.ammo.size() && theirs.ammo[vendor_selected_];
}

bool Inventory::click(sim::Character& character, float x, float y) {
    const auto cats = categories(character);
    const auto in = [&](const UiRect& r) { return x >= X(r.x) && x <= X(r.x + r.w) && y >= Y(r.y) && y <= Y(r.y + r.h); };
    const auto over_bar = [&](const Side& side) {
        return side.last_first > 0 && in({side.bar.x - kBarGrip, side.bar.y, side.bar.w + 2 * kBarGrip, side.bar.h});
    };
    if (!cats.empty() && in(kLeft)) {
        category_ = (category_ + cats.size() - 1) % cats.size();
        selected_ = ours_.first = 0;
        vendor_side_ = false;
    } else if (!cats.empty() && in(kRight)) {
        category_ = (category_ + 1) % cats.size();
        selected_ = ours_.first = 0;
        vendor_side_ = false;
    } else if (over_bar(ours_) || (other() && over_bar(theirs_))) {
        dragged_ = over_bar(ours_) ? &ours_ : &theirs_;
        drag(*dragged_, y);
    } else if (in(kButtons[2])) {
        return true;
    } else if (in(kButtons[0]) && loot_world_) {
        // Take what the container's column has selected, or give ours.
        const auto picked = selection(character);
        sim::Entity* box = loot_world_->entity(loot_);
        const sim::Player* me = loot_world_->player();
        if (picked && box && me) {
            if (picked->second) {
                const TheirColumn theirs = their_column(character);
                if (vendor_selected_ < theirs.source.size() && character.can_carry_one_more(picked->first)) {
                    box->take_item(*loot_world_, theirs.source[vendor_selected_], me->id());
                }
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
                    request_ = std::pair{label == "Use"    ? Request::Use
                                         : label == "Read" ? Request::Read
                                                           : Request::Equip,
                                         picked->first};
                }
            }
        }
    } else if (in(kButtons[0]) && shop_) {
        // Buy what the vendor's column has selected, or sell ours.
        const auto picked = selection(character);
        const auto def = picked ? character.rules().item_defs.find(picked->first) : character.rules().item_defs.end();
        if (def != character.rules().item_defs.end()) {
            if (picked->second && game::buys_ammo(character, picked->first)) {
                // A gun they carry: a magazine of its rounds, as many as
                // they may carry; at the most already, nothing is bought.
                const int price = game::buy_price(character, def->second, true);
                if (character.money >= price && character.give_ammo(picked->first, def->second.magazine) > 0) {
                    character.money -= price;
                    sounds_.push_back("weapons/misc/ammo_pickup.wav");
                    sounds_.push_back("Interface/InfoBar/Money_Gained.wav");
                }
            } else if (picked->second) {
                const int price = game::buy_price(character, def->second);
                if (character.money >= price && character.can_carry_one_more(picked->first)) {
                    character.money -= price;
                    ++character.items[picked->first];
                    game::bought_from(*shop_->vendor, character.rules(), sold_goods(), picked->first);
                    // A weapon sold (an item_type with "weapon_" in it;
                    // vampire.dll 0x100da4ab): the vendor's OnSellWeapon.
                    if (def->second.type.find("weapon_") != std::string::npos && shop_->world) {
                        if (sim::Entity* vendor = shop_->world->entity(shop_->npc)) {
                            vendor->fire_output(*shop_->world, "OnSellWeapon", shop_->npc);
                        }
                    }
                    restock();
                    sounds_.push_back("Interface/InfoBar/Money_Gained.wav");
                }
            } else if (game::buys(def->second, shop_->restrict_flags) &&
                       game::sell_to(character.rules(), sold_goods(), picked->first)) {
                // It goes into the vendor's goods.
                character.money += game::sell_price(character, def->second);
                if (--character.items[picked->first] <= 0) {
                    character.items.erase(picked->first);
                }
                sold_goods().push_back(picked->first);
                restock();
                sounds_.push_back("Interface/InfoBar/Money_Gained.wav");
            }
        }
    } else {
        const auto on = [&](const UiRect& r) { return r.w > 0 && x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h; };
        for (const auto& [tab, place] : tabs_) {
            if (on(place)) {
                tab_ = tab;
                selected_ = ours_.first = 0;
                vendor_side_ = false;
                return false;
            }
        }
        for (std::size_t i = 0; i < ours_.tiles.size(); ++i) {
            if (on(ours_.tiles[i])) {
                selected_ = i;
                vendor_side_ = false;
            }
        }
        for (std::size_t i = 0; other() && i < theirs_.tiles.size(); ++i) {
            if (on(theirs_.tiles[i])) {
                vendor_selected_ = i;
                vendor_side_ = true;
            }
        }
    }
    return false;
}

void Inventory::draw_tiles(const sim::Character& character, Side& side, bool theirs, const std::vector<Tile>& tiles,
                           std::optional<std::size_t> selected) {
    const auto rect = [&](const UiRect& r) { return UiRect{X(r.x), Y(r.y), X(r.w), Y(r.h)}; };
    // Each tile's art and the part of it used: 100 wide; the sprite's
    // height, or all of it for the taller armor pictures.
    struct Art {
        const formats::ItemDef* def = nullptr;
        std::string file;
        bool found = false;
        UiRect uv{0, 0, 1, 1};
    };
    std::vector<Art> arts;
    std::vector<float> heights;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const formats::ItemDef& def = character.rules().item_defs.at(tiles[i].item);
        const bool on = selected && *selected == i;
        Art art{&def, sprite(character, def, on), false, {}};
        if (tiles[i].ammo && !def.sprite_ammo.empty()) {
            std::string file = on || def.sprite_ammo_unselected.empty() ? def.sprite_ammo : def.sprite_ammo_unselected;
            std::replace(file.begin(), file.end(), '\\', '/');
            std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            art.file = file;
        }
        const auto size = ui_.image_size(art.file);
        const float tw = size ? size->first : 128, th = size ? size->second : 64;
        const float uw = std::min(def.sprite_width, tw);
        const float uh = th > 64 ? th : std::min(def.sprite_height, th);
        art.found = size.has_value();
        art.uv = {0, 0, uw / tw, uh / th};
        arts.push_back(std::move(art));
        heights.push_back(kTileW * uh / uw);
    }
    const game::ItemGrid grid = game::lay_out_items(heights, side.first, selected.value_or(tiles.size()), kSpace);
    side.first = grid.first;
    side.last_first = grid.last_first;
    side.rows = grid.rows;
    side.shown_rows = grid.shown_rows;
    side.tiles.assign(tiles.size(), UiRect{});
    std::vector<UiRect> places(tiles.size()); // At 1280x720; no size: not shown.
    std::optional<UiRect> framed;
    float bottom = kTileTop;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const game::ItemGrid::Place& place = grid.places[i];
        if (!place.shown) {
            continue;
        }
        // Theirs stand at the right edge, read from the left all the same.
        const float x = theirs ? kVendorTileX - kColumnStep * static_cast<float>(grid.columns - 1 - place.column)
                               : kTileX + kColumnStep * static_cast<float>(place.column);
        const UiRect tile = places[i] = {x, place.y, kTileW, place.height};
        side.tiles[i] = rect(tile);
        bottom = std::max(bottom, tile.y + tile.h);
        if (selected && *selected == i) {
            ui_.fill(rect(tile), kSelected);
            framed = tile;
        }
        if (arts[i].found) {
            // Armour half scrolled away: the part of it that shows.
            UiRect uv = arts[i].uv;
            uv.y += uv.h * place.cut / heights[i];
            uv.h *= place.height / heights[i];
            ui_.image(arts[i].file, rect(tile), {}, uv);
        } else {
            // Its picture cannot be found (the shipped locket's, pull toy's
            // and animal training book's names are wrong): its name, a word
            // a line where it does not fit (*OpenBL's*).
            const std::string name = arts[i].def->print_name.empty() ? tiles[i].item : arts[i].def->print_name;
            std::string longest;
            std::stringstream parts(name);
            for (std::string word; parts >> word;) {
                longest = word.size() > longest.size() ? word : longest;
            }
            const render::UiFont* f = fitted("Vamp_Plain", 16, 8, longest, X(kTileW));
            if (!f) {
                continue;
            }
            std::vector<std::string> lines;
            std::stringstream words(name);
            for (std::string word; words >> word;) {
                if (!lines.empty() && ui_.text_width(*f, lines.back() + " " + word) <= X(kTileW)) {
                    lines.back() += " " + word;
                } else {
                    lines.push_back(word);
                }
            }
            const float line = Y(17);
            float at = Y(tile.y + tile.h * 0.5f) - line * static_cast<float>(lines.size()) * 0.5f + f->ascent();
            for (const std::string& l : lines) {
                ui_.text(*f, std::round(X(tile.x + tile.w * 0.5f) - ui_.text_width(*f, l) * 0.5f), std::round(at), l, kText);
                at += line;
            }
        }
    }
    // Over its neighbours: it is wider than the tile.
    if (framed) {
        ui_.image("hud/selectionframe", rect({framed->x - 6, framed->y - 6, framed->w + 12, framed->h + 12}), {},
                  {0, 55.0f / 256, 191.0f / 256, 127.0f / 256});
    }
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const UiRect& tile = places[i];
        if (tile.w <= 0) {
            continue;
        }
        // Its count (a vgui2::Label over the tile, VBarterUI): HudFont,
        // bottom-right in a box 95 by 58 of the tile's 100 by 64 frame from
        // its corner; white under the mouse, else LabelDimText.
        if (!tiles[i].label.empty()) {
            if (const render::UiFont* f = ui_.font("HudFont")) {
                const bool hovered = mouse_.first >= X(tile.x) && mouse_.first <= X(tile.x + tile.w) &&
                                     mouse_.second >= Y(tile.y) && mouse_.second <= Y(tile.y + tile.h);
                const float right = X(tile.x + tile.w * 0.95f), low = Y(tile.y + tile.h * 58.0f / 64.0f);
                ui_.text(*f, std::round(right - ui_.text_width(*f, tiles[i].label)), std::round(low - f->descent()),
                         tiles[i].label, hovered ? render::UiColor{1, 1, 1, 1} : render::UiColor::rgba8(160, 170, 149));
            }
        }
        if (tiles[i].fresh) {
            if (const render::UiFont* f = font("Vamp_Small", 12)) {
                ui_.text(*f, std::round(X(tile.x + 5)), std::round(Y(tile.y + 4) + f->ascent()), "New", kMoney);
            }
        }
    }
    side.bar = {};
    if (side.last_first > 0) {
        side.bar = {theirs ? kTheirBarX : kBarX, kTileTop, kBarW, bottom - kTileTop};
        const float thumb = side.bar.h * static_cast<float>(side.shown_rows) / static_cast<float>(side.rows);
        const float at = (side.bar.h - thumb) * static_cast<float>(side.first) / static_cast<float>(side.last_first);
        const UiRect grip = rect({side.bar.x - kBarGrip, side.bar.y, side.bar.w + 2 * kBarGrip, side.bar.h});
        const bool lit = dragged_ == &side || (mouse_.first >= grip.x && mouse_.first <= grip.x + grip.w &&
                                               mouse_.second >= grip.y && mouse_.second <= grip.y + grip.h);
        ui_.fill(rect(side.bar), UiColor::rgba8(0, 0, 0, 150));
        ui_.fill(rect({side.bar.x, side.bar.y + at, side.bar.w, thumb}), lit ? kBarLit : kBar);
    }
}

void Inventory::draw_tabs(const sim::Character& character, const Category& category) {
    const auto rect = [&](const UiRect& r) { return UiRect{X(r.x), Y(r.y), X(r.w), Y(r.h)}; };
    const render::UiFont* f = fitted("Vamp_Plain", 18, 8, "Valuables", X(kTabs.w - 11)); // The longest of them.
    if (category.icon != "generalinven" || category.items.size() < kTabsFrom || !f) {
        return;
    }
    const auto& defs = character.rules().item_defs;
    const game::BagTab current = tab(character, category);
    float y = kTabs.y;
    for (const auto& [tab, name] : game::kBagTabs) {
        std::size_t held = 0;
        bool any_new = false;
        for (const std::string& item : category.items) {
            if (tab == game::BagTab::All || game::bag_tab(item, defs.at(item)) == tab) {
                ++held;
                any_new = any_new || fresh(character, item);
            }
        }
        if (held == 0) {
            continue;
        }
        const UiRect place = rect({kTabs.x, y, kTabs.w, kTabs.h});
        const bool on = tab == current;
        const bool over = mouse_.first >= place.x && mouse_.first <= place.x + place.w && mouse_.second >= place.y &&
                          mouse_.second <= place.y + place.h;
        ui_.fill(place, UiColor::rgba8(0, 0, 0, 150));
        if (on) {
            ui_.fill({place.x + place.w - X(2), place.y, X(2), place.h}, kSelected);
        }
        const float wide = ui_.text_width(*f, name);
        ui_.text(*f, std::round(place.x + place.w - X(7) - wide), std::round(place.y + (place.h + f->ascent() - f->descent()) * 0.5f),
                 name, on ? kTitle : over ? kButtonOn : kTabOff);
        if (any_new && tab != game::BagTab::All) {
            ui_.fill({place.x, place.y, X(2), place.h}, kMoney); // Something new in it.
        }
        tabs_.emplace_back(tab, place);
        y += kTabStep;
    }
}

std::string Inventory::info_model(const sim::Character& character) const {
    const auto picked = selection(character);
    if (!picked) {
        return {};
    }
    const auto found = character.rules().item_defs.find(picked->first);
    if (found == character.rules().item_defs.end()) {
        return {};
    }
    return selection_is_ammo(character) && !found->second.ammo_info_model.empty() ? found->second.ammo_info_model
                                                                                  : found->second.info_model;
}

render::UiRect Inventory::picture_rect() const {
    return {X(kPicture.x), Y(kPicture.y), X(kPicture.w), Y(kPicture.h)};
}

void Inventory::draw(const sim::Character& character) {
    const auto cats = categories(character);
    const auto rect = [&](const UiRect& r) { return UiRect{X(r.x), Y(r.y), X(r.w), Y(r.h)}; };
    ours_.tiles.clear();
    theirs_.tiles.clear();
    tabs_.clear();
    ours_.last_first = theirs_.last_first = 0;
    // What is carried no more is new again when it comes back.
    if (known_) {
        std::erase_if(*known_, [&](const std::string& item) {
            const auto had = character.items.find(item);
            return had == character.items.end() || had->second <= 0;
        });
    }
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
        const std::vector<std::string> items = shown_items(character, cat);
        selected_ = std::min(selected_, items.size() - 1);
        if (known_ && !vendor_side_) {
            known_->insert(items[selected_]); // Selected: seen.
            if (formats::iequals(items[selected_], sim::kKeyring)) {
                const std::vector<std::string> keys = character.keys_on_ring();
                known_->insert(keys.begin(), keys.end());
            }
        }
        const auto over = [&](const UiRect& r) {
            return mouse_.first >= X(r.x) && mouse_.first <= X(r.x + r.w) && mouse_.second >= Y(r.y) &&
                   mouse_.second <= Y(r.y + r.h);
        };
        ui_.image(over(kLeft) ? "hud/barter_loot/bart_catcycle_l_dwn" : "hud/barter_loot/bart_catcycle_l_up", rect(kLeft));
        ui_.image(over(kRight) ? "hud/barter_loot/bart_catcycle_r_dwn" : "hud/barter_loot/bart_catcycle_r_up", rect(kRight));
        ui_.image("hud/catagory_icons/" + cat.icon, rect(kIcon));
        // A stack's count over its tile: "\n%d/%d", its count and limit
        // (shown at 1 too); OpenBL's: of anything else, how many past one.
        std::vector<Tile> tiles;
        for (const std::string& item : items) {
            const formats::ItemDef& def = character.rules().item_defs.at(item);
            const int count = character.items.at(item);
            tiles.push_back({item,
                             def.stackable ? std::to_string(count) + "/" + std::to_string(def.stack_limit)
                             : count > 1   ? "x" + std::to_string(count)
                                           : std::string(),
                             false, fresh(character, item)});
        }
        draw_tabs(character, cat);
        draw_tiles(character, ours_, false, tiles, vendor_side_ ? std::nullopt : std::optional(selected_));
    }

    const auto draw_theirs = [&](const TheirColumn& shown) {
        std::vector<Tile> tiles;
        for (std::size_t i = 0; i < shown.items.size(); ++i) {
            tiles.push_back({shown.items[i], shown.labels[i], shown.ammo[i], false});
        }
        draw_tiles(character, theirs_, true, tiles, vendor_side_ ? std::optional(vendor_selected_) : std::nullopt);
    };

    // A container's: the loot picture and its items.
    if (loot_world_ && theirs) {
        ui_.image("hud/barter_loot/bart_icon_loot", rect(kVendorIcon));
        const TheirColumn shown = their_column(character);
        vendor_selected_ = std::min(vendor_selected_, shown.items.empty() ? 0 : shown.items.size() - 1);
        draw_theirs(shown);
    }

    // The vendor's: the cash register, its picture, its goods; the money.
    if (shop_) {
        ui_.image("hud/catagory_icons/cashregister", rect(kVendorIcon));
        if (!shop_->image.empty() && !formats::iequals(shop_->image, "hud/catagory_icons/cashregister") &&
            ui_.image_size(shop_->image)) {
            ui_.image(shop_->image, rect(kVendorImage));
        }
        const TheirColumn shown = their_column(character);
        vendor_selected_ = std::min(vendor_selected_, shown.items.empty() ? 0 : shown.items.size() - 1);
        draw_theirs(shown);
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
    // A gun the player carries, in the other column: its ammunition.
    const bool as_ammo = selection_is_ammo(character) && !def.ammo_print_name.empty();
    const bool buys_ammo = shop_ && vendors && game::buys_ammo(character, picked->first);
    ui_.image("hud/infowindow", rect(kPanel));
    if (picture_ && !(as_ammo && !def.ammo_info_model.empty() ? def.ammo_info_model : def.info_model).empty()) {
        // Its infomodel, turned in the model panel (client.dll 0x10184c42).
        ui_.texture(*picture_, rect(kPicture));
    } else {
        // Without its model: its tile art, as large as fits.
        const std::string art = sprite(character, def, false);
        const auto size = ui_.image_size(art);
        const float tw = size ? size->first : 128, th = size ? size->second : 64;
        const float uw = std::min(def.sprite_width, tw);
        const float uh = th > 64 ? th : std::min(def.sprite_height, th);
        const float k = std::min(kPicture.w / uw, kPicture.h / uh);
        ui_.image(art, rect({kPicture.x + (kPicture.w - uw * k) * 0.5f, kPicture.y + (kPicture.h - uh * k) * 0.5f, uw * k, uh * k}),
                  {}, {0, 0, uw / tw, uh / th});
    }
    // Its name, in smaller lettering and then on two lines where it is long
    // ("Bustin' It: Harmful If Swallowed Hint Book"; OpenBL's).
    const std::string& title = as_ammo ? def.ammo_print_name : def.print_name;
    if (const render::UiFont* f = fitted("Vamp_MainFont", 26, 20, title, X(kTextWidth))) {
        const std::vector<std::string> lines = ui_.wrap(*f, title, X(kTextWidth));
        float at = Y(kTitleBaseline) - (lines.size() > 1 ? Y(6) : 0.0f);
        for (const std::string& line : lines) {
            ui_.text(*f, X(kTextX), std::round(at), line, kTitle);
            at += Y(22);
        }
    }
    if (const render::UiFont* f = font("Vamp_Plain", 20)) {
        float ty = kTextBaseline;
        if (shop_) {
            // What it costs us, or what the vendor pays.
            const int price = vendors ? game::buy_price(character, def, buys_ammo) : game::sell_price(character, def);
            ui_.text(*f, X(kTextX), Y(ty), "Value: $" + std::to_string(price), kText);
            ty += kLineStep;
        }
        // The wallet's: "Your Cash: $N", a blank line, and its step's line
        // (UI_Wallet_Strings' Name1, then Name2 to Name5: 0x1016eb51).
        std::vector<std::string> paragraphs{as_ammo ? def.ammo_description : def.description};
        if (!def.status_sprites.empty()) {
            const auto table = character.rules().name_tables.find("UI_Wallet_Strings");
            const auto name = [&](std::size_t i) {
                return table != character.rules().name_tables.end() && i < table->second.size() ? table->second[i]
                                                                                               : std::string();
            };
            paragraphs = {name(1) + " $" + std::to_string(character.money), "", name(wallet_step(character) + 2)};
        }
        // A weapon's figures, in yellow, above it (0x1018626a; not for a gun
        // shown as its ammunition, 0x10184fdd); the window scrolls when they
        // do not fit (its RichText's scroll bar: the mouse wheel here).
        std::vector<std::pair<std::string, UiColor>> lines;
        if (!as_ammo && !selection_is_ammo(character)) {
            for (const std::string& figure : game::weapon_figures(character, picked->first, def)) {
                for (const std::string& line : ui_.wrap(*f, figure, X(kTextWidth))) {
                    lines.emplace_back(line, kFigures);
                }
            }
        }
        // The keyring's: its keys, in the figures' yellow (0x1018564f).
        if (formats::iequals(picked->first, sim::kKeyring) && !vendors) {
            const game::KeyringText ring = game::keyring_text(character);
            for (const std::string& line : ui_.wrap(*f, ring.heading, X(kTextWidth))) {
                lines.emplace_back(line, kText);
            }
            lines.emplace_back(std::string(), kText);
            for (const std::string& key : ring.keys.empty() ? std::vector<std::string>{ring.none} : ring.keys) {
                for (const std::string& line : ui_.wrap(*f, key, X(kTextWidth))) {
                    lines.emplace_back(line, kFigures);
                }
            }
            paragraphs.clear();
        }
        for (const std::string& paragraph : paragraphs) {
            if (paragraph.empty()) {
                lines.emplace_back(std::string(), kText);
            }
            for (const std::string& line : ui_.wrap(*f, paragraph, X(kTextWidth))) {
                lines.emplace_back(line, kText);
            }
        }
        const std::string key = picked->first + (vendors ? "|v" : "|o");
        if (key != text_for_) {
            text_for_ = key;
            text_scroll_ = 0;
        }
        const int room = std::max(1, static_cast<int>((kTextBottom - ty) / kLineStep) + 1);
        text_scroll_ = std::clamp(text_scroll_, 0, std::max(0, static_cast<int>(lines.size()) - room));
        for (int i = text_scroll_; i < static_cast<int>(lines.size()) && i < text_scroll_ + room; ++i) {
            if (!lines[i].first.empty()) {
                ui_.text(*f, X(kTextX), Y(ty), lines[i].first, lines[i].second);
            }
            ty += kLineStep;
        }
    }

    // Equip (weapons; the armor worn cannot be) or, bartering, Buy or Sell;
    // Drop (if it can be); Exit.
    const std::string type = first_word(def.type);
    std::pair<std::string, bool> first;
    if (loot_world_ && vendors) {
        first = {"Take", character.can_carry_one_more(picked->first)};
    } else if (loot_world_) {
        first = {def.droppable ? "Give" : "Can't drop", def.droppable};
    } else if (shop_ && vendors) {
        // (A gun's rounds: Buy whenever they can pay, 0x1007d760.)
        first = {"Buy", character.money >= game::buy_price(character, def, buys_ammo) &&
                            (buys_ammo || character.can_carry_one_more(picked->first))};
    } else if (shop_) {
        // (A stack the vendor holds at its limit takes no more.)
        const bool sells = game::buys(def, shop_->restrict_flags) && game::sell_to(character.rules(), sold_goods(), picked->first);
        first = {sells ? "Sell" : "Can't Sell", sells};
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
