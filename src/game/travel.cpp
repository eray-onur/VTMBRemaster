#include "openbl/game/travel.hpp"

#include "openbl/formats/path.hpp"

#include <cstdlib>

namespace openbl::game {

std::array<TravelDestination, 12> travel_destinations(bool sewer) {
    std::array<TravelDestination, 12> d{{
        {"santamonica", "santamonica", "sm_hub_1", "Santamonica_Open", 256, 256, 171, 171, 264, 526},
        {"museum", "museum", "la_museum_1", "Museum_Open", 128, 128, 117, 80, 509, 512},
        {"hollywood", "hollywood", "hw_hub_1", "Hollywood_Open", 256, 256, 171, 171, 481, 314},
        {"groutmansion", "grout", "la_malkavian_1", "Mansion_Open", 256, 128, 189, 84, 819, 122},
        {"griffith", "griffith", "sp_observatory_1", "Griffith_Open", 256, 128, 156, 81, 595, 226},
        {"giovanni", "giovanni", "sp_giovanni_1", "Giovanni_Open", 256, 128, 234, 128, 330, 93},
        {"downtown", "downtown", "la_hub_1", "Downtown_Open", 256, 256, 171, 171, 690, 402},
        {"dane", "dane", "la_dane_1", "Dane_Open", 256, 128, 179, 81, 77, 682},
        {"chinatown", "chinatown", "ch_hub_1", "Chinatown_Open", 256, 256, 171, 171, 804, 226},
        {"society", "society", "sp_soc_1", "Society_Open", 256, 128, 203, 79, 2, 433},
        {"609", "609", "hw_609_1", "Kingsway_Open", 256, 128, 165, 85, 386, 226},
        {"downtown", "downtown", "sp_ninesintro", "Ninesintro_Open", 256, 256, 171, 171, 690, 402},
    }};
    if (sewer) {
        d[10].w = 169;
        d[10].x = 377;
        d[10].y = 222;
    }
    return d;
}

TravelTransition travel_transition(bool sewer, std::size_t index) {
    const auto d = travel_destinations(sewer);
    return {sewer ? "sewer_map_landmark" : "taxi_landmark", sewer ? "sewer_map_trigger" : "taxi_trigger",
            std::string(d.at(index).map)};
}

std::vector<LoadingTip> parse_loading_tips(const formats::KvDocument& doc) {
    std::vector<LoadingTip> out;
    auto text = [](const formats::KvNode& n, std::string_view key) {
        const formats::KvNode* k = n.find(key);
        return k && !k->is_block ? k->value : std::string();
    };
    for (const formats::KvNode& root : doc.roots) {
        if (!root.is_block || !formats::iequals(root.key, "LoadingTips")) {
            continue;
        }
        for (const formats::KvNode& section : root.children) {
            if (!section.is_block) {
                continue;
            }
            for (const formats::KvNode& tip : section.children) {
                if (!tip.is_block || !formats::iequals(tip.key, "Tip")) {
                    continue;
                }
                LoadingTip t;
                t.type = text(tip, "Type");
                t.story_state = std::atoi(text(tip, "StoryState").c_str());
                t.size = text(tip, "Size");
                t.template_name = text(tip, "CharTemplate");
                t.text = text(tip, "Text");
                if (!t.text.empty()) {
                    out.push_back(std::move(t));
                }
            }
        }
    }
    return out;
}

std::optional<LoadingTip> pick_loading_tip(const std::vector<LoadingTip>& tips, int story_state,
                                           std::string_view template_name, std::mt19937& rng) {
    std::vector<const LoadingTip*> fit;
    for (const LoadingTip& t : tips) {
        if (t.story_state == story_state &&
            (t.template_name.empty() || formats::iequals(t.template_name, template_name))) {
            fit.push_back(&t);
        }
    }
    if (fit.empty()) {
        // None for this story state: client.dll asks again for state 0
        // (0x10151c9e).
        return story_state != 0 ? pick_loading_tip(tips, 0, template_name, rng) : std::nullopt;
    }
    return *fit[std::uniform_int_distribution<std::size_t>(0, fit.size() - 1)(rng)];
}

} // namespace openbl::game
