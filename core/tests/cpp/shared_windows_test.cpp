// Windows shared between members, through every layer on a simulated network: opening, pictures
// across a lossy network, and every way a window ends.
#include "group_simulation.hpp"
#include "window/shared_windows.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

namespace media = osdrop::media;
namespace protocol = osdrop::protocol;
namespace window = osdrop::window;
using osdrop::Error;
using osdrop::Microseconds;
using osdrop::test::SimulatedMeshNetwork;
using osdrop::test::SimulatedNode;
using protocol::WindowCloseReason;
using protocol::WindowReturnReason;
using std::chrono::milliseconds;

const protocol::WindowLook kLook{
    .pixel_width = 2940, .pixel_height = 1912, .scale_percent = 200, .title = "main.swift"};

struct SharedWindowsTest : ::testing::Test {
    SimulatedMeshNetwork network;
    std::map<std::uint32_t, std::vector<std::uint8_t>> sent; ///< by frame ID, window 1 only
    std::uint32_t next_frame = 0;
    std::size_t keyframes_read = 0;

    void SetUp() override {
        network.capture_wire = false;
        osdrop::test::form_group(network, 2);
    }
    SimulatedNode& owner() { return network.node(0); }
    SimulatedNode& viewer() { return network.node(1); }
    window::ShownWindowId shown_id(std::uint32_t window_id) {
        return {.owner = owner().mesh.device_id(), .window_id = window_id};
    }

    std::uint32_t share() {
        const auto id =
            owner().windows->share(viewer().mesh.device_id(), kLook, "Visual Studio Code");
        EXPECT_TRUE(id.has_value());
        owner().mesh.flush(network.now);
        network.run_for(milliseconds(5));
        return id.value();
    }
    void send(std::uint32_t window_id, std::size_t size, bool keyframe) {
        std::vector<std::uint8_t> data(size);
        for (std::size_t i = 0; i < size; ++i) {
            data[i] = static_cast<std::uint8_t>(next_frame * 31 + i * 7);
        }
        ASSERT_TRUE(owner()
                        .windows
                        ->send_frame(window_id,
                                     {.keyframe = keyframe,
                                      .codec_config = keyframe,
                                      .capture_time_us = next_frame,
                                      .data = data},
                                     network.now)
                        .has_value());
        owner().mesh.flush(network.now);
        sent[next_frame++] = std::move(data);
    }
    /// Whether the viewer asked for a keyframe since the last call.
    bool keyframe_wanted() {
        const std::size_t before =
            std::exchange(keyframes_read, owner().windows_observer.keyframes_needed.size());
        return keyframes_read > before;
    }
    const std::map<std::uint32_t, std::vector<std::uint8_t>>& received(std::uint32_t window_id) {
        return viewer().windows_observer.shown.at(shown_id(window_id)).frames;
    }
};

TEST_F(SharedWindowsTest, AWindowOpensAndAsksForItsFirstPicture) {
    const std::uint32_t id = share();
    const auto& shown = viewer().windows_observer.shown;
    ASSERT_TRUE(shown.contains(shown_id(id)));
    EXPECT_EQ(shown.at(shown_id(id)).look, kLook);
    EXPECT_EQ(shown.at(shown_id(id)).app_name, "Visual Studio Code");
    EXPECT_TRUE(keyframe_wanted());

    send(id, 60'000, true);
    network.run_for(milliseconds(20));
    EXPECT_EQ(received(id), sent);
}

TEST_F(SharedWindowsTest, PicturesCrossALossyNetworkIntact) {
    const std::uint32_t id = share();
    network.datagram_loss = 0.02;
    network.datagram_jitter = Microseconds{1'500};
    constexpr std::uint32_t kFrames = 300; // five seconds at 60 frames per second
    for (std::uint32_t number = 0; number < kFrames; ++number) {
        const bool keyframe = keyframe_wanted();
        send(id, keyframe ? 60'000 : 6'000 + (number % 7) * 500, keyframe);
        network.run_for(milliseconds(16));
    }
    for (const auto& [frame_id, data] : received(id)) {
        ASSERT_EQ(data, sent.at(frame_id)) << "frame " << frame_id;
    }
    EXPECT_GT(received(id).size(), kFrames * 9 / 10);
}

TEST_F(SharedWindowsTest, ALostLastPictureStillArrivesWhenTheWindowStaysStill) {
    const std::uint32_t id = share();
    send(id, 5'000, true);
    network.run_for(milliseconds(20));
    network.datagram_loss = 1.0;
    send(id, 5'000, false); // the last change before the window goes still
    network.run_for(milliseconds(10));
    network.datagram_loss = 0;
    ASSERT_FALSE(received(id).contains(1));
    network.run_for(milliseconds(100));
    EXPECT_EQ(received(id), sent);
}

TEST_F(SharedWindowsTest, ALargePictureLeavesEvenlyAndCompletely) {
    const std::uint32_t id = share();
    send(id, 1'000'000, true); // 870 fragments: about 83 ms at the paced rate
    network.run_for(milliseconds(40));
    EXPECT_TRUE(received(id).empty()) << "not in one burst";
    network.run_for(milliseconds(60));
    EXPECT_EQ(received(id), sent);
    EXPECT_FALSE(viewer().windows_observer.shown.empty());
}

TEST_F(SharedWindowsTest, AChangedLookArrivesAndAnUnchangedOneIsNotSent) {
    const std::uint32_t id = share();
    protocol::WindowLook look = kLook;
    look.pixel_width = 1'000;
    look.title = "";
    ASSERT_TRUE(owner().windows->update(id, look).has_value());
    owner().mesh.flush(network.now);
    network.run_for(milliseconds(5));
    EXPECT_EQ(viewer().windows_observer.shown.at(shown_id(id)).look, look);

    look.pixel_width = 1'001; // odd
    EXPECT_EQ(owner().windows->update(id, look).error(), Error::ValueOutOfRange);
    EXPECT_EQ(owner().windows->update(id + 1, kLook).error(), Error::NotFound);
}

TEST_F(SharedWindowsTest, EitherSideEndsAWindow) {
    const std::uint32_t first = share();
    ASSERT_TRUE(owner().windows->close(first, WindowCloseReason::AppClosed).has_value());
    owner().mesh.flush(network.now);
    network.run_for(milliseconds(5));
    ASSERT_EQ(viewer().windows_observer.closed.size(), 1U);
    EXPECT_EQ(viewer().windows_observer.closed[0],
              std::pair(shown_id(first), std::optional(WindowCloseReason::AppClosed)));

    const std::uint32_t second = share();
    EXPECT_NE(second, first) << "an ID is never used again";
    ASSERT_TRUE(viewer()
                    .windows->return_window(shown_id(second), WindowReturnReason::ClosedByUser)
                    .has_value());
    viewer().mesh.flush(network.now);
    network.run_for(milliseconds(5));
    EXPECT_EQ(owner().windows_observer.returned,
              (std::vector<std::pair<std::uint32_t, std::optional<WindowReturnReason>>>{
                  {second, WindowReturnReason::ClosedByUser}}));
    EXPECT_EQ(owner().windows->close(second, WindowCloseReason::BroughtBack).error(),
              Error::NotFound);
}

TEST_F(SharedWindowsTest, ALostConnectionGivesTheWindowBackOnBothSides) {
    const std::uint32_t id = share();
    send(id, 1'000'000, true); // still leaving when the connection breaks
    network.break_connection(network.open_links().begin()->first);
    network.run_for(milliseconds(50));
    EXPECT_EQ(owner().windows_observer.returned,
              (std::vector<std::pair<std::uint32_t, std::optional<WindowReturnReason>>>{
                  {id, std::nullopt}}));
    ASSERT_EQ(viewer().windows_observer.closed.size(), 1U);
    EXPECT_EQ(viewer().windows_observer.closed[0].second, std::nullopt);
}

TEST_F(SharedWindowsTest, AViewerThatLosesPowerGivesTheWindowBack) {
    const std::uint32_t id = share();
    viewer().frozen = true;
    network.run_for(std::chrono::seconds(11));
    ASSERT_EQ(owner().windows_observer.returned.size(), 1U);
    EXPECT_EQ(owner().windows_observer.returned[0].first, id);
}

TEST_F(SharedWindowsTest, WithoutThePermissionNoWindowIsShown) {
    const std::uint32_t id = share();
    osdrop::group::Permissions no_windows;
    no_windows.windows = false;
    ASSERT_TRUE(viewer()
                    .group->set_permissions(owner().mesh.device_id(), no_windows, network.now)
                    .has_value());
    viewer().mesh.flush(network.now);
    network.run_for(milliseconds(5));
    EXPECT_TRUE(viewer().windows_observer.shown.empty()) << "the open window goes back";
    ASSERT_EQ(owner().windows_observer.returned.size(), 1U);
    EXPECT_EQ(owner().windows_observer.returned[0],
              std::pair(id, std::optional(WindowReturnReason::NotPermitted)));
    EXPECT_EQ(owner().windows->share(viewer().mesh.device_id(), kLook, "App").error(),
              Error::NotPermitted);

    // An owner that ignores the announced capabilities is refused by the viewer.
    ASSERT_TRUE(
        owner()
            .mesh
            .send_message(viewer().mesh.device_id(),
                          protocol::WindowOpen{.window_id = 9, .look = kLook, .app_name = "App"},
                          network.now)
            .has_value());
    network.run_for(milliseconds(5));
    EXPECT_TRUE(viewer().windows_observer.shown.empty());
}

TEST_F(SharedWindowsTest, BothSidesLimitTheirWindows) {
    const window::WindowTunables limits;
    for (std::size_t i = 0; i < limits.max_shared; ++i) {
        share();
    }
    EXPECT_EQ(owner().windows->share(viewer().mesh.device_id(), kLook, "App").error(),
              Error::PeerBusy);
    for (std::uint32_t id = 100; id < 120; ++id) { // a faulty owner
        ASSERT_TRUE(owner()
                        .mesh
                        .send_message(
                            viewer().mesh.device_id(),
                            protocol::WindowOpen{.window_id = id, .look = kLook, .app_name = "App"},
                            network.now)
                        .has_value());
    }
    network.run_for(milliseconds(5));
    EXPECT_EQ(viewer().windows_observer.shown.size(), limits.max_shown);
}

TEST_F(SharedWindowsTest, SharingNeedsAConnectedMember) {
    EXPECT_EQ(owner().windows->share(protocol::Id{0xEE}, kLook, "App").error(),
              Error::InvalidState);
    protocol::WindowLook long_title = kLook;
    long_title.title = std::string(256, 't');
    EXPECT_EQ(owner().windows->share(viewer().mesh.device_id(), long_title, "App").error(),
              Error::InvalidString);
}

TEST_F(SharedWindowsTest, ADecoderThatFailedGetsAKeyframe) {
    const std::uint32_t id = share();
    send(id, 5'000, true);
    network.run_for(milliseconds(300));
    static_cast<void>(keyframe_wanted());
    ASSERT_TRUE(viewer().windows->request_keyframe(shown_id(id)).has_value());
    viewer().mesh.flush(network.now);
    network.run_for(milliseconds(5));
    EXPECT_TRUE(keyframe_wanted());
    send(id, 5'000, false);
    network.run_for(milliseconds(20));
    EXPECT_FALSE(received(id).contains(1)) << "useless to a decoder that starts over";
    send(id, 5'000, true);
    network.run_for(milliseconds(20));
    EXPECT_TRUE(received(id).contains(2));
}

TEST_F(SharedWindowsTest, AThirdComputerCannotTouchAWindowItDoesNotShow) {
    const std::uint32_t id = share();
    owner().windows->on_message(
        protocol::Id{0xEE},
        protocol::WindowReturn{.window_id = id, .reason = WindowReturnReason::ClosedByUser});
    owner().windows->on_message(protocol::Id{0xEE}, protocol::KeyframeRequest{.window_id = id});
    EXPECT_TRUE(owner().windows_observer.returned.empty());
    EXPECT_EQ(owner().windows_observer.keyframes_needed.size(), 1U) << "the viewer's own";
}

TEST_F(SharedWindowsTest, AStillWindowLetsTheMeshSleep) {
    const std::uint32_t id = share();
    send(id, 5'000, true);
    network.run_for(std::chrono::seconds(2)); // the last fragment's repeats are over
    EXPECT_EQ(owner().windows->next_wakeup(), osdrop::TimePoint::max());
    EXPECT_EQ(viewer().windows->next_wakeup(), osdrop::TimePoint::max());
}

// --- Input ---------------------------------------------------------------------------------------

struct WindowInputTest : SharedWindowsTest {
    std::uint32_t id = 0;

    void SetUp() override {
        SharedWindowsTest::SetUp();
        id = share();
    }
    void presence(bool hovered, bool keyboard, std::uint8_t modifiers = 0, bool caps = false) {
        ASSERT_TRUE(viewer()
                        .windows
                        ->set_presence(shown_id(id),
                                       {.hovered = hovered,
                                        .keyboard = keyboard,
                                        .modifiers = modifiers,
                                        .locks = caps ? protocol::kCapsLock : std::uint8_t{0}})
                        .has_value());
        settle();
    }
    void input(const osdrop::control::Injection& event) {
        ASSERT_TRUE(viewer().windows->input(shown_id(id), event, network.now).has_value());
        settle();
    }
    void key(std::uint16_t usage, protocol::KeyAction action) {
        input(protocol::KeyEvent{.usage = usage, .action = action});
    }
    void button(protocol::ButtonAction action, std::int32_t x) {
        input(protocol::ButtonEvent{
            .button = 0, .action = action, .click_count = 1, .x = x, .y = 32});
    }
    void settle() {
        viewer().mesh.flush(network.now);
        network.run_for(milliseconds(3));
    }
    /// What reached the owner's app since the last call, as short text.
    std::vector<std::string> arrived() {
        std::vector<std::string> text;
        for (const auto& event : std::exchange(owner().windows_observer.inputs, {})) {
            if (const auto* move = std::get_if<osdrop::control::MoveCursor>(&event)) {
                text.push_back("move " + std::to_string(move->position.x));
            } else if (const auto* pressed = std::get_if<protocol::KeyEvent>(&event)) {
                text.push_back((pressed->action == protocol::KeyAction::Up ? "key up " : "key ") +
                               std::to_string(pressed->usage));
            } else if (const auto* clicked = std::get_if<protocol::ButtonEvent>(&event)) {
                text.push_back(
                    (clicked->action == protocol::ButtonAction::Up ? "button up " : "button ") +
                    std::to_string(clicked->x));
            } else if (const auto* caps = std::get_if<osdrop::control::SetCapsLock>(&event)) {
                text.emplace_back(caps->on ? "caps on" : "caps off");
            } else {
                text.emplace_back("scroll");
            }
        }
        return text;
    }
    using Texts = std::vector<std::string>;
};

TEST_F(WindowInputTest, TheOwnerHearsOfANewSizeOnlyForAWindowItShares) {
    ASSERT_TRUE(viewer().windows->resize(shown_id(id), 960, 1009).has_value());
    settle();
    EXPECT_EQ(
        owner().windows_observer.resizes,
        (std::vector<protocol::WindowResize>{{.window_id = id, .width = 960, .height = 1009}}));
    // The answer comes also when the app keeps its size; a look nobody waits for does not.
    const int before = viewer().windows_observer.updates;
    for (int i = 0; i < 2; ++i) {
        ASSERT_TRUE(owner().windows->update(id, kLook).has_value());
        owner().mesh.flush(network.now);
        settle();
        EXPECT_EQ(viewer().windows_observer.updates, before + 1);
    }
    EXPECT_FALSE(viewer().windows->resize(shown_id(id), 0, 1009).has_value());
    EXPECT_FALSE(viewer().windows->resize(shown_id(id + 1), 960, 1009).has_value());
    ASSERT_TRUE(owner().windows->close(id, protocol::WindowCloseReason::BroughtBack).has_value());
    ASSERT_TRUE(viewer().windows->resize(shown_id(id), 800, 600).has_value()) << "on their way";
    settle();
    EXPECT_EQ(owner().windows_observer.resizes.size(), 1U);
}

TEST_F(WindowInputTest, InputReachesTheWindowWhileTheCursorAndKeyboardAreThere) {
    key(4, protocol::KeyAction::Down);
    input(osdrop::control::MoveCursor{.position = {.x = 5, .y = 5}});
    button(protocol::ButtonAction::Down, 5);
    EXPECT_EQ(arrived(), Texts{}) << "the window has neither yet";

    presence(true, false);
    input(osdrop::control::MoveCursor{.position = {.x = 16, .y = 5}});
    button(protocol::ButtonAction::Down, 32);
    button(protocol::ButtonAction::Up, 32);
    input(protocol::ScrollEvent{.dy = 256, .x = 1, .y = 1});
    key(4, protocol::KeyAction::Down);
    EXPECT_EQ(arrived(), (Texts{"move 16", "button 32", "button up 32", "scroll"}));

    presence(true, true, 0, true);
    key(4, protocol::KeyAction::Down);
    key(4, protocol::KeyAction::Repeat);
    key(4, protocol::KeyAction::Up);
    key(4, protocol::KeyAction::Up);
    EXPECT_EQ(arrived(), (Texts{"caps on", "key 4", "key 4", "key up 4"}));
    EXPECT_EQ(owner().windows_observer.presences,
              (std::vector<std::pair<bool, bool>>{{true, false}, {true, true}}));
}

TEST_F(WindowInputTest, EverythingHeldIsReleasedOnEveryWayOut) {
    const Texts released{"key up 5", "key up 4", "button up 48"};
    const auto hold = [&] {
        presence(true, true);
        key(4, protocol::KeyAction::Down);
        key(5, protocol::KeyAction::Down);
        button(protocol::ButtonAction::Down, 32);
        input(osdrop::control::MoveCursor{.position = {.x = 48, .y = 5}});
        static_cast<void>(arrived());
    };
    hold();
    presence(false, false);
    EXPECT_EQ(arrived(), released) << "the window lost both";

    hold();
    presence(true, false);
    EXPECT_EQ(arrived(), (Texts{"key up 5", "key up 4"})) << "only the keyboard left";
    presence(false, false);
    EXPECT_EQ(arrived(), (Texts{"button up 48"}));

    hold();
    osdrop::group::Permissions no_control;
    no_control.control = false;
    ASSERT_TRUE(owner()
                    .group->set_permissions(viewer().mesh.device_id(), no_control, network.now)
                    .has_value());
    EXPECT_EQ(arrived(), released) << "the permission was withdrawn";
    presence(true, true);
    key(4, protocol::KeyAction::Down);
    EXPECT_EQ(arrived(), Texts{});
    ASSERT_TRUE(
        owner().group->set_permissions(viewer().mesh.device_id(), {}, network.now).has_value());

    hold();
    ASSERT_TRUE(owner().windows->close(id, WindowCloseReason::BroughtBack).has_value());
    EXPECT_EQ(arrived(), released) << "the owner took the window back";
    owner().mesh.flush(network.now);

    id = share();
    hold();
    ASSERT_TRUE(viewer()
                    .windows->return_window(shown_id(id), WindowReturnReason::ClosedByUser)
                    .has_value());
    settle();
    EXPECT_EQ(arrived(), released) << "the viewer gave it back";

    id = share();
    hold();
    network.break_connection(network.open_links().begin()->first);
    EXPECT_EQ(arrived(), released) << "the session ended";
    EXPECT_EQ(owner().windows_observer.presences.back(), std::pair(false, false));
}

TEST_F(WindowInputTest, ASilentViewerHoldsNothingAndContinuesWhenItIsBack) {
    presence(true, true);
    key(4, protocol::KeyAction::Down);
    static_cast<void>(arrived());
    viewer().frozen = true;
    network.run_for(milliseconds(900));
    EXPECT_EQ(arrived(), Texts{"key up 4"});
    EXPECT_EQ(owner().windows_observer.presences.back(), std::pair(false, false));

    viewer().frozen = false;
    network.run_for(milliseconds(900));
    key(5, protocol::KeyAction::Down);
    const Texts after = arrived();
    ASSERT_FALSE(after.empty());
    EXPECT_EQ(after.back(), "key 5") << "the window still has the keyboard";
}

TEST_F(WindowInputTest, TheIconReachesTheViewerOfTheWindowOnly) {
    std::vector<std::uint8_t> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13,
                                  'I',  'H', 'D', 'R', 0,    0,    0,    64,   0, 0, 0, 64};
    png.resize(5'000, 7);
    ASSERT_TRUE(owner().windows->set_icon(id, png).has_value());
    owner().mesh.flush(network.now);
    settle();
    EXPECT_EQ(viewer().windows_observer.icons, (std::vector<std::vector<std::uint8_t>>{png}));

    EXPECT_FALSE(owner().windows->set_icon(id, {1, 2, 3}).has_value()) << "not an image";
    EXPECT_FALSE(owner().windows->set_icon(id + 1, png).has_value());
    ASSERT_TRUE(
        viewer()
            .windows->return_window(shown_id(id), protocol::WindowReturnReason::ClosedByUser)
            .has_value());
    ASSERT_TRUE(owner().windows->set_icon(id, png).has_value()) << "on its way";
    owner().mesh.flush(network.now);
    settle();
    EXPECT_EQ(viewer().windows_observer.icons.size(), 1U);
}

TEST_F(WindowInputTest, TheCursorKindIsSentWhenItChanges) {
    for (const auto kind :
         {protocol::CursorKind::Text, protocol::CursorKind::Text, protocol::CursorKind::Arrow}) {
        ASSERT_TRUE(owner().windows->set_cursor(id, kind).has_value());
        owner().mesh.flush(network.now);
        network.run_for(milliseconds(3));
    }
    EXPECT_EQ(viewer().windows_observer.cursors,
              (std::vector{protocol::CursorKind::Text, protocol::CursorKind::Arrow}));
}

TEST(WindowShortcuts, ControlAndCommandSwapBetweenAMacAndAPc) {
    for (const auto viewer_platform : {protocol::Platform::Windows, protocol::Platform::MacOS}) {
        SimulatedMeshNetwork network;
        osdrop::test::form_group(network, 2, {protocol::Platform::MacOS, viewer_platform});
        auto& owner = network.node(0);
        auto& viewer = network.node(1);
        const auto id = owner.windows->share(viewer.mesh.device_id(), kLook, "App");
        ASSERT_TRUE(id.has_value());
        owner.mesh.flush(network.now);
        network.run_for(milliseconds(5));
        const window::ShownWindowId shown{.owner = owner.mesh.device_id(), .window_id = id.value()};
        // Ctrl is held as the window gets the keyboard; then C.
        ASSERT_TRUE(
            viewer.windows->set_presence(shown, {.hovered = true, .keyboard = true, .modifiers = 1})
                .has_value());
        ASSERT_TRUE(
            viewer.windows->input(shown, protocol::KeyEvent{.usage = 6}, network.now).has_value());
        viewer.mesh.flush(network.now);
        network.run_for(milliseconds(5));
        const auto& inputs = owner.windows_observer.inputs;
        ASSERT_EQ(inputs.size(), 3U); // Caps Lock, the modifier, C
        const bool swaps = viewer_platform == protocol::Platform::Windows;
        EXPECT_EQ(std::get<protocol::KeyEvent>(inputs[1]).usage, swaps ? 0xE3 : 0xE0)
            << "Ctrl+C on a PC copies as Command+C";
        EXPECT_EQ(std::get<protocol::KeyEvent>(inputs[2]).usage, 6);
    }
}

} // namespace
