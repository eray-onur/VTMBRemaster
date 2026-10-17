#include "openbl/game/barter.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::game {

namespace {

int haggle_index(const sim::Character& character) {
    return std::max(0, character.trait("Haggle").value_or(1) - 1);
}

} // namespace

std::vector<std::string> stock(const formats::Vendor& vendor, int stage, int vendor_state) {
    std::vector<std::string> out;
    for (const auto& item : vendor.items) {
        if (!item.ammo_only && item.min_stage <= stage && item.min_vendor_state <= vendor_state &&
            std::find(out.begin(), out.end(), item.internal_name) == out.end()) {
            out.push_back(item.internal_name);
        }
    }
    return out;
}

int buy_price(const sim::Character& character, const formats::ItemDef& item) {
    return static_cast<int>(
        std::lround(item.worth * character.rules().table("Barter_Buy_Adjustment", haggle_index(character), 1.0f)));
}

int sell_price(const sim::Character& character, const formats::ItemDef& item) {
    return static_cast<int>(
        std::lround(item.worth * character.rules().table("Barter_Sell_Adjustment", haggle_index(character), 1.0f)));
}

} // namespace openbl::game
