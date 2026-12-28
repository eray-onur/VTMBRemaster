#include "openbl/game/barter.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

int haggle_index(const sim::Character& character) {
    return std::max(0, character.trait("Haggle").value_or(1) - 1);
}

} // namespace

std::vector<std::string> stock(const formats::Vendor& vendor, int stage, int vendor_state,
                               const std::function<bool(const std::string&)>& carried) {
    std::vector<std::string> out;
    for (const auto& item : vendor.items) {
        if (item.min_stage <= stage && item.min_vendor_state <= vendor_state &&
            (!item.ammo_only || (carried && carried(item.internal_name))) &&
            std::find(out.begin(), out.end(), item.internal_name) == out.end()) {
            out.push_back(item.internal_name);
        }
    }
    return out;
}

bool listed(const formats::Vendor& vendor, std::string_view item) {
    return std::any_of(vendor.items.begin(), vendor.items.end(),
                       [&](const formats::VendorItem& v) { return formats::iequals(v.internal_name, item); });
}

namespace {

const formats::ItemDef* def_of(const sim::Rules& rules, std::string_view item) {
    const auto def = rules.item_defs.find(std::string(item));
    return def == rules.item_defs.end() ? nullptr : &def->second;
}

} // namespace

bool buys(const formats::ItemDef& item, int vendor_restrict_flags) {
    return item.droppable && (item.restrict_flags == 0 || (item.restrict_flags & vendor_restrict_flags) != 0);
}

bool sell_to(const sim::Rules& rules, const std::vector<std::string>& sold, std::string_view item) {
    const formats::ItemDef* def = def_of(rules, item);
    if (!def || !def->stackable) {
        return true;
    }
    const auto held = std::count_if(sold.begin(), sold.end(), [&](const std::string& s) { return formats::iequals(s, item); });
    return held < def->stack_limit;
}

void bought_from(const formats::Vendor& vendor, const sim::Rules& rules, std::vector<std::string>& sold,
                 std::string_view item) {
    const formats::ItemDef* def = def_of(rules, item);
    if (listed(vendor, item) || !def || !def->stackable) {
        return;
    }
    const auto it = std::find_if(sold.begin(), sold.end(), [&](const std::string& s) { return formats::iequals(s, item); });
    if (it != sold.end()) {
        sold.erase(it);
    }
}

bool buys_ammo(const sim::Character& character, const std::string& item) {
    const auto def = character.rules().item_defs.find(item);
    const auto had = character.items.find(item);
    return def != character.rules().item_defs.end() && sim::keeps_rounds(def->second) &&
           had != character.items.end() && had->second > 0;
}

// (Both cut short to whole dollars: _ftol, 0x10431320.)
int buy_price(const sim::Character& character, const formats::ItemDef& item, bool ammo) {
    const float worth = static_cast<float>(ammo ? item.ammo_worth : item.worth);
    const float price = worth * character.rules().table("Barter_Buy_Adjustment", haggle_index(character), 1.0f);
    return static_cast<int>(price);
}

int sell_price(const sim::Character& character, const formats::ItemDef& item) {
    const float worth = static_cast<float>(item.player_sell);
    const float price = worth * character.rules().table("Barter_Sell_Adjustment", haggle_index(character), 1.0f);
    return static_cast<int>(price);
}

} // namespace openbl::game
