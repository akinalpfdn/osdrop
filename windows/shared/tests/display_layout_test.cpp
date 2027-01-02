// Where the user's displays and the stages belong, and what of Windows' moves is undone.
#include <osdrop/win/display_layout.hpp>
#include <osdrop/win/window_stage.hpp>

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using osdrop::win::DisplayLayout;
using osdrop::win::Pixel;
using osdrop::win::PixelRect;
using osdrop::win::PixelSize;
using osdrop::win::ShownDisplay;
using Displays = std::vector<ShownDisplay>;

constexpr PixelSize kStage{.width = 1972, .height = 1482};

ShownDisplay display(std::wstring name, Pixel at, PixelSize size, bool stage = false) {
    return {.name = std::move(name),
            .rect = {.left = at.x,
                     .top = at.y,
                     .right = at.x + size.width,
                     .bottom = at.y + size.height},
            .stage = stage};
}

const ShownDisplay kMain = display(L"1", {.x = 0, .y = 0}, {.width = 2560, .height = 1440});

ShownDisplay second(Pixel at = {.x = 2560, .y = 200}) {
    return display(L"2", at, {.width = 1920, .height = 1080});
}

ShownDisplay stage(std::wstring name, Pixel at, PixelSize size = kStage) {
    return display(std::move(name), at, size, true);
}

Pixel origin(const PixelRect& rect) {
    return {.x = rect.left, .y = rect.top};
}

class DisplayLayoutTest : public testing::Test {
protected:
    void change(const Displays& before) {
        layout.changing(before, now);
        layout.changed(now);
    }

    DisplayLayout layout;
    DisplayLayout::Clock::time_point now{std::chrono::hours(1)};
};

TEST_F(DisplayLayoutTest, PutsTheUsersDisplaysBackWhenAStageMovedThem) {
    change(Displays{kMain, second()});
    const Pixel place = layout.add(L"S", kStage);
    EXPECT_EQ(place, (Pixel{.x = -1972, .y = 1440}));
    const auto moves = layout.moves(
        Displays{kMain, second({.x = 4532, .y = 0}), stage(L"S", {.x = 2560, .y = 0})}, now);
    EXPECT_EQ(moves,
              (std::map<std::wstring, PixelRect>{
                  {L"1", kMain.rect}, {L"2", second().rect}, {L"S", stage(L"S", place).rect}}));
    EXPECT_TRUE(layout.moves(Displays{kMain, second(), stage(L"S", place)}, now).empty());
}

TEST_F(DisplayLayoutTest, PutsThemBackAlsoWhenAStageTookLongToCome) {
    layout.changing(Displays{kMain, second()}, now);
    now += std::chrono::seconds(5);
    const Displays moved{kMain, second({.x = 4532, .y = 0}), stage(L"S", {.x = 2560, .y = 0})};
    layout.changed(now);
    layout.add(L"S", kStage);
    EXPECT_EQ(origin(layout.moves(moved, now).at(L"2")), (Pixel{.x = 2560, .y = 200}));
}

TEST_F(DisplayLayoutTest, PutsThemBackAfterTheLastStageWent) {
    change(Displays{kMain, second()});
    layout.add(L"S", kStage);
    now += std::chrono::minutes(5);
    change(Displays{kMain, second(), stage(L"S", {.x = -1972, .y = 1440})});
    layout.remove(L"S");
    const auto moves = layout.moves(Displays{kMain, second({.x = 2560, .y = 0})}, now);
    EXPECT_EQ(origin(moves.at(L"2")), (Pixel{.x = 2560, .y = 200}));
}

TEST_F(DisplayLayoutTest, KeepsWhatTheUserChangesMeanwhile) {
    change(Displays{kMain, second()});
    const Pixel place = layout.add(L"S", kStage);
    now += std::chrono::minutes(1);
    const Displays moved{kMain, second({.x = 2560, .y = 300}), stage(L"S", place)};
    EXPECT_TRUE(layout.moves(moved, now).empty());
    change(moved);
    const auto moves =
        layout.moves(Displays{kMain, second({.x = 4480, .y = 0}), stage(L"S", place)}, now);
    EXPECT_EQ(origin(moves.at(L"2")), (Pixel{.x = 2560, .y = 300}));
}

TEST_F(DisplayLayoutTest, MovesAStageOutOfTheWayOfTheUsersDisplays) {
    change(Displays{kMain, second()});
    const Pixel place = layout.add(L"S", kStage);
    now += std::chrono::minutes(1);
    const ShownDisplay left = second({.x = -1920, .y = 1000}); // where the stage is
    const auto moves = layout.moves(Displays{kMain, left, stage(L"S", place)}, now);
    EXPECT_EQ(origin(moves.at(L"2")), (Pixel{.x = -1920, .y = 1000}));
    EXPECT_TRUE(
        osdrop::win::stands_apart(moves.at(L"S"), std::vector<PixelRect>{kMain.rect, left.rect}));
}

TEST_F(DisplayLayoutTest, DoesNotRepeatATryThatWindowsDidNotFollow) {
    change(Displays{kMain, second()});
    layout.add(L"S", kStage);
    const Displays refused{kMain, second({.x = 4532, .y = 0}), stage(L"S", {.x = 2560, .y = 0})};
    EXPECT_FALSE(layout.moves(refused, now).empty());
    layout.tried(refused);
    EXPECT_TRUE(layout.moves(refused, now).empty());
    const Displays another{kMain, second({.x = 6480, .y = 0}), stage(L"S", {.x = 2560, .y = 0})};
    EXPECT_FALSE(layout.moves(another, now).empty()) << "a new arrangement gets a new try";
}

TEST_F(DisplayLayoutTest, LeavesAStageAloneThatHasNoPlaceYet) {
    change(Displays{kMain, second()});
    const Displays arrived{kMain, second(), stage(L"S", {.x = 4480, .y = 0})};
    EXPECT_TRUE(layout.moves(arrived, now).empty());
}

TEST_F(DisplayLayoutTest, GivesAStageItsSizeBack) {
    change(Displays{kMain, second()});
    const Pixel place = layout.add(L"S", kStage);
    const auto moves = layout.moves(
        Displays{kMain, second(), stage(L"S", place, {.width = 3420, .height = 2214})}, now);
    EXPECT_EQ(moves.at(L"S"), stage(L"S", place).rect);
}

TEST_F(DisplayLayoutTest, KeepsStagesWhereWindowsLeavesThem) {
    change(Displays{kMain, second()});
    std::vector<PixelRect> all{kMain.rect, second().rect};
    for (const std::wstring name : {L"A", L"B", L"C", L"D", L"E"}) {
        const PixelRect rect = stage(name, layout.add(name, kStage)).rect;
        EXPECT_TRUE(osdrop::win::stands_clear(rect, all)) << "no row or column with another";
        all.push_back(rect);
    }
}

TEST_F(DisplayLayoutTest, MovesTheOuterStagesUpWhenTheInnerOneGoes) {
    change(Displays{kMain, second()});
    const Pixel inner = layout.add(L"A", kStage);
    const Pixel outer = layout.add(L"B", kStage);
    EXPECT_EQ(outer, (Pixel{.x = -2 * 1972, .y = 1440 + 1482}));
    layout.remove(L"A");
    EXPECT_EQ(layout.add(L"B", kStage), inner);
    EXPECT_EQ(layout.add(L"C", kStage), outer);
    layout.remove(L"C");
    EXPECT_EQ(layout.add(L"B", kStage), inner) << "the inner one stays";
}

} // namespace
