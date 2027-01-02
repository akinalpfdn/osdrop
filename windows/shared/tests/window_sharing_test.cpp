// Sending a window of this PC and every way it comes back, with everything around it in memory.
#include <osdrop/win/window_sharing.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace win = osdrop::win;
using win::PixelRect;
using win::PixelSize;
using win::SharedLook;
using win::StageSize;
using win::ViewerId;
using win::WindowNotice;
using win::WindowPlace;

constexpr ViewerId kMac{1, 2, 3};
constexpr PixelRect kMain{.left = 0, .top = 0, .right = 2560, .bottom = 1440};
constexpr WindowPlace kOriginal{.frame = {.left = 100, .top = 50, .right = 1100, .bottom = 850},
                                .dpi = 96};
constexpr win::Pixel kHome{.x = 400, .y = 300};
constexpr win::Pixel kStageOrigin{.x = -4096, .y = 1440};

/// What the fakes saw, in order, and how they answer.
struct World {
    std::vector<std::string> events;
    std::map<std::uint32_t, SharedLook> looks;
    std::vector<osdrop_cursor_kind> cursors;
    std::vector<osdrop_input> inputs;
    std::optional<osdrop_result> share_error;
    std::optional<osdrop_cursor_kind> cursor_kind = OSDROP_CURSOR_ARROW;
    std::uint32_t last_id = 0;
    int stages = 0;
    win::Pixel stage_origin = kStageOrigin;
    std::optional<win::Pixel> moved_by_windows; ///< where a stage is once its old monitor went
    bool stage_lost = false;
    bool stage_fails = false;
    bool resize_fails = false;
    bool picture_fails = false;
    std::uint32_t most_percent = 200;

    void note(std::string event) { events.push_back(std::move(event)); }
    [[nodiscard]] bool saw(const std::string& event) const {
        return std::ranges::find(events, event) != events.end();
    }
    [[nodiscard]] auto count(const std::string& event) const {
        return std::ranges::count(events, event);
    }
};

/// The app's side of a window, which outlives Osdrop's.
struct App {
    std::string title = "main.cpp";
    WindowPlace place = kOriginal;
    bool refuses_to_move = false;
    PixelSize smallest{.width = 1, .height = 1}; ///< in points
    int raises = 0;
    int moves = 0;
};

class FakeWindow final : public win::AppWindow {
public:
    FakeWindow(World& world, App& app) : world_(world), app_(app) {}
    std::string title() const override { return app_.title; }
    std::string app_name() const override { return "Editor"; }
    WindowPlace place() const override { return app_.place; }
    bool move(const PixelRect& frame) override {
        if (app_.refuses_to_move) {
            return false;
        }
        ++app_.moves;
        const auto dpi = static_cast<std::int32_t>(world_.most_percent * 96 / 100);
        app_.place.dpi = static_cast<std::uint32_t>(dpi);
        app_.place.frame = frame;
        app_.place.maximised = false;
        app_.place.frame.right = std::max(frame.right, frame.left + app_.smallest.width * dpi / 96);
        app_.place.frame.bottom =
            std::max(frame.bottom, frame.top + app_.smallest.height * dpi / 96);
        return true;
    }
    void restore(const WindowPlace& place) override {
        world_.note("window back");
        app_.place = place;
    }
    void raise() override { ++app_.raises; }

private:
    World& world_;
    App& app_;
};

class FakeStage final : public win::WindowStage {
public:
    FakeStage(World& world, const StageSize& size) : world_(world), size_(size) { ++world_.stages; }
    ~FakeStage() override {
        --world_.stages;
        world_.note("stage gone");
    }
    FakeStage(const FakeStage&) = delete;
    FakeStage& operator=(const FakeStage&) = delete;
    FakeStage(FakeStage&&) = delete;
    FakeStage& operator=(FakeStage&&) = delete;
    StageSize size() const override { return size_; }
    PixelRect picture() const override {
        return {.left = world_.stage_origin.x,
                .top = world_.stage_origin.y,
                .right = world_.stage_origin.x + size_.picture.width,
                .bottom = world_.stage_origin.y + size_.picture.height};
    }
    void occupied() override {}
    std::wstring display_name() const override { return L"\\\\.\\DISPLAY9"; }
    bool refresh() override {
        if (world_.moved_by_windows) {
            world_.stage_origin = *world_.moved_by_windows;
        }
        return !world_.stage_lost;
    }
    bool resize(const StageSize& size) override {
        world_.note("stage resized");
        if (world_.resize_fails) {
            return false;
        }
        size_ = size;
        return true;
    }

private:
    World& world_;
    StageSize size_;
};

class FakePicture final : public win::WindowPicture {
public:
    explicit FakePicture(World& world) : world_(world) { world_.note("picture"); }
    ~FakePicture() override { world_.note("picture gone"); }
    FakePicture(const FakePicture&) = delete;
    FakePicture& operator=(const FakePicture&) = delete;
    FakePicture(FakePicture&&) = delete;
    FakePicture& operator=(FakePicture&&) = delete;
    void request_keyframe() override { world_.note("keyframe"); }

private:
    World& world_;
};

class FakeLink final : public win::WindowViewerLink {
public:
    explicit FakeLink(World& world) : world_(world) {}
    win::Expected<std::uint32_t, osdrop_result> share_window(const ViewerId& /*viewer*/,
                                                             const SharedLook& look,
                                                             const std::string& /*app_name*/,
                                                             std::optional<std::uint16_t>
                                                             /*grab*/) override {
        if (world_.share_error) {
            return win::Expected<std::uint32_t, osdrop_result>::failure(*world_.share_error);
        }
        world_.note("share");
        world_.looks[++world_.last_id] = look;
        return world_.last_id;
    }
    void update_window(std::uint32_t id, const SharedLook& look) override {
        world_.note("update");
        world_.looks[id] = look;
    }
    void send_window_frame(std::uint32_t /*id*/, std::span<const std::uint8_t> /*annexb*/,
                           bool /*keyframe*/, std::uint64_t /*capture_time_us*/) override {}
    void close_window(std::uint32_t id, osdrop_window_close_reason reason) override {
        world_.note("close " + std::to_string(id) + " " + std::to_string(reason));
    }
    void set_window_cursor(std::uint32_t /*id*/, osdrop_cursor_kind kind) override {
        world_.cursors.push_back(kind);
    }

private:
    World& world_;
};

class FakeInput final : public win::BorrowableInput {
public:
    explicit FakeInput(World& world) : world_(world) {}
    win::Pixel cursor() override { return kHome; }
    bool take() override { return true; }
    void inject(const osdrop_input& input) override { world_.inputs.push_back(input); }
    void give_back(std::optional<win::Pixel> cursor) override {
        world_.note(cursor == kHome ? "cursor home" : "cursor kept");
    }

private:
    World& world_;
};

class WindowSharingTest : public testing::Test {
protected:
    std::uint32_t send() {
        sharing.send(kMac);
        return world.last_id;
    }
    [[nodiscard]] WindowNotice notice() const { return shell.notice; }
    void expect_back(const App& app_back) const {
        EXPECT_EQ(app_back.place, kOriginal);
        EXPECT_EQ(world.stages, 0) << "its monitor is gone";
        EXPECT_TRUE(shell.windows.empty());
        EXPECT_FALSE(shell.sending);
    }

    World world;
    App app;
    App* front = &app;
    WindowNotice no_front = WindowNotice::NoWindow;
    win::SharingState shell;
    FakeLink link{world};
    FakeInput device{world};
    win::WindowBorrow::Clock::time_point now{std::chrono::hours(1)};
    win::WindowBorrow borrow{device, [this] { return now; }};
    win::WindowServices services{
        .front_window =
            [this] {
                using Found = win::Expected<std::unique_ptr<win::AppWindow>, WindowNotice>;
                return front == nullptr ? Found::failure(no_front)
                                        : Found(std::make_unique<FakeWindow>(world, *front));
            },
        .make_stage = [this](const StageSize& size) -> std::unique_ptr<win::WindowStage> {
            return world.stage_fails ? nullptr : std::make_unique<FakeStage>(world, size);
        },
        .start_picture = [this](std::uint32_t /*id*/, const win::WindowStage& /*stage*/)
            -> std::unique_ptr<win::WindowPicture> {
            return world.picture_fails ? nullptr : std::make_unique<FakePicture>(world);
        },
        .monitors = [] { return std::vector<PixelRect>{kMain}; },
        .cursor_kind = [this] { return world.cursor_kind; }};
    win::WindowSharing sharing{link, services, borrow,
                               [this](const win::SharingState& state) { shell = state; }};
};

TEST_F(WindowSharingTest, MovesTheFrontWindowToItsOwnMonitorAndSendsItsPicture) {
    const std::uint32_t id = send();
    EXPECT_EQ(notice(), WindowNotice::None);
    ASSERT_EQ(shell.windows.size(), 1U);
    EXPECT_EQ(
        shell.windows.front(),
        (win::SharedWindow{.id = id, .viewer = kMac, .app_name = "Editor", .title = "main.cpp"}));
    EXPECT_EQ(app.place.frame,
              (PixelRect{.left = -4096, .top = 1440, .right = -2096, .bottom = 3040}));
    EXPECT_EQ(
        world.looks.at(id),
        (SharedLook{
            .pixel_width = 2000, .pixel_height = 1600, .scale_percent = 200, .title = "main.cpp"}));
    EXPECT_EQ(world.events, (std::vector<std::string>{"share", "picture"}));
    EXPECT_EQ(app.raises, 1);
    sharing.keyframe_needed(id);
    sharing.keyframe_needed(id + 1);
    EXPECT_EQ(world.count("keyframe"), 1);
}

TEST_F(WindowSharingTest, PutsAWindowBackBeforeItsMonitorGoes) {
    const std::uint32_t id = send();
    world.events.clear();
    sharing.bring_back(id);
    expect_back(app);
    EXPECT_EQ(world.events,
              (std::vector<std::string>{"window back", "picture gone", "stage gone", "close 1 1"}));
    EXPECT_EQ(app.raises, 2);
    sharing.bring_back(id);
    EXPECT_EQ(world.events.size(), 4U);
}

TEST_F(WindowSharingTest, PutsAMaximisedWindowBackMaximised) {
    app.place.maximised = true;
    const WindowPlace before = app.place;
    sharing.bring_back(send());
    EXPECT_EQ(app.place, before);
}

TEST_F(WindowSharingTest, ExplainsWhyTheOtherComputerGaveAWindowBack) {
    const std::vector<std::pair<std::uint8_t, WindowNotice>> cases{
        {std::uint8_t{0}, WindowNotice::Disconnected},
        {static_cast<std::uint8_t>(OSDROP_WINDOW_CLOSED_BY_USER), WindowNotice::None},
        {static_cast<std::uint8_t>(OSDROP_WINDOW_NOT_PERMITTED), WindowNotice::Refused},
        {static_cast<std::uint8_t>(OSDROP_WINDOW_RETURN_FAILED), WindowNotice::PictureFailed},
        {static_cast<std::uint8_t>(OSDROP_WINDOW_BUSY), WindowNotice::Refused}};
    for (const auto& [reason, expected] : cases) {
        const std::uint32_t id = send();
        world.events.clear();
        sharing.returned(id, reason);
        expect_back(app);
        EXPECT_EQ(notice(), expected) << int{reason};
        EXPECT_EQ(shell.notice_viewer, expected == WindowNotice::None ? ViewerId{} : kMac);
        EXPECT_EQ(world.events.back(), "stage gone") << "the other computer already knows";
    }
    sharing.dismiss_notice();
    EXPECT_EQ(notice(), WindowNotice::None);
}

TEST_F(WindowSharingTest, BringsEveryWindowBackAtOnce) {
    App second;
    send();
    front = &second;
    send();
    EXPECT_EQ(world.stages, 2);
    sharing.bring_all_back();
    expect_back(app);
    expect_back(second);
}

TEST_F(WindowSharingTest, TellsTheOtherComputerThatTheAppClosedTheWindow) {
    sharing.app_closed(send());
    EXPECT_TRUE(world.saw("close 1 2"));
    expect_back(app); // it may only have been hidden
}

TEST_F(WindowSharingTest, HoldsTheWindowOnItsStage) {
    const std::uint32_t id = send();
    const WindowPlace held = app.place;
    sharing.window_moved(id);
    EXPECT_EQ(app.moves, 1) << "it did not move";
    app.place.frame = {.left = -32000, .top = -32000, .right = -31840, .bottom = -31961};
    sharing.window_moved(id); // minimised
    EXPECT_EQ(app.place, held);
    app.place.maximised = true;
    sharing.window_moved(id);
    EXPECT_EQ(app.place, held);
    sharing.window_moved(id + 1);
    EXPECT_EQ(app.moves, 3);
}

TEST_F(WindowSharingTest, FollowsAStageThatMovesAndEndsWithOneThatGoes) {
    const std::uint32_t id = send();
    osdrop_input move{};
    move.kind = OSDROP_INPUT_POINTER;
    sharing.presence(id, true, false);
    world.stage_origin = {.x = -5000, .y = 2000};
    sharing.screens_changed();
    EXPECT_EQ(app.place.frame.left, -5000);
    sharing.input(id, move);
    EXPECT_EQ(world.inputs.back().x, -5000 * 16);

    world.stage_lost = true;
    sharing.screens_changed();
    expect_back(app);
    EXPECT_EQ(notice(), WindowNotice::NoMonitor);
}

TEST_F(WindowSharingTest, TellsTheOtherComputerANewTitleOnce) {
    const std::uint32_t id = send();
    sharing.title_changed(id);
    EXPECT_FALSE(world.saw("update")) << "it is the same";
    app.title = std::string(300, 'a');
    sharing.title_changed(id);
    sharing.title_changed(id);
    EXPECT_EQ(world.count("update"), 1);
    EXPECT_EQ(world.looks.at(id).title.size(), win::kMaxTitleBytes);
    EXPECT_EQ(shell.windows.front().title.size(), win::kMaxTitleBytes);
}

TEST_F(WindowSharingTest, GivesAWindowTheSizeTheOtherComputerWants) {
    const std::uint32_t id = send();
    world.events.clear();
    sharing.resize(id, 1200, 900);
    EXPECT_EQ(world.events,
              (std::vector<std::string>{"picture gone", "stage resized", "update", "picture"}));
    EXPECT_EQ(world.looks.at(id).pixel_width, 2400);
    EXPECT_EQ(world.looks.at(id).pixel_height, 1800);
    EXPECT_EQ(app.place.frame.right - app.place.frame.left, 2400);

    world.events.clear();
    sharing.resize(id, 1200, 900);
    EXPECT_EQ(world.events, (std::vector<std::string>{"update"})) << "only the answer";
    sharing.resize(id + 1, 700, 700);
    EXPECT_EQ(world.events.size(), 1U);
    sharing.bring_back(id);
    expect_back(app);
}

TEST_F(WindowSharingTest, FollowsTheNewMonitorWhenTheOldOneGoesAfterResizing) {
    const auto id = send();
    world.moved_by_windows = win::Pixel{.x = 4480, .y = 0};
    sharing.resize(id, 1200, 900);
    EXPECT_EQ(app.place.frame.left, 4480);
    EXPECT_EQ(app.place.frame.top, 0);
    EXPECT_EQ(app.place.frame.right, 4480 + 2400);
}

TEST_F(WindowSharingTest, TakesTheSizeAnAppKeeps) {
    app.smallest = {.width = 1100, .height = 820};
    const std::uint32_t id = send();
    EXPECT_EQ(world.looks.at(id).pixel_width, 2200);
    EXPECT_EQ(world.looks.at(id).pixel_height, 1640);
    sharing.resize(id, 900, 700);
    EXPECT_EQ(world.looks.at(id).pixel_width, 2200);
    EXPECT_EQ(world.looks.at(id).pixel_height, 1640);
    EXPECT_EQ(world.events.back(), "picture");
}

TEST_F(WindowSharingTest, KeepsTheSizeWhenTheMonitorTakesNoOther) {
    const std::uint32_t id = send();
    const SharedLook before = world.looks.at(id);
    world.resize_fails = true;
    world.events.clear();
    sharing.resize(id, 1200, 900);
    EXPECT_EQ(world.events,
              (std::vector<std::string>{"picture gone", "stage resized", "update", "picture"}));
    EXPECT_EQ(world.looks.at(id), before);
    EXPECT_EQ(notice(), WindowNotice::None);
    EXPECT_EQ(shell.windows.size(), 1U);
}

TEST_F(WindowSharingTest, BringsAWindowBackWhenItsMonitorIsGoneWhileResizing) {
    const std::uint32_t id = send();
    world.resize_fails = true;
    world.stage_lost = true;
    sharing.resize(id, 1200, 900);
    expect_back(app);
    EXPECT_EQ(notice(), WindowNotice::NoMonitor);
    EXPECT_TRUE(world.saw("close 1 3"));
}

TEST_F(WindowSharingTest, BringsAWindowBackWhenItsPictureFails) {
    sharing.picture_failed(send());
    expect_back(app);
    EXPECT_EQ(notice(), WindowNotice::PictureFailed);

    const std::uint32_t id = send();
    world.picture_fails = true;
    sharing.resize(id, 1200, 900);
    expect_back(app);
    EXPECT_EQ(notice(), WindowNotice::PictureFailed);

    send();
    expect_back(app);
    EXPECT_EQ(notice(), WindowNotice::PictureFailed);
    EXPECT_TRUE(world.saw("close 3 3"));
}

TEST_F(WindowSharingTest, ExplainsWhatKeepsAWindowHere) {
    front = nullptr;
    for (const WindowNotice why :
         {WindowNotice::NoWindow, WindowNotice::FullScreen, WindowNotice::Elevated}) {
        no_front = why;
        send();
        EXPECT_EQ(notice(), why);
    }
    front = &app;

    world.stage_fails = true;
    send();
    EXPECT_EQ(notice(), WindowNotice::NoMonitor);
    world.stage_fails = false;

    app.refuses_to_move = true;
    send();
    EXPECT_EQ(notice(), WindowNotice::CannotMove);
    expect_back(app);
    app.refuses_to_move = false;

    const std::vector<std::pair<osdrop_result, WindowNotice>> cases{
        {OSDROP_ERROR_UNSUPPORTED_VERSION, WindowNotice::NeedsUpdate},
        {OSDROP_ERROR_NOT_PERMITTED, WindowNotice::Refused},
        {OSDROP_ERROR_INVALID_STATE, WindowNotice::Disconnected}};
    for (const auto& [error, expected] : cases) {
        world.share_error = error;
        send();
        EXPECT_EQ(notice(), expected);
        expect_back(app);
    }
}

TEST_F(WindowSharingTest, SendsNoMoreThanFourWindows) {
    std::vector<App> apps(5);
    for (App& each : apps) {
        front = &each;
        send();
    }
    EXPECT_EQ(notice(), WindowNotice::TooMany);
    EXPECT_EQ(shell.windows.size(), 4U);
    EXPECT_EQ(apps.back().place, kOriginal);
    sharing.bring_back(2);
    send();
    EXPECT_EQ(notice(), WindowNotice::None);
}

TEST_F(WindowSharingTest, PutsTheOtherComputersInputInTheWindowItIsIn) {
    const std::uint32_t id = send();
    osdrop_input move{};
    move.kind = OSDROP_INPUT_POINTER;
    sharing.input(id, move);
    EXPECT_TRUE(world.inputs.empty());
    EXPECT_FALSE(sharing.in_use());

    sharing.presence(id, true, false);
    EXPECT_TRUE(sharing.in_use());
    sharing.input(id, move);
    ASSERT_EQ(world.inputs.size(), 1U);
    EXPECT_EQ(world.inputs.front().x, kStageOrigin.x * 16);
    sharing.check_cursor();
    sharing.check_cursor();
    world.cursor_kind.reset();
    sharing.check_cursor();
    world.cursor_kind = OSDROP_CURSOR_TEXT;
    sharing.check_cursor();
    EXPECT_EQ(world.cursors,
              (std::vector<osdrop_cursor_kind>{OSDROP_CURSOR_ARROW, OSDROP_CURSOR_TEXT}));

    sharing.presence(id, true, true);
    sharing.presence(id, false, true);
    EXPECT_EQ(app.raises, 2) << "once for the keyboard";
    sharing.presence(id, false, false);
    EXPECT_TRUE(world.saw("cursor home"));
    EXPECT_FALSE(sharing.in_use());
}

TEST_F(WindowSharingTest, GivesTheCursorBackWithTheWindow) {
    const std::uint32_t id = send();
    osdrop_input move{};
    move.kind = OSDROP_INPUT_POINTER;
    sharing.presence(id, true, false);
    sharing.input(id, move);
    world.events.clear();
    sharing.bring_back(id);
    EXPECT_EQ(world.events.front(), "cursor home");
    sharing.input(id, move);
    EXPECT_EQ(world.inputs.size(), 1U);
}

} // namespace
