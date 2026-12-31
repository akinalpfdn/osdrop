#include <osdrop/win/window_sizing.hpp>

#include <gtest/gtest.h>

#include <optional>

namespace {

using osdrop::win::PixelSize;
using osdrop::win::WindowSizing;

constexpr PixelSize kScreen{.width = 1920, .height = 1040};

struct WindowSizingTest : ::testing::Test {
    WindowSizing sizing{{.width = 1800, .height = 1260}, 200}; // 900 x 630 points
    void SetUp() override { sizing.settled({.width = 900, .height = 630}, 96); }
};

TEST_F(WindowSizingTest, AsksForTheSizeTheUserGaveInPointsOfTheOwner) {
    EXPECT_EQ(sizing.resized({.width = 960, .height = 1009}, 96), (PixelSize{960, 1009}));
    EXPECT_EQ(sizing.resized({.width = 960, .height = 1009}, 96), std::nullopt) << "asked already";
    EXPECT_EQ(sizing.resized({.width = 1200, .height = 900}, 144), (PixelSize{800, 600}))
        << "at 150%";
}

TEST_F(WindowSizingTest, AsksForNothingWhenTheSizeMeansTheSame) {
    EXPECT_EQ(sizing.resized({.width = 900, .height = 630}, 96), std::nullopt) << "only moved";
    EXPECT_EQ(sizing.resized({.width = 1125, .height = 788}, 120), std::nullopt)
        << "moved to a monitor at 125%";
    EXPECT_EQ(sizing.resized({.width = 0, .height = 0}, 96), std::nullopt) << "minimised";
    EXPECT_EQ(sizing.resized({.width = 900, .height = 630}, 96), std::nullopt) << "and restored";
}

TEST_F(WindowSizingTest, FollowsTheSizeTheAppTook) {
    EXPECT_FALSE(sizing.follows({.width = 1800, .height = 1260}, 200)) << "a new title";
    ASSERT_TRUE(sizing.resized({.width = 300, .height = 400}, 96).has_value());
    // The app's smallest size.
    EXPECT_TRUE(sizing.follows({.width = 1280, .height = 960}, 200));
    const PixelSize client = sizing.client(96, kScreen);
    EXPECT_EQ(client, (PixelSize{640, 480}));
    sizing.settled(client, 96);
    EXPECT_EQ(sizing.resized(client, 96), std::nullopt) << "its own change asks for nothing";

    ASSERT_TRUE(sizing.resized({.width = 500, .height = 480}, 96).has_value());
    EXPECT_TRUE(sizing.follows({.width = 1280, .height = 960}, 200))
        << "the app keeps that size, and the window goes back to it";
    EXPECT_FALSE(sizing.follows({.width = 1280, .height = 960}, 200));
}

TEST_F(WindowSizingTest, SettlesAtEveryScaleOfThisPc) {
    // Whatever the scale, the client area made for a picture means the picture's own points.
    for (const std::uint32_t dpi : {96U, 120U, 144U, 168U, 192U, 240U}) {
        for (std::int32_t points = 640; points <= 1000; points += 2) {
            ASSERT_TRUE(sizing.follows({.width = points * 2, .height = points * 2 + 4}, 200));
            const PixelSize client = sizing.client(dpi, {.width = 8000, .height = 8000});
            sizing.settled({.width = points, .height = points + 2}, 96);
            EXPECT_EQ(sizing.resized(client, dpi), std::nullopt) << points << " at " << dpi;
        }
    }
}

TEST_F(WindowSizingTest, StaysWithinWhatTheProtocolCarries) {
    EXPECT_EQ(sizing.resized({.width = 20000, .height = 5}, 96), (PixelSize{8192, 5}));
}

TEST(WindowSizing, AHeldWindowIsGrabbedBesideItsIconAndButtons) {
    using osdrop::win::grab_of;
    using osdrop::win::held_at;
    EXPECT_EQ(held_at(1000, 400, 96), 400);
    EXPECT_EQ(held_at(1000, 0, 96), 48) << "the icon opens a menu";
    EXPECT_EQ(held_at(1000, 1000, 96), 840) << "the buttons close and resize";
    EXPECT_EQ(held_at(1000, 1000, 192), 680) << "they are larger on a scaled monitor";
    EXPECT_EQ(held_at(100, 900, 96), 48);
    EXPECT_EQ(grab_of(250, 1000), 250);
    EXPECT_EQ(grab_of(-5, 1000), 0);
    EXPECT_EQ(grab_of(1200, 1000), 1000);
    EXPECT_EQ(grab_of(5, 0), 0);
}

} // namespace
