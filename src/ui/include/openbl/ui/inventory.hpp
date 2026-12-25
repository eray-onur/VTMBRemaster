#pragma once

// The inventory (key I; docs/UI.md#inventory): the original's panel over the
// game. A category (melee, ranged, thrown weapons, armor, general items),
// cycled with its arrows; its items as tiles under it, one selected; the
// selected item's picture, name and description in the middle, with Equip,
// Drop and Exit under it. Measured on footage of the original at 1280x720.
//
// Bartering (npc.StartBarter) is the same screen with the vendor's goods in
// a column on the right, the money carried at the top, the selected item's
// price, and Buy or Sell. Looting a container is the same again: its items
// on the right under the loot picture, and Take or Give (UIBarterActionStrs).


#include "openbl/render/ui_renderer.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/entity.hpp"

namespace openbl::sim {
class World;
}

#include <cmath>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace openbl::ui {

class Inventory {
public:
    explicit Inventory(render::UiRenderer& ui) : ui_(ui) {}

    // The categories that have items, in the original's order, with their
    // items' classnames.
    struct Category {
        std::string icon; // hud/catagory_icons/<icon>.
        std::vector<std::string> items;
    };
    static std::vector<Category> categories(const sim::Character& character);

    // Bartering with a vendor (game/barter.hpp: its stock and prices), or
    // not. `world`'s player: whose guns make the vendor's AmmoOnly items
    // its stock. `npc`: the vendor (sim::Npc), whose sold goods join its
    // column after the stock (kNoEntity: none, the goods kept with the
    // screen). `world` and `vendor` outlive it.
    // `restrict_flags`: StartBarter's second argument (game::buys).
    void open_shop(const formats::Vendor& vendor, int stage, int vendor_state, sim::World& world,
                   sim::EntityId npc = sim::kNoEntity, int restrict_flags = 0);
    // Closing tells the vendor: its OnBarterClose (docs/UI.md, barter).
    void close_shop();
    bool shopping() const { return shop_.has_value(); }
    // Looting a container (sim::Entity::contents); `world` outlives it.
    void open_loot(sim::World& world, sim::EntityId container);
    void close_loot() { loot_world_ = nullptr; loot_ = sim::kNoEntity; }
    bool looting() const { return loot_world_ != nullptr; }
    sim::EntityId loot_container() const { return loot_; }

    // A click at (x, y): an arrow changes the category, a tile selects its
    // item, Buy and Sell trade. True if it was on Exit (the screen closes).
    bool click(sim::Character& character, float x, float y);
    // What the inventory's own buttons ask of the game, once (the game holds
    // the weapons in hand): Equip a weapon or the clothes, Use a blood pack
    // (sim::drink_blood_pack), Drop an item on the floor.
    enum class Request { Equip, Use, Drop, Read };
    std::optional<std::pair<Request, std::string>> take_request() { return std::exchange(request_, std::nullopt); }
    // The sounds a trade made, from the player, once: GiveAmmo's
    // weapons/misc/ammo_pickup.wav for a gun's rounds, then
    // Interface/InfoBar/Money_Gained.wav for any buy or sale (vampire.dll
    // 0x100da588, 0x100da831).
    std::vector<std::string> take_sounds() { return std::exchange(sounds_, {}); }
    // The model panel (docs/UI.md#model-panels): the selected item's
    // infomodel (empty: none), where it is shown (screen pixels), and the
    // picture of it the game draws (null: the tile art stands in).
    std::string info_model(const sim::Character& character) const;
    render::UiRect picture_rect() const;
    void set_picture(const rhi::Texture* picture) { picture_ = picture; }

    // The mouse is at (x, y): the arrow under it lights.
    void point(float x, float y) { mouse_ = {x, y}; }
    // The mouse wheel turned (notches, up positive): the item window's text
    // scrolls, a line a notch.
    // Over a container's column of more than 24 tiles: a page of them.
    void scroll(float notches);

    void draw(const sim::Character& character);

private:
    float X(float x) const { return x * ui_.width() / 1280.0f; }
    float Y(float y) const { return y * ui_.height() / 720.0f; }
    const render::UiFont* font(std::string_view face, int tall_at_720) const;
    // An item's tile art for this character: armor pictures are per clan
    // and sex (the files name Brujah's female ones).
public:
    // The item's art for the player: its selected (`weapon`) or plain
    // (`weapon_s`) sprite, the armour pictures (drawn for a Brujah woman in
    // the item files) made the player's clan's and sex's.
    static std::string sprite(const sim::Character& character, const formats::ItemDef& item, bool selected);

private:
    // The first button's action for one of the player's items, and whether
    // it can be done now.
    static std::pair<std::string, bool> action(const sim::Character& character, const formats::ItemDef& item);
    // Columns of tiles, the first from x down, the next `step` over when it
    // is full, each tile with its count label (empty: none) and, `ammo` set,
    // the ammo art; from the item `first` on. Returns each item's place on
    // the screen (no size: not drawn).
    std::vector<render::UiRect> columns(const sim::Character& character, const std::vector<std::string>& items, float x,
                                        float step, std::optional<std::size_t> selected,
                                        const std::vector<std::string>& labels = {}, const std::vector<bool>& ammo = {},
                                        std::size_t first = 0);
    // The container's or vendor's column as shown (VBarterUI): one tile
    // per class, in the order first held; a class the player carries
    // already shows its ammo art, or is not shown if it has none
    // (0x1016dfa4) unless it stacks (OpenBL's: shown by its own art).
    // `source`: each tile's first unit in other().
    struct TheirColumn {
        std::vector<std::string> items, labels;
        std::vector<std::size_t> source;
        std::vector<bool> ammo;
    };
    TheirColumn their_column(const sim::Character& character) const;
    void draw_theirs(const sim::Character& character, const TheirColumn& shown);
    // The selected item, and whether it is the vendor's.
    std::optional<std::pair<std::string, bool>> selection(const sim::Character& character) const;
    // Whether the selection is a tile of the other column shown as its
    // ammunition (a class the player carries): the item window shows its
    // ammoprintname, ammodescription and ammoinfomodel (client.dll 0x10184c2b).
    bool selection_is_ammo(const sim::Character& character) const;

    struct Shop {
        std::string image; // The vendor's VendorImage.
        std::vector<std::string> items; // The stock, then the goods sold to it.
        std::vector<std::string> stock;
        const formats::Vendor* vendor = nullptr;
        sim::World* world = nullptr;
        sim::EntityId npc = sim::kNoEntity;
        std::vector<std::string> sold; // With no vendor NPC.
        int restrict_flags = 0;
    };
    // The vendor's sold goods (its Npc's, or the screen's own).
    std::vector<std::string>& sold_goods();
    void restock();

    render::UiRenderer& ui_;
    std::pair<float, float> mouse_{-1.0f, -1.0f};
    std::size_t category_ = 0;
    std::size_t selected_ = 0;
    const rhi::Texture* picture_ = nullptr;
    std::optional<Shop> shop_;
    sim::World* loot_world_ = nullptr;
    sim::EntityId loot_ = sim::kNoEntity;
    // The right-hand column: the vendor's goods or the container's items.
    const std::vector<std::string>* other() const;
    bool vendor_side_ = false; // The selection is in the vendor's column.
    std::size_t vendor_selected_ = 0;
    // The tiles as last drawn (screen), for clicks.
    std::vector<render::UiRect> tiles_, vendor_tiles_;
    std::size_t vendor_first_ = 0; // The first of theirs shown (the wheel pages them).
    std::size_t vendor_count_ = 0;
    std::optional<std::pair<Request, std::string>> request_;
    std::vector<std::string> sounds_;
    int text_scroll_ = 0;   // The item window's first line shown.
    std::string text_for_;  // The item it was scrolled for.
};

} // namespace openbl::ui
