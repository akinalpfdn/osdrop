// The stage of a shared window: its size and scale, its place off the desktop, and input on it.
#include <osdrop/win/window_stage.hpp>

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace {

using osdrop::win::Pixel;
using osdrop::win::PixelRect;
using osdrop::win::PixelSize;
using osdrop::win::StageSize;

/// The maintainer's PC: the main monitor, and a lower one to its right.
constexpr std::array<PixelRect, 2> kDesktop{
    PixelRect{.left = 0, .top = 0, .right = 2560, .bottom = 1440},
    PixelRect{.left = 2560, .top = 200, .right = 4480, .bottom = 1280}};

PixelRect rect_at(Pixel origin, PixelSize size) {
    return {.left = origin.x,
            .top = origin.y,
            .right = origin.x + size.width,
            .bottom = origin.y + size.height};
}

TEST(WindowStage, HasTwicePerPointPixelsAndRoomForATaskbar) {
    const StageSize size = osdrop::win::stage_for_window({.width = 1201, .height = 800}, 96);
    EXPECT_EQ(size.picture, (PixelSize{.width = 2402, .height = 1600}));
    EXPECT_EQ(size.scale_percent, 200U);
    EXPECT_EQ(size.monitor(), (PixelSize{.width = 2402, .height = 1696}));
}

TEST(WindowStage, KeepsAWindowsPointsFromAScaledMonitor) {
    EXPECT_EQ(osdrop::win::stage_for_window({.width = 1800, .height = 1200}, 144),
              osdrop::win::stage_for_points({.width = 1200, .height = 800}));
    EXPECT_EQ(osdrop::win::stage_for_window({.width = 1200, .height = 800}, 0),
              osdrop::win::stage_for_points({.width = 1200, .height = 800}))
        << "a monitor whose scale is not known";
}

TEST(WindowStage, TakesASmallerScaleWhenTheEncoderCannotTakeThePicture) {
    const StageSize maximised = osdrop::win::stage_for_points({.width = 2560, .height = 1392});
    EXPECT_EQ(maximised.scale_percent, 150U);
    EXPECT_EQ(maximised.picture, (PixelSize{.width = 3840, .height = 2088}));
    const StageSize largest = osdrop::win::stage_for_points({.width = 9000, .height = 9000});
    EXPECT_EQ(largest.scale_percent, 100U);
    EXPECT_EQ(largest.picture, osdrop::win::kLargestPicture);
}

TEST(WindowStage, KeepsItsPointsAtTheScaleWindowsOffers) {
    const StageSize size = osdrop::win::stage_for_points({.width = 1000, .height = 800}, 150);
    EXPECT_EQ(size.picture, (PixelSize{.width = 1500, .height = 1200}));
    EXPECT_EQ(size.scale_percent, 150U);
    EXPECT_EQ(osdrop::win::stage_for_points({.width = 1000, .height = 800}, 0).scale_percent, 100U);
}

TEST(WindowStage, IsNeverSmallerThanWindowsNeedsForTheScaleAndAlwaysEven) {
    const StageSize smallest = osdrop::win::stage_for_points({.width = 1, .height = 1});
    EXPECT_EQ(smallest.picture, (PixelSize{.width = 1600, .height = 1280}));
    for (std::int32_t width = 801; width < 4096; width += 97) {
        const StageSize size = osdrop::win::stage_for_points({.width = width, .height = 1151});
        EXPECT_EQ(size.picture.width % 2, 0) << width;
        EXPECT_EQ(size.picture.height % 2, 0) << width;
        EXPECT_EQ(size.monitor().height % 2, 0) << width;
        EXPECT_LE(size.picture.width, osdrop::win::kLargestPicture.width) << width;
    }
}

TEST(WindowStage, StandsOffACornerOfTheDesktopTheBottomLeftOneFirst) {
    const PixelSize size{.width = 1600, .height = 1000};
    const std::vector<Pixel> places = osdrop::win::stage_places(size, kDesktop);
    ASSERT_EQ(places.size(), 4U);
    EXPECT_EQ(places.at(0), (Pixel{.x = -1600, .y = 1440}));
    EXPECT_EQ(places.at(1), (Pixel{.x = -1600, .y = -1000}));
    EXPECT_EQ(places.at(2), (Pixel{.x = 4480, .y = 1280}));
    EXPECT_EQ(places.at(3), (Pixel{.x = 4480, .y = -800}));
    for (const Pixel place : places) {
        EXPECT_TRUE(osdrop::win::stands_apart(rect_at(place, size), kDesktop));
    }
    EXPECT_TRUE(osdrop::win::stage_places(size, {}).empty());
}

TEST(WindowStage, SeveralStandApartFromEachOther) {
    std::vector<PixelRect> monitors(kDesktop.begin(), kDesktop.end());
    for (const PixelSize size :
         {PixelSize{.width = 1600, .height = 1000}, PixelSize{.width = 3200, .height = 2000},
          PixelSize{.width = 1600, .height = 1376}, PixelSize{.width = 2000, .height = 1400}}) {
        const PixelRect stage = rect_at(osdrop::win::stage_places(size, monitors).front(), size);
        EXPECT_TRUE(osdrop::win::stands_apart(stage, monitors));
        monitors.push_back(stage);
    }
}

TEST(WindowStage, DoesNotStandApartBesideOrOverAnotherMonitor) {
    EXPECT_FALSE(osdrop::win::stands_apart(
        {.left = 4480, .top = 1279, .right = 5000, .bottom = 2000}, kDesktop));
    EXPECT_FALSE(osdrop::win::stands_apart({.left = -100, .top = 1440, .right = 1, .bottom = 2000},
                                           kDesktop));
    EXPECT_FALSE(osdrop::win::stands_apart({.left = 100, .top = 100, .right = 200, .bottom = 200},
                                           kDesktop));
}

TEST(WindowStage, StandsClearWithoutAPixelRowOrColumnInCommon) {
    // Measured: Windows left the first where it was put and moved the other two.
    EXPECT_TRUE(osdrop::win::stands_clear({.left = -1972, .top = 1440, .right = 0, .bottom = 2922},
                                          kDesktop));
    EXPECT_FALSE(osdrop::win::stands_clear(
        {.left = 4480, .top = 1280, .right = 6080, .bottom = 2280}, kDesktop));
    const PixelRect above{.left = -1972, .top = -1482, .right = 0, .bottom = 0};
    EXPECT_FALSE(osdrop::win::stands_clear({.left = -1700, .top = 1440, .right = 0, .bottom = 2936},
                                           std::vector<PixelRect>{above}));
}

TEST(WindowStage, PutsInputOnThePictureAndNeverBesideIt) {
    const PixelRect picture{.left = -1600, .top = 1440, .right = 0, .bottom = 2440};
    EXPECT_EQ(osdrop::win::stage_point(0, 0, picture), (Pixel{.x = -1600, .y = 1440}));
    EXPECT_EQ(osdrop::win::stage_point(100 * 16 + 15, 50 * 16, picture),
              (Pixel{.x = -1500, .y = 1490}));
    EXPECT_EQ(osdrop::win::stage_point(-900, 5'000'000, picture), (Pixel{.x = -1600, .y = 2439}));
    EXPECT_EQ(osdrop::win::stage_point(1600 * 16, 1000 * 16, picture), (Pixel{.x = -1, .y = 2439}));
}

TEST(WindowStage, AWindowGoesBackToItsPlaceOrToTheMainMonitorWhenThatIsGone) {
    const PixelRect on_second{.left = 2600, .top = 300, .right = 3600, .bottom = 1100};
    EXPECT_EQ(osdrop::win::place_back(on_second, kDesktop), on_second);
    const std::array<PixelRect, 1> main{kDesktop.front()};
    EXPECT_EQ(osdrop::win::place_back(on_second, main),
              (PixelRect{.left = 780, .top = 320, .right = 1780, .bottom = 1120}));
    const PixelRect large{.left = 2600, .top = 300, .right = 6600, .bottom = 2100};
    EXPECT_EQ(osdrop::win::place_back(large, main), main.front());
    EXPECT_EQ(osdrop::win::place_back(large, {}), large) << "no monitor is known";
}

} // namespace
