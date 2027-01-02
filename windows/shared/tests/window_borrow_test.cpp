// The other computer's input in a shared window: this PC's cursor borrowed and given back.
#include <osdrop/win/window_borrow.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <vector>

namespace {

using namespace std::chrono_literals;
using osdrop::win::Pixel;
using osdrop::win::PixelRect;
using osdrop::win::WindowBorrow;

constexpr Pixel kHome{.x = 400, .y = 300};
constexpr PixelRect kPicture{.left = -1600, .top = 1440, .right = 0, .bottom = 2720};

class FakeDevice final : public osdrop::win::BorrowableInput {
public:
    Pixel cursor() override { return at; }
    bool take() override {
        ++takes;
        return available;
    }
    void inject(const osdrop_input& input) override { inputs.push_back(input); }
    void give_back(std::optional<Pixel> cursor) override { given_back.push_back(cursor); }

    Pixel at = kHome;
    bool available = true;
    int takes = 0;
    std::vector<osdrop_input> inputs;
    std::vector<std::optional<Pixel>> given_back;
};

osdrop_input input_at(osdrop_input_kind kind, std::int32_t x, std::int32_t y) {
    osdrop_input input{};
    input.kind = kind;
    input.x = x;
    input.y = y;
    return input;
}

class WindowBorrowTest : public testing::Test {
protected:
    FakeDevice device;
    WindowBorrow::Clock::time_point now{1h};
    WindowBorrow borrow{device, [this] { return now; }};
    osdrop_input move = input_at(OSDROP_INPUT_POINTER, 160, 320);
};

TEST_F(WindowBorrowTest, PutsInputOnThePictureAndTheCursorBackAfterwards) {
    borrow.apply(move);
    EXPECT_TRUE(device.inputs.empty()) << "the other computer's cursor is not in the window";

    borrow.begin(kPicture);
    EXPECT_EQ(device.takes, 0) << "nothing is taken before there is input";
    borrow.apply(move);
    borrow.apply(input_at(OSDROP_INPUT_KEY, 7, 9));
    ASSERT_EQ(device.inputs.size(), 2U);
    EXPECT_EQ(device.inputs.at(0).x, -1590 * 16);
    EXPECT_EQ(device.inputs.at(0).y, 1460 * 16);
    EXPECT_EQ(device.inputs.at(1).x, 7) << "a key has no position";
    EXPECT_EQ(device.takes, 1);

    device.at = {.x = -1590, .y = 1460};
    borrow.begin(kPicture); // the keyboard came too
    borrow.end();
    EXPECT_EQ(device.given_back, (std::vector<std::optional<Pixel>>{kHome}));
    borrow.end();
    borrow.apply(move);
    EXPECT_EQ(device.given_back.size(), 1U);
    EXPECT_EQ(device.inputs.size(), 2U);
}

TEST_F(WindowBorrowTest, LeavesACursorThatCameBackWithTheWindow) {
    borrow.begin(kPicture);
    borrow.apply(move);
    borrow.end(true);
    EXPECT_EQ(device.given_back, (std::vector<std::optional<Pixel>>{std::nullopt}));
}

TEST_F(WindowBorrowTest, LeavesACursorItNeverTook) {
    borrow.begin(kPicture);
    borrow.end();
    EXPECT_TRUE(device.given_back.empty());
}

TEST_F(WindowBorrowTest, GivesTheCursorToThisPcsUserAtOnceAndWaitsUntilTheyStop) {
    borrow.begin(kPicture);
    borrow.apply(move);
    device.at = {.x = -1590, .y = 1460};
    borrow.used_locally();
    EXPECT_EQ(device.given_back, (std::vector<std::optional<Pixel>>{kHome}))
        << "it was on a monitor nobody sees";

    device.at = {.x = 340, .y = 260};
    now += 900ms;
    borrow.apply(move);
    borrow.used_locally();
    now += 900ms;
    borrow.apply(move);
    EXPECT_EQ(device.inputs.size(), 1U) << "still in use";
    EXPECT_EQ(device.given_back.size(), 1U) << "and the cursor is left alone";

    now += 200ms;
    borrow.apply(move);
    EXPECT_EQ(device.inputs.size(), 2U);
    EXPECT_EQ(device.takes, 2);
    borrow.end();
    EXPECT_EQ(device.given_back.back(), (Pixel{.x = 340, .y = 260})) << "where its user left it";
}

TEST_F(WindowBorrowTest, LeavesACursorItsUserMovesOnTheirOwnMonitors) {
    borrow.begin(kPicture);
    borrow.apply(input_at(OSDROP_INPUT_KEY, 0, 0));
    device.at = {.x = 1000, .y = 500};
    borrow.used_locally();
    EXPECT_EQ(device.given_back, (std::vector<std::optional<Pixel>>{std::nullopt}))
        << "keys are released, the cursor stays";
}

TEST_F(WindowBorrowTest, TriesAgainWhenInjectionWasNotPossible) {
    device.available = false;
    borrow.begin(kPicture);
    borrow.apply(move);
    EXPECT_TRUE(device.inputs.empty());
    device.available = true;
    borrow.apply(move);
    EXPECT_EQ(device.inputs.size(), 1U);
}

} // namespace
