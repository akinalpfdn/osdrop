// OsdropService's rules for virtual monitors (DEVPLAN Phase 26): a monitor goes with its client,
// one that Windows holds on to is tried again, and Osplay's settings are left as they were.
#include <osdrop/win/monitor_keeper.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>

namespace {

namespace monitor = osdrop::win::monitor;
using monitor::Result;

constexpr monitor::Start kWindow{.width = 1600, .height = 1000};

class FakeSettings final : public monitor::DriverSettingsFile {
public:
    std::optional<std::string> read() override {
        return readable ? std::optional(contents) : std::nullopt;
    }
    bool write(const std::string& text) override {
        if (writable) {
            contents = text;
        }
        return writable;
    }
    void remove() override { contents.clear(); }

    std::string contents;
    bool readable = true;
    bool writable = true;
};

class FakeDevices final : public monitor::MonitorDevices {
public:
    explicit FakeDevices(FakeSettings& settings) : settings_(settings) {}

    Result prepare(std::size_t /*index*/) override { return prepared; }
    bool start(std::size_t index) override {
        read_at_start = settings_.contents;
        if (osplay_writes) {
            settings_.contents = *osplay_writes;
        }
        running.at(index) = true;
        return starts;
    }
    bool stop(std::size_t index) override {
        ++stops;
        if (held > 0) {
            --held;
            return false;
        }
        running.at(index) = false;
        return true;
    }
    bool is_running(std::size_t index) override { return running.at(index); }
    std::string instance(std::size_t index) override { return "DEVICE" + std::to_string(index); }

    std::array<bool, monitor::kMaxMonitors> running{};
    Result prepared = Result::Ok;
    bool starts = true;
    int held = 0; ///< how many times Windows refuses to let a monitor go
    int stops = 0;
    std::string read_at_start;
    std::optional<std::string> osplay_writes; ///< while the device starts

private:
    FakeSettings& settings_;
};

class MonitorKeeperTest : public testing::Test {
protected:
    [[nodiscard]] std::size_t running() const {
        return static_cast<std::size_t>(std::ranges::count(devices.running, true));
    }

    FakeSettings settings;
    FakeDevices devices{settings};
    monitor::MonitorKeeper keeper{devices, settings};
};

TEST_F(MonitorKeeperTest, StartsAMonitorAndNamesItsDevice) {
    EXPECT_EQ(keeper.handle(kWindow),
              (monitor::Reply{.result = Result::Ok, .monitor = 0, .device = "DEVICE0"}));
    EXPECT_EQ(keeper.handle(kWindow).monitor, 1);
    EXPECT_EQ(running(), 2U);
}

TEST_F(MonitorKeeperTest, TheDeviceReadsItsSizeAndOsplaysFileComesBack) {
    settings.contents = "osplay's";
    EXPECT_EQ(keeper.handle(kWindow).result, Result::Ok);
    EXPECT_NE(devices.read_at_start.find("<width>1600</width>"), std::string::npos);
    EXPECT_EQ(settings.contents, "osplay's");
}

TEST_F(MonitorKeeperTest, LeavesNoFileWhereThereWasNone) {
    EXPECT_EQ(keeper.handle(kWindow).result, Result::Ok);
    EXPECT_TRUE(settings.contents.empty());
}

TEST_F(MonitorKeeperTest, KeepsWhatOsplayWritesWhileTheDeviceStarts) {
    settings.contents = "before";
    devices.osplay_writes = "osplay's new session";
    EXPECT_EQ(keeper.handle(kWindow).result, Result::Ok);
    EXPECT_EQ(settings.contents, "osplay's new session");
}

TEST_F(MonitorKeeperTest, StopsOnlyMonitorsThatWereStarted) {
    EXPECT_EQ(keeper.handle(monitor::Stop{.monitor = 0}).result, Result::NotStarted);
    static_cast<void>(keeper.handle(kWindow));
    EXPECT_EQ(keeper.handle(monitor::Stop{.monitor = 0}).result, Result::Ok);
    EXPECT_EQ(keeper.handle(monitor::Stop{.monitor = 0}).result, Result::NotStarted);
    EXPECT_EQ(running(), 0U);
}

TEST_F(MonitorKeeperTest, HasALimitAndReusesWhatIsFree) {
    for (std::size_t i = 0; i < monitor::kMaxMonitors; ++i) {
        ASSERT_EQ(keeper.handle(kWindow).result, Result::Ok);
    }
    EXPECT_EQ(keeper.handle(kWindow).result, Result::NoMonitorLeft);
    static_cast<void>(keeper.handle(monitor::Stop{.monitor = 3}));
    EXPECT_EQ(keeper.handle(kWindow).monitor, 3);
}

TEST_F(MonitorKeeperTest, TriesAgainWhenWindowsHoldsAMonitor) {
    static_cast<void>(keeper.handle(kWindow));
    devices.held = 2;
    EXPECT_EQ(keeper.handle(monitor::Stop{.monitor = 0}).result, Result::DeviceFailed);
    EXPECT_FALSE(keeper.tidy());
    EXPECT_TRUE(keeper.tidy());
    EXPECT_EQ(running(), 0U);
}

TEST_F(MonitorKeeperTest, AMonitorThatIsStillThereIsNotGivenOutAgain) {
    static_cast<void>(keeper.handle(kWindow));
    devices.held = 2;
    static_cast<void>(keeper.handle(monitor::Stop{.monitor = 0}));
    EXPECT_EQ(keeper.handle(kWindow).monitor, 1);
}

TEST_F(MonitorKeeperTest, EveryMonitorGoesWithTheClient) {
    static_cast<void>(keeper.handle(kWindow));
    static_cast<void>(keeper.handle(kWindow));
    keeper.release_all();
    EXPECT_EQ(running(), 0U);
}

TEST_F(MonitorKeeperTest, AMonitorLeftByACrashGoesWhenTheServiceStarts) {
    devices.running.at(2) = true;
    keeper.release_all();
    EXPECT_EQ(running(), 0U);
    EXPECT_EQ(devices.stops, 1); // the others were not touched
}

TEST_F(MonitorKeeperTest, AFailedStartLeavesNothingBehind) {
    settings.contents = "osplay's";
    devices.starts = false;
    EXPECT_EQ(keeper.handle(kWindow).result, Result::DeviceFailed);
    EXPECT_EQ(running(), 0U);
    EXPECT_EQ(settings.contents, "osplay's");
    devices.starts = true;
    EXPECT_EQ(keeper.handle(kWindow).monitor, 0);
}

TEST_F(MonitorKeeperTest, SaysWhyNothingStarted) {
    devices.prepared = Result::DriverMissing;
    EXPECT_EQ(keeper.handle(kWindow).result, Result::DriverMissing);
    devices.prepared = Result::Ok;
    settings.writable = false;
    EXPECT_EQ(keeper.handle(kWindow).result, Result::SettingsFailed);
    settings.readable = false;
    EXPECT_EQ(keeper.handle(kWindow).result, Result::SettingsFailed);
    EXPECT_EQ(running(), 0U);
}

TEST_F(MonitorKeeperTest, AnswersWhatItCannotRead) {
    const auto reply = [this](const monitor::Bytes& bytes) {
        return monitor::decode_reply(keeper.handle(bytes)).value().result;
    };
    auto bytes = monitor::encode(monitor::Request{kWindow});
    EXPECT_EQ(reply(bytes), Result::Ok);
    bytes[4] = 9;
    EXPECT_EQ(reply(bytes), Result::UnsupportedVersion);
    EXPECT_EQ(reply({}), Result::Malformed);
}

} // namespace
