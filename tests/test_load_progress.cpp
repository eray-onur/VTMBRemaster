#include "openbl/core/jobs.hpp"
#include "openbl/core/load_progress.hpp"

#include <doctest/doctest.h>

#include <thread>
#include <vector>

using openbl::core::LoadProgress;
using Stage = LoadProgress::Stage;

TEST_CASE("Load progress: grows from stage to stage to full") {
    std::vector<float> shown;
    LoadProgress load([&](float p) { shown.push_back(p); }, std::chrono::milliseconds(0));
    LoadProgress::enter(Stage::Session);
    LoadProgress::enter(Stage::Map);
    LoadProgress::within(1, 2);
    LoadProgress::enter(Stage::Read);
    const float begun = load.progress();
    LoadProgress::within(1, 2);
    const float half = load.progress();
    LoadProgress::enter(Stage::World);
    CHECK(begun < half);
    CHECK(half < load.progress());
    LoadProgress::enter(Stage::Send);
    CHECK(load.progress() < 1.0f);
    load.finish();
    CHECK(load.progress() == 1.0f);
    REQUIRE(shown.size() > 6);
    for (std::size_t i = 1; i < shown.size(); ++i) {
        CHECK(shown[i] >= shown[i - 1]);
    }
    CHECK(shown.back() == 1.0f);
}

TEST_CASE("Load progress: a second one beside a load does nothing") {
    LoadProgress one(nullptr), other(nullptr);
    LoadProgress::enter(Stage::Start);
    LoadProgress::within(1, 1);
    CHECK(one.progress() > 0.0f);
    other.finish();
    CHECK(other.progress() == 0.0f);
}

TEST_CASE("Load progress: only the loading thread moves it, none without a load") {
    LoadProgress::enter(Stage::Props); // Nothing is watching: nothing happens.
    int shown = 0;
    const auto me = std::this_thread::get_id();
    LoadProgress load(
        [&](float) {
            CHECK(std::this_thread::get_id() == me);
            ++shown;
        },
        std::chrono::milliseconds(0));
    LoadProgress::enter(Stage::Read);
    openbl::core::JobPool pool(3);
    pool.parallel_for(1000, [](std::size_t i) { LoadProgress::within(i, 1000); });
    std::thread([] { LoadProgress::enter(Stage::Send); }).join();
    CHECK(load.progress() < 0.9f);
    CHECK(shown > 0);
}
