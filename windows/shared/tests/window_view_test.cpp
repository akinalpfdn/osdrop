#include <osdrop/win/window_view.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace {

using osdrop::win::fit_picture;
using osdrop::win::initial_client;
using osdrop::win::PixelSize;
using osdrop::win::ViewRect;
using osdrop::win::WindowView;
using std::chrono::milliseconds;
using Texts = std::vector<std::string>;

TEST(WindowView, FitsThePictureInTheClientArea) {
    EXPECT_EQ(fit_picture({2000, 1000}, {1000, 500}), (ViewRect{0, 0, 1000, 500}));
    EXPECT_EQ(fit_picture({2000, 1000}, {1000, 700}), (ViewRect{0, 100, 1000, 600}));
    EXPECT_EQ(fit_picture({1000, 2000}, {1000, 1000}), (ViewRect{250, 0, 750, 1000}));
    EXPECT_EQ(fit_picture({0, 0}, {1000, 1000}), ViewRect{});
    EXPECT_EQ(fit_picture({10, 10}, {0, 500}), ViewRect{}) << "a minimised window";
}

TEST(WindowView, StartsAsLargeAsOnItsOwnComputer) {
    const PixelSize screen{1920, 1040};
    // 900 x 630 points at two pixels each.
    EXPECT_EQ(initial_client({1800, 1260}, 200, 96, screen), (PixelSize{900, 630}));
    EXPECT_EQ(initial_client({1800, 1260}, 200, 144, screen), (PixelSize{1350, 945})) << "150%";
    EXPECT_EQ(initial_client({1800, 1260}, 200, 192, {3840, 2080}), (PixelSize{1800, 1260}))
        << "200%: each pixel shown as it is";
    EXPECT_EQ(initial_client({2940, 1912}, 100, 96, screen), (PixelSize{1599, 1040}))
        << "made smaller to fit, in shape";
    EXPECT_EQ(initial_client({2940, 1912}, 0, 96, screen), PixelSize{});
}

struct WindowViewInput : ::testing::Test {
    Texts texts;
    // The picture has two pixels per client pixel, with bars of 100 above and below it.
    WindowView view{{2000, 1000},
                    {.interval = milliseconds(500), .width = 4, .height = 4},
                    {.presence =
                         [this](const osdrop_window_presence& p) {
                             texts.push_back("presence " + std::to_string(p.hovered) +
                                             std::to_string(p.keyboard) +
                                             std::to_string(p.caps_lock) + " " +
                                             std::to_string(p.modifiers));
                         },
                     .input = [this](const osdrop_input& i) { texts.push_back(describe(i)); }}};
    WindowView::Clock::time_point now{};

    void SetUp() override { view.set_client({1000, 700}); }
    static std::string describe(const osdrop_input& i) {
        const std::string at = std::to_string(i.x / 16) + "," + std::to_string(i.y / 16);
        switch (i.kind) {
        case OSDROP_INPUT_POINTER:
            return "move " + at;
        case OSDROP_INPUT_KEY:
            return "key " + std::to_string(i.usage) + " " + std::to_string(i.action);
        case OSDROP_INPUT_BUTTON:
            return "button" + std::to_string(i.button) + " " + std::to_string(i.action) + " x" +
                   std::to_string(i.click_count) + " " + at;
        default:
            return "scroll " + std::to_string(i.dx) + "," + std::to_string(i.dy);
        }
    }
    Texts taken() { return std::exchange(texts, {}); }
};

TEST_F(WindowViewInput, TheMouseCountsOnlyOverThePicture) {
    view.mouse_moved({500, 50});
    view.button(0, true, {500, 50}, now);
    view.button(0, false, {500, 50}, now);
    view.wheel({.vertical = 120, .horizontal = 0}, {500, 50});
    EXPECT_EQ(taken(), (Texts{"presence 000 0"})) << "in the bar above it";
    view.mouse_moved({10, 110});
    view.mouse_moved({20, 110});
    view.wheel({.vertical = 120, .horizontal = 0}, {20, 110});
    view.mouse_left();
    EXPECT_EQ(taken(), (Texts{"presence 100 0", "move 20,20", "move 40,20", "scroll 0,256",
                              "presence 000 0"}));
}

TEST_F(WindowViewInput, ADragKeepsTheMouseUntilItsButtonIsReleased) {
    view.button(0, true, {0, 100}, now);
    EXPECT_TRUE(view.holds_buttons());
    view.mouse_moved({-10, 90});
    view.mouse_left();
    view.button(0, false, {-10, 90}, now);
    EXPECT_EQ(taken(), (Texts{"presence 100 0", "button0 1 x1 0,0", "move -20,-20",
                              "button0 2 x1 -20,-20", "presence 000 0"}));
    EXPECT_FALSE(view.holds_buttons());
}

TEST_F(WindowViewInput, ReleasesWhatIsHeldWhenTheMouseIsTakenAway) {
    view.button(0, true, {0, 100}, now);
    view.button(1, true, {0, 100}, now);
    view.mouse_moved({-10, 90});
    static_cast<void>(taken());
    view.release_buttons();
    EXPECT_FALSE(view.holds_buttons());
    view.release_buttons();
    EXPECT_EQ(taken(), (Texts{"button0 2 x1 -20,-20", "button1 2 x1 -20,-20", "presence 000 0"}));
}

TEST_F(WindowViewInput, CountsDoubleClicksWithThisPcsSettings) {
    const auto click = [&](osdrop::win::Pixel at) {
        view.button(0, true, at, now);
        view.button(0, false, at, now);
    };
    click({100, 200});
    now += milliseconds(300);
    click({101, 201});
    now += milliseconds(501);
    click({101, 201});
    now += milliseconds(100);
    click({110, 201});
    now += milliseconds(100);
    view.button(1, true, {110, 201}, now);
    Texts counts;
    for (const std::string& text : taken()) {
        if (text.starts_with("button") && text[8] == '1') {
            counts.push_back(text.substr(0, 12));
        }
    }
    EXPECT_EQ(counts, (Texts{"button0 1 x1", "button0 1 x2", "button0 1 x1", "button0 1 x1",
                             "button1 1 x1"}));
}

TEST_F(WindowViewInput, KeysCountWhileTheWindowHasTheKeyboard) {
    constexpr osdrop::win::ScanCode kA{.code = 0x1E, .extended = false};
    view.key(kA, true);
    EXPECT_EQ(taken(), Texts{});
    view.focused(0b1, true);
    view.key(kA, true);
    view.key(kA, true);
    view.key(kA, false);
    view.key({.code = 0x7F, .extended = true}, true);
    view.caps_lock(false);
    view.unfocused();
    view.key(kA, false);
    view.caps_lock(true);
    EXPECT_EQ(taken(), (Texts{"presence 011 1", "key 4 1", "key 4 3", "key 4 2", "presence 010 0",
                              "presence 000 0"}));
}

TEST_F(WindowViewInput, ALargerWindowMovesThePositionsWithThePicture) {
    view.set_client({2000, 1000});
    view.mouse_moved({500, 250});
    EXPECT_EQ(taken().back(), "move 500,250");
    view.set_picture({1000, 500});
    view.mouse_moved({500, 250});
    EXPECT_EQ(taken().back(), "move 250,125");
}

} // namespace
