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

} // namespace
