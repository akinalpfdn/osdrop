// Windows dragged across computers by their title bar, over the simulated network
// (docs/PROTOCOL.md, "Window drags"): away from the controller and from a computer it controls,
// back to their owner, and every way the button is let go.

#include "control_fixture.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace osdrop::test::control_fixture; // NOLINT(google-build-using-namespace)
using control::DraggedWindow;

constexpr std::uint32_t kShownId = 7;

class WindowDrag : public InputControl {
protected:
    void press() { button(0, 0, ButtonAction::Down); }
    void release() { button(0, 0, ButtonAction::Up); }
    /// Computer 0's cursor, on computer 1, pushes through that computer's edges.
    void push_left() { move(0, kWidth - 1, 400, -2 * kWidth, 0); }
    void push_right() { move(0, kWidth - 1, 400, 2 * kWidth, 0); }

    void start(std::size_t on, const DraggedWindow& window) {
        command(on, [&](control::Control& c) { c.window_drag_started(window); });
    }
    DraggedWindow own(std::size_t on) { return {.owner = id(on), .window_id = 0}; }
    DraggedWindow shown(std::size_t owner) { return {.owner = id(owner), .window_id = kShownId}; }
    /// The window that came to `on` is in place; whether the platform presses the button itself.
    bool place(std::size_t on, layout::Point where) {
        bool press_here = false;
        command(on, [&](control::Control& c) { press_here = c.window_placed(where); });
        return press_here;
    }

    const std::vector<std::pair<DraggedWindow, osdrop::mesh::DeviceId>>& taken(std::size_t on) {
        return node(on).control_observer.windows_taken;
    }
    const std::vector<bool>& held(std::size_t on) { return node(on).control_observer.windows_held; }
    std::vector<protocol::ButtonEvent> buttons_on(std::size_t on) {
        std::vector<protocol::ButtonEvent> buttons;
        for (const control::Injection& injection : node(on).control_observer.injected) {
            if (const auto* event = std::get_if<protocol::ButtonEvent>(&injection)) {
                buttons.push_back(*event);
            }
        }
        return buttons;
    }
    /// Takes a window of computer 0 across to computer 1.
    void carry_across() {
        press();
        start(0, own(0));
        cross_from_0(); // finds the window
        cross_from_0();
    }
};

TEST_F(WindowDrag, AWindowOfTheControllerGoesToTheNextComputerAndIsHeldThere) {
    carry_across();
    ASSERT_EQ(taken(0).size(), 1U);
    EXPECT_EQ(taken(0).back(), std::pair(own(0), id(1)));
    EXPECT_EQ(held(1), std::vector{true});
    EXPECT_TRUE(buttons_on(1).empty()) << "nothing is pressed until the window is there";

    move(0, kWidth - 1, 400, 100, 0);
    EXPECT_FALSE(place(1, at(90, 400))) << "the controller's button is injected";
    ASSERT_EQ(buttons_on(1).size(), 1U);
    EXPECT_EQ(buttons_on(1).back().action, ButtonAction::Down);
    EXPECT_EQ(buttons_on(1).back().x, at(90, 400).x);
    const auto* moved = std::get_if<control::MoveCursor>(&node(1).control_observer.injected.back());
    ASSERT_NE(moved, nullptr);
    EXPECT_EQ(moved->position, at(100, 400)) << "the window catches up with the cursor";

    release();
    EXPECT_EQ(buttons_on(1).back().action, ButtonAction::Up);
    EXPECT_EQ(held(1), (std::vector{true, false}));
    EXPECT_FALSE(place(1, at(90, 400)));
    EXPECT_EQ(buttons_on(1).size(), 2U);
}

TEST_F(WindowDrag, AButtonLetGoBeforeTheWindowComesPressesNothing) {
    carry_across();
    release();
    EXPECT_EQ(held(1), (std::vector{true, false}));
    EXPECT_FALSE(place(1, at(0, 400)));
    EXPECT_TRUE(buttons_on(1).empty());
}

TEST_F(WindowDrag, AShownWindowGoesHomeToItsOwnerTheController) {
    cross_from_0();
    press();
    start(1, shown(0));
    push_left(); // asks computer 1
    push_left();
    ASSERT_EQ(taken(1).size(), 1U);
    EXPECT_EQ(taken(1).back(), std::pair(shown(0), id(0)));
    ASSERT_EQ(buttons_on(1).size(), 1U)
        << "the platform releases it: a release at the edge would snap the window there";
    EXPECT_EQ(node(0).control_observer.ended.back().reason, CaptureEnd::Returned);
    EXPECT_EQ(held(0), std::vector{true});
    EXPECT_TRUE(place(0, at(kWidth - 1, 400))) << "this computer's own hand holds the button";
    release();
    EXPECT_EQ(held(0), (std::vector{true, false}));
}

TEST_F(WindowDrag, AWindowOfAControlledComputerComesToTheController) {
    cross_from_0();
    press();
    start(1, own(1));
    push_left();
    push_left();
    ASSERT_EQ(taken(1).size(), 1U);
    EXPECT_EQ(taken(1).back(), std::pair(own(1), id(0)));
    EXPECT_EQ(held(0), std::vector{true});
}

TEST_F(WindowDrag, AWindowGoesThereAndBackWithoutLettingGo) {
    carry_across();
    EXPECT_FALSE(place(1, at(0, 400)));
    push_left();
    EXPECT_TRUE(node(0).control->capturing()) << "nothing moves on computer 1 yet: a wall";
    network.run_for(milliseconds(300)); // until it may be asked again
    start(1, shown(0));
    push_left();
    push_left();
    EXPECT_FALSE(node(0).control->capturing());
    EXPECT_EQ(taken(1).back(), std::pair(shown(0), id(0)));
    EXPECT_EQ(held(1), (std::vector{true, false}));
    EXPECT_EQ(held(0), std::vector{true});

    // The owner moves the window itself now, and it goes once more.
    start(0, own(0));
    cross_from_0();
    cross_from_0();
    EXPECT_EQ(taken(0).size(), 2U);
    EXPECT_EQ(held(0), (std::vector{true, false}));
}

TEST_F(WindowDrag, AShownWindowGoesToNoThirdComputer) {
    cross_from_0();
    press();
    start(1, shown(0));
    push_right();
    push_right();
    EXPECT_TRUE(taken(1).empty());
    EXPECT_TRUE(node(2).control_observer.controlled.empty());
}

TEST_F(WindowDrag, AComputerThatTakesNoWindowsIsAWall) {
    osdrop::group::Permissions no_windows;
    no_windows.windows = false;
    ASSERT_TRUE(node(1).group->set_permissions(id(0), no_windows, network.now).has_value());
    network.run_for(milliseconds(50));
    carry_across();
    EXPECT_TRUE(taken(0).empty());
    EXPECT_FALSE(node(0).control->capturing());
}

TEST_F(WindowDrag, AMoveThatEndedIsAWallAgain) {
    press();
    start(0, own(0));
    command(0, [](control::Control& c) { c.window_drag_stopped(); });
    cross_from_0();
    cross_from_0();
    EXPECT_TRUE(taken(0).empty());
    EXPECT_FALSE(node(0).control->capturing());
}

TEST_F(WindowDrag, EveryWayTheCursorLeavesLetsTheWindowGo) {
    carry_across();
    EXPECT_FALSE(place(1, at(0, 400)));
    command(0, [](control::Control& c) { c.return_home(protocol::LeaveReason::ReleasedByHotkey); });
    EXPECT_EQ(held(1), (std::vector{true, false}));
    EXPECT_TRUE(held_after(node(1).control_observer.injected).buttons.empty());
    EXPECT_TRUE(held(0).empty()) << "the window stays where it went";
    release();

    carry_across();
    EXPECT_FALSE(place(1, at(0, 400)));
    move(1, 500, 400, 5, 5); // someone uses computer 1 itself
    EXPECT_EQ(held(1), (std::vector{true, false, true, false}));
    EXPECT_TRUE(held_after(node(1).control_observer.injected).buttons.empty());
}

TEST_F(WindowDrag, ALostControllerLetsTheWindowGo) {
    carry_across();
    EXPECT_FALSE(place(1, at(0, 400)));
    node(0).frozen = true;
    network.run_for(milliseconds(1'500));
    EXPECT_EQ(held(1), (std::vector{true, false}));
    EXPECT_TRUE(held_after(node(1).control_observer.injected).buttons.empty());
}

} // namespace
